#include <Arduino.h>
#include <esp32-hal-log.h>
#include <new>

#include "RtspServer.h"
#include "Settings.h"
#include "mem_caps.h"

namespace {

constexpr char kBusyResponse[] = "RTSP/1.0 503 Service Unavailable\r\n\r\n";

void trackFd(int fd, fd_set *set, int *maxFd) {
  if (fd >= 0 && set != nullptr) {
    FD_SET(fd, set);
    if (fd > *maxFd) *maxFd = fd;
  }
}

}  // namespace

bool RtspServer::begin() {
  listener_ = net::listenTcp(settings::rtspPort(), int(cfg::kMaxRtspSessions));
  if (!listener_) return false;
  if (sessions_ == nullptr) {
    sessions_ = static_cast<RtspSession *>(memcaps::malloc(sizeof(RtspSession) * cfg::kMaxRtspSessions));
    if (sessions_ == nullptr) {
      listener_.reset();
      log_e("cannot allocate %u RTSP session slots", unsigned(cfg::kMaxRtspSessions));
      return false;
    }
    for (size_t i = 0; i < cfg::kMaxRtspSessions; ++i) new (&sessions_[i]) RtspSession();
  }
  udpRtp_ = net::bindUdp(cfg::kRtpServerPort);
  udpRtcp_ = net::bindUdp(uint16_t(cfg::kRtpServerPort + 1));
  if (!udpRtp_ || !udpRtcp_) {
    log_w("UDP transport unavailable: clients must use RTSP over TCP");
    udpRtp_.reset();
    udpRtcp_.reset();
  }
  shared_.udpRtp = &udpRtp_;
  shared_.udpRtcp = &udpRtcp_;
  shared_.udpServerPort = cfg::kRtpServerPort;
  log_i("RTSP server on port %u (UDP %s)", unsigned(settings::rtspPort()), udpRtp_ ? "enabled" : "disabled");
  return true;
}

bool RtspServer::rebind() {
  listener_.reset();
  listener_ = net::listenTcp(settings::rtspPort(), int(cfg::kMaxRtspSessions));
  if (!listener_) {
    log_e("cannot listen on RTSP port %u", unsigned(settings::rtspPort()));
    return false;
  }
  log_i("RTSP server rebinded on port %u", unsigned(settings::rtspPort()));
  return true;
}

void RtspServer::end() {
  if (sessions_ != nullptr) {
    for (size_t i = 0; i < cfg::kMaxRtspSessions; ++i) {
      sessions_[i].close("server stopped");
      sessions_[i].~RtspSession();
    }
    memcaps::free(sessions_);
    sessions_ = nullptr;
  }
  listener_.reset();
  udpRtp_.reset();
  udpRtcp_.reset();
}

bool RtspServer::wantsFrames() const {
  if (sessions_ == nullptr) return false;
  for (size_t i = 0; i < cfg::kMaxRtspSessions; ++i) {
    if (sessions_[i].playing()) return true;
  }
  return false;
}

size_t RtspServer::sessionCount() const {
  if (sessions_ == nullptr) return 0;
  size_t n = 0;
  for (size_t i = 0; i < cfg::kMaxRtspSessions; ++i) n += sessions_[i].active() ? 1 : 0;
  return n;
}

void RtspServer::collectFds(fd_set *readFds, fd_set *writeFds, int *maxFd) const {
  trackFd(listener_.fd(), readFds, maxFd);
  trackFd(udpRtp_.fd(), readFds, maxFd);
  trackFd(udpRtcp_.fd(), readFds, maxFd);
  if (sessions_ == nullptr) return;
  for (size_t i = 0; i < cfg::kMaxRtspSessions; ++i) {
    const RtspSession &s = sessions_[i];
    if (!s.active()) continue;
    trackFd(s.socketFd(), readFds, maxFd);
    if (s.wantsWrite()) trackFd(s.socketFd(), writeFds, maxFd);
  }
}

bool RtspServer::hasPendingWork() const {
  if (sessions_ == nullptr) return false;
  for (size_t i = 0; i < cfg::kMaxRtspSessions; ++i) {
    if (sessions_[i].hasPendingUdp()) return true;
  }
  return false;
}

void RtspServer::acceptClients(uint32_t nowMs) {
  if (sessions_ == nullptr) return;
  for (;;) {
    sockaddr_in peer = {};
    net::Socket client = net::acceptClient(listener_, &peer);
    if (!client) return;
    RtspSession *slot = nullptr;
    for (size_t i = 0; i < cfg::kMaxRtspSessions; ++i) {
      if (!sessions_[i].active()) {
        slot = &sessions_[i];
        break;
      }
    }
    if (slot == nullptr) {
      net::sendSome(client, kBusyResponse, sizeof(kBusyResponse) - 1);
      log_w("RTSP client rejected: %u sessions already active", unsigned(cfg::kMaxRtspSessions));
      continue;  // Socket destructor closes it
    }
    slot->open(static_cast<net::Socket &&>(client), peer, nowMs);
  }
}

void RtspServer::drainUdp(uint32_t nowMs) {
  if (sessions_ == nullptr) return;
  // Incoming RTCP receiver reports keep UDP sessions alive; RTP socket input is
  // discarded so that its receive queue never fills up.
  uint8_t buf[256];
  for (net::Socket *s : {&udpRtcp_, &udpRtp_}) {
    if (!s->valid()) continue;
    for (int i = 0; i < 8; ++i) {
      sockaddr_in from = {};
      socklen_t len = sizeof(from);
      const ssize_t n = recvfrom(s->fd(), buf, sizeof(buf), MSG_DONTWAIT, reinterpret_cast<sockaddr *>(&from), &len);
      if (n < 0) break;
      for (size_t j = 0; j < cfg::kMaxRtspSessions; ++j) {
        if (sessions_[j].matchesUdpPeer(from)) sessions_[j].touch(nowMs);
      }
    }
  }
}

void RtspServer::poll(uint32_t nowMs, uint64_t nowUs, FrameHub &hub) {
  if (!listener_ || sessions_ == nullptr) return;
  acceptClients(nowMs);
  drainUdp(nowMs);
  for (size_t i = 0; i < cfg::kMaxRtspSessions; ++i) sessions_[i].poll(nowMs, nowUs, hub, shared_);
}

#include <WiFi.h>
#include <SPIFFS.h>
#include <time.h>

#include "HttpMjpegServer.h"

#include <esp_system.h>
#include <esp32-hal-log.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "Auth.h"
#include "Camera.h"
#include "Flashlight.h"
#include "HttpQuery.h"
#include "LogCapture.h"
#include "Onvif.h"
#include "Ptz.h"
#include "Settings.h"
#include "Supervisor.h"
#include "WifiLink.h"
#include "mem_caps.h"
#include "webpage.h"

// PlatformIO environment name, injected by platformio.ini for /status.
#ifndef XCAM_PIOENV
#define XCAM_PIOENV "unknown"
#endif

namespace {

constexpr uint32_t kRequestTimeoutMs = 5000;
constexpr uint32_t kNoFrameTimeoutMs = 10000;
constexpr char kBoundary[] = "esp32camframe";
constexpr char kBusy[] = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
constexpr size_t kStatusCapacity = 1536;  // /status JSON, built on the heap

bool startsWith(const char *s, const char *prefix) { return strncmp(s, prefix, strlen(prefix)) == 0; }

// "GET /path " or "GET /path?query"
bool isGet(const char *request, const char *path) {
  if (!startsWith(request, "GET ")) return false;
  const size_t n = strlen(path);
  return strncmp(request + 4, path, n) == 0 && (request[4 + n] == ' ' || request[4 + n] == '?');
}

// "Authorization: <scheme> <credentials>" header value, as a view into `req`.
std::string_view authHeader(const char *req) {
  size_t len = 0;
  const char *v = httpquery::headerValue(req, "Authorization", &len);
  return v != nullptr ? std::string_view(v, len) : std::string_view();
}

bool wantsKeepAlive(const char *req) {
  size_t clen = 0;
  const char *conn = httpquery::headerValue(req, "Connection", &clen);
  if (conn != nullptr) {
    if (clen >= 5) {
      for (size_t i = 0; i + 5 <= clen; ++i) {
        if ((conn[i] | 32) == 'c' && (conn[i + 1] | 32) == 'l' && (conn[i + 2] | 32) == 'o' &&
            (conn[i + 3] | 32) == 's' && (conn[i + 4] | 32) == 'e') {
          return false;
        }
      }
    }
    return true;
  }
  const char *eol = strstr(req, "\r\n");
  return eol != nullptr && eol - req >= 8 && memcmp(eol - 8, "HTTP/1.1", 8) == 0;
}

const char *connHeader(bool ka) { return ka ? "keep-alive" : "close"; }

void trackFd(int fd, fd_set *set, int *maxFd) {
  if (fd >= 0 && set != nullptr) {
    FD_SET(fd, set);
    if (fd > *maxFd) *maxFd = fd;
  }
}

// Persists a framesize then applies it live; rolls back when the sensor
// rejects the value so settings and hardware never disagree.
bool applyFrameSize(int fs) {
  if (!settings::setFrameSize(fs)) return false;
  if (camera::running() && !camera::setFrameSize(settings::frameSize())) {
    settings::setFrameSize(int(camera::frameSize()));
    return false;
  }
  return true;
}

bool applyQuality(int q) {
  if (!settings::setJpegQuality(q)) return false;
  if (camera::running() && !camera::setQuality(settings::jpegQuality())) {
    settings::setJpegQuality(camera::jpegQuality());
    return false;
  }
  return true;
}

const char *frameSizeName(int fs) {
  switch (framesize_t(fs)) {
    case FRAMESIZE_QVGA: return "QVGA 320x240";
    case FRAMESIZE_320X320: return "320x320";
    case FRAMESIZE_CIF: return "CIF 400x296";
    case FRAMESIZE_HVGA: return "HVGA 480x320";
    case FRAMESIZE_VGA: return "VGA 640x480";
    case FRAMESIZE_SVGA: return "SVGA 800x600";
    case FRAMESIZE_XGA: return "XGA 1024x768";
    case FRAMESIZE_HD: return "HD 1280x720";
    case FRAMESIZE_SXGA: return "SXGA 1280x1024";
    case FRAMESIZE_UXGA: return "UXGA 1600x1200";
    default: return "?";
  }
}

// Sensor output dimensions for a framesize (0,0 when unknown).
void frameSizeDims(int fs, int *w, int *h) {
  *w = *h = 0;
  switch (framesize_t(fs)) {
    case FRAMESIZE_QVGA: *w = 320; *h = 240; break;
    case FRAMESIZE_320X320: *w = 320; *h = 320; break;
    case FRAMESIZE_CIF: *w = 400; *h = 296; break;
    case FRAMESIZE_HVGA: *w = 480; *h = 320; break;
    case FRAMESIZE_VGA: *w = 640; *h = 480; break;
    case FRAMESIZE_SVGA: *w = 800; *h = 600; break;
    case FRAMESIZE_XGA: *w = 1024; *h = 768; break;
    case FRAMESIZE_HD: *w = 1280; *h = 720; break;
    case FRAMESIZE_SXGA: *w = 1280; *h = 1024; break;
    case FRAMESIZE_UXGA: *w = 1600; *h = 1200; break;
    default: break;
  }
}

// JSON description of the adjustable settings (never exposes the password).
size_t settingsJson(char *out, size_t cap) {
  static const int kSizes[] = {FRAMESIZE_QVGA,  FRAMESIZE_320X320, FRAMESIZE_CIF,
                               FRAMESIZE_HVGA,  FRAMESIZE_VGA,      FRAMESIZE_SVGA,
                               FRAMESIZE_XGA,   FRAMESIZE_HD,      FRAMESIZE_SXGA,
                               FRAMESIZE_UXGA};
  const settings::ImageCtl &im = settings::imageCtl();
  int n = snprintf(out, cap,
                   "{\"frameSize\":%d,\"frameSizeName\":\"%s\",\"quality\":%d,\"auth\":%s,"
                   "\"authHttp\":%s,\"authRtsp\":false,"
                   "\"user\":\"%s\",\"rtspPort\":%u,\"rtspPath\":\"%s\","
                   "\"panPin\":%d,\"tiltPin\":%d,\"tcpbuf\":%u,"
                   "\"ctl\":{\"flipV\":%s,\"flipH\":%s,\"brightness\":%d,\"contrast\":%d,"
                   "\"saturation\":%d,\"sharpness\":%d,\"effect\":%d,\"awb\":%s,\"awbGain\":%s,"
                   "\"aec\":%s,\"agc\":%s,\"aeLevel\":%d,\"exposure\":%u,\"gain\":%u},"
                   "\"maxFrameSize\":%d,\"psram\":%s,"
                   "\"frameSizes\":[",
                   int(camera::running() ? camera::frameSize() : settings::frameSize()),
                   frameSizeName(int(camera::running() ? camera::frameSize() : settings::frameSize())),
                   camera::running() ? camera::jpegQuality() : settings::jpegQuality(),
                   settings::httpAuth() ? "true" : "false",
                   settings::httpAuth() ? "true" : "false",
                   settings::rtspUser().c_str(),
                   unsigned(settings::rtspPort()), settings::rtspPath().c_str(),
                   settings::panPin(), settings::tiltPin(), unsigned(settings::tcpExtra()),
                   im.flipV ? "true" : "false", im.flipH ? "true" : "false",
                   int(im.brightness), int(im.contrast), int(im.saturation),
                   int(im.sharpness), int(im.effect),
                   im.awb ? "true" : "false", im.awbGain ? "true" : "false",
                   im.aec ? "true" : "false", im.agc ? "true" : "false",
                   int(im.aeLevel), unsigned(im.exposure), unsigned(im.gain),
                   int(settings::maxFrameSize()),
                   memcaps::hasPsram() ? "true" : "false");
  for (size_t i = 0; i < sizeof(kSizes) / sizeof(kSizes[0]) && size_t(n) < cap; ++i) {
    n += snprintf(out + n, cap - size_t(n), "%s{\"v\":%d,\"n\":\"%s\"}", i == 0 ? "" : ",", kSizes[i],
                  frameSizeName(kSizes[i]));
  }
  if (size_t(n) < cap) n += snprintf(out + n, cap - size_t(n), "]}");
  return size_t(n);
}

}  // namespace

bool HttpMjpegServer::begin() {
  listener_ = net::listenTcp(cfg::kHttpPort, int(cfg::kMaxHttpClients));
  if (!listener_) return false;
  clients_ = static_cast<Client *>(memcaps::malloc(sizeof(Client) * cfg::kMaxHttpClients));
  if (clients_ == nullptr) {
    listener_.reset();
    log_e("cannot allocate %u HTTP client slots", unsigned(cfg::kMaxHttpClients));
    return false;
  }
  for (size_t i = 0; i < cfg::kMaxHttpClients; ++i) new (&clients_[i]) Client();
  log_i("HTTP server on port %u (/mjpeg, /jpg)", unsigned(cfg::kHttpPort));
  return true;
}

void HttpMjpegServer::end() {
  if (clients_ != nullptr) {
    for (size_t i = 0; i < cfg::kMaxHttpClients; ++i) {
      close(clients_[i]);
      clients_[i].~Client();
    }
    memcaps::free(clients_);
    clients_ = nullptr;
  }
  listener_.reset();
}

bool HttpMjpegServer::wantsFrames() const {
  if (clients_ == nullptr) return false;
  for (size_t i = 0; i < cfg::kMaxHttpClients; ++i) {
    const Client &c = clients_[i];
    if (c.sock.valid() && (c.mode == Mode::kStream || c.mode == Mode::kSnapshot)) return true;
  }
  return false;
}

void HttpMjpegServer::collectFds(fd_set *readFds, fd_set *writeFds, int *maxFd) const {
  trackFd(listener_.fd(), readFds, maxFd);
  if (clients_ == nullptr) return;
  for (size_t i = 0; i < cfg::kMaxHttpClients; ++i) {
    const Client &c = clients_[i];
    if (!c.sock.valid()) continue;
    trackFd(c.sock.fd(), readFds, maxFd);
    if (!c.out.empty() && !c.out.isThrottled()) {
      trackFd(c.sock.fd(), writeFds, maxFd);
    }
  }
}

void HttpMjpegServer::close(Client &c, const char *why) {
  if (why != nullptr && (c.mode == Mode::kStream || c.mode == Mode::kSnapshot)) {
    log_w("video client dropped: %s", why);
    net::abortConnection(c.sock);  // do not keep its video queued
  }
  c.out.clear();  // first: it may point into the frame slot
  c.frame.reset();
  c.sock.reset();
  c.boost.release();
  c.mode = Mode::kRequest;
  c.rxLen = 0;
  memcaps::free(c.ownedBody);
  c.ownedBody = nullptr;
  memcaps::free(c.onvifBody);
  c.onvifBody = nullptr;
  c.onvifLen = 0;
  c.onvifGot = 0;
  c.postSettings = false;
  c.keepAlive = false;
  c.soapAction[0] = '\0';
}

void HttpMjpegServer::acceptClients(uint32_t nowMs) {
  for (;;) {
    net::Socket s = net::acceptClient(listener_, nullptr);
    if (!s) return;
    Client *slot = nullptr;
    for (size_t i = 0; i < cfg::kMaxHttpClients; ++i) {
      if (!clients_[i].sock.valid()) {
        slot = &clients_[i];
        break;
      }
    }
    if (slot == nullptr) {
      // Reclaim an idle keep-alive slot before refusing a new connection.
      for (size_t i = 0; i < cfg::kMaxHttpClients; ++i) {
        Client &c = clients_[i];
        if (c.sock.valid() && c.mode == Mode::kRequest && c.keepAlive && c.rxLen == 0 && c.out.empty()) {
          close(c);
          slot = &c;
          break;
        }
      }
    }
    if (slot == nullptr) {
      net::sendSome(s, kBusy, sizeof(kBusy) - 1);
      continue;  // Socket destructor closes it
    }
    slot->sock = static_cast<net::Socket &&>(s);
    slot->mode = Mode::kRequest;
    slot->postSettings = false;
    slot->keepAlive = false;
    slot->soapAction[0] = '\0';
    slot->rxLen = 0;
    slot->lastSequence = 0;
    slot->sinceMs = nowMs;
  }
}

void HttpMjpegServer::handleRequest(Client &c, FrameHub &hub, size_t rtspSessions) {
  char response[768];
  int n = 0;
  c.keepAlive = wantsKeepAlive(c.rx);
  const Mode replyMode = c.keepAlive ? Mode::kKeepAliveReply : Mode::kClosing;
  // HTTP Basic protection for the web UI / MJPEG / API (settings::httpAuth).
  // POST /onvif/ stays open: NVR/ONVIF clients cannot do HTTP auth and the
  // endpoint exposes metadata only, never the video.
  // Recovery paths reachable without auth so a locked-out device can always
  // be recovered from the LAN: ?factory=1 wipes everything, ?authreset=1 only
  // disables authentication and restores the default credentials. Neither may
  // be combined with another parameter (export would leak the password).
  if (settings::httpAuth() && !httpquery::isRecoveryRequest(c.rx) && !startsWith(c.rx, "POST /onvif/") &&
      !auth::basicOk(authHeader(c.rx), settings::rtspUser(), settings::rtspPass())) {
    static const char unauth[] =
        "HTTP/1.1 401 Unauthorized\r\nWWW-Authenticate: Basic realm=\"esp32xcam\"\r\n"
        "Connection: close\r\nContent-Length: 0\r\n\r\n";
    c.out.append(unauth, sizeof(unauth) - 1);
    c.mode = Mode::kClosing;
    return;
  }
  if (isGet(c.rx, "/status")) {
    // The JSON outgrows any comfortable stack buffer: one heap block, kept.
    static char *body = nullptr;
    if (body == nullptr) body = static_cast<char *>(memcaps::malloc(kStatusCapacity));
    const FrameHub::Stats t = hub.peekTotals();
    int iw = 0, ih = 0;
    frameSizeDims(int(camera::running() ? camera::frameSize() : settings::frameSize()), &iw, &ih);
    // Read once: querying the chip pauses both cores, not something to do on
    // every poll while video is flowing.
    static const uint32_t flashChip = [] {
      uint32_t size = 0;
      return esp_flash_get_physical_size(nullptr, &size) == ESP_OK ? size : 0u;
    }();
    const int b = body == nullptr ? -1 : snprintf(
        body, kStatusCapacity,
        "{\"camera\":{\"running\":%s,\"pid\":\"0x%04x\",\"initError\":%d},"
        "\"frames\":{\"captured\":%lu,\"lastSize\":%u,\"captureFailed\":%lu,"
        "\"rtpRejected\":%lu,\"noFreeSlot\":%lu,\"grabStalls\":%lu,"
        "\"maxGrabMs\":%lu,\"lastJpegError\":\"%s\"},"
        "\"mem\":{\"heap\":%u,\"minHeap\":%u,\"maxBlock\":%u,\"psram\":%u},"
        "\"net\":{\"rssi\":%d,\"channel\":%d,\"txPower\":%d,\"rtspSessions\":%u,"
        "\"tcpbuf\":%u,\"enlargedSockets\":%u},"
        "\"sys\":{\"host\":\"%s\",\"uptimeS\":%lu,\"ip\":\"%s\",\"mac\":\"%s\",\"resetReason\":%d,"
        "\"crashRestarts\":%u,\"wifiRestarts\":%u},"
        "\"ptz\":{\"running\":%s,\"pan\":%d,\"tilt\":%d,"
        "\"panPin\":%d,\"tiltPin\":%d},"
        "\"flash\":{\"running\":%s,\"on\":%s},"
        "\"image\":{\"frameSize\":%d,\"quality\":%d,\"auth\":%s,"
        "\"rtspPort\":%u,\"rtspPath\":\"%s\",\"w\":%d,\"h\":%d},"
        "\"build\":{\"env\":\"%s\",\"board\":\"%s\",\"chip\":\"%s\",\"flash\":%u,"
        "\"flashChip\":%u,\"psramSize\":%u,\"built\":\"%s %s\"}}\n",
        camera::running() ? "true" : "false", unsigned(camera::sensorPid()), camera::lastInitError(),
        static_cast<unsigned long>(t.captured), unsigned(t.lastSize),
        static_cast<unsigned long>(t.captureFailed), static_cast<unsigned long>(t.rtpRejected),
        static_cast<unsigned long>(t.noFreeSlot), static_cast<unsigned long>(t.grabStalls),
        static_cast<unsigned long>(t.maxGrabMs), rtpjpeg::toString(hub.lastJpegError()),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)),
        unsigned(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)), WiFi.RSSI(), int(WiFi.channel()),
        int(WiFi.getTxPower()), unsigned(rtspSessions), unsigned(settings::tcpExtra()),
        net::SendBoost::active(), wifilink::hostname(), static_cast<unsigned long>(millis() / 1000),
        WiFi.localIP().toString().c_str(), WiFi.macAddress().c_str(), int(esp_reset_reason()),
        unsigned(supervisor::crashRestarts()), unsigned(supervisor::wifiRestarts()),
        ptz::running() ? "true" : "false", ptz::pan(), ptz::tilt(), settings::panPin(), settings::tiltPin(),
        flashlight::running() ? "true" : "false", flashlight::on() ? "true" : "false",
        int(camera::running() ? camera::frameSize() : settings::frameSize()),
        camera::running() ? camera::jpegQuality() : settings::jpegQuality(),
        settings::httpAuth() ? "true" : "false", unsigned(settings::rtspPort()),
        settings::rtspPath().c_str(), iw, ih, XCAM_PIOENV, board::kName, ESP.getChipModel(),
        unsigned(ESP.getFlashChipSize()), unsigned(flashChip), unsigned(ESP.getPsramSize()), __DATE__, __TIME__);
    c.mode = replyMode;
    if (b <= 0 || size_t(b) >= kStatusCapacity) {
      static const char e[] = "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
      c.out.append(e, sizeof(e) - 1);
      c.mode = Mode::kClosing;
      return;
    }
    n = snprintf(response, sizeof(response),
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: %s\r\n"
                 "Content-Length: %d\r\n\r\n",
                 connHeader(c.keepAlive), b);
    if (!c.out.append(response, size_t(n)) || !c.out.append(body, size_t(b))) {
      c.out.clear();
      c.mode = Mode::kClosing;
    }
    return;
  } else if (isGet(c.rx, "/ptz/home")) {
    ptz::home();
    const int b = snprintf(response + 200, sizeof(response) - 200,
                           "{\"pan\":%d,\"tilt\":%d}\n", ptz::pan(), ptz::tilt());
    n = snprintf(response, 200,
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: %s\r\n"
                 "Content-Length: %d\r\n\r\n",
                 connHeader(c.keepAlive), b);
    memcpy(response + n, response + 200, size_t(b));
    n += b;
    c.mode = replyMode;
  } else if (isGet(c.rx, "/ptz")) {
    const char *q = strstr(c.rx, "/ptz?");
    if (q != nullptr) {
      const char *pp = strstr(q, "pan=");
      const char *tt = strstr(q, "tilt=");
      const char *pv = strstr(q, "panvel=");
      const char *tv = strstr(q, "tiltvel=");
      if (pp != nullptr) ptz::setPan(atoi(pp + 4));
      if (tt != nullptr) ptz::setTilt(atoi(tt + 5));
      if (pv != nullptr || tv != nullptr) {
        ptz::continuous(pv != nullptr ? float(atof(pv + 7)) : 0.0f,
                        tv != nullptr ? float(atof(tv + 9)) : 0.0f);
      }
    }
    const int b = snprintf(response + 200, sizeof(response) - 200,
                           "{\"pan\":%d,\"tilt\":%d}\n", ptz::pan(), ptz::tilt());
    n = snprintf(response, 200,
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: %s\r\n"
                 "Content-Length: %d\r\n\r\n",
                 connHeader(c.keepAlive), b);
    memcpy(response + n, response + 200, size_t(b));
    n += b;
    c.mode = replyMode;
  } else if (isGet(c.rx, "/flashlight")) {
    // GET /flashlight        -> {"running":bool,"on":bool}
    // GET /flashlight?on=0|1 -> sets the LED, same JSON reply
    char on[4];
    if (httpquery::param(c.rx, "on", on, sizeof(on)) != nullptr) flashlight::set(atoi(on) != 0);
    const int b = snprintf(response + 200, sizeof(response) - 200,
                           "{\"running\":%s,\"on\":%s}\n",
                           flashlight::running() ? "true" : "false",
                           flashlight::on() ? "true" : "false");
    n = snprintf(response, 200,
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: %s\r\n"
                 "Content-Length: %d\r\n\r\n",
                 connHeader(c.keepAlive), b);
    memcpy(response + n, response + 200, size_t(b));
    n += b;
    c.mode = replyMode;
  } else if (startsWith(c.rx, "POST /onvif/") || startsWith(c.rx, "POST /settings")) {
    c.postSettings = startsWith(c.rx, "POST /settings");
    c.soapAction[0] = '\0';
    if (!c.postSettings) {
      size_t saLen = 0;
      const char *action = httpquery::headerValue(c.rx, "SOAPAction", &saLen);
      if (action != nullptr && saLen > 0) {
        if (saLen >= 2 && action[0] == '"' && action[saLen - 1] == '"') {
          ++action;
          saLen -= 2;
        }
        const size_t cp = saLen < sizeof(c.soapAction) - 1 ? saLen : sizeof(c.soapAction) - 1;
        memcpy(c.soapAction, action, cp);
        c.soapAction[cp] = '\0';
      }
    }
    size_t clLen = 0;
    const char *cl = httpquery::headerValue(c.rx, "Content-Length", &clLen);
    long parsedLen = 0;
    if (cl != nullptr && clLen > 0) {
      char num[16];
      const size_t cp = clLen < sizeof(num) - 1 ? clLen : sizeof(num) - 1;
      memcpy(num, cl, cp);
      num[cp] = '\0';
      parsedLen = strtol(num, nullptr, 10);
    }
    if (parsedLen <= 0 || parsedLen > 3072) {
      static const char bad[] = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
      c.out.append(bad, sizeof(bad) - 1);
      c.mode = Mode::kClosing;
      return;
    }
    if (c.onvifBody == nullptr) {
      c.onvifBody = static_cast<uint8_t *>(memcaps::malloc(3072));
      if (c.onvifBody == nullptr) {
        static const char e[] = "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
        net::sendSome(c.sock, e, sizeof(e) - 1);
        close(c);
        return;
      }
    }
    c.onvifLen = uint16_t(parsedLen);
    const char *he = strstr(c.rx, "\r\n\r\n");
    const size_t hdrEnd = he != nullptr ? size_t(he - c.rx) + 4 : c.rxLen;
    size_t already = c.rxLen > hdrEnd ? c.rxLen - hdrEnd : 0;
    if (already > c.onvifLen) already = c.onvifLen;
    memcpy(c.onvifBody, c.rx + hdrEnd, already);
    c.onvifGot = uint16_t(already);
    c.rxLen = 0;
    c.mode = Mode::kOnvifRx;
    c.sinceMs = millis();
    return;
  } else if (isGet(c.rx, "/favicon.ico")) {
    n = snprintf(response, sizeof(response),
                 "HTTP/1.1 204 No Content\r\nConnection: %s\r\n\r\n", connHeader(c.keepAlive));
    c.out.append(response, size_t(n));
    c.mode = replyMode;
    return;
  } else if (isGet(c.rx, "/logview")) {
    // Standalone log console (gzipped in PROGMEM).
    const int hn = snprintf(response, sizeof(response),
                            "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                            "Content-Encoding: gzip\r\nCache-Control: no-store\r\n"
                            "Connection: close\r\nContent-Length: %u\r\n\r\n",
                            unsigned(sizeof(kLogViewHtmlGz)));
    c.out.append(response, size_t(hn));
    c.out.appendExternal(kLogViewHtmlGz, sizeof(kLogViewHtmlGz));
    c.mode = Mode::kClosing;
    return;
  } else if (isGet(c.rx, "/logs")) {
    // Last ~24 KB of firmware log (ESP_LOG + Arduino log_* via wrap), plain text.
    char clv[8];
    if (httpquery::param(c.rx, "clear", clv, sizeof(clv)) != nullptr && atoi(clv) != 0) {
      logcap::clear();
      n = snprintf(response, sizeof(response),
                   "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\n"
                   "Connection: %s\r\nContent-Length: 2\r\n\r\nok",
                   connHeader(c.keepAlive));
      c.out.append(response, size_t(n));
      c.mode = replyMode;
      return;
    }
    // Per-request buffer: avoids sharing a static buffer across concurrent
    // /logs clients; small incremental replies go straight into c.out and free
    // immediately.
    uint8_t *logBuf = static_cast<uint8_t *>(memcaps::malloc(24 * 1024 + 1));
    if (logBuf == nullptr) {
      static const char e[] = "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
      c.out.append(e, sizeof(e) - 1);
      c.mode = Mode::kClosing;
    } else {
      char sv[12];
      uint32_t pos = logcap::total();
      const bool inc = httpquery::param(c.rx, "since", sv, sizeof(sv)) != nullptr;
      const size_t bl = inc
          ? logcap::dumpSince(reinterpret_cast<char *>(logBuf), 24 * 1024,
                              uint32_t(strtoul(sv, nullptr, 10)), &pos)
          : logcap::dump(reinterpret_cast<char *>(logBuf), 24 * 1024);
      const int hn = snprintf(response, sizeof(response),
                              "HTTP/1.1 200 OK\r\nContent-Type: text/plain; charset=utf-8\r\n"
                              "Cache-Control: no-store\r\nX-Log-Pos: %lu\r\n"
                              "Connection: %s\r\nContent-Length: %u\r\n\r\n",
                              (unsigned long)pos, connHeader(c.keepAlive), unsigned(bl));
      c.out.append(response, size_t(hn));
      if (bl <= c.out.room()) {
        c.out.append(logBuf, bl);
        memcaps::free(logBuf);
      } else {
        c.out.appendExternal(logBuf, bl);
        c.ownedBody = logBuf;  // freed once flushed
      }
      c.mode = replyMode;
    }
    return;
  } else if (isGet(c.rx, "/snap")) {
    // Reuse a fresh frame from FrameHub when streaming so we do not steal a DMA
    // buffer; fall back to a direct grab when idle.
    FrameRef ref = hub.latestSnapshot();
    CameraFrame fb;
    const uint8_t *jpgData = nullptr;
    size_t jpgLen = 0;
    if (ref) {
      jpgData = ref->data;
      jpgLen = ref->length;
    } else if (camera::running()) {
      fb = camera::grab();
      if (fb) {
        jpgData = fb->buf;
        jpgLen = fb->len;
      }
    }
    if (jpgData == nullptr || jpgLen == 0) {
      static const char e[] = "HTTP/1.1 503 Service Unavailable\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
      c.out.append(e, sizeof(e) - 1);
      c.mode = Mode::kClosing;
      return;
    }
    const time_t now = time(nullptr);
    char name[48];
    if (now > 1700000000) {
      struct tm tmv;
      gmtime_r(&now, &tmv);
      snprintf(name, sizeof(name), "/snap_%04d%02d%02d_%02d%02d%02d.jpg", tmv.tm_year + 1900,
               tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec);
    } else {
      snprintf(name, sizeof(name), "/snap_%08lx.jpg", (unsigned long)millis());
    }
    File f = SPIFFS.open(name, FILE_WRITE);
    if (!f) {
      static const char e[] = "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
      c.out.append(e, sizeof(e) - 1);
      c.mode = Mode::kClosing;
      return;
    }
    const size_t written = f.write(jpgData, jpgLen);
    f.close();
    fb.release();
    ref.reset();
    const int b = snprintf(response + 200, sizeof(response) - 200,
                           "{\"saved\":\"%s\",\"size\":%u}\n", name + 1, unsigned(written));
    n = snprintf(response, 200,
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: %s\r\n"
                 "Content-Length: %d\r\n\r\n",
                 connHeader(c.keepAlive), b);
    memcpy(response + n, response + 200, size_t(b));
    n += b;
    c.mode = replyMode;
  } else if (isGet(c.rx, "/files")) {
    // JSON list of JPEG snapshots stored on SPIFFS.
    char body[1400];
    int bl = snprintf(body, sizeof(body), "[\n");
    File dir = SPIFFS.open("/");
    if (dir) {
      File f = dir.openNextFile();
      bool first = true;
      while (f && bl < int(sizeof(body)) - 80) {
        const String fn = f.name();
        if (fn.endsWith(".jpg")) {
          bl += snprintf(body + bl, sizeof(body) - size_t(bl), "%s{\"name\":\"%s\",\"size\":%u}",
                         first ? "" : ",", fn.c_str(), unsigned(f.size()));
          first = false;
        }
        f.close();
        f = dir.openNextFile();
      }
      dir.close();
    }
    if (bl < int(sizeof(body))) bl += snprintf(body + bl, sizeof(body) - size_t(bl), "\n]\n");
    n = snprintf(response, sizeof(response),
                 "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                 "Content-Length: %d\r\n\r\n%s",
                 bl, body);
    c.mode = Mode::kClosing;
  } else if (isGet(c.rx, "/file")) {
    // GET /file?name=x.jpg        -> download
    // GET /file?name=x.jpg&del=1   -> delete
    char name[64] = "", delv[16] = "";
    const char *np = httpquery::param(c.rx, "name", name, sizeof(name));
    const char *dp = httpquery::param(c.rx, "del", delv, sizeof(delv));
    const bool del = dp != nullptr && atoi(dp) != 0;
    const String sname = String(name);
    bool nameOk = np != nullptr && name[0] != '\0' && !strstr(name, "..") &&
                  name[0] != '/' && strchr(name, '/') == nullptr &&
                  sname.endsWith(".jpg");
    if (!nameOk) {
      n = snprintf(response, sizeof(response),
                   "HTTP/1.1 400 Bad Request\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
      c.mode = Mode::kClosing;
    } else if (del) {
      const bool ok = SPIFFS.remove(String("/") + name);
      const int b = snprintf(response + 200, sizeof(response) - 200,
                             "{\"deleted\":%s}\n", ok ? "true" : "false");
      n = snprintf(response, 200,
                   "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n"
                   "Content-Length: %d\r\n\r\n",
                   b);
      memcpy(response + n, response + 200, size_t(b));
      n += b;
      c.mode = Mode::kClosing;
    } else {
      File f = SPIFFS.open(String("/") + name, FILE_READ);
      if (!f || f.size() == 0 || f.size() > 400 * 1024) {
        if (f) f.close();
        n = snprintf(response, sizeof(response),
                     "HTTP/1.1 404 Not Found\r\nConnection: close\r\nContent-Length: 0\r\n\r\n");
        c.mode = Mode::kClosing;
      } else {
        uint8_t *buf = (uint8_t *)memcaps::malloc(f.size());
        if (buf == nullptr) {
          f.close();
          n = snprintf(response, sizeof(response),
                       "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\n"
                       "Content-Length: 0\r\n\r\n");
          c.mode = Mode::kClosing;
        } else {
          const size_t rd = f.read(buf, f.size());
          f.close();
          const int hn = snprintf(response, sizeof(response),
                                  "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\n"
                                  "Content-Disposition: attachment; filename=\"%s\"\r\n"
                                  "Cache-Control: no-store\r\nConnection: close\r\n"
                                  "Content-Length: %u\r\n\r\n",
                                  name, unsigned(rd));
          c.out.append(response, size_t(hn));
          c.out.appendExternal(buf, rd);
          c.ownedBody = buf;  // freed by close(), once flushed
          c.mode = Mode::kClosing;
          return;
        }
      }
    }
  } else if (isGet(c.rx, "/settings")) {
    // GET /settings                        -> current values as JSON
    // GET /settings?export=1                -> full backup JSON (incl. password)
    // GET /settings?framesize=N&quality=N   -> apply + persist (live)
    // GET /settings?auth=0|1&user=..&pass=.. -> protection toggle + credentials
    // GET /settings?bri=&con=&sat=&shr=&fx=&awb=&awbg=&aec=&agc=&ael=&expo=&gain=&flip=
    //                                       -> image controls, applied live
    char val[80];
    if (httpquery::has(c.rx, "export")) {  // ?export or ?export=1
      char body[1536];
      const size_t bl = settings::exportJson(body, sizeof(body));
      n = snprintf(response, sizeof(response),
                   "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                   "Content-Disposition: attachment; filename=\"settings.json\"\r\n"
                   "Connection: close\r\nContent-Length: %u\r\n\r\n",
                   unsigned(bl));
      c.out.append(response, size_t(n));
      c.out.append(body, bl);
      c.mode = Mode::kClosing;
      return;
    }
    bool ok = true;
    const char *p;
    if ((p = httpquery::param(c.rx, "framesize", val, sizeof(val))) != nullptr) ok = applyFrameSize(atoi(p));
    if (ok && (p = httpquery::param(c.rx, "quality", val, sizeof(val))) != nullptr) ok = applyQuality(atoi(p));
    if (ok && (p = httpquery::param(c.rx, "auth", val, sizeof(val))) != nullptr) {
      settings::setAuthHttp(atoi(p) != 0);
    }
    if (ok && (p = httpquery::param(c.rx, "authhttp", val, sizeof(val))) != nullptr) {
      settings::setAuthHttp(atoi(p) != 0);
    }
    if (ok && (p = httpquery::param(c.rx, "rtspport", val, sizeof(val))) != nullptr) {
      const int oldPort = settings::rtspPort();
      if (!settings::setRtspPort(atoi(p))) {
        ok = false;
      } else if (rtspRebind_ && !rtspRebind_()) {
        settings::setRtspPort(oldPort);  // keep settings and listener in sync
        rtspRebind_();
        ok = false;
      }
    }
    if (ok && (p = httpquery::param(c.rx, "path", val, sizeof(val))) != nullptr) {
      ok = settings::setRtspPath(String(p));
    }
    if (ok && (p = httpquery::param(c.rx, "tcpbuf", val, sizeof(val))) != nullptr) {
      settings::setTcpExtra(atol(p));  // next video connections use it
    }
    if (ok) {
      char pv[16], tv[16];
      const char *pp = httpquery::param(c.rx, "panpin", pv, sizeof(pv));
      const char *tp = httpquery::param(c.rx, "tiltpin", tv, sizeof(tv));
      if (pp != nullptr || tp != nullptr) {
        const int pan = pp != nullptr ? atoi(pp) : settings::panPin();
        const int tilt = tp != nullptr ? atoi(tp) : settings::tiltPin();
        if (!settings::setServoPins(pan, tilt)) {
          ok = false;
        } else {
          ptz::end();
          ptz::begin(false);  // re-attach LEDC on the new GPIOs and re-home
        }
      }
    }
    if (ok) {
      // Image controls: any of these params rebuilds the ImageCtl from the
      // current values plus the overrides, then applies it to the sensor.
      settings::ImageCtl im = settings::imageCtl();
      bool touched = false;
      auto pick = [&](const char *key, int dflt, int lo, int hi, int8_t *dst) {
        char b[24];
        const char *v = httpquery::param(c.rx, key, b, sizeof(b));
        if (v == nullptr) return;
        int x = atoi(v);
        *dst = int8_t(x < lo ? lo : (x > hi ? hi : x));
        touched = true;
      };
      auto pickb = [&](const char *key, bool *dst) {
        char b[8];
        const char *v = httpquery::param(c.rx, key, b, sizeof(b));
        if (v == nullptr) return;
        *dst = atoi(v) != 0;
        touched = true;
      };
      pick("bri", 0, -2, 2, &im.brightness);
      pick("con", 0, -2, 2, &im.contrast);
      pick("sat", 0, -2, 2, &im.saturation);
      pick("shr", 0, -2, 2, &im.sharpness);
      pick("fx", 0, 0, 6, &im.effect);
      pick("ael", 0, -2, 2, &im.aeLevel);
      {
        char b[16];
        if (const char *v = httpquery::param(c.rx, "expo", b, sizeof(b))) {
          im.exposure = uint16_t(atoi(v) < 0 ? 0 : atoi(v));
          touched = true;
        }
        if (const char *v = httpquery::param(c.rx, "gain", b, sizeof(b))) {
          im.gain = uint8_t(atoi(v) < 0 ? 0 : (atoi(v) > 255 ? 255 : atoi(v)));
          touched = true;
        }
        if (const char *v = httpquery::param(c.rx, "flip", b, sizeof(b))) {
          const int f = atoi(v) & 3;
          im.flipV = f & 1;
          im.flipH = f & 2;
          touched = true;
        }
      }
      pickb("awb", &im.awb);
      pickb("awbg", &im.awbGain);
      pickb("aec", &im.aec);
      pickb("agc", &im.agc);
      if (touched) {
        settings::setImageCtl(im);
        if (!camera::applyImage()) ok = false;
      }
    }
    if (ok && httpquery::param(c.rx, "imgreset", val, sizeof(val)) != nullptr) {
      settings::resetImageCtl();
      camera::applyImage();
    }
    if (ok && httpquery::param(c.rx, "authreset", val, sizeof(val)) != nullptr) {
      settings::resetAuth();
    }
    if (ok && httpquery::param(c.rx, "factory", val, sizeof(val)) != nullptr) {
      settings::factoryReset();
      ptz::end();
      ptz::begin(false);
    }
#ifdef XCAM_TEST_HOOKS
    if (httpquery::has(c.rx, "testhang")) supervisor::testHang();
    if (httpquery::has(c.rx, "testwifi")) supervisor::testDropWifi();
#endif
    if (ok && httpquery::param(c.rx, "reboot", val, sizeof(val)) != nullptr) {
      const char ack[] = "{\"rebooting\":true}";
      n = snprintf(response, sizeof(response),
                   "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                   "Connection: close\r\nContent-Length: %u\r\n\r\n%s",
                   unsigned(sizeof(ack) - 1), ack);
      c.out.append(response, size_t(n));
      c.mode = Mode::kClosing;
      // Reboot shortly after: gives the ACK a chance to flush first.
      rebootAtMs_ = millis() + 300;
      return;
    }
    if (ok) {
      // user and pass are applied together when either is present
      char u[40], pw[64];
      const char *us = httpquery::param(c.rx, "user", u, sizeof(u));
      const char *ps = httpquery::param(c.rx, "pass", pw, sizeof(pw));
      if (us != nullptr || ps != nullptr) {
        settings::setCredentials(us != nullptr ? String(us) : settings::rtspUser(),
                                 ps != nullptr ? String(ps) : settings::rtspPass());
      }
    }
    char body[1536];
    const size_t bl = settingsJson(body, sizeof(body));
    if (!ok || bl == 0 || bl >= sizeof(body)) {
      n = snprintf(response, sizeof(response),
                   "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\n"
                   "Connection: close\r\nContent-Length: 13\r\n\r\n{\"ok\":false}");
      c.mode = Mode::kClosing;
    } else {
      n = snprintf(response, sizeof(response),
                   "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: %s\r\n"
                   "Content-Length: %u\r\n\r\n",
                   connHeader(c.keepAlive), unsigned(bl));
      c.out.append(response, size_t(n));
      c.out.append(body, bl);
      c.mode = replyMode;
      return;
    }
  } else if (isGet(c.rx, "/mjpeg")) {
    n = snprintf(response, sizeof(response),
                 "HTTP/1.1 200 OK\r\nContent-Type: multipart/x-mixed-replace; boundary=%s\r\n"
                 "Cache-Control: no-store\r\nConnection: close\r\nAccess-Control-Allow-Origin: *\r\n\r\n",
                 kBoundary);
    c.mode = Mode::kStream;
    c.boost.grow(c.sock, settings::tcpExtra());
  } else if (isGet(c.rx, "/jpg")) {
    c.mode = Mode::kSnapshot;  // headers go out with the frame (Content-Length)
    return;
  } else if (isGet(c.rx, "/")) {
    // Full control page gzipped in PROGMEM: header first, bytes zero-copy as the
    // outbox's external span (static storage stays valid until flushed).
    const int hn = snprintf(response, sizeof(response),
                            "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                            "Content-Encoding: gzip\r\nCache-Control: no-store\r\n"
                            "Connection: close\r\nContent-Length: %u\r\n\r\n",
                            unsigned(sizeof(kIndexHtmlGz)));
    c.out.append(response, size_t(hn));
    c.out.appendExternal(kIndexHtmlGz, sizeof(kIndexHtmlGz));
    c.mode = Mode::kClosing;
    return;
  } else {
    const bool get = startsWith(c.rx, "GET ");
    n = snprintf(response, sizeof(response), "HTTP/1.1 %s\r\nConnection: close\r\nContent-Length: 0\r\n\r\n",
                 get ? "404 Not Found" : "405 Method Not Allowed");
    c.mode = Mode::kClosing;
  }
  if (n <= 0 || size_t(n) >= sizeof(response) || !c.out.append(response, size_t(n))) {
    log_e("HTTP response does not fit");
    c.out.clear();
    c.mode = Mode::kClosing;
  }
}

void HttpMjpegServer::queueFrame(Client &c, FrameHub &hub) {
  c.frame.reset();
  FrameRef f = hub.latestAfter(c.lastSequence);
  if (!f) return;
  char header[200];
  int n;
  if (c.mode == Mode::kStream) {
    // The CRLF ending the previous part is sent as the start of the next
    // delimiter ("\r\n--boundary"), RFC 2046 5.1.1: the JPEG bytes are queued
    // zero-copy and must be the last item of the outbox.
    n = snprintf(header, sizeof(header),
                 "%s--%s\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\nX-Timestamp-Us: %llu\r\n\r\n",
                 c.lastSequence != 0 ? "\r\n" : "", kBoundary, unsigned(f->length),
                 static_cast<unsigned long long>(f->captureUs));
  } else {
    // X-Capture-Epoch carries the wall-clock time when NTP has synced, so a
    // saved snapshot can be dated without decoding the JPEG.
    n = snprintf(header, sizeof(header),
                 "HTTP/1.1 200 OK\r\nContent-Type: image/jpeg\r\nContent-Length: %u\r\n"
                 "X-Capture-Epoch: %lld\r\n"
                 "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
                 unsigned(f->length), static_cast<long long>(time(nullptr)));
    c.mode = Mode::kClosing;
  }
  if (n <= 0 || size_t(n) >= sizeof(header) || !c.out.append(header, size_t(n))) {
    c.mode = Mode::kClosing;
    return;
  }
  c.lastSequence = f->sequence;
  c.frame = static_cast<FrameRef &&>(f);
  c.out.appendExternal(c.frame->data, c.frame->length);
}

void HttpMjpegServer::pollClient(Client &c, uint32_t nowMs, FrameHub &hub, size_t rtspSessions) {
  // Read the request; afterwards just drain input to notice a closed peer.
  for (;;) {
    char scratch[64];
    const bool collecting = c.mode == Mode::kRequest;
    const bool onvifRx = c.mode == Mode::kOnvifRx;
    char *dst = collecting ? c.rx + c.rxLen
                           : onvifRx ? (char *)(c.onvifBody + c.onvifGot) : scratch;
    size_t room = collecting ? sizeof(c.rx) - 1 - c.rxLen
                             : onvifRx ? 3072 - c.onvifGot : sizeof(scratch);
    if (room == 0) {
      close(c, "rx buffer full");
      return;
    }
    const net::IoResult r = net::recvSome(c.sock, dst, room);
    if (r.status == net::IoStatus::kWouldBlock) break;
    if (r.status != net::IoStatus::kOk) {
      close(c, r.status == net::IoStatus::kClosed ? "peer closed" : "recv error");
      return;
    }
    if (collecting) c.rxLen += r.bytes;
    if (onvifRx) c.onvifGot += uint16_t(r.bytes);
    c.sinceMs = nowMs;
  }

  if (c.mode == Mode::kOnvifRx) {
    if (c.onvifGot >= c.onvifLen) {
      if (c.postSettings) {
        // POST /settings: flat JSON settings backup -> apply everything live.
        const bool ok = settings::importJson(reinterpret_cast<const char *>(c.onvifBody), c.onvifLen);
        if (ok) {
          camera::setFrameSize(settings::frameSize());
          camera::setQuality(settings::jpegQuality());
          camera::applyImage();
          ptz::end();
          ptz::begin(false);
          if (rtspRebind_) rtspRebind_();
        }
        char body[1536];
        const size_t bl = settingsJson(body, sizeof(body));
        char resp[256];
        const char *status = ok ? "200 OK" : "400 Bad Request";
        const int hn = snprintf(resp, sizeof(resp),
                                "HTTP/1.1 %s\r\nContent-Type: application/json\r\n"
                                "Connection: %s\r\nContent-Length: %u\r\n\r\n",
                                status, connHeader(c.keepAlive), ok ? unsigned(bl) : 13u);
        c.out.append(resp, size_t(hn));
        if (ok) {
          c.out.append(body, bl);
        } else {
          static const char bad[] = "{\"ok\":false}";
          c.out.append(bad, sizeof(bad) - 1);
        }
        c.mode = c.keepAlive ? Mode::kKeepAliveReply : Mode::kClosing;
      } else {
        char *soap = static_cast<char *>(memcaps::malloc(4096));
        if (soap == nullptr) {
          close(c);
          return;
        }
        const size_t rn = onvif::handle(c.soapAction[0] ? c.soapAction : nullptr,
                                        c.onvifBody, c.onvifLen, soap, 3800);
        if (rn == 0) {
          memcaps::free(soap);
          static const char err[] =
              "HTTP/1.1 500 Internal Server Error\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
          c.out.append(err, sizeof(err) - 1);
          c.mode = Mode::kClosing;
        } else {
          char hdr[192];
          const int hn = snprintf(hdr, sizeof(hdr),
                                  "HTTP/1.1 200 OK\r\nContent-Type: application/soap+xml\r\n"
                                  "Connection: %s\r\nContent-Length: %u\r\n\r\n",
                                  connHeader(c.keepAlive), unsigned(rn));
          c.out.append(hdr, size_t(hn));
          c.out.append(soap, rn);
          memcaps::free(soap);
          c.mode = c.keepAlive ? Mode::kKeepAliveReply : Mode::kClosing;
        }
      }
    } else if (nowMs - c.sinceMs > kRequestTimeoutMs) {
      close(c, "post body timeout");
      return;
    }
  }

  if (c.mode == Mode::kRequest) {
    c.rx[c.rxLen] = '\0';
    if (strstr(c.rx, "\r\n\r\n") != nullptr) {
      handleRequest(c, hub, rtspSessions);
    } else if (nowMs - c.sinceMs > kRequestTimeoutMs) {
      close(c);
      return;
    }
  }

  // Next frame only once the previous one is completely sent.
  if ((c.mode == Mode::kStream || c.mode == Mode::kSnapshot) && c.out.empty()) {
    const uint32_t before = c.lastSequence;
    queueFrame(c, hub);
    if (c.lastSequence != before) {
      c.sinceMs = nowMs;
    } else if (nowMs - c.sinceMs > kNoFrameTimeoutMs) {
      log_w("HTTP client dropped: no camera frame for %u s", unsigned(kNoFrameTimeoutMs / 1000));
      close(c);
      return;
    }
  }

  // Video clients get a much longer stall budget than plain requests: a few
  // seconds of TCP backpressure (crowded 2.4 GHz, weak antenna) must degrade
  // the stream, not kill it — a dropped MJPEG client freezes the picture
  // forever because browsers never retry a dead <img> stream.
  const bool isVideo = c.mode == Mode::kStream || c.mode == Mode::kSnapshot;
  const uint32_t stallMs = isVideo ? 10000 : cfg::kSendStallTimeoutMs;
  switch (c.out.flush(c.sock, nowMs, stallMs, c.boost.allowance(c.sock))) {
    case net::FlushResult::kFailed:
      close(c, "tcp send stall/error");
      return;
    case net::FlushResult::kDone:
      if (c.mode == Mode::kClosing) {
        close(c);
      } else if (c.mode == Mode::kKeepAliveReply) {
        memcaps::free(c.ownedBody);
        c.ownedBody = nullptr;
        c.mode = Mode::kRequest;
        c.rxLen = 0;
        c.sinceMs = nowMs;
        c.postSettings = false;
        c.onvifLen = 0;
        c.onvifGot = 0;
        c.soapAction[0] = '\0';
      }
      break;
    case net::FlushResult::kPending:
      break;
  }
}

void HttpMjpegServer::poll(uint32_t nowMs, FrameHub &hub, size_t rtspSessions) {
  if (rebootAtMs_ != 0 && (int32_t)(millis() - rebootAtMs_) >= 0) {
    ESP.restart();
  }
  if (!listener_ || clients_ == nullptr) return;
  acceptClients(nowMs);
  for (size_t i = 0; i < cfg::kMaxHttpClients; ++i) {
    Client &c = clients_[i];
    if (c.sock.valid()) pollClient(c, nowMs, hub, rtspSessions);
  }
}

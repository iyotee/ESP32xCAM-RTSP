// ESP32xCAM-RTSP - RTSP (RFC 2326 + RFC 2435) and HTTP MJPEG streaming
// for ESP32 camera boards. https://github.com/iyotee/ESP32xCAM-RTSP
//
// Architecture:
// - Dedicated capture task (FrameHub) drains the camera driver when viewers are
//   active, decoupled from network stalls via ref-counted slots.
// - Event-driven network loop uses lwIP select() across all RTSP, HTTP, OTA,
//   and WS-Discovery sockets so TCP ACKs and incoming requests wake immediately
//   without fixed delay(1) polling overhead.
#include <Arduino.h>
#include <ESPmDNS.h>
#include <SPIFFS.h>
#include <WiFi.h>
#include <esp_timer.h>
#include <lwip/sockets.h>
#include <time.h>

#include "Camera.h"
#include "Flashlight.h"
#include "FrameHub.h"
#include "HttpMjpegServer.h"
#include "LogCapture.h"
#include "OnvifDiscovery.h"
#include "OtaServer.h"
#include "Ptz.h"
#include "RtspServer.h"
#include "Settings.h"
#include "Supervisor.h"
#include "WifiLink.h"
#include "config.h"

namespace {

constexpr uint32_t kWifiBootTimeoutMs = 30000;
constexpr uint32_t kStatsIntervalMs = 10000;
constexpr uint32_t kCameraRetryMs = 5000;
constexpr uint32_t kMaxContinuousBurstMs = 20;  // yield periodically to IDLE1 / capture

FrameHub gHub;
RtspServer gRtsp;
HttpMjpegServer gHttp;
bool gStreaming = false;
uint32_t gLastStatsMs = 0;
uint32_t gLastCameraTryMs = 0;
uint32_t gLastYieldMs = 0;
bool gImageConfirmed = false;

void stopStreaming() {
  if (!gStreaming) return;
  gStreaming = false;
  gHub.pause();
  gRtsp.end();
  gHttp.end();
  gHub.releaseMemory();
  camera::end();
  log_i("streaming stopped for firmware update (free heap %u)", unsigned(ESP.getFreeHeap()));
}

OtaServer gOta(stopStreaming);

void logStats(uint32_t nowMs) {
  // [[maybe_unused]]: log_i() compiles to nothing below CORE_DEBUG_LEVEL 3.
  [[maybe_unused]] const FrameHub::Stats s = gHub.takeStats();
  [[maybe_unused]] const float seconds = float(nowMs - gLastStatsMs) / 1000.0f;
  log_i("%.1f fps, last frame %u B, %u RTSP session(s), rejected %u, capture errors %u, heap %u, psram %u, "
        "RSSI %d",
        double(s.captured / seconds), unsigned(s.lastSize), unsigned(gRtsp.sessionCount()), unsigned(s.rtpRejected),
        unsigned(s.captureFailed), unsigned(ESP.getFreeHeap()), unsigned(ESP.getFreePsram()), WiFi.RSSI());
  gLastStatsMs = nowMs;
}

void addFd(int fd, fd_set *set, int *maxFd) {
  if (fd >= 0 && set != nullptr) {
    FD_SET(fd, set);
    if (fd > *maxFd) *maxFd = fd;
  }
}

void waitSockets(uint32_t nowMs, bool streamingDemand, bool udpActive) {
  // Guarantee IDLE1 & capture task get CPU even under sustained zero-EAGAIN TX.
  if (nowMs - gLastYieldMs >= kMaxContinuousBurstMs) {
    gLastYieldMs = nowMs;
    delay(1);
    return;
  }

  fd_set readFds;
  fd_set writeFds;
  FD_ZERO(&readFds);
  FD_ZERO(&writeFds);
  int maxFd = -1;

  addFd(gOta.listenFd(), &readFds, &maxFd);
  addFd(gOta.clientFd(), &readFds, &maxFd);
  if (gOta.wantsWrite()) addFd(gOta.clientFd(), &writeFds, &maxFd);

  if (!gOta.updating()) {
    addFd(onvifdiscovery::fd(), &readFds, &maxFd);
    if (gStreaming) {
      gRtsp.collectFds(&readFds, &writeFds, &maxFd);
      gHttp.collectFds(&readFds, &writeFds, &maxFd);
    }
  }

  if (maxFd < 0) {
    gLastYieldMs = nowMs;
    delay(5);
    return;
  }

  // Wake quickly when frames are demanded or paced UDP is sending, sleep
  // longer when completely idle.
  timeval tv = {};
  if (gOta.updating() || udpActive) {
    tv.tv_usec = 1000;  // 1 ms
  } else if (streamingDemand) {
    tv.tv_usec = 3000;  // 3 ms max before checking newly captured frames
  } else {
    tv.tv_usec = 20000;  // 20 ms idle poll for PTZ/WiFi/stats
  }

  const uint64_t t0 = uint64_t(esp_timer_get_time());
  const int ready = select(maxFd + 1, &readFds, &writeFds, nullptr, &tv);
  const uint64_t elapsedUs = uint64_t(esp_timer_get_time()) - t0;
  // If select() yielded to FreeRTOS (>= 500 us) or hit timeout, lower-priority
  // tasks already ran.
  if (ready == 0 || elapsedUs >= 500) {
    gLastYieldMs = millis();
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  logcap::begin();  // capture every ESP_LOG line for the /logs endpoint
  log_i("%s starting, reset reason %d", cfg::kServerName, int(esp_reset_reason()));

  supervisor::begin();  // count a watchdog or crash restart
  settings::begin();  // NVS: frame size, quality, stream credentials
  SPIFFS.begin(true);  // snapshot storage for /snap + /files (non-fatal)
  wifilink::begin();
  if (!wifilink::waitConnected(kWifiBootTimeoutMs)) {
    // A new image that cannot join the network must not stay installed.
    ota::rollbackIfPending("no WiFi");
    log_w("WiFi not connected yet, continuing (the driver keeps retrying)");
  }
  if (wifilink::connected()) {
    // Wall clock for snapshot timestamps and log correlation.
    configTime(0, 0, "pool.ntp.org", "time.google.com");
    // mDNS: reach the camera as <hostname>.local on the LAN.
    if (MDNS.begin(wifilink::hostname())) {
      MDNS.addService("http", "tcp", cfg::kHttpPort);
      MDNS.addService("rtsp", "tcp", settings::rtspPort());
      log_i("mDNS: http://%s.local/  rtsp://%s.local:%u/%s", wifilink::hostname(), wifilink::hostname(),
            unsigned(settings::rtspPort()), settings::rtspPath().c_str());
    }
  }

  // The OTA server starts before the camera so that a camera fault can still
  // be fixed remotely.
  gOta.begin();
  ptz::begin();  // servos may be absent: non-fatal
  flashlight::begin();
  onvifdiscovery::begin();

  gStreaming = gRtsp.begin() && gHttp.begin();
  gHttp.setRtspRebind([] { return gRtsp.rebind(); });
  if (!gStreaming) log_e("cannot open listening sockets");

  gLastCameraTryMs = millis();
  if (!camera::begin()) log_e("camera init failed, retrying every %u s", unsigned(kCameraRetryMs / 1000));
  gHub.begin();

  if (wifilink::connected() && camera::running()) {
    ota::confirmImageIfPending();
    gImageConfirmed = true;
  }
  gLastStatsMs = millis();
  gLastYieldMs = gLastStatsMs;
  log_i("ready: rtsp://%s:%u/%s  http://%s/mjpeg", WiFi.localIP().toString().c_str(),
        unsigned(settings::rtspPort()), settings::rtspPath().c_str(), WiFi.localIP().toString().c_str());
  supervisor::watchLoop();  // last: setup() may legitimately take long
}

void loop() {
  const uint32_t nowMs = millis();
  const uint64_t nowUs = uint64_t(esp_timer_get_time());

  supervisor::feed();
  wifilink::poll(nowMs);
  ptz::poll(nowMs);
  gOta.poll();
  if (gOta.updating()) {
    waitSockets(nowMs, false, false);
    return;
  }

  onvifdiscovery::poll();

  bool demand = false;
  bool udpActive = false;
  if (gStreaming) {
    if (!camera::running() && nowMs - gLastCameraTryMs > kCameraRetryMs) {
      gLastCameraTryMs = nowMs;
      camera::begin();
    }
    if (!gImageConfirmed && wifilink::connected() && camera::running()) {
      ota::confirmImageIfPending();
      gImageConfirmed = true;
    }
    demand = gRtsp.wantsFrames() || gHttp.wantsFrames();
    gHub.setDemand(demand, gRtsp.sessionCount() > 0);
    gRtsp.poll(nowMs, nowUs, gHub);
    gHttp.poll(nowMs, gHub, gRtsp.sessionCount());
    udpActive = gRtsp.hasPendingWork();
  }

  if (nowMs - gLastStatsMs >= kStatsIntervalMs) logStats(nowMs);
  waitSockets(nowMs, demand, udpActive);
}

// Minimal non-blocking HTTP/1.1 server: "/" status page, "/mjpeg" multipart
// stream and "/jpg" single snapshot. Frames come from the shared FrameHub and
// are sent zero-copy; a browser never blocks the RTSP clients.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <functional>

#include "FrameHub.h"
#include "config.h"
#include "net/Outbox.h"
#include "net/Socket.h"
#include "net/TcpTuning.h"

class HttpMjpegServer {
 public:
  bool begin();
  void end();
  // Called when /settings changes the RTSP port: rebind the listener.
  void setRtspRebind(std::function<bool()> fn) { rtspRebind_ = std::move(fn); }
  void poll(uint32_t nowMs, FrameHub &hub, size_t rtspSessions);
  bool wantsFrames() const;

 private:
  enum class Mode : uint8_t { kRequest, kStream, kSnapshot, kClosing, kOnvifRx };

  struct Client {
    net::Socket sock;
    net::SendBoost boost;  // /mjpeg connections only
    uint8_t *ownedBody = nullptr;  // heap response body, freed on close
    Mode mode = Mode::kRequest;
    char rx[512];
    size_t rxLen = 0;
    net::Outbox<4096> out;  // SOAP replies fit (~3.8 KB)
    FrameRef frame;
    uint32_t lastSequence = 0;
    uint32_t sinceMs = 0;
    uint8_t *onvifBody = nullptr;  // allocated on first POST body
    uint16_t onvifLen = 0;
    uint16_t onvifGot = 0;
    bool postSettings = false;  // POST body is a settings JSON, not ONVIF SOAP
  };

  void acceptClients(uint32_t nowMs);
  void pollClient(Client &c, uint32_t nowMs, FrameHub &hub, size_t rtspSessions);
  void handleRequest(Client &c, FrameHub &hub, size_t rtspSessions);
  void queueFrame(Client &c, FrameHub &hub);
  void close(Client &c, const char *why = nullptr);

  net::Socket listener_;
  // Heap-allocated (PSRAM when present): four ~5 KB client slots would
  // otherwise overflow the classic ESP32's .bss segment.
  Client *clients_ = nullptr;
  std::function<bool()> rtspRebind_;
  uint32_t rebootAtMs_ = 0;  // delayed ESP.restart() requested via /settings
};

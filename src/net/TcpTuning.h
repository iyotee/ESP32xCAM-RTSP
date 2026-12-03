// Bigger TCP send buffer for video sockets.
//
// The prebuilt Arduino lwIP caps unacknowledged data per connection at
// TCP_SND_BUF (5744 bytes) and does not implement SO_SNDBUF, so a video stream
// tops out at 5744 B per round trip and visibly stalls whenever WiFi latency
// rises. SendBoost grants one socket extra send-buffer credit (see TcpBudget
// for the limits). It holds one of the few "enlarged socket" places until
// release() or destruction.
//
// On the classic ESP32 queued data (lwIP and WiFi driver copies) lives in
// internal RAM, so allowance() throttles an enlarged socket when that heap
// runs low or when a second video stream shares it. The ESP32-S3 builds keep
// those buffers in PSRAM.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "net/Socket.h"

namespace net {

// Resets a TCP connection whose peer stopped cooperating. A graceful close
// keeps the unsent data queued in RAM while lwIP retries for many minutes.
// Call just before closing the socket.
void abortConnection(const Socket &s);

class SendBoost {
 public:
  SendBoost() = default;
  ~SendBoost() { release(); }
  SendBoost(const SendBoost &) = delete;
  SendBoost &operator=(const SendBoost &) = delete;

  // Call when a video stream starts on `s`: registers it and adds `extra`
  // bytes once per held place; false when disabled or refused.
  bool grow(const Socket &s, uint16_t extra);
  // Gives the place back (the credit itself dies with the connection).
  void release();
  // Bytes `s` may hand to lwIP now (SIZE_MAX when not enlarged).
  size_t allowance(const Socket &s) const;
  static unsigned active();

 private:
  bool counted_ = false;  // this object is one of the video streams
  bool held_ = false;
  uint16_t extra_ = 0;
};

}  // namespace net

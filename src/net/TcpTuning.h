// Bigger TCP send buffer for video sockets.
//
// The prebuilt Arduino lwIP caps unacknowledged data per connection at
// TCP_SND_BUF (5744 bytes) and does not implement SO_SNDBUF, so a video stream
// tops out at 5744 B per round trip and visibly stalls whenever WiFi latency
// rises. SendBoost grants one socket extra send-buffer credit (see TcpBudget
// for the limits). It holds one of the few "enlarged socket" places until
// release() or destruction.
#pragma once

#include <stdint.h>

#include "net/Socket.h"

namespace net {

class SendBoost {
 public:
  SendBoost() = default;
  ~SendBoost() { release(); }
  SendBoost(const SendBoost &) = delete;
  SendBoost &operator=(const SendBoost &) = delete;

  // Adds `extra` bytes once per held place; false when disabled or refused.
  bool grow(const Socket &s, uint16_t extra);
  // Gives the place back (the credit itself dies with the connection).
  void release();
  static unsigned active();

 private:
  bool held_ = false;
};

}  // namespace net

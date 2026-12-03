// Decides what to do while a station is without WiFi.
#pragma once

#include <stdint.h>

namespace supervise {

enum class LinkAction : uint8_t { kNone, kReconnect, kRestart };

// Asks for a fresh association every `reconnectEveryMs` of outage, and for a
// restart once the outage reaches `restartAfterMs`. Safe across millis() wrap.
class LinkWatch {
 public:
  LinkWatch(uint32_t reconnectEveryMs, uint32_t restartAfterMs)
      : reconnectEveryMs_(reconnectEveryMs), restartAfterMs_(restartAfterMs) {}
  LinkAction update(bool connected, uint32_t nowMs);

 private:
  uint32_t reconnectEveryMs_;
  uint32_t restartAfterMs_;
  uint32_t downSinceMs_ = 0;
  uint32_t lastTryMs_ = 0;
  bool down_ = false;
};

}  // namespace supervise

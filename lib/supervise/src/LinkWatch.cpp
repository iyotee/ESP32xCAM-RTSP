#include "LinkWatch.h"

namespace supervise {

LinkAction LinkWatch::update(bool connected, uint32_t nowMs) {
  if (connected) {
    down_ = false;
    return LinkAction::kNone;
  }
  if (!down_) {
    down_ = true;
    downSinceMs_ = lastTryMs_ = nowMs;
    return LinkAction::kNone;
  }
  if (nowMs - downSinceMs_ >= restartAfterMs_) return LinkAction::kRestart;
  if (nowMs - lastTryMs_ >= reconnectEveryMs_) {
    lastTryMs_ = nowMs;
    return LinkAction::kReconnect;
  }
  return LinkAction::kNone;
}

}  // namespace supervise

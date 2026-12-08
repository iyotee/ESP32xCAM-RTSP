// One capture per frame period, shared by every RTSP and HTTP client.
//
// A dedicated FreeRTOS capture task drains the camera driver whenever someone
// is watching and at least one consumer is ready (preventing wasted PSRAM
// copies/parses when the WiFi link is slower than the sensor). Consumers hold
// a reference-counted FrameRef while sending and jump to the newest frame when
// done so latency never builds up.
#pragma once

#include <Arduino.h>
#include <atomic>
#include <stddef.h>
#include <stdint.h>

#include "JpegScan.h"

struct FrameSlot {
  uint8_t *data = nullptr;
  size_t capacity = 0;
  size_t length = 0;
  rtpjpeg::JpegInfo rtp;  // valid only if rtpValid (pointers into data)
  bool rtpValid = false;
  uint64_t captureUs = 0;  // esp_timer time at the start of the exposure
  uint32_t sequence = 0;   // 0 = empty slot
  std::atomic<uint16_t> refs{0};

  void resetMeta() {
    data = nullptr;
    capacity = 0;
    length = 0;
    rtp = rtpjpeg::JpegInfo{};
    rtpValid = false;
    captureUs = 0;
    sequence = 0;
    refs.store(0, std::memory_order_relaxed);
  }
};

// Move-only handle keeping a slot alive across the capture/network boundary.
class FrameRef {
 public:
  FrameRef() = default;
  ~FrameRef() { reset(); }
  FrameRef(FrameRef &&other) noexcept : slot_(other.slot_) { other.slot_ = nullptr; }
  FrameRef &operator=(FrameRef &&other) noexcept {
    if (this != &other) {
      reset();
      slot_ = other.slot_;
      other.slot_ = nullptr;
    }
    return *this;
  }
  FrameRef(const FrameRef &) = delete;
  FrameRef &operator=(const FrameRef &) = delete;

  explicit operator bool() const { return slot_ != nullptr; }
  const FrameSlot *operator->() const { return slot_; }
  const FrameSlot &operator*() const { return *slot_; }
  void reset() {
    if (slot_ != nullptr) {
      slot_->refs.fetch_sub(1, std::memory_order_acq_rel);
      slot_ = nullptr;
    }
  }

 private:
  friend class FrameHub;
  // Used only by FrameHub::latestAfter() which already incremented refs under mux_.
  static FrameRef adopt(FrameSlot *slot) {
    FrameRef r;
    r.slot_ = slot;
    return r;
  }

  FrameSlot *slot_ = nullptr;
};

class FrameHub {
 public:
  void begin();
  // Updates capture demand (`wantFrames`) and whether RFC 2435 JPEG scanning
  // is needed (`needRtp`). Called from the network loop.
  void setDemand(bool wantFrames, bool needRtp);
  // Pauses the capture task cleanly before camera::end() / OTA.
  void pause();
  void resume();

  // Newest frame with sequence > `afterSequence`, or an empty ref. Thread-safe.
  FrameRef latestAfter(uint32_t afterSequence);
  // Latest captured frame regardless of sequence (for snapshots), if recent.
  FrameRef latestSnapshot();
  // Drops every unreferenced slot (used before OTA to give memory back).
  void releaseMemory();

  struct Stats {
    uint32_t captured = 0;
    uint32_t rtpRejected = 0;   // frames HTTP can serve but RFC 2435 cannot carry
    uint32_t noFreeSlot = 0;
    uint32_t captureFailed = 0;
    uint32_t grabStalls = 0;    // esp_camera_fb_get() blocked > 100 ms
    uint32_t maxGrabMs = 0;     // longest grab() wait since boot
    size_t lastSize = 0;
  };
  Stats takeStats();  // counters since the previous takeStats(), then reset
  Stats peekTotals() const;
  rtpjpeg::JpegError lastJpegError() const;

 private:
  // Latest frame + up to 5 concurrently sending RTSP/HTTP consumers in PSRAM.
  static constexpr size_t kMaxSlots = 6;
  static constexpr size_t kNoPsramSlots = 3;

  static void taskEntry(void *arg);
  void taskLoop();
  size_t slotCount() const;
  FrameSlot *freeSlotLocked();
  bool store(FrameSlot &slot, const uint8_t *data, size_t length, uint64_t captureUs, bool parseRtp);

  mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  TaskHandle_t task_ = nullptr;
  FrameSlot slots_[kMaxSlots];
  FrameSlot *latest_ = nullptr;
  uint32_t sequence_ = 0;
  uint64_t nextCaptureUs_ = 0;
  uint64_t waitingSinceUs_ = 0;
  uint64_t lastCaptureUs_ = 0;
  bool latestConsumed_ = true;
  std::atomic<bool> demand_{false};
  std::atomic<bool> needRtp_{false};
  std::atomic<bool> pauseReq_{false};
  std::atomic<bool> inGrab_{false};
  Stats stats_;
  Stats totals_;
  rtpjpeg::JpegError lastJpegError_ = rtpjpeg::JpegError::kOk;
};

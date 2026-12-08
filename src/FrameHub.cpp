#include <Arduino.h>
#include <esp32-hal-log.h>
#include <esp_timer.h>
#include <soc/soc_caps.h>
#include <string.h>

#include "Camera.h"
#include "FrameHub.h"
#include "config.h"
#include "mem_caps.h"

namespace {

constexpr size_t kAllocGranularity = 16 * 1024;
// When the driver reports no ready frame for this long, grab() anyway (it
// blocks at most one sensor frame) rather than starving forever.
constexpr uint64_t kMaxWaitForFrameUs = 500 * 1000;
// Refresh an unconsumed latest_ at most every 100 ms so slow viewers still get
// a low-latency frame without burning PSRAM bandwidth at 22 fps.
constexpr uint64_t kUnconsumedRefreshUs = 100 * 1000;

}  // namespace

void FrameHub::begin() {
  if (task_ != nullptr) return;
  xTaskCreatePinnedToCore(taskEntry, "cam_cap", 4096, this, 1, &task_, ARDUINO_RUNNING_CORE);
}

void FrameHub::taskEntry(void *arg) { static_cast<FrameHub *>(arg)->taskLoop(); }

size_t FrameHub::slotCount() const { return memcaps::hasPsram() ? kMaxSlots : kNoPsramSlots; }

void FrameHub::setDemand(bool wantFrames, bool needRtp) {
  const bool wasDemanded = demand_.exchange(wantFrames, std::memory_order_acq_rel);
  needRtp_.store(needRtp, std::memory_order_release);
  if (wantFrames && !wasDemanded && task_ != nullptr) {
    xTaskNotifyGive(task_);
  }
}

void FrameHub::pause() {
  pauseReq_.store(true, std::memory_order_release);
  if (task_ != nullptr) xTaskNotifyGive(task_);
  const uint32_t start = millis();
  while (inGrab_.load(std::memory_order_acquire) && millis() - start < 1500) {
    delay(5);
  }
}

void FrameHub::resume() {
  pauseReq_.store(false, std::memory_order_release);
  if (task_ != nullptr) xTaskNotifyGive(task_);
}

FrameSlot *FrameHub::freeSlotLocked() {
  const size_t n = slotCount();
  for (size_t i = 0; i < n; ++i) {
    FrameSlot &s = slots_[i];
    if (&s != latest_ && s.refs.load(std::memory_order_acquire) == 0) return &s;
  }
  return nullptr;
}

bool FrameHub::store(FrameSlot &slot, const uint8_t *data, size_t length, uint64_t captureUs, bool parseRtp) {
  if (length > slot.capacity) {
    const size_t capacity = (length + kAllocGranularity - 1) / kAllocGranularity * kAllocGranularity;
    void *grown = memcaps::realloc(slot.data, capacity);
    if (grown == nullptr) {
      log_e("cannot allocate %u bytes for a frame", unsigned(capacity));
      return false;
    }
    slot.data = static_cast<uint8_t *>(grown);
    slot.capacity = capacity;
  }
  memcpy(slot.data, data, length);
  slot.length = length;
  slot.captureUs = captureUs;
  if (parseRtp) {
    const rtpjpeg::JpegError err = rtpjpeg::parseJpeg(slot.data, length, true, slot.rtp);
    slot.rtpValid = err == rtpjpeg::JpegError::kOk;
    portENTER_CRITICAL(&mux_);
    lastJpegError_ = err;
    if (!slot.rtpValid) {
      ++stats_.rtpRejected;
      ++totals_.rtpRejected;
    }
    portEXIT_CRITICAL(&mux_);
    if (!slot.rtpValid) {
      log_w("frame not RTP/JPEG compatible (%s), %u bytes", rtpjpeg::toString(err), unsigned(length));
    }
  } else {
    slot.rtpValid = false;
  }
  slot.sequence = ++sequence_;
  if (slot.sequence == 0) slot.sequence = ++sequence_;  // 0 means "none"
  return true;
}

void FrameHub::taskLoop() {
  for (;;) {
    if (pauseReq_.load(std::memory_order_acquire) || !demand_.load(std::memory_order_acquire) ||
        !camera::running()) {
      portENTER_CRITICAL(&mux_);
      latest_ = nullptr;  // ages unseen: next viewer gets a fresh capture
      latestConsumed_ = true;
      portEXIT_CRITICAL(&mux_);
      waitingSinceUs_ = 0;
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
      continue;
    }

    const uint64_t nowUs = uint64_t(esp_timer_get_time());
    if (nowUs < nextCaptureUs_) {
      const uint64_t waitMs = (nextCaptureUs_ - nowUs) / 1000;
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(waitMs > 0 ? (waitMs > 20 ? 20 : waitMs) : 1));
      continue;
    }

    // Backpressure: if nobody has started reading latest_ yet and it is still
    // fresh, wait for a consumer wakeup or the refresh window instead of
    // churning PSRAM copies nobody reads.
    bool holdBack = false;
    portENTER_CRITICAL(&mux_);
    if (latest_ != nullptr && !latestConsumed_ && (nowUs - latest_->captureUs) < kUnconsumedRefreshUs) {
      holdBack = true;
    }
    portEXIT_CRITICAL(&mux_);
    if (holdBack) {
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(15));
      continue;
    }

    if (!esp_camera_available_frames()) {
      if (waitingSinceUs_ == 0) waitingSinceUs_ = nowUs;
      if (nowUs - waitingSinceUs_ < kMaxWaitForFrameUs) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(3));
        continue;
      }
    }
    waitingSinceUs_ = 0;

    portENTER_CRITICAL(&mux_);
    FrameSlot *slot = freeSlotLocked();
    if (slot == nullptr) {
      ++stats_.noFreeSlot;
      ++totals_.noFreeSlot;
    }
    portEXIT_CRITICAL(&mux_);
    if (slot == nullptr) {
      ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5));
      continue;
    }

    inGrab_.store(true, std::memory_order_release);
    if (pauseReq_.load(std::memory_order_acquire)) {
      inGrab_.store(false, std::memory_order_release);
      continue;
    }
    const int64_t grabStartUs = esp_timer_get_time();
    CameraFrame fb = camera::grab();
    const uint32_t grabMs = uint32_t((esp_timer_get_time() - grabStartUs) / 1000);
    if (grabMs > 100) {
      portENTER_CRITICAL(&mux_);
      ++stats_.grabStalls;
      ++totals_.grabStalls;
      if (grabMs > stats_.maxGrabMs) stats_.maxGrabMs = grabMs;
      if (grabMs > totals_.maxGrabMs) totals_.maxGrabMs = grabMs;
      portEXIT_CRITICAL(&mux_);
      log_w("camera grab blocked %u ms", unsigned(grabMs));
    }
    if (!fb || fb->format != PIXFORMAT_JPEG || fb->len == 0) {
      inGrab_.store(false, std::memory_order_release);
      portENTER_CRITICAL(&mux_);
      ++stats_.captureFailed;
      ++totals_.captureFailed;
      portEXIT_CRITICAL(&mux_);
      nextCaptureUs_ = uint64_t(esp_timer_get_time()) + cfg::kFramePeriodUs / 4;
      continue;
    }

    const uint64_t afterGrabUs = uint64_t(esp_timer_get_time());
    uint64_t captureUs = uint64_t(fb->timestamp.tv_sec) * 1000000u + uint64_t(fb->timestamp.tv_usec);
    if (captureUs <= lastCaptureUs_ || captureUs > afterGrabUs) captureUs = afterGrabUs;
    lastCaptureUs_ = captureUs;

    const bool parseRtp = needRtp_.load(std::memory_order_acquire);
    const bool ok = store(*slot, fb->buf, fb->len, captureUs, parseRtp);
    fb.release();  // return driver DMA buffer immediately
    inGrab_.store(false, std::memory_order_release);
    if (!ok) continue;

    portENTER_CRITICAL(&mux_);
    latest_ = slot;
    latestConsumed_ = false;
    ++stats_.captured;
    ++totals_.captured;
    stats_.lastSize = slot->length;
    totals_.lastSize = slot->length;
    portEXIT_CRITICAL(&mux_);

    const uint64_t doneUs = uint64_t(esp_timer_get_time());
    nextCaptureUs_ += cfg::kFramePeriodUs;
    if (nextCaptureUs_ + cfg::kFramePeriodUs < doneUs || nextCaptureUs_ > doneUs + cfg::kFramePeriodUs) {
      nextCaptureUs_ = doneUs + cfg::kFramePeriodUs;
    }
  }
}

FrameRef FrameHub::latestAfter(uint32_t afterSequence) {
  FrameSlot *picked = nullptr;
  portENTER_CRITICAL(&mux_);
  if (latest_ != nullptr && latest_->sequence != afterSequence) {
    latest_->refs.fetch_add(1, std::memory_order_acq_rel);
    latestConsumed_ = true;
    picked = latest_;
  }
  portEXIT_CRITICAL(&mux_);
  if (picked != nullptr && task_ != nullptr) {
    xTaskNotifyGive(task_);
  }
  return FrameRef::adopt(picked);
}

FrameRef FrameHub::latestSnapshot() {
  FrameSlot *picked = nullptr;
  const uint64_t nowUs = uint64_t(esp_timer_get_time());
  portENTER_CRITICAL(&mux_);
  if (latest_ != nullptr && (nowUs - latest_->captureUs) < 250000ull) {
    latest_->refs.fetch_add(1, std::memory_order_acq_rel);
    picked = latest_;
  }
  portEXIT_CRITICAL(&mux_);
  return FrameRef::adopt(picked);
}

void FrameHub::releaseMemory() {
  portENTER_CRITICAL(&mux_);
  const size_t n = slotCount();
  for (size_t i = 0; i < n; ++i) {
    FrameSlot &s = slots_[i];
    if (s.refs.load(std::memory_order_acquire) != 0) continue;
    if (&s == latest_) latest_ = nullptr;
    uint8_t *buf = s.data;
    s.resetMeta();
    portEXIT_CRITICAL(&mux_);
    memcaps::free(buf);
    portENTER_CRITICAL(&mux_);
  }
  portEXIT_CRITICAL(&mux_);
}

FrameHub::Stats FrameHub::takeStats() {
  portENTER_CRITICAL(&mux_);
  const Stats s = stats_;
  stats_ = Stats{};
  stats_.lastSize = s.lastSize;
  portEXIT_CRITICAL(&mux_);
  return s;
}

FrameHub::Stats FrameHub::peekTotals() const {
  portENTER_CRITICAL(&mux_);
  const Stats s = totals_;
  portEXIT_CRITICAL(&mux_);
  return s;
}

rtpjpeg::JpegError FrameHub::lastJpegError() const {
  portENTER_CRITICAL(&mux_);
  const rtpjpeg::JpegError err = lastJpegError_;
  portEXIT_CRITICAL(&mux_);
  return err;
}

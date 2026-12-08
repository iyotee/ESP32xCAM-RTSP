// Fixed- or dynamic-capacity transmit queue drained into a non-blocking TCP
// socket. Data leaves in order: the internal buffer first, then an optional
// external span (zero-copy, e.g. JPEG bytes owned by a FrameHub slot). Partial
// writes resume byte-exact. A peer that accepts no byte for `stallTimeoutMs`
// while data is pending is reported as failed.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "net/Socket.h"

namespace net {

enum class FlushResult : uint8_t { kDone, kPending, kFailed };

class OutboxCore {
 public:
  static constexpr size_t kMinChunkWhenThrottled = 1436;

  bool valid() const { return buf_ != nullptr && cap_ > 0; }
  bool empty() const { return pos_ == len_ && extLen_ == 0; }
  bool hasExternal() const { return extLen_ != 0; }
  size_t capacity() const { return cap_; }
  size_t remaining() const { return (len_ - pos_) + extLen_; }
  // Bytes that reserve() can still provide (0 while an external span is queued).
  size_t room() const { return (buf_ == nullptr || extLen_ != 0) ? 0 : cap_ - (len_ - pos_); }

  // Contiguous writable area of `n` bytes, or nullptr if it does not fit.
  // Finish with commit(written).
  uint8_t *reserve(size_t n) {
    if (buf_ == nullptr || extLen_ != 0) return nullptr;  // external data must stay last
    if (n > cap_ - len_ && pos_ != 0) {
      memmove(buf_, buf_ + pos_, len_ - pos_);
      len_ -= pos_;
      pos_ = 0;
    }
    return n <= cap_ - len_ ? buf_ + len_ : nullptr;
  }
  void commit(size_t n) { len_ += n; }

  bool append(const void *data, size_t n) {
    uint8_t *p = reserve(n);
    if (p == nullptr) return false;
    memcpy(p, data, n);
    commit(n);
    return true;
  }
  // Queues `data` without copying: it must stay valid until empty().
  bool appendExternal(const uint8_t *data, size_t n) {
    if (extLen_ != 0) return false;
    ext_ = data;
    extLen_ = n;
    return true;
  }
  bool isThrottled() const { return throttled_; }

  void clear() {
    pos_ = len_ = extLen_ = 0;
    ext_ = nullptr;
    stalled_ = false;
    throttled_ = false;
  }

  // `maxBytes` bounds what this call hands to the socket (see net::SendBoost);
  // an exhausted bound counts like a socket that would block, and sub-MSS
  // throttled dribbles are deferred when at least one MSS remains queued.
  FlushResult flush(const Socket &s, uint32_t nowMs, uint32_t stallTimeoutMs, size_t maxBytes = SIZE_MAX) {
    throttled_ = false;
    while (!empty()) {
      if (maxBytes != SIZE_MAX && maxBytes < kMinChunkWhenThrottled && remaining() >= kMinChunkWhenThrottled) {
        maxBytes = 0;
      }
      const bool internal = pos_ < len_;
      const uint8_t *data = internal ? buf_ + pos_ : ext_;
      size_t n = internal ? len_ - pos_ : extLen_;
      if (n > maxBytes) n = maxBytes;
      if (n == 0) throttled_ = true;
      const IoResult r = n == 0 ? IoResult{IoStatus::kWouldBlock, 0} : sendSome(s, data, n);
      if (r.status == IoStatus::kOk) {
        if (maxBytes != SIZE_MAX) maxBytes -= r.bytes;
        stalled_ = false;
        if (internal) {
          pos_ += r.bytes;
        } else {
          ext_ += r.bytes;
          extLen_ -= r.bytes;
        }
      } else if (r.status == IoStatus::kWouldBlock) {
        if (!stalled_) {
          stalled_ = true;
          stallSinceMs_ = nowMs;
        }
        return nowMs - stallSinceMs_ > stallTimeoutMs ? FlushResult::kFailed : FlushResult::kPending;
      } else {
        return FlushResult::kFailed;
      }
    }
    clear();
    return FlushResult::kDone;
  }

 protected:
  uint8_t *rawBuf() const { return buf_; }
  void bind(uint8_t *buf, size_t cap) {
    buf_ = buf;
    cap_ = cap;
    clear();
  }

 private:
  uint8_t *buf_ = nullptr;
  size_t cap_ = 0;
  size_t pos_ = 0;
  size_t len_ = 0;
  const uint8_t *ext_ = nullptr;
  size_t extLen_ = 0;
  uint32_t stallSinceMs_ = 0;
  bool stalled_ = false;
  bool throttled_ = false;
};

template <size_t Capacity>
class Outbox : public OutboxCore {
 public:
  Outbox() { bind(storage_, Capacity); }

 private:
  uint8_t storage_[Capacity];
};

// Heap/PSRAM-backed outbox (storage allocated via memcaps::malloc on open()).
class DynOutbox : public OutboxCore {
 public:
  DynOutbox() = default;
  ~DynOutbox() { release(); }
  DynOutbox(const DynOutbox &) = delete;
  DynOutbox &operator=(const DynOutbox &) = delete;

  bool allocate(size_t cap);
  void release();
};

}  // namespace net

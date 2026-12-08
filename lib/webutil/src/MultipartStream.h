// Incremental, zero-allocation multipart/form-data parser for streaming OTA uploads.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace webutil {

class MultipartUpload {
 public:
  using Sink = bool (*)(const uint8_t *data, size_t len, void *ctx);

  // Extracts `boundary=...` from a Content-Type header value and resets state.
  bool begin(const char *contentType, size_t contentTypeLen);
  void reset();

  // Feeds an incoming byte chunk; invokes `sink` for each contiguous slice of
  // the uploaded file body. Returns false on malformed header / sink error.
  bool feed(const uint8_t *data, size_t len, Sink sink, void *ctx);

  bool started() const { return state_ == State::kBody || state_ == State::kDone; }
  bool finished() const { return state_ == State::kDone; }
  bool failed() const { return state_ == State::kError; }

 private:
  enum class State : uint8_t { kPrelude, kPartHeaders, kBody, kDone, kError };

  static constexpr size_t kMaxBoundary = 70;
  static constexpr size_t kMaxHeaderBuf = 512;
  // "\r\n--" (4) + boundary (70) = 74 bytes max marker length.
  static constexpr size_t kMaxMarker = 4 + kMaxBoundary;

  bool handlePrelude(const uint8_t *&data, size_t &len);
  bool handleHeaders(const uint8_t *&data, size_t &len);
  bool handleBody(const uint8_t *data, size_t len, Sink sink, void *ctx);

  State state_ = State::kError;
  char marker_[kMaxMarker + 1] = {};  // "\r\n--<boundary>"
  size_t markerLen_ = 0;
  char hdr_[kMaxHeaderBuf] = {};
  size_t hdrLen_ = 0;
  uint8_t tail_[kMaxMarker] = {};
  size_t tailLen_ = 0;
};

}  // namespace webutil

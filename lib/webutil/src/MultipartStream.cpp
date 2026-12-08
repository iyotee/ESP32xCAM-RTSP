#include "MultipartStream.h"

#include <ctype.h>
#include <string.h>

namespace webutil {
namespace {

bool ieqPrefix(const char *s, size_t len, const char *lit) {
  const size_t n = strlen(lit);
  if (len < n) return false;
  for (size_t i = 0; i < n; ++i) {
    if (tolower(static_cast<unsigned char>(s[i])) != tolower(static_cast<unsigned char>(lit[i]))) return false;
  }
  return true;
}

const char *findMem(const uint8_t *hay, size_t hayLen, const char *needle, size_t needleLen) {
  if (needleLen == 0 || hayLen < needleLen) return nullptr;
  const uint8_t first = static_cast<uint8_t>(needle[0]);
  const size_t limit = hayLen - needleLen;
  for (size_t i = 0; i <= limit; ++i) {
    const void *hit = memchr(hay + i, first, limit - i + 1);
    if (hit == nullptr) return nullptr;
    i = size_t(static_cast<const uint8_t *>(hit) - hay);
    if (memcmp(hay + i, needle, needleLen) == 0) return reinterpret_cast<const char *>(hay + i);
  }
  return nullptr;
}

}  // namespace

void MultipartUpload::reset() {
  state_ = State::kError;
  markerLen_ = 0;
  hdrLen_ = 0;
  tailLen_ = 0;
}

bool MultipartUpload::begin(const char *contentType, size_t contentTypeLen) {
  reset();
  if (contentType == nullptr || contentTypeLen == 0) return false;
  if (!ieqPrefix(contentType, contentTypeLen, "multipart/form-data")) return false;

  // Locate `boundary=` parameter (case-insensitive key, value optionally quoted).
  const char *p = contentType;
  const char *end = contentType + contentTypeLen;
  const char *bval = nullptr;
  size_t blen = 0;
  while (p < end) {
    if (ieqPrefix(p, size_t(end - p), "boundary=")) {
      const char *v = p + 9;
      if (v < end && *v == '"') {
        ++v;
        const char *q = static_cast<const char *>(memchr(v, '"', size_t(end - v)));
        if (q == nullptr) return false;
        bval = v;
        blen = size_t(q - v);
      } else {
        const char *semi = static_cast<const char *>(memchr(v, ';', size_t(end - v)));
        const char *e = semi != nullptr ? semi : end;
        while (e > v && (e[-1] == ' ' || e[-1] == '\t')) --e;
        bval = v;
        blen = size_t(e - v);
      }
      break;
    }
    ++p;
  }
  if (bval == nullptr || blen == 0 || blen > kMaxBoundary) return false;

  memcpy(marker_, "\r\n--", 4);
  memcpy(marker_ + 4, bval, blen);
  markerLen_ = 4 + blen;
  marker_[markerLen_] = '\0';
  state_ = State::kPrelude;
  return true;
}

bool MultipartUpload::handlePrelude(const uint8_t *&data, size_t &len) {
  // First boundary has no leading "\r\n": it starts with "--<boundary>\r\n".
  const char *firstBnd = marker_ + 2;
  const size_t firstLen = markerLen_ - 2;
  // Accumulate in hdr_ until "--<boundary>\r\n" is seen.
  while (len > 0) {
    if (hdrLen_ >= kMaxHeaderBuf) {
      state_ = State::kError;
      return false;
    }
    size_t take = kMaxHeaderBuf - hdrLen_;
    if (take > len) take = len;
    memcpy(hdr_ + hdrLen_, data, take);
    hdrLen_ += take;
    data += take;
    len -= take;

    const char *hit = findMem(reinterpret_cast<const uint8_t *>(hdr_), hdrLen_, firstBnd, firstLen);
    if (hit != nullptr) {
      const size_t after = size_t(hit - hdr_) + firstLen;
      if (after + 2 <= hdrLen_) {
        if (hdr_[after] != '\r' || hdr_[after + 1] != '\n') {
          state_ = State::kError;
          return false;
        }
        const size_t rem = hdrLen_ - (after + 2);
        memmove(hdr_, hdr_ + after + 2, rem);
        hdrLen_ = rem;
        state_ = State::kPartHeaders;
        return true;
      }
    } else if (hdrLen_ > firstLen + 2) {
      // Drop preamble bytes before any potential partial boundary prefix.
      const size_t keep = firstLen + 2;
      memmove(hdr_, hdr_ + hdrLen_ - keep, keep);
      hdrLen_ = keep;
    }
  }
  return true;
}

bool MultipartUpload::handleHeaders(const uint8_t *&data, size_t &len) {
  for (;;) {
    // Check if hdr_ already contains "\r\n\r\n" (from prelude remainder).
    const char *eoh = findMem(reinterpret_cast<const uint8_t *>(hdr_), hdrLen_, "\r\n\r\n", 4);
    if (eoh != nullptr) {
      const size_t bodyOff = size_t(eoh - hdr_) + 4;
      const size_t rem = hdrLen_ - bodyOff;
      // Preserve any body bytes that arrived in the same chunk after the headers.
      memmove(hdr_, hdr_ + bodyOff, rem);
      hdrLen_ = rem;
      state_ = State::kBody;
      return true;
    }
    if (len == 0) return true;
    if (hdrLen_ >= kMaxHeaderBuf) {
      state_ = State::kError;
      return false;
    }
    hdr_[hdrLen_++] = static_cast<char>(*data++);
    --len;
  }
}

bool MultipartUpload::handleBody(const uint8_t *data, size_t len, Sink sink, void *ctx) {
  if (hdrLen_ > 0) {
    const size_t n = hdrLen_;
    hdrLen_ = 0;
    if (!handleBody(reinterpret_cast<const uint8_t *>(hdr_), n, sink, ctx)) return false;
    if (state_ != State::kBody) return true;
  }
  if (len == 0) return true;

  // Small chunks: combine with tail_ in a contiguous window so a marker split
  // across any sequence of tiny reads cannot slip past.
  if (len < markerLen_) {
    uint8_t win[2 * kMaxMarker];
    if (tailLen_ > 0) memcpy(win, tail_, tailLen_);
    memcpy(win + tailLen_, data, len);
    const size_t winLen = tailLen_ + len;

    const char *hit = findMem(win, winLen, marker_, markerLen_);
    if (hit != nullptr) {
      const size_t before = size_t(hit - reinterpret_cast<const char *>(win));
      if (before > 0 && !sink(win, before, ctx)) {
        state_ = State::kError;
        return false;
      }
      tailLen_ = 0;
      state_ = State::kDone;
      return true;
    }

    size_t emit = winLen >= markerLen_ ? winLen - (markerLen_ - 1) : 0;
    const void *cr = memchr(win + emit, '\r', winLen - emit);
    const size_t keep = cr != nullptr ? size_t((win + winLen) - static_cast<const uint8_t *>(cr)) : 0;
    emit = winLen - keep;
    if (emit > 0 && !sink(win, emit, ctx)) {
      state_ = State::kError;
      return false;
    }
    if (keep > 0) memcpy(tail_, win + emit, keep);
    tailLen_ = keep;
    return true;
  }

  // len >= markerLen_: if tail_ is non-empty, joining markerLen_ bytes from
  // `data` is guaranteed to cover any marker starting inside tail_.
  if (tailLen_ > 0) {
    uint8_t win[2 * kMaxMarker];
    memcpy(win, tail_, tailLen_);
    memcpy(win + tailLen_, data, markerLen_);
    const size_t winLen = tailLen_ + markerLen_;

    const char *hit = findMem(win, winLen, marker_, markerLen_);
    if (hit != nullptr) {
      const size_t before = size_t(hit - reinterpret_cast<const char *>(win));
      if (before > 0 && !sink(win, before, ctx)) {
        state_ = State::kError;
        return false;
      }
      tailLen_ = 0;
      state_ = State::kDone;
      return true;
    }
    if (!sink(tail_, tailLen_, ctx)) {
      state_ = State::kError;
      return false;
    }
    tailLen_ = 0;
  }

  const char *hit = findMem(data, len, marker_, markerLen_);
  if (hit != nullptr) {
    const size_t before = size_t(hit - reinterpret_cast<const char *>(data));
    if (before > 0 && !sink(data, before, ctx)) {
      state_ = State::kError;
      return false;
    }
    state_ = State::kDone;
    return true;
  }

  const size_t maxKeep = markerLen_ - 1;
  const void *cr = memchr(data + (len - maxKeep), '\r', maxKeep);
  const size_t keep = cr != nullptr ? size_t((data + len) - static_cast<const uint8_t *>(cr)) : 0;
  const size_t emit = len - keep;
  if (emit > 0 && !sink(data, emit, ctx)) {
    state_ = State::kError;
    return false;
  }
  if (keep > 0) {
    memcpy(tail_, data + emit, keep);
    tailLen_ = keep;
  }
  return true;
}

bool MultipartUpload::feed(const uint8_t *data, size_t len, Sink sink, void *ctx) {
  if (state_ == State::kError) return false;
  if (state_ == State::kDone) return true;
  if (state_ == State::kPrelude && !handlePrelude(data, len)) return false;
  if (state_ == State::kPartHeaders && !handleHeaders(data, len)) return false;
  if (state_ == State::kBody && !handleBody(data, len, sink, ctx)) return false;
  return state_ != State::kError;
}

}  // namespace webutil

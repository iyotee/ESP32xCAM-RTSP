#include "LogCapture.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <esp_log.h>
#include <esp_rom_sys.h>

#include "mem_caps.h"

namespace logcap {
namespace {

// Log history lives in PSRAM when the board has it (24 KB), and shrinks to
// 8 KB of internal RAM on classic ESP32 where every DRAM byte counts.
constexpr size_t kBufPsram = 24 * 1024;
constexpr size_t kBufSmall = 8 * 1024;
uint8_t *gBuf = nullptr;
size_t gCap = 0;
volatile size_t gHead = 0;   // next write position (wraps)
volatile size_t gFill = 0;   // bytes stored, saturates at gCap
volatile uint32_t gTotal = 0;  // bytes ever appended (monotonic cursor)
bool gInstalled = false;

void appendRaw(const char *s, size_t n) {
  if (gBuf == nullptr || gCap == 0) return;
  for (size_t i = 0; i < n; ++i) {
    gBuf[gHead] = uint8_t(s[i]);
    gHead = (gHead + 1) % gCap;
    if (gFill < gCap) gFill = size_t(gFill) + 1;
  }
  gTotal = gTotal + uint32_t(n);
}

int captureVprintf(const char *fmt, va_list ap) {
  char line[384];
  const int n = vsnprintf(line, sizeof(line), fmt, ap);
  if (n > 0) appendRaw(line, size_t(n) < sizeof(line) ? size_t(n) : sizeof(line) - 1);
  // Keep the UART console output identical to the default handler.
  esp_rom_printf("%s", line);
  return n;
}

}  // namespace

void feed(const char *s, size_t n) { appendRaw(s, n); }

// Arduino's log_i/w/e/d/v do NOT go through esp_log: they call log_printf ->
// log_printfv -> ets_printf. --wrap=log_printfv (see platformio.ini) routes
// every Arduino log line through here so the ring buffer sees everything.
#if defined(ARDUINO)
extern "C" int __real_log_printfv(const char *format, va_list arg);
extern "C" int __wrap_log_printfv(const char *format, va_list arg) {
  va_list copy;
  va_copy(copy, arg);
  char line[512];
  const int n = vsnprintf(line, sizeof(line), format, copy);
  va_end(copy);
  if (n > 0) feed(line, size_t(n) < sizeof(line) ? size_t(n) : sizeof(line) - 1);
  return __real_log_printfv(format, arg);
}
#endif

void begin() {
  if (gInstalled) return;
  gCap = memcaps::hasPsram() ? kBufPsram : kBufSmall;
  gBuf = static_cast<uint8_t *>(memcaps::malloc(gCap));
  gInstalled = true;
  esp_log_set_vprintf(captureVprintf);
}

size_t dump(char *out, size_t cap) {
  if (cap == 0 || gBuf == nullptr) return 0;
  const size_t fill = gFill < gCap ? gFill : gCap;
  const size_t oldest = (gHead + gCap - fill) % gCap;
  size_t n = 0;
  // Emit oldest -> newest so the text reads chronologically.
  for (size_t i = 0; i < fill && n + 1 < cap; ++i) {
    out[n++] = char(gBuf[(oldest + i) % gCap]);
  }
  out[n] = '\0';
  return n;
}

void clear() {
  gHead = 0;
  gFill = 0;
  gTotal = 0;
}

uint32_t total() { return gTotal; }

size_t dumpSince(char *out, size_t cap, uint32_t since, uint32_t *posOut) {
  if (cap == 0 || gBuf == nullptr) {
    if (posOut) *posOut = gTotal;
    return 0;
  }
  const uint32_t total = gTotal;
  // Absolute position of the oldest byte still held in the ring.
  const uint32_t stored = total < uint32_t(gCap) ? total : uint32_t(gCap);
  const uint32_t oldest = total - stored;
  uint32_t from = since > oldest ? since : oldest;
  if (from > total) from = total;
  uint32_t n = total - from;
  if (n > cap - 1) {           // keep the newest bytes, drop the oldest
    n = uint32_t(cap - 1);
    from = total - n;
  }
  for (uint32_t i = 0; i < n; ++i) {
    out[i] = char(gBuf[(from + i) % gCap]);
  }
  out[n] = '\0';
  if (posOut) *posOut = total;
  return n;
}

}  // namespace logcap

#include "LogCapture.h"

#include <Arduino.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <esp_log.h>
#include <esp_rom_sys.h>
#include <freertos/FreeRTOS.h>

#include "mem_caps.h"

namespace logcap {
namespace {

// Log history lives in PSRAM when the board has it (24 KB), and shrinks to
// 8 KB of internal RAM on classic ESP32 where every DRAM byte counts.
constexpr size_t kBufPsram = 24 * 1024;
constexpr size_t kBufSmall = 8 * 1024;
portMUX_TYPE gMux = portMUX_INITIALIZER_UNLOCKED;
uint8_t *gBuf = nullptr;
size_t gCap = 0;
size_t gHead = 0;
size_t gFill = 0;
uint32_t gTotal = 0;
bool gInstalled = false;

void appendRaw(const char *s, size_t n) {
  if (gBuf == nullptr || gCap == 0 || n == 0) return;
  if (xPortInIsrContext()) return;  // PSRAM ring cannot be safely touched from an ISR
  portENTER_CRITICAL(&gMux);
  for (size_t i = 0; i < n; ++i) {
    gBuf[gHead] = uint8_t(s[i]);
    gHead = (gHead + 1) % gCap;
    if (gFill < gCap) ++gFill;
  }
  gTotal += uint32_t(n);
  portEXIT_CRITICAL(&gMux);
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
  portENTER_CRITICAL(&gMux);
  const size_t fill = gFill < gCap ? gFill : gCap;
  const size_t oldest = (gHead + gCap - fill) % gCap;
  size_t n = 0;
  for (size_t i = 0; i < fill && n + 1 < cap; ++i) {
    out[n++] = char(gBuf[(oldest + i) % gCap]);
  }
  portEXIT_CRITICAL(&gMux);
  out[n] = '\0';
  return n;
}

void clear() {
  portENTER_CRITICAL(&gMux);
  gHead = 0;
  gFill = 0;
  gTotal = 0;
  portEXIT_CRITICAL(&gMux);
}

uint32_t total() {
  portENTER_CRITICAL(&gMux);
  const uint32_t t = gTotal;
  portEXIT_CRITICAL(&gMux);
  return t;
}

size_t dumpSince(char *out, size_t cap, uint32_t since, uint32_t *posOut) {
  if (cap == 0 || gBuf == nullptr) {
    if (posOut) *posOut = total();
    return 0;
  }
  portENTER_CRITICAL(&gMux);
  const uint32_t curTotal = gTotal;
  const uint32_t stored = curTotal < uint32_t(gCap) ? curTotal : uint32_t(gCap);
  const uint32_t oldest = curTotal - stored;
  uint32_t from = since > oldest ? since : oldest;
  if (from > curTotal) from = curTotal;
  uint32_t n = curTotal - from;
  if (n > cap - 1) {
    n = uint32_t(cap - 1);
    from = curTotal - n;
  }
  for (uint32_t i = 0; i < n; ++i) {
    out[i] = char(gBuf[(from + i) % gCap]);
  }
  portEXIT_CRITICAL(&gMux);
  out[n] = '\0';
  if (posOut) *posOut = curTotal;
  return n;
}

}  // namespace logcap

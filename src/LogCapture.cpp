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
bool gInstalled = false;

void append(const char *s, size_t n) {
  if (gBuf == nullptr) return;
  for (size_t i = 0; i < n; ++i) {
    gBuf[gHead] = uint8_t(s[i]);
    gHead = (gHead + 1) % gCap;
    if (gFill < gCap) gFill = size_t(gFill) + 1;
  }
}

int captureVprintf(const char *fmt, va_list ap) {
  char line[384];
  const int n = vsnprintf(line, sizeof(line), fmt, ap);
  if (n > 0) append(line, size_t(n) < sizeof(line) ? size_t(n) : sizeof(line) - 1);
  // Keep the UART console output identical to the default handler.
  esp_rom_printf("%s", line);
  return n;
}

}  // namespace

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
}

}  // namespace logcap

// RAM ring buffer capturing everything written through ESP_LOG (log_i/w/e,
// WiFi events, driver messages...). Served read-only by GET /logs so the
// device can be debugged without a USB cable.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace logcap {

// Installs the vprintf hook. Call once, as early as possible in setup().
void begin();
// Appends raw text to the ring buffer (used by the log_printfv wrap).
void feed(const char *s, size_t n);
// Copies the buffered log into `out` (NUL-terminated). Returns bytes written
// excluding the terminator. Safe to call from the HTTP task.
size_t dump(char *out, size_t cap);
// Empties the ring buffer.
void clear();

}  // namespace logcap

// Rules for enlarging the TCP send buffer of video sockets (see net/TcpTuning).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace tcpbudget {

constexpr uint16_t kMss = 1436;
constexpr uint16_t kMinExtra = 2048;
// 5744 (lwIP default) + 12 segments = 16 segments: TCP_SND_QUEUELEN.
constexpr uint16_t kMaxExtra = 12 * kMss;
// Sockets enlarged at once: queued data costs internal RAM on the classic
// ESP32, PSRAM on the ESP32-S3.
constexpr unsigned kMaxGrownInternalRam = 1;
constexpr unsigned kMaxGrownPsram = 2;
constexpr size_t kMinFreeInternalHeap = 64 * 1024;
// Internal heap that enlarged sockets leave untouched when queued TCP data
// lives there (classic ESP32).
constexpr size_t kHeapFloor = 40 * 1024;

// 0 (or less) disables; any other request is brought into [kMinExtra, kMaxExtra].
uint16_t clampExtra(long requested);
// Whether one more socket may receive `extra` bytes of send buffer.
bool mayGrow(uint16_t extra, unsigned grownSockets, unsigned maxGrown, size_t freeInternalHeap);
// Bytes an enlarged socket may hand to lwIP now when queued data lives in
// internal RAM. `stockRoom` (what is left of the standard lwIP window) is
// always allowed. Beyond it only a lone video stream may go, since another
// stream's share of that heap cannot be bounded; each queued byte then costs
// about two of heap: lwIP's copy and the WiFi driver's.
size_t sendAllowance(size_t freeInternalHeap, size_t stockRoom, unsigned videoStreams);

}  // namespace tcpbudget

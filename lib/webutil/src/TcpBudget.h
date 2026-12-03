// Rules for enlarging the TCP send buffer of video sockets (see net/TcpTuning).
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace tcpbudget {

constexpr uint16_t kMss = 1436;
constexpr uint16_t kMinExtra = 2048;
// 5744 (lwIP default) + 12 segments = 16 segments: TCP_SND_QUEUELEN.
constexpr uint16_t kMaxExtra = 12 * kMss;
constexpr unsigned kMaxGrownSockets = 2;
constexpr size_t kMinFreeInternalHeap = 64 * 1024;

// 0 (or less) disables; any other request is brought into [kMinExtra, kMaxExtra].
uint16_t clampExtra(long requested);
// Whether one more socket may receive `extra` bytes of send buffer.
bool mayGrow(uint16_t extra, unsigned grownSockets, size_t freeInternalHeap);

}  // namespace tcpbudget

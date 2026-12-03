#include "TcpBudget.h"

namespace tcpbudget {

uint16_t clampExtra(long requested) {
  if (requested <= 0) return 0;
  if (requested < kMinExtra) return kMinExtra;
  if (requested > kMaxExtra) return kMaxExtra;
  return static_cast<uint16_t>(requested);
}

bool mayGrow(uint16_t extra, unsigned grownSockets, unsigned maxGrown, size_t freeInternalHeap) {
  return extra != 0 && grownSockets < maxGrown && freeInternalHeap >= kMinFreeInternalHeap;
}

size_t sendAllowance(size_t freeInternalHeap, size_t stockRoom, unsigned videoStreams) {
  if (videoStreams > 1) return stockRoom;
  size_t heapRoom = freeInternalHeap > kHeapFloor ? (freeInternalHeap - kHeapFloor) / 2 : 0;
  if (heapRoom < kMss) heapRoom = 0;  // a dribble would cost a whole segment buffer
  return heapRoom > stockRoom ? heapRoom : stockRoom;
}

}  // namespace tcpbudget

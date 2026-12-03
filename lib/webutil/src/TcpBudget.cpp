#include "TcpBudget.h"

namespace tcpbudget {

uint16_t clampExtra(long requested) {
  if (requested <= 0) return 0;
  if (requested < kMinExtra) return kMinExtra;
  if (requested > kMaxExtra) return kMaxExtra;
  return static_cast<uint16_t>(requested);
}

bool mayGrow(uint16_t extra, unsigned grownSockets, size_t freeInternalHeap) {
  return extra != 0 && grownSockets < kMaxGrownSockets && freeInternalHeap >= kMinFreeInternalHeap;
}

}  // namespace tcpbudget

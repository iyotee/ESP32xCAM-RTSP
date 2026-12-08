#include <Arduino.h>

#include "mem_caps.h"
#include "net/Outbox.h"

namespace net {

bool DynOutbox::allocate(size_t cap) {
  if (valid() && capacity() == cap) {
    clear();
    return true;
  }
  release();
  if (cap == 0) return false;
  uint8_t *mem = static_cast<uint8_t *>(memcaps::malloc(cap));
  if (mem == nullptr) return false;
  bind(mem, cap);
  return true;
}

void DynOutbox::release() {
  uint8_t *mem = rawBuf();
  bind(nullptr, 0);
  if (mem != nullptr) memcaps::free(mem);
}

}  // namespace net

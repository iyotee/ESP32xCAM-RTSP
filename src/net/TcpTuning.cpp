#include "net/TcpTuning.h"

#include <esp32-hal-log.h>
#include <esp_heap_caps.h>
#include <lwip/api.h>
#include <lwip/tcp.h>
#include <lwip/tcpip.h>
// The header declares lwip_socket_dbg_get_socket() outside its own
// extern "C" block.
extern "C" {
#include <lwip/priv/sockets_priv.h>
}

#include "TcpBudget.h"

namespace net {
namespace {

unsigned gGrown = 0;

// lwIP offers no per-socket API for this: add to the pcb's free send space
// while holding the TCP/IP core lock. ACKs keep the enlarged budget.
bool addCredit(int fd, uint16_t extra) {
  bool done = false;
  LOCK_TCPIP_CORE();
  struct lwip_sock *entry = lwip_socket_dbg_get_socket(fd);
  if (entry != nullptr && entry->conn != nullptr && NETCONNTYPE_GROUP(netconn_type(entry->conn)) == NETCONN_TCP) {
    struct tcp_pcb *pcb = entry->conn->pcb.tcp;
    if (pcb != nullptr && pcb->state == ESTABLISHED && uint32_t(pcb->snd_buf) + extra <= 0xFFFFu) {
      pcb->snd_buf = static_cast<tcpwnd_size_t>(pcb->snd_buf + extra);
      done = true;
    }
  }
  UNLOCK_TCPIP_CORE();
  return done;
}

}  // namespace

bool SendBoost::grow(const Socket &s, uint16_t extra) {
  if (held_) return true;
  if (!s.valid() || extra == 0) return false;
  // 8BIT: plain INTERNAL also counts IRAM, which lwIP cannot allocate from.
  const size_t freeHeap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!tcpbudget::mayGrow(extra, gGrown, freeHeap)) {
    log_w("TCP send buffer left as is: %u enlarged socket(s), %u B of internal heap free", gGrown,
          unsigned(freeHeap));
    return false;
  }
  if (!addCredit(s.fd(), extra)) {
    log_w("cannot enlarge the TCP send buffer");
    return false;
  }
  held_ = true;
  ++gGrown;
  log_i("TCP send buffer +%u B (%u enlarged socket(s))", unsigned(extra), gGrown);
  return true;
}

void SendBoost::release() {
  if (!held_) return;
  held_ = false;
  --gGrown;
}

unsigned SendBoost::active() { return gGrown; }

}  // namespace net

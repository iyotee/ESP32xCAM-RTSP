#include "net/TcpTuning.h"

#include <esp32-hal-log.h>
#include <esp_heap_caps.h>
#include <sdkconfig.h>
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

#if CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP
constexpr unsigned kMaxGrown = tcpbudget::kMaxGrownPsram;
#else
constexpr unsigned kMaxGrown = tcpbudget::kMaxGrownInternalRam;
#endif

unsigned gGrown = 0;
unsigned gVideoStreams = 0;

// The established TCP pcb behind `fd`, or nullptr. Call with the core locked.
struct tcp_pcb *establishedPcb(int fd) {
  struct lwip_sock *entry = lwip_socket_dbg_get_socket(fd);
  if (entry == nullptr || entry->conn == nullptr || NETCONNTYPE_GROUP(netconn_type(entry->conn)) != NETCONN_TCP) {
    return nullptr;
  }
  struct tcp_pcb *pcb = entry->conn->pcb.tcp;
  return pcb != nullptr && pcb->state == ESTABLISHED ? pcb : nullptr;
}

// lwIP offers no per-socket API for this: add to the pcb's free send space
// while holding the TCP/IP core lock. ACKs keep the enlarged budget.
bool addCredit(int fd, uint16_t extra) {
  bool done = false;
  LOCK_TCPIP_CORE();
  struct tcp_pcb *pcb = establishedPcb(fd);
  if (pcb != nullptr && uint32_t(pcb->snd_buf) + extra <= 0xFFFFu) {
    pcb->snd_buf = static_cast<tcpwnd_size_t>(pcb->snd_buf + extra);
    done = true;
  }
  UNLOCK_TCPIP_CORE();
  return done;
}

#if !CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP
// What is left of the standard TCP_SND_BUF window on an enlarged socket.
size_t stockRoom(int fd, uint16_t extra) {
  size_t room = 0;
  LOCK_TCPIP_CORE();
  const struct tcp_pcb *pcb = establishedPcb(fd);
  if (pcb != nullptr) {
    const size_t total = size_t(TCP_SND_BUF) + extra;
    const size_t queued = total > pcb->snd_buf ? total - pcb->snd_buf : 0;
    room = queued < size_t(TCP_SND_BUF) ? size_t(TCP_SND_BUF) - queued : 0;
  }
  UNLOCK_TCPIP_CORE();
  return room;
}
#endif

}  // namespace

void abortConnection(const Socket &s) {
  if (!s.valid()) return;
  LOCK_TCPIP_CORE();
  struct lwip_sock *entry = lwip_socket_dbg_get_socket(s.fd());
  if (entry != nullptr && entry->conn != nullptr && NETCONNTYPE_GROUP(netconn_type(entry->conn)) == NETCONN_TCP) {
    struct tcp_pcb *pcb = entry->conn->pcb.tcp;
    // Frees the queued data and sends RST; netconn's error callback detaches
    // the pcb, so the following close() only releases the socket.
    if (pcb != nullptr && pcb->state != LISTEN) tcp_abort(pcb);
  }
  UNLOCK_TCPIP_CORE();
}

bool SendBoost::grow(const Socket &s, uint16_t extra) {
  if (!counted_) {
    counted_ = true;
    ++gVideoStreams;
  }
  if (held_) return true;
  if (!s.valid() || extra == 0) return false;
  // 8BIT: plain INTERNAL also counts IRAM, which lwIP cannot allocate from.
  const size_t freeHeap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (!tcpbudget::mayGrow(extra, gGrown, kMaxGrown, freeHeap)) {
    log_w("TCP send buffer left as is: %u enlarged socket(s), %u B of internal heap free", gGrown,
          unsigned(freeHeap));
    return false;
  }
  if (!addCredit(s.fd(), extra)) {
    log_w("cannot enlarge the TCP send buffer");
    return false;
  }
  held_ = true;
  extra_ = extra;
  ++gGrown;
  log_i("TCP send buffer +%u B (%u enlarged socket(s))", unsigned(extra), gGrown);
  return true;
}

void SendBoost::release() {
  if (counted_) {
    counted_ = false;
    --gVideoStreams;
  }
  if (!held_) return;
  held_ = false;
  --gGrown;
}

size_t SendBoost::allowance(const Socket &s) const {
#if CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP
  (void)s;
  return SIZE_MAX;  // queued TCP data lives in PSRAM
#else
  if (!held_ || !s.valid()) return SIZE_MAX;
  return tcpbudget::sendAllowance(heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
                                  stockRoom(s.fd(), extra_), gVideoStreams);
#endif
}

unsigned SendBoost::active() { return gGrown; }

}  // namespace net

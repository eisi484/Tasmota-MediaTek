// SPDX-License-Identifier: GPL-3.0-or-later
#include "closed_connections.h"
extern "C" {
#include <lwip/tcp_impl.h>
#include <lwip/tcpip.h>
}
namespace {
// Runs in the lwIP thread, which owns the list. New entries are added at its head.
void trim(void*) {
  unsigned count = 0;
  for (tcp_pcb* pcb = tcp_tw_pcbs; pcb;) {
    tcp_pcb* next = pcb->next;
    // In this state it only frees the entry; nothing is sent.
    if (++count > mt7697::kClosedConnections) tcp_abort(pcb);
    pcb = next;
  }
}
}
namespace mt7697 {
// If the request cannot be queued now, the next closed connection repeats it.
void release_closed_connections() { tcpip_callback_with_block(trim, nullptr, 0); }
}

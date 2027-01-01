// SPDX-License-Identifier: GPL-3.0-or-later
#include <assert.h>
#include <stdio.h>
#include "../platform/closed_connections.h"
extern "C" {
#include <lwip/tcp_impl.h>
#include <lwip/tcpip.h>
tcp_pcb* tcp_tw_pcbs = nullptr;
}
static bool full = false;
static int aborted = 0;
// Like lwIP: unlink, then free. Following a freed entry crashes.
static tcp_pcb entries[100];
static void add(int id) { entries[id] = {tcp_tw_pcbs, id}; tcp_tw_pcbs = &entries[id]; }
extern "C" void tcp_abort(tcp_pcb* pcb) {
  tcp_pcb** link = &tcp_tw_pcbs;
  while (*link && *link != pcb) link = &(*link)->next;
  assert(*link);
  *link = pcb->next;
  ++aborted;
  *pcb = {reinterpret_cast<tcp_pcb*>(8), -1};
}
extern "C" err_t tcpip_callback_with_block(void (*function)(void*), void* context, u8_t block) {
  assert(!block);  // The main loop must not wait for the lwIP thread
  if (full) return -1;
  function(context);
  return 0;
}
static int count() { int n = 0; for (auto* p = tcp_tw_pcbs; p; p = p->next) ++n; return n; }
int main() {
  const int limit = mt7697::kClosedConnections;
  mt7697::release_closed_connections();
  assert(!count());
  int id = 0;
  while (id < limit) { add(++id); mt7697::release_closed_connections(); }
  assert(count() == limit && !aborted);
  // A full queue frees nothing; the next closed connection catches up.
  full = true;
  while (id < limit + 50) { add(++id); mt7697::release_closed_connections(); }
  assert(count() == limit + 50);
  full = false;
  mt7697::release_closed_connections();
  assert(count() == limit && aborted == 50);
  for (auto* p = tcp_tw_pcbs; p; p = p->next) assert(p->id == id--);  // the newest remain
  while (tcp_tw_pcbs) tcp_abort(tcp_tw_pcbs);
  puts("Closed connections: limit, order and retry passed");
}

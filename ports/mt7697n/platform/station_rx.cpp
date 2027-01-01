// SPDX-License-Identifier: GPL-3.0-or-later
#include "station_rx.h"
#include "sdk_network.h"
#include <string.h>
extern "C" {
#include <lwip/netif.h>
#include <lwip/pbuf.h>
#include <lwip/tcpip.h>
}
namespace mt7697 {
void observe_station_frame(pbuf* packet, netif* iface) {
  uint8_t destination[6];
  if (iface->name[0] == 's' && iface->name[1] == 't' &&
      pbuf_copy_partial(packet, destination, sizeof(destination), 0) == sizeof(destination) &&
      !memcmp(destination, iface->hwaddr, sizeof(destination))) {
    station_frame_received();
  }
}
}
#ifndef MT7697_NETWORK_TRACE  // The trace build has its own wrapper.
extern "C" err_t __real_tcpip_input(struct pbuf*, struct netif*);
extern "C" err_t __wrap_tcpip_input(struct pbuf* packet, struct netif* iface) {
  mt7697::observe_station_frame(packet, iface);
  return __real_tcpip_input(packet, iface);
}
#endif

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
struct pbuf;
struct netif;
namespace mt7697 {
// Counts frames addressed to the station. Never changes the packet.
void observe_station_frame(pbuf* packet, netif* iface);
}

// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace mt7697 {
// The prebuilt lwIP keeps every connection that this side closed for two minutes in
// the 36 KiB heap it also receives with. Without a limit about 200 requests in that
// time fill it, and the lamp no longer answers anything, not even ARP.
constexpr unsigned kClosedConnections = 16;
// Frees all but the newest of them. Call after closing a connection; does not wait.
void release_closed_connections();
}

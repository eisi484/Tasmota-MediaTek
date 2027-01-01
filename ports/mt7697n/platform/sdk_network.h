// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "network.h"
#include <atomic>

namespace mt7697 {
// Initialize the radio. The BSP waits for it without a limit, and after a radio
// failure the first restart can leave it unavailable; restart early once then.
void radio_begin();
bool station_start(const char* ssid, const char* password);
bool station_stop();
bool station_online();
bool station_recover(RecoveryStep step, const char* ssid, const char* password);
// Connection-failure event, called from the SDK's Wi-Fi task.
void station_failure_event(uint32_t code);
// A frame addressed to the station arrived. Called from the SDK's receive path.
void station_frame_received();
// Counters since boot, for WifiStatus. Failures of an outage stay readable after it.
struct StationDiagnostics {
  unsigned init_ms = 0;              // Duration of the radio initialization
  unsigned starts = 0, start_failures = 0, stops = 0, stop_failures = 0;
  unsigned idle_disconnects = 0;     // Disconnect rejected without an association
  int disconnect_result = 0;         // Last negative disconnect result
  int reload_result = 0, radio_result = 0;  // Last recovery results
  unsigned silences = 0;             // Associated with a lease, but nothing was received
  const char* failed_step = "none";  // Last failed start step
  std::atomic<unsigned> failures{0}, failure_code{0};
};
const StationDiagnostics& station_diagnostics();
// DHCP/static DNS server in network byte order, 0 when unset.
uint32_t station_dns_server(uint8_t index);
// Ask the radio processor. After a router rejected the lamp it has been seen to
// stop answering; only a restart recovers it. Blocks up to five seconds then.
bool station_responsive();
class SdkNetworkDriver final : public NetworkDriver {
 public:
  bool start(const char* ssid, const char* password) override;
  bool stop() override;
  bool recover(RecoveryStep step, const char* ssid, const char* password) override;
  bool online() override;
};
}

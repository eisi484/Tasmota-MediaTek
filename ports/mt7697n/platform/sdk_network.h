// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "network.h"

namespace mt7697 {
bool station_start(const char* ssid, const char* password);
bool station_stop();
bool station_online();
// Counters since boot, for WifiStatus. Failures of an outage stay readable after it.
struct StationDiagnostics {
  unsigned starts = 0, start_failures = 0, stops = 0, stop_failures = 0;
  unsigned idle_disconnects = 0;     // Disconnect rejected without an association
  int disconnect_result = 0;         // Last negative disconnect result
  const char* failed_step = "none";  // Last failed start step
};
const StationDiagnostics& station_diagnostics();
// DHCP/static DNS server in network byte order, 0 when unset.
uint32_t station_dns_server(uint8_t index);
class SdkNetworkDriver final : public NetworkDriver {
 public:
  bool start(const char* ssid, const char* password) override;
  bool stop() override;
  bool online() override;
};
}

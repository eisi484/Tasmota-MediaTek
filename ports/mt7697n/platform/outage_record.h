// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

namespace mt7697 {
// What the station did during an outage. Saved to retained SRAM before the
// last-resort restart, so the result stays readable until power is removed.
struct OutageRecord {
  uint32_t duration = 0;          // Seconds
  uint8_t tries[4] = {};          // Per RecoveryStep
  int32_t reload_result = 0, radio_result = 0, disconnect_result = 0;
  uint32_t failures = 0;          // SDK connection-failure events
  uint32_t failure_code = 0;      // Last event: port, reason low, reason high
  uint32_t step = 0;              // RecoveryStep active at the end
  uint32_t unresponsive = 0;      // The radio processor stopped answering
};
void save_outage(const OutageRecord& record);
bool load_outage(OutageRecord& record);
}

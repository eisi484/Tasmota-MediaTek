// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

namespace mt7697 {
// SDK radio commands can block the main task forever. A supervisor task
// restarts the chip when the main loop stops, and feeds the hardware watchdog,
// which covers a stopped scheduler. Long main-loop work must stay below the limit.
constexpr uint32_t kLoopLimitMs = 60000;
constexpr uint32_t kHardwareWatchdogSeconds = 30;
bool watchdog_begin();
void watchdog_beat();  // Called by every main-loop pass.
bool loop_stalled(uint32_t now, uint32_t last_beat);
}

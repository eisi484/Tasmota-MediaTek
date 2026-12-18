// SPDX-License-Identifier: GPL-3.0-or-later
#include "watchdog.h"
#include "system.h"
#include <atomic>
extern "C" {
#include <FreeRTOS.h>
#include <task.h>
#include <task_def.h>
#include <hal_wdt.h>
}

namespace mt7697 {
namespace {
std::atomic<uint32_t> last_beat{0};
std::atomic<uint32_t> restart_at{0};
std::atomic<bool> restart_due{false};
bool running = false;
uint32_t now_ms() { return xTaskGetTickCount() * portTICK_PERIOD_MS; }
void supervise(void*) {
  for (;;) {
    // Read the beat first: a later beat must not appear to lie in the future.
    const uint32_t beat = last_beat.load();
    const bool overdue = restart_due.load() && static_cast<int32_t>(now_ms() - restart_at.load()) >= 0;
    if (overdue || loop_stalled(now_ms(), beat)) {
      prepare_watchdog_restart();
      restart();
    }
    hal_wdt_feed(HAL_WDT_FEED_MAGIC);
    vTaskDelay(1000 / portTICK_PERIOD_MS);
  }
}
}
bool loop_stalled(uint32_t now, uint32_t beat) { return now - beat >= kLoopLimitMs; }
void watchdog_beat() { last_beat.store(now_ms()); }
void watchdog_restart_within(uint32_t ms) {
  restart_at.store(now_ms() + ms);
  restart_due.store(true);
}
void watchdog_restart_cancel() { restart_due.store(false); }
bool watchdog_begin() {
  if (running) return true;
  watchdog_beat();
  hal_wdt_config_t config = {};
  config.mode = HAL_WDT_MODE_RESET;
  config.seconds = kHardwareWatchdogSeconds;
  // Without its supervisor the hardware watchdog must stay off.
  if (hal_wdt_init(&config) != HAL_WDT_STATUS_OK) return false;
  if (xTaskCreate(supervise, "wdog", 1024 / sizeof(StackType_t), nullptr,
                  TASK_PRIORITY_HARD_REALTIME, nullptr) != pdPASS) return false;
  running = hal_wdt_enable(HAL_WDT_ENABLE_MAGIC) == HAL_WDT_STATUS_OK;
  return running;
}
}

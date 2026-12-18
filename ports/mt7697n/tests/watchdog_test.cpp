// SPDX-License-Identifier: GPL-3.0-or-later
#include "../platform/watchdog.h"
#include "../platform/system.h"
#include <cassert>
#include <cstdio>
extern "C" {
#include <FreeRTOS.h>
#include <task.h>
#include <hal_wdt.h>
}
static uint32_t ticks = 0;
static int feeds = 0, enables = 0, tasks = 0, prepared = 0, passes = 0;
static bool create_ok = true;
static void (*entry)(void*) = nullptr;
struct Stop {};
extern "C" {
hal_wdt_status_t hal_wdt_init(hal_wdt_config_t* c) { assert(c->mode == HAL_WDT_MODE_RESET && c->seconds == 30); return HAL_WDT_STATUS_OK; }
hal_wdt_status_t hal_wdt_enable(uint32_t m) { assert(m == HAL_WDT_ENABLE_MAGIC); ++enables; return HAL_WDT_STATUS_OK; }
hal_wdt_status_t hal_wdt_feed(uint32_t m) { assert(m == HAL_WDT_FEED_MAGIC); ++feeds; return HAL_WDT_STATUS_OK; }
}
uint32_t xTaskGetTickCount() { return ticks; }
int xTaskCreate(void (*f)(void*), const char*, unsigned, void*, unsigned, void**) { ++tasks; entry = f; return create_ok ? pdPASS : 0; }
static int beats_left = 0;
void vTaskDelay(uint32_t t) { ticks += t; ++passes; if (beats_left > 0) { --beats_left; mt7697::watchdog_beat(); } assert(passes < 2000); }
namespace mt7697 {
void prepare_watchdog_restart() { ++prepared; }
[[noreturn]] void restart() { throw Stop(); }
}
int main() {
  create_ok = false;
  assert(!mt7697::watchdog_begin() && !enables);  // Never armed without a supervisor.
  create_ok = true;
  ticks = 0xffffff00;  // Tick counter wraps while supervised.
  assert(mt7697::watchdog_begin() && mt7697::watchdog_begin() && enables == 1 && tasks == 2);
  beats_left = 300;
  bool stopped = false;
  try { entry(nullptr); } catch (const Stop&) { stopped = true; }
  // Healthy for 300 s, then restarted 60 s after the last beat.
  assert(stopped && prepared == 1 && passes >= 359 && passes <= 361 && feeds == passes);
  // An announced restart is enforced even while the main loop keeps beating.
  passes = feeds = 0; beats_left = 300; stopped = false;
  mt7697::watchdog_beat();
  mt7697::watchdog_restart_within(10000);
  try { entry(nullptr); } catch (const Stop&) { stopped = true; }
  assert(stopped && prepared == 2 && passes == 10);
  // A cancelled deadline no longer applies.
  passes = feeds = 0; beats_left = 100; stopped = false;
  mt7697::watchdog_beat();
  mt7697::watchdog_restart_cancel();
  try { entry(nullptr); } catch (const Stop&) { stopped = true; }
  assert(stopped && passes >= 159 && passes <= 161);
  assert(!mt7697::loop_stalled(59999, 0) && mt7697::loop_stalled(60000, 0));
  puts("Watchdog tests passed: supervision, stall limit, wraparound, failed task creation");
}

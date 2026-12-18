#pragma once
typedef enum {
  HAL_WDT_TIMEOUT_RESET = 0, HAL_WDT_SOFTWARE_RESET = 1, HAL_WDT_NONE_RESET = 2
} hal_wdt_reset_status_t;
hal_wdt_reset_status_t hal_wdt_get_reset_status(void);
#include <stdint.h>
typedef enum { HAL_WDT_STATUS_INVALID_PARAMETER = -2, HAL_WDT_STATUS_INVALID_MAGIC = -1, HAL_WDT_STATUS_OK = 0 } hal_wdt_status_t;
typedef enum { HAL_WDT_MODE_RESET = 0, HAL_WDT_MODE_INTERRUPT = 1 } hal_wdt_mode_t;
typedef struct { hal_wdt_mode_t mode; uint32_t seconds; } hal_wdt_config_t;
#define HAL_WDT_ENABLE_MAGIC (3405691582)
#define HAL_WDT_DISABLE_MAGIC (3405643877)
#define HAL_WDT_FEED_MAGIC (3735931646)
hal_wdt_status_t hal_wdt_init(hal_wdt_config_t*);
hal_wdt_status_t hal_wdt_enable(uint32_t);
hal_wdt_status_t hal_wdt_disable(uint32_t);
hal_wdt_status_t hal_wdt_feed(uint32_t);

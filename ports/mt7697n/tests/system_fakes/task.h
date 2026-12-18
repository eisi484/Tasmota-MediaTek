#pragma once
unsigned uxTaskGetStackHighWaterMark(void*);
#ifdef __cplusplus
extern "C++" {
#include <stdint.h>
uint32_t xTaskGetTickCount();
void vTaskDelay(uint32_t);
int xTaskCreate(void (*)(void*), const char*, unsigned, void*, unsigned, void**);
}
#endif
#define pdPASS 1
#define portTICK_PERIOD_MS 1

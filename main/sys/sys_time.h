#pragma once

// Milliseconds since boot (esp_timer), wrapping after 49 days: intervals are computed as unsigned differences.
// millis() is also the time base the NMEA2000 library expects from its platform (N2kDef.h declares it extern "C").

#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

extern "C" uint32_t millis(void);

inline void delayMs(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

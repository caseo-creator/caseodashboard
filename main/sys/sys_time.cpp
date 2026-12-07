#include "sys_time.h"

#include "esp_timer.h"

extern "C" uint32_t millis(void) { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

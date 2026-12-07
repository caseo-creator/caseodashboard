#pragma once
// PC preview: simulated time (g_host_ms, advanced by main.cpp).
#include <stdint.h>
extern "C" uint32_t millis(void);
inline void delayMs(uint32_t) {}

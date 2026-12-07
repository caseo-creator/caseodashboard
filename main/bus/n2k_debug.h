#pragma once

// Console debug traces for the NMEA2000 / CAN (TWAI) link: controller state, error counters, driver alerts,
// raw frames and decoded messages. Output goes to the console (UART USB-C port, 115200 baud).

#include <NMEA2000_esp32_twai.h>

// 1 = print every received raw CAN frame (rate limited, see N2K_DEBUG_MAX_FRAMES_PER_S), 0 = counters only.
#ifndef N2K_DEBUG_PRINT_FRAMES
#define N2K_DEBUG_PRINT_FRAMES 1
#endif
#ifndef N2K_DEBUG_MAX_FRAMES_PER_S
#define N2K_DEBUG_MAX_FRAMES_PER_S 20
#endif
#ifndef N2K_DEBUG_REPORT_MS
#define N2K_DEBUG_REPORT_MS 2000
#endif

// Registers the raw frame / alert / message listeners. Call before NMEA2000.Open().
void N2kDebug_Attach(NMEA2000_esp32_twai &bus);

// Prints the result of NMEA2000.Open() and the TWAI state right after it.
void N2kDebug_AfterOpen();

// Call from the main loop: prints a status report every N2K_DEBUG_REPORT_MS.
void N2kDebug_Loop(tNMEA2000 &bus);

// ESP32 clock set from the NMEA2000 bus (UTC), local time in the France time zone (CET/CEST, daylight saving handled
// by the C library). Sources, best first:
//   PGN 126992 System Time, PGN 129029 GNSS Position Data, PGN 129033 Time & Date (sent by many GNSS receivers and
//   AIS transceivers that do not send 126992), PGN 129793 AIS UTC and Date Report (time of the AIS base stations
//   received, last resort).
//   then the LC76G receiver on the board I2C bus (gnss.cpp, valid fix only), before the AIS base stations.
// A source is used only while no better one was heard in the last minute.
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

class tNMEA2000;

// Sets the France time zone and listens to the time PGNs on the bus (call after N2K::attach, before Open).
void N2kTime_Attach(tNMEA2000 &bus);

// True once the clock has been set from the bus (it then keeps running if the GNSS goes silent).
bool N2kTime_IsSet();

// PGN of the source that last set the clock (0: never set, kN2kTimeLocalGnss: the board GNSS receiver).
constexpr uint32_t kN2kTimeLocalGnss = 1;
uint32_t N2kTime_SourcePgn();

// UTC from the board GNSS receiver (gnss task): days since 1970, seconds in the day.
void N2kTime_SetFromGnss(uint16_t days, double seconds);

// Local time (France). Returns false while the clock has never been set.
bool N2kTime_Local(struct tm *out);

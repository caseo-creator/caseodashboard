// ESP32 clock set from the NMEA2000 bus: UTC from PGN 126992 (System Time) or PGN 129029 (GNSS Position Data),
// local time in the France time zone (CET/CEST, daylight saving handled by the C library).
#pragma once

#include <stdbool.h>
#include <time.h>

class tNMEA2000;

// Sets the France time zone and listens to the time PGNs on the bus (call after N2K::attach, before Open).
void N2kTime_Attach(tNMEA2000 &bus);

// True once the clock has been set from the bus (it then keeps running if the GNSS goes silent).
bool N2kTime_IsSet();

// Local time (France). Returns false while the clock has never been set.
bool N2kTime_Local(struct tm *out);

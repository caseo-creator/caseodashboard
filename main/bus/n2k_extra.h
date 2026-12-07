// NMEA2000 data not handled by n2k_data: bus link state (for the top-bar LED) and sea water temperature.
#pragma once

#include <stdbool.h>
#include <stdint.h>

class tNMEA2000;

enum class LinkState : uint8_t { Idle, Ok, Error };  // grey: no traffic, green: receiving, red: bus error

// Listens to every message on the bus (call after N2K::attach, before Open).
void N2kExtra_Attach(tNMEA2000 &bus);

// Error: TWAI controller bus-off / recovering or error passive (no other node acknowledging, wiring...);
// Ok: a message received in the last 2 s; Idle otherwise.
LinkState N2kExtra_Link();

// Sea water temperature (deg C) from PGN 130310, 130311, 130312 or 130316 (source "sea"), if received in the last 10 s.
bool N2kExtra_SeaTemp(float *celsius);

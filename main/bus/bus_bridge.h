// Bridges between the B&G Network and the NMEA2000 bus (experimental, both directions off at start-up).
//
// B&G Network -> NMEA2000 (enabled on the NMEA2000 debug page), data the ACP2 pilot does not give on its NMEA0183
// output (so not on the bus through the 0183 gateway):
//   PGN 127245 Rudder                 from ch 0x0B, every 250 ms
//   PGN 127237 Heading/track control  pilot mode (steering mode), locked heading, pilot heading, every 1 s
//   PGN 127250 Vessel heading         pilot compass ch 0x49 (magnetic), every 250 ms
// A PGN is not sent while another device sends it (seen from another address in the last 5 s): the pilot heading
// most likely reaches the bus already as HDM through the gateway.
//
// NMEA2000 -> B&G Network (enabled on the B&G Network debug page): the wind (see BgNet_SetWind in bgnet.h).
#pragma once

#include <stdint.h>

class tNMEA2000;

// Declares the transmitted PGNs. Call before NMEA2000.Open().
void Bridge_Attach(tNMEA2000 &bus);
// Call from the bus task loop: feeds the wind to the B&G Network module, sends the due NMEA2000 messages.
void Bridge_Loop();

void Bridge_SetN2kTx(bool on);  // UI
bool Bridge_N2kTxEnabled();

enum BridgePgnState : uint8_t {
  kBridgeOff,       // transmission disabled
  kBridgeNoData,    // no fresh B&G Network value
  kBridgeOther,     // another device sends this PGN: not sent
  kBridgeSending,   // sent
  kBridgeFailed,    // last send refused by the library (no address claimed yet, CAN buffer full)
};
struct BridgePgnStats {
  uint32_t pgn;
  uint8_t state;      // BridgePgnState
  uint8_t other;      // address of the other source when kBridgeOther
  uint32_t sent, failed;
  uint32_t last_ms;   // last successful send
};
constexpr int kBridgePgnCount = 3;
void Bridge_GetN2kStats(BridgePgnStats out[kBridgePgnCount]);

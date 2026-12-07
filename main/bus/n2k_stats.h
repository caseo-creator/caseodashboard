// NMEA2000 statistics for the debug page: CAN controller state and error counters, frame and message counters, and
// per source address (with the model name from the product information) and per PGN counters.
#pragma once

#include <stdbool.h>
#include <stdint.h>

class tNMEA2000;
class NMEA2000_esp32_twai;

// Registers the frame listener, the message handler and the device list. Call before NMEA2000.Open().
void N2kStats_Attach(NMEA2000_esp32_twai &bus);

// Call from the main loop: copies the device names, applies the counter reset requested by the UI.
void N2kStats_Loop();

enum N2kCanState : uint8_t { kN2kCanStopped, kN2kCanRunning, kN2kCanBusOff, kN2kCanRecovering, kN2kCanNoDriver };

struct N2kSourceCounter {
  uint8_t address;
  uint32_t count;     // messages
  uint32_t last_ms;   // millis() of the last one
  char model[20];     // model ID from PGN 126996, "" until known
};
struct N2kPgnCounter {
  uint32_t pgn;
  uint32_t count;
  uint32_t last_ms;
};
constexpr int kN2kMaxSources = 48;
constexpr int kN2kMaxPgns = 64;

struct N2kStats {
  // CAN controller (TWAI)
  uint8_t state;  // N2kCanState
  uint32_t tec, rec;                  // transmit / receive error counters (>= 128: error passive)
  uint32_t bus_errors, arb_lost, tx_failed, rx_missed, rx_overrun;
  uint8_t own_address;                // this node's address on the bus
  // Traffic
  uint32_t frames;    // CAN frames received
  uint32_t messages;  // NMEA2000 messages (after fast-packet reassembly)
  int source_count, pgn_count;
  N2kSourceCounter sources[kN2kMaxSources];  // sorted by address
  N2kPgnCounter pgns[kN2kMaxPgns];           // sorted by PGN
};

// Consistent copy, safe from the UI task.
void N2kStats_Get(N2kStats *out);
// Clears the traffic counters (applied by N2kStats_Loop()); the controller counters are the driver's own.
void N2kStats_Reset();

// Address of a device that sent `pgn` in the last `within_ms` ms (this node's own messages are not received), or -1.
int N2kStats_PgnSource(uint32_t pgn, uint32_t within_ms);

// Short French name of a PGN, "" when unknown ("propriétaire" for the proprietary ranges).
const char *N2kStats_PgnName(uint32_t pgn);

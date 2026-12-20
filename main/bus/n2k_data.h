// n2k_data: NMEA2000 data for the CaseoDashboard (MIT licence).
// Decodes a fixed set of PGNs (heading, speeds, wind, depth, position, route, rudder) into
// smoothed values that become NAN when stale, and computes the true wind when needed. Uses Timo Lappalainen's
// NMEA2000 library.

#ifndef N2K_MODULE_H
#define N2K_MODULE_H

#include <stdint.h>
#include <stdio.h>

#include "sys_time.h"
#include <NMEA2000.h>

namespace N2K {

// Smoothing factors (exponential moving averages)
// FVT: A_WIND is by default 0.2, A_SPD also 0.2
extern float A_HDG;
extern float A_SPD;
extern float A_WIND;
extern float A_RDR;

// Convenience helper to set all smoothing factors at once.
void setSmoothingFactors(float aHdg, float aSpd, float aWind, float aRdr);


// ---------------- Default compile-time timeout (can be overridden) ------------
#ifndef N2K_TIMEOUT_MS
  static const uint32_t TIMEOUT_MS = 1000;
#else
  static const uint32_t TIMEOUT_MS = N2K_TIMEOUT_MS;
#endif

#ifndef N2K_PRINT_GLOBAL_INTERVAL_MS
  static const uint32_t PRINT_INTERVAL_MS = 500;
#else
  static const uint32_t PRINT_INTERVAL_MS = N2K_PRINT_GLOBAL_INTERVAL_MS;
#endif

// ---------------- Init / service / debug --------------------------------------
void begin(tNMEA2000 &bus);
void process(tNMEA2000 &bus);  // decodes the received messages, under the lock below

// The values are updated by the bus task (process) and read by others: hold a Lock while reading a set of them
// (several floats, the 64-bit position, the two halves of a smoothed angle) so that they are consistent.
void lock();
void unlock();
struct Lock {
  Lock() { lock(); }
  ~Lock() { unlock(); }
  Lock(const Lock &) = delete;
  Lock &operator=(const Lock &) = delete;
};
void printEMA();

// Attach only message handler & internal bus pointer without configuring/opening the bus.
// Useful when you want to configure tNMEA2000 yourself (e.g. talker / node mode) but still
// use the smoothing of this module.
void attach(tNMEA2000 &bus);

// ---------------- Runtime timeout control -------------------------------------
void     setTimeoutMs(uint32_t ms);
uint32_t getTimeoutMs();

// True wind source selection
// If enabled, the library will prefer calculated TWA/TWS derived from AWA/AWS + STW (fallback SOG).
void setUseCalculatedTrueWind(bool enable);
bool getUseCalculatedTrueWind();

// ---------------- Smoothed getters (sticky last-good while fresh) -------------
float hdgTrueSmoothed();  // deg
float hdgMagSmoothed();   // deg
float cogSmoothed();  // deg
float sogSmoothed();  // kn
float stwSmoothed();  // kn
float awsSmoothed();  // kn
float awaSmoothed();  // deg
float twsSmoothed();  // kn
float twaSmoothed();  // deg
float rdrSmoothed();  // deg

// Navigation to waypoint
float dtwNmSmoothed(); // nm, distance to active waypoint
float btwSmoothed();   // deg, bearing to waypoint (position -> destination)
float xtcNmSmoothed(); // nm, signed cross-pre_track error (-port, +stbd)

// Estimated time to waypoint (time-to-go, not absolute ETA)
int16_t etwDays();     // days to waypoint (-1 if stale)
int8_t  etwHours();    // hours to waypoint (-1 if stale)
int8_t  etwMinutes();  // minutes to waypoint (-1 if stale)

// ---------------- Essentials (no smoothing, sticky) ---------------------------
float magVar();       // deg
float depth();        // m
double latitude();     // deg
double longitude();    // deg

// ---------------- Per-field freshness helpers ---------------------------------
bool hasFreshHDG();
bool hasFreshCOG();
bool hasFreshSOG();
bool hasFreshSTW();
bool hasFreshAWS();
bool hasFreshAWA();
bool hasFreshTWS();
bool hasFreshTWA();
bool hasFreshDepth();
bool hasFreshLatitude();
bool hasFreshLongitude();
bool hasFreshRDR();
bool hasFreshMagVar();

bool hasFreshDTW();
bool hasFreshBTW();
bool hasFreshXTC();
bool hasFreshETW();

// Back-compat aliases (deprecated)
inline float rudderSmoothed() { return rdrSmoothed(); }
inline bool  hasFreshRudder() { return hasFreshRDR(); }

} // namespace N2K

#endif // N2K_MODULE_H
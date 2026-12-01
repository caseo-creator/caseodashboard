// Automatic trip ("sortie") detection and statistics, from the GNSS position:
//  - start: the boat is more than 100 m away from where it was waiting;
//  - end: the boat has stayed within a 30 m circle for 5 minutes (the trip ends when it entered that circle).
// The last finished trip is saved in flash and shown again after a restart until a new trip starts.
#pragma once

#include <stdint.h>
#include <time.h>

namespace ui {

struct Data;

enum class TripState : uint8_t { Waiting, Running, Finished };

struct TripStats {
  TripState state;
  time_t start_utc, end_utc;  // 0: clock not set
  uint32_t duration_s;
  float distance_nm;
  float sog_max, stw_max, tws_max, aws_max;  // kn
  float stw_avg, tws_avg;                    // kn
  float depth_min;                           // m (> 1000: no depth)
};

constexpr float kTripStartM = 100.0f;
constexpr float kTripStopRadiusM = 30.0f;
constexpr uint32_t kTripStopS = 300;

void tripInit();                            // loads the last finished trip
void tripUpdate(const Data &d, uint32_t now_ms, bool utc_ok, time_t utc);  // call often, samples every 2 s
const TripStats &tripStats();               // for the current trip, duration is up to now
void tripReset();                           // forgets the current / last trip, waits for a new departure

}  // namespace ui

// Wind and boat speed history for the wind trend and performance pages: one sample every 5 s, the last 2 hours.
// Each sample averages the 10 Hz instrument data over its 5 s: true wind speed (mean and gust), true wind direction
// (TWD = heading + TWA), boat speed through water, TWA and VMG. A sample is "steady" when the TWA stayed within 20°
// on the same side (no tack or gybe): only those are used for the best VMG.
#pragma once

#include <stdint.h>

namespace ui {

struct Data;

constexpr uint32_t kWindSampleMs = 5000;
constexpr int kWindHistoryLen = 1440;  // 2 h

enum : uint8_t {
  kWsWind = 1,    // tws, gust
  kWsTwd = 2,     // twd
  kWsBoat = 4,    // stw, twa, vmg
  kWsSteady = 8,  // TWA steady over the sample
};

struct WindSample {
  float tws, gust;  // kn
  float twd;        // deg 0..360
  float stw;        // kn
  float twa;        // deg -180..180, negative = port
  float vmg;        // kn, + towards the wind
  uint8_t flags;
};

void windHistoryUpdate(const Data &d, uint32_t now_ms);  // call at 10 Hz, from every page
int windHistoryCount();
// Sample `age` (0 = newest); false when age >= count.
bool windHistoryGet(int age, WindSample *out);
// Incremented at each new sample: the pages redraw their plots when it changes.
uint32_t windHistoryVersion();

// Signed TWA (-180..180, negative = port) from the 0..360 clockwise angle.
inline float signedTwa(float a) { return a > 180.0f ? a - 360.0f : a; }

}  // namespace ui

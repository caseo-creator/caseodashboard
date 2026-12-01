#include "trip.h"

#include <math.h>
#include <string.h>
#include <Preferences.h>
#include "ui_internal.h"

namespace ui {
namespace {

constexpr uint32_t kSampleMs = 2000;
constexpr float kMinStepM = 5.0f;       // GPS jitter: shorter steps are not added (the reference point is kept)
constexpr float kMaxSpeedMs = 20.0f;    // ~39 kn: faster jumps are GPS glitches
constexpr char kPrefsNs[] = "Trip";
constexpr uint32_t kPrefsVersion = 1;

struct Accum {
  float distance_m;
  double stw_sum, tws_sum;
  uint32_t stw_n, tws_n;
  float sog_max, stw_max, tws_max, aws_max, depth_min;
};

TripStats g_stats = {};
Accum g_acc = {};
Accum g_acc_at_stop = {};  // accumulators when the boat entered the current 30 m circle

bool g_have_ref = false;
double g_ref_lat = 0, g_ref_lon = 0;     // waiting: departure reference; running: last counted position
double g_stop_lat = 0, g_stop_lon = 0;   // centre of the current 30 m circle
uint32_t g_stop_since_ms = 0;
uint32_t g_start_ms = 0;
uint32_t g_last_sample_ms = 0;
uint32_t g_last_ref_ms = 0;
uint32_t g_near_ref_ms = 0;  // waiting: last time (and position) the boat was within the stop radius of the reference
double g_near_lat = 0, g_near_lon = 0;
bool g_sampled = false;

float distanceM(double lat1, double lon1, double lat2, double lon2) {  // equirectangular, fine below a few km
  const double k = M_PI / 180.0;
  const double x = (lon2 - lon1) * k * cos(0.5 * (lat1 + lat2) * k);
  const double y = (lat2 - lat1) * k;
  return (float)(6371000.0 * sqrt(x * x + y * y));
}

void accReset(Accum &a) {
  memset(&a, 0, sizeof(a));
  a.depth_min = 1e6f;
}

void publish(uint32_t now_ms) {
  g_stats.distance_nm = g_acc.distance_m / 1852.0f;
  g_stats.sog_max = g_acc.sog_max;
  g_stats.stw_max = g_acc.stw_max;
  g_stats.tws_max = g_acc.tws_max;
  g_stats.aws_max = g_acc.aws_max;
  g_stats.stw_avg = g_acc.stw_n ? (float)(g_acc.stw_sum / g_acc.stw_n) : 0;
  g_stats.tws_avg = g_acc.tws_n ? (float)(g_acc.tws_sum / g_acc.tws_n) : 0;
  g_stats.depth_min = g_acc.depth_min;
  if (g_stats.state == TripState::Running) g_stats.duration_s = (now_ms - g_start_ms) / 1000;
}

void save() {
  Preferences p;
  if (!p.begin(kPrefsNs, false)) return;
  p.putUInt("ver", kPrefsVersion);
  p.putBytes("last", &g_stats, sizeof(g_stats));
  p.end();
}

}  // namespace

void tripInit() {
  memset(&g_stats, 0, sizeof(g_stats));
  g_stats.state = TripState::Waiting;
  accReset(g_acc);
  Preferences p;
  if (p.begin(kPrefsNs, true)) {
    TripStats s;
    if (p.getUInt("ver", 0) == kPrefsVersion && p.getBytes("last", &s, sizeof(s)) == sizeof(s) &&
        s.state == TripState::Finished) {
      g_stats = s;
    }
    p.end();
  }
}

void tripReset() {
  memset(&g_stats, 0, sizeof(g_stats));
  g_stats.state = TripState::Waiting;
  accReset(g_acc);
  g_have_ref = false;
  save();
}

const TripStats &tripStats() { return g_stats; }

void tripUpdate(const Data &d, uint32_t now_ms, bool utc_ok, time_t utc) {
  if (g_sampled && now_ms - g_last_sample_ms < kSampleMs) return;
  g_sampled = true;
  g_last_sample_ms = now_ms;
  if (!(d.lat_ok && d.lon_ok)) return;
  const double lat = d.lat, lon = d.lon;

  if (g_stats.state != TripState::Running) {
    if (!g_have_ref) {
      g_ref_lat = lat;
      g_ref_lon = lon;
      g_have_ref = true;
      g_near_ref_ms = now_ms;
      g_near_lat = lat;
      g_near_lon = lon;
      return;
    }
    const float away = distanceM(g_ref_lat, g_ref_lon, lat, lon);
    if (away <= kTripStopRadiusM) {
      g_near_ref_ms = now_ms;
      g_near_lat = lat;
      g_near_lon = lon;
    }
    if (away <= kTripStartM) return;
    // Departure: a new trip replaces the last one.
    const TripState old = g_stats.state;
    memset(&g_stats, 0, sizeof(g_stats));
    (void)old;
    g_stats.state = TripState::Running;
    // The trip started when the boat left the reference point, not when it reached 100 m.
    g_start_ms = g_near_ref_ms;
    g_stats.start_utc = utc_ok ? utc - (time_t)((now_ms - g_start_ms) / 1000) : 0;
    accReset(g_acc);
    g_acc.distance_m = distanceM(g_near_lat, g_near_lon, lat, lon);  // travelled since that moment
    g_acc_at_stop = g_acc;
    g_ref_lat = lat;
    g_ref_lon = lon;
    g_last_ref_ms = now_ms;
    g_stop_lat = lat;
    g_stop_lon = lon;
    g_stop_since_ms = now_ms;
    publish(now_ms);
    return;
  }

  // Running: distance and statistics.
  const float step = distanceM(g_ref_lat, g_ref_lon, lat, lon);
  const float dt = (now_ms - g_last_ref_ms) / 1000.0f;
  if (step >= kMinStepM) {
    if (dt > 0 && step / dt <= kMaxSpeedMs) g_acc.distance_m += step;
    g_ref_lat = lat;
    g_ref_lon = lon;
    g_last_ref_ms = now_ms;
  }
  if (d.sog_ok && d.sog > g_acc.sog_max && d.sog < 40) g_acc.sog_max = d.sog;
  if (d.stw_ok) {
    if (d.stw > g_acc.stw_max) g_acc.stw_max = d.stw;
    g_acc.stw_sum += d.stw;
    g_acc.stw_n++;
  }
  if (d.tws_ok) {
    if (d.tws > g_acc.tws_max) g_acc.tws_max = d.tws;
    g_acc.tws_sum += d.tws;
    g_acc.tws_n++;
  }
  if (d.aws_ok && d.aws > g_acc.aws_max) g_acc.aws_max = d.aws;
  if (d.depth_ok && d.depth < g_acc.depth_min) g_acc.depth_min = d.depth;

  // Arrival: 5 minutes within 30 m of the point where the boat stopped moving.
  if (distanceM(g_stop_lat, g_stop_lon, lat, lon) > kTripStopRadiusM) {
    g_stop_lat = lat;
    g_stop_lon = lon;
    g_stop_since_ms = now_ms;
    g_acc_at_stop = g_acc;
  } else if (now_ms - g_stop_since_ms >= kTripStopS * 1000) {
    g_acc = g_acc_at_stop;  // the 5 minutes spent stopped are not part of the trip
    g_stats.state = TripState::Finished;
    g_stats.duration_s = (g_stop_since_ms - g_start_ms) / 1000;
    g_stats.end_utc = utc_ok ? utc - (time_t)((now_ms - g_stop_since_ms) / 1000) : 0;
    publish(now_ms);
    save();
    g_ref_lat = lat;  // waiting again from here
    g_ref_lon = lon;
    g_have_ref = true;
    g_near_ref_ms = now_ms;
    g_near_lat = lat;
    g_near_lon = lon;
    return;
  }
  publish(now_ms);
}

}  // namespace ui

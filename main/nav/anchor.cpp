#include "anchor.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "net_link.h"
#include "nvs_store.h"
#include "nav_data.h"
#include "sys_time.h"

namespace ui {
namespace {

constexpr char kNs[] = "Anchor";
constexpr uint32_t kOutsideMs = 10000;     // outside the circle this long: alarm
constexpr uint32_t kGpsLostMs = 60000;
constexpr uint32_t kSilenceMs = 600000;    // after an acknowledgement
constexpr uint32_t kTrackMs = 10000;
constexpr double kEarthR = 6371000.0;

AnchorStatus g_st = {AnchorState::Off, 0, 0, kAnchorRadiusDefault, false, 0, 0, 0, false, false, 0};
uint32_t g_outside_since = 0;   // 0: inside
uint32_t g_pos_ms = 0;          // last fresh position
uint32_t g_silence_until = 0;
bool g_left_after_ack = false;  // came back inside after the acknowledgement

struct TrackPoint {
  float e, n;
};
TrackPoint *g_track = nullptr;
int g_track_head = 0, g_track_n = 0;
uint32_t g_track_version = 0, g_track_due = 0;

void save() {
  NvsStore s(kNs, true);
  if (!s.ok()) return;
  s.putBool("armed", g_st.state != AnchorState::Off);
  const double pos[2] = {g_st.lat, g_st.lon};
  s.putBlob("pos", pos, sizeof(pos));
  s.putInt("radius", (int32_t)lroundf(g_st.radius_m));
}

void offsetM(double lat, double lon, float *e, float *n) {  // boat relative to the anchor, equirectangular
  const double k = M_PI / 180.0;
  *e = (float)((lon - g_st.lon) * k * cos(g_st.lat * k) * kEarthR);
  *n = (float)((lat - g_st.lat) * k * kEarthR);
}

void trackClear() {
  g_track_head = g_track_n = 0;
  g_track_version++;
}

void trackPush(float e, float n) {
  if (g_track == nullptr) {
    g_track = static_cast<TrackPoint *>(malloc(sizeof(TrackPoint) * kAnchorTrackLen));
    if (g_track == nullptr) return;
  }
  g_track[g_track_head] = {e, n};
  g_track_head = (g_track_head + 1) % kAnchorTrackLen;
  if (g_track_n < kAnchorTrackLen) g_track_n++;
  g_track_version++;
}

// Demo mode sends the Pushover messages too (to try the alerts), marked so they cannot be taken for real ones.
// The healthchecks.io sentinel runs in demo too (ui_core.cpp).
const char *demoTag() { return g_demo ? "[D\xC3\x89MO] " : ""; }

void raiseAlarm(const Data &d) {
  g_st.state = AnchorState::Alarm;
  g_st.silenced = false;
  char msg[200], url[100];
  if (g_st.gps_lost) {
    snprintf(msg, sizeof(msg), "Position GPS perdue depuis plus d'une minute. Ancre %.5f, %.5f.", g_st.lat, g_st.lon);
    snprintf(url, sizeof(url), "https://maps.google.com/?q=%.6f,%.6f", g_st.lat, g_st.lon);
  } else {
    int n = snprintf(msg, sizeof(msg), "Bateau \xC3\xA0 %.0f m de l'ancre (rayon %.0f m).", g_st.dist_m, g_st.radius_m);
    if (d.tws_ok) n += snprintf(msg + n, sizeof(msg) - n, " TWS %.0f nd.", d.tws);
    if (d.depth_ok) snprintf(msg + n, sizeof(msg) - n, " Fond %.1f m.", d.depth);
    snprintf(url, sizeof(url), "https://maps.google.com/?q=%.6f,%.6f", d.lat, d.lon);
  }
  char title[48];
  snprintf(title, sizeof(title), "%s%s", demoTag(), g_st.gps_lost ? "Ca\xC3\xA9o : GPS perdu" : "Ca\xC3\xA9o : D\xC3\x89RAPAGE");
  Net_AlarmRaise(title, msg, url);
}

}  // namespace

void anchorInit() {
  NvsStore s(kNs, false);
  if (!s.ok()) return;
  g_st.radius_m = (float)s.getInt("radius", (int32_t)kAnchorRadiusDefault);
  if (g_st.radius_m < kAnchorRadiusMin || g_st.radius_m > kAnchorRadiusMax) g_st.radius_m = kAnchorRadiusDefault;
  double pos[2];
  if (s.getBool("armed", false) && s.getBlob("pos", pos, sizeof(pos)) == sizeof(pos)) {
    g_st.state = AnchorState::Armed;
    g_st.lat = pos[0];
    g_st.lon = pos[1];
    g_pos_ms = millis();  // the GPS gets a minute to come back after the restart
  }
}

void anchorUpdate(const Data &d, uint32_t now) {
  g_st.pos_ok = d.lat_ok && d.lon_ok;
  if (g_st.state == AnchorState::Off) return;
  if (g_st.pos_ok) {
    g_pos_ms = now;
    float e, n;
    offsetM(d.lat, d.lon, &e, &n);
    g_st.dist_m = sqrtf(e * e + n * n);
    float b = atan2f(e, n) * 180.0f / (float)M_PI;
    g_st.bearing = b < 0 ? b + 360.0f : b;
    if (g_st.dist_m > g_st.max_dist_m) g_st.max_dist_m = g_st.dist_m;
    if ((int32_t)(now - g_track_due) >= 0 || g_track_n == 0) {
      g_track_due = now + kTrackMs;
      trackPush(e, n);
    }
  }

  const bool outside = g_st.pos_ok && g_st.dist_m > g_st.radius_m;
  if (!outside) g_outside_since = 0;
  else if (g_outside_since == 0) g_outside_since = now;
  const bool gps_lost = now - g_pos_ms > kGpsLostMs;

  if (g_st.state == AnchorState::Armed) {
    if (g_st.silenced) {
      if (!outside && !gps_lost) g_left_after_ack = true;
      const bool again = (g_left_after_ack && outside && now - g_outside_since >= kOutsideMs) ||
                         (int32_t)(now - g_silence_until) >= 0;
      if (!again) return;
      if (!outside && !gps_lost) {  // silence over and back inside: armed again
        g_st.silenced = false;
        return;
      }
    }
    if (gps_lost || (outside && now - g_outside_since >= kOutsideMs)) {
      g_st.gps_lost = gps_lost && !outside;
      raiseAlarm(d);
    }
  }
}

void anchorDrop(const Data &d) {
  if (!(d.lat_ok && d.lon_ok)) return;
  g_st.state = AnchorState::Armed;
  g_st.lat = d.lat;
  g_st.lon = d.lon;
  g_st.dist_m = g_st.max_dist_m = 0;
  g_st.gps_lost = g_st.silenced = false;
  g_st.armed_ms = millis();
  g_outside_since = 0;
  g_pos_ms = millis();
  g_track_due = 0;
  trackClear();
  save();
  char msg[160], title[48], url[100];
  const double alat = fabs(d.lat), alon = fabs(d.lon);
  snprintf(msg, sizeof(msg),
           "Surveillance de mouillage arm\xC3\xA9" "e, rayon %.0f m.\nAncre : %d\xC2\xB0%06.3f' %c  %d\xC2\xB0%06.3f' %c",
           g_st.radius_m, (int)alat, (alat - (int)alat) * 60.0, d.lat < 0 ? 'S' : 'N', (int)alon,
           (alon - (int)alon) * 60.0, d.lon < 0 ? 'W' : 'E');
  snprintf(title, sizeof(title), "%sCa\xC3\xA9o : mouillage", demoTag());
  snprintf(url, sizeof(url), "https://maps.google.com/?q=%.6f,%.6f", d.lat, d.lon);
  Net_Notify(title, msg, url);
}

void anchorRaise() {
  const bool was_alarm = g_st.state == AnchorState::Alarm || g_st.silenced;
  g_st.state = AnchorState::Off;
  g_st.silenced = false;
  save();
  if (was_alarm) Net_AlarmCancel();
}

void anchorSetRadius(float m) {
  g_st.radius_m = fminf(kAnchorRadiusMax, fmaxf(kAnchorRadiusMin, m));
  save();
}

void anchorAck() {
  if (g_st.state != AnchorState::Alarm) return;
  g_st.state = AnchorState::Armed;
  g_st.silenced = true;
  g_left_after_ack = false;
  g_silence_until = millis() + kSilenceMs;
  Net_AlarmCancel();
}

const AnchorStatus &anchorStatus() { return g_st; }

int anchorTrackCount() { return g_track_n; }

bool anchorTrackGet(int age, float *east, float *north) {
  if (age < 0 || age >= g_track_n) return false;
  const TrackPoint &p = g_track[(g_track_head - 1 - age + kAnchorTrackLen) % kAnchorTrackLen];
  *east = p.e;
  *north = p.n;
  return true;
}

uint32_t anchorTrackVersion() { return g_track_version; }

}  // namespace ui

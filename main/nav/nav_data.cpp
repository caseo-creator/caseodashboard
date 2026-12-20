// Navigation data and background watch (nav_data.h): data fusion, anchor watch, trip, wind history, anchor web page.

#include "nav_data.h"

#include <math.h>
#include <string.h>
#include <time.h>

#include "anchor.h"
#include "anchor_web.h"
#include "gnss.h"
#include "n2k_data.h"
#include "n2k_extra.h"
#include "n2k_time.h"
#include "net_link.h"
#include "sys_time.h"
#include "trip.h"
#include "wind_history.h"

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#else
#include <lvgl.h>  // host preview: the nav step runs on an LVGL timer
#endif

#ifndef UI_DEMO_DEFAULT
#define UI_DEMO_DEFAULT 0  // 1: demo mode (simulated values) on a fresh flash; then the settings page choice, saved
#endif

namespace ui {

Data g_data = {};
bool g_demo = UI_DEMO_DEFAULT;
PosSource g_pos_source = PosSource::kNone;

namespace {

constexpr uint32_t kStepMs = 100;      // 10 Hz
constexpr uint32_t kUiAliveMs = 10000;  // display considered stuck past this

volatile uint32_t g_ui_alive_ms = 0;
volatile bool g_ui_radio = false, g_ui_anchor_page = false;

#ifdef ESP_PLATFORM
SemaphoreHandle_t g_lock = nullptr;
#endif

void readN2k(Data &d) {
  {
    N2K::Lock l;  // a consistent set of values (the bus task updates them)
  d.awa_ok = N2K::hasFreshAWA();       d.awa = N2K::awaSmoothed();
  d.aws_ok = N2K::hasFreshAWS();       d.aws = N2K::awsSmoothed();
  d.twa_ok = N2K::hasFreshTWA();       d.twa = N2K::twaSmoothed();
  d.tws_ok = N2K::hasFreshTWS();       d.tws = N2K::twsSmoothed();
  d.stw_ok = N2K::hasFreshSTW();       d.stw = N2K::stwSmoothed();
  d.sog_ok = N2K::hasFreshSOG();       d.sog = N2K::sogSmoothed();
  d.cog_ok = N2K::hasFreshCOG();       d.cog = N2K::cogSmoothed();
  d.depth = N2K::depth();
  d.depth_ok = N2K::hasFreshDepth() && isfinite(d.depth) && d.depth <= 100;
  d.hdg_ok = N2K::hasFreshHDG();       d.hdg = N2K::hdgMagSmoothed();
  if (BgNet_Rudder(&d.rudder)) d.rudder_ok = true;  // pilot rudder sensor on the B&G Network first
  else { d.rudder_ok = N2K::hasFreshRudder(); d.rudder = N2K::rudderSmoothed(); }
  d.pilot_ok = BgNet_GetPilot(&d.pilot);
  d.sea_temp_ok = N2kExtra_SeaTemp(&d.sea_temp);
  d.lat_ok = N2K::hasFreshLatitude();  d.lat = N2K::latitude();
  d.lon_ok = N2K::hasFreshLongitude(); d.lon = N2K::longitude();
  // Board GNSS receiver (LC76G, I2C): position, SOG and COG when the NMEA2000 bus gives none.
  g_pos_source = d.lat_ok && d.lon_ok ? PosSource::kN2k : PosSource::kNone;
  if (!(d.lat_ok && d.lon_ok) && Gnss_Position(&d.lat, &d.lon)) {
    d.lat_ok = d.lon_ok = true;
    g_pos_source = PosSource::kGnss;
  }
  if (!d.sog_ok || !d.cog_ok) {
    float sog, cog;
    if (Gnss_Motion(&sog, &cog)) {
      if (!d.sog_ok) { d.sog = sog; d.sog_ok = true; }
      if (!d.cog_ok && !isnan(cog)) { d.cog = cog; d.cog_ok = true; }
    }
  }
  d.btw = N2K::btwSmoothed();          d.btw_ok = N2K::hasFreshBTW() && isfinite(d.btw);
  d.dtw = N2K::dtwNmSmoothed();        d.dtw_ok = N2K::hasFreshDTW() && isfinite(d.dtw);
  d.xte = N2K::xtcNmSmoothed();        d.xte_ok = N2K::hasFreshXTC() && isfinite(d.xte);
  d.etw_ok = N2K::hasFreshETW() && N2K::etwHours() >= 0;
  d.etw_days = N2K::etwDays();
  d.etw_hours = N2K::etwHours();
  d.etw_minutes = N2K::etwMinutes();
  }
}


float wrap360(float a) {
  a = fmodf(a, 360.0f);
  return a < 0 ? a + 360.0f : a;
}

// Close-hauled sailing: values wander a few percent around a base, with a tack every 45 s while in standby.
void readDemo(Data &d) {
  const float t = millis() / 1000.0f;
  auto wave = [t](float period, float phase = 0) { return sinf(2.0f * (float)M_PI * (t / period + phase)); };
  const bool port_tack = ((int)(t / 45.0f)) % 2 == 1;

  float awa = 40.0f + 4.0f * wave(9) + 2.0f * wave(23, 0.3f);
  float twa = 50.0f + 3.0f * wave(13, 0.1f);
  float hdg = (port_tack ? 305.0f : 215.0f) + 4.0f * wave(19, 0.4f);
  const bool port = port_tack;
  d.awa = port ? 360.0f - awa : awa;
  d.twa = port ? 360.0f - twa : twa;
  d.hdg = wrap360(hdg);
  d.aws = 16.0f * (1.0f + 0.05f * wave(7) + 0.03f * wave(17, 0.5f));
  d.tws = 12.5f * (1.0f + 0.04f * wave(11, 0.2f));
  d.stw = 6.4f * (1.0f + 0.04f * wave(15, 0.7f));
  d.sog = d.stw * 1.04f + 0.1f * wave(21);
  d.cog = wrap360(d.hdg + 4.0f + 1.0f * wave(25));
  d.depth = 14.0f + 1.5f * wave(40);
  d.sea_temp = 12.4f + 0.2f * wave(120);
  d.sea_temp_ok = true;
  d.rudder = 6.0f * wave(8, 0.25f);
  {  // position integrated from SOG / COG, so that the trip page has something to show
    static double lat = 49.3770, lon = -1.7900;  // off Carteret
    static float last_t = 0;
    const float dt = t - last_t;
    last_t = t;
    if (dt > 0 && dt < 5) {
      const double m = d.sog * 0.5144444 * dt;
      lat += m * cos(d.cog * M_PI / 180.0) / 111120.0;
      lon += m * sin(d.cog * M_PI / 180.0) / (111120.0 * cos(lat * M_PI / 180.0));
    }
    d.lat = lat;
    d.lon = lon;
  }
  d.btw = wrap360(232.0f + 2.0f * wave(33));
  d.dtw = 4.8f - fmodf(t / 600.0f, 4.5f);
  d.xte = 0.12f * wave(37);
  const float hours = d.dtw / (d.sog > 0.1f ? d.sog : 0.1f);
  d.etw_days = (int)(hours / 24);
  d.etw_hours = (int)hours % 24;
  d.etw_minutes = (int)(hours * 60) % 60;
  d.awa_ok = d.aws_ok = d.twa_ok = d.tws_ok = d.stw_ok = d.sog_ok = d.cog_ok = d.depth_ok = d.hdg_ok = true;
  d.rudder_ok = d.lat_ok = d.lon_ok = d.btw_ok = d.dtw_ok = d.xte_ok = d.etw_ok = true;
  // Pilot in auto on the tack's heading (engaging for 4 s after each tack, the alarm 6 between 20 and 30 s).
  const float t_tack = fmodf(t, 45.0f);
  d.pilot_ok = true;
  d.pilot = {};
  d.pilot.mode = kBgNetPilotAuto;
  d.pilot.source = 0x12;
  d.pilot.engaging = t_tack < 4.0f;
  d.pilot.steer = kBgNetSteerCompass;
  d.pilot.status = d.pilot.engaging ? 0x1501 : 0x1101;
  d.pilot.heading = (int16_t)lroundf(d.hdg) % 360;
  d.pilot.locked_heading = port_tack ? 305 : 215;
  d.pilot.last_ms = millis();
  if (t_tack > 20.0f && t_tack < 30.0f) {
    d.pilot.alarm = 6;
    strcpy(d.pilot.alarm_text, ((int)t % 2) ? "PILOT" : "FAULT");
  }
}


// Snapshot for the anchor web page (anchor_web.h), once a second; the track only when it changed.
void publishAnchorWeb() {
  static uint32_t due = 0, track_version = UINT32_MAX;
  const uint32_t t = millis();
  if ((int32_t)(t - due) < 0) return;
  due = t + 1000;
  const AnchorStatus &a = anchorStatus();
  const Data &d = g_data;
  AnchorWebInfo i = {};
  i.state = a.state == AnchorState::Off ? 0 : a.state == AnchorState::Armed ? 1 : 2;
  i.silenced = a.silenced;
  i.gps_lost = a.gps_lost;
  i.pos_ok = d.lat_ok && d.lon_ok;
  i.demo = g_demo;
  i.lat = a.lat;
  i.lon = a.lon;
  i.boat_lat = d.lat;
  i.boat_lon = d.lon;
  i.radius_m = a.radius_m;
  i.dist_m = a.dist_m;
  i.bearing = a.bearing;
  i.max_dist_m = a.max_dist_m;
  i.armed_s = a.armed_ms != 0 ? (t - a.armed_ms) / 1000 : UINT32_MAX;
  i.tws = d.tws_ok ? d.tws : NAN;
  i.twd = d.tws_ok && d.twa_ok && d.hdg_ok ? fmodf(d.hdg + d.twa + 360.0f, 360.0f) : NAN;
  i.aws = d.aws_ok ? d.aws : NAN;
  i.depth = d.depth_ok ? d.depth : NAN;
  i.sog = d.sog_ok ? d.sog : NAN;
  i.cog = d.cog_ok ? d.cog : NAN;
  i.hdg = d.hdg_ok ? d.hdg : NAN;
  AnchorWeb_SetInfo(i);
  if (anchorTrackVersion() != track_version) {
    track_version = anchorTrackVersion();
    AnchorWeb_SetTrack(anchorTrackCount(), anchorTrackGet);
  }
}


// One 10 Hz step, under the lock.
void navStep() {
  NavLock l;
  if (g_demo) {
    readDemo(g_data);
    BgNetWind w;  // demo wind on the B&G Network too (sent only if the transmission is on, B&G page)
    w.awa = g_data.awa > 180.0f ? g_data.awa - 360.0f : g_data.awa;
    w.twa = g_data.twa > 180.0f ? g_data.twa - 360.0f : g_data.twa;
    w.aws = g_data.aws;
    w.tws = g_data.tws;
    w.twd = fmodf(g_data.hdg + g_data.twa, 360.0f);
    BgNet_SetDemoWind(w);
  } else {
    readN2k(g_data);
  }
  const uint32_t now = millis();
  time_t utc = 0;
  const bool utc_ok = nowUtc(&utc);
  tripUpdate(g_data, now, utc_ok, utc);  // the trip is followed in the background
  windHistoryUpdate(g_data, now);       // and the wind history (trend and performance pages)
  anchorUpdate(g_data, now);
  // The WiFi radio only runs for the anchor watch (armed, or its page shown) and the network settings view.
  const bool armed = anchorStatus().state != AnchorState::Off;
  Net_SetWanted(armed || g_ui_radio);
  // healthchecks.io sentinel: only while the watch is armed AND its page is shown (paused on leaving the page, so
  // the board can be switched off from another page without a "board down" alert). Demo included, to try it.
  Net_SentinelSet(armed && g_ui_anchor_page);
  const uint32_t ui_ms = g_ui_alive_ms;
  if (ui_ms != 0 && now - ui_ms < kUiAliveMs) Net_SentinelAlive();  // pings stop if the display is stuck
  publishAnchorWeb();
}

#ifdef ESP_PLATFORM
void navTask(void *) {
  esp_task_wdt_add(nullptr);
  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    navStep();
    esp_task_wdt_reset();
    static uint32_t mem_ms = 0;  // internal RAM on the console every minute (WiFi and TLS need ~40 KB)
    if (millis() - mem_ms >= 60000) {
      mem_ms = millis();
      ESP_LOGI("nav", "internal RAM free %u (min %u, largest %u)",
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    }
    vTaskDelayUntil(&wake, pdMS_TO_TICKS(kStepMs));
  }
}
#else
void navTimer(lv_timer_t *) { navStep(); }
#endif

}  // namespace

// Demo: arbitrary date, 29 November 2026 10:47 local time (CET, 09:47 UTC) at boot, running at real speed.
constexpr time_t kDemoStartUtc = 1795945620;

bool nowUtc(time_t *utc) {
  if (g_demo) {
    *utc = kDemoStartUtc + (time_t)(millis() / 1000);
    return true;
  }
  if (!N2kTime_IsSet()) return false;
  *utc = time(nullptr);
  return true;
}

#ifdef ESP_PLATFORM
void navInit() {
  if (g_lock == nullptr) g_lock = xSemaphoreCreateRecursiveMutex();
}
void navLock() { xSemaphoreTakeRecursive(g_lock, portMAX_DELAY); }
void navUnlock() { xSemaphoreGiveRecursive(g_lock); }

void navStart() {
  // Core 1 with the buses, above them: the anchor watch must not wait for a display or bus burst.
  xTaskCreatePinnedToCore(navTask, "nav", 6144, nullptr, 6, nullptr, 1);
}
#else
void navInit() {}
void navLock() {}
void navUnlock() {}
void navStart() { lv_timer_create(navTimer, kStepMs, nullptr); }
#endif

void navSetUiWants(bool radio, bool anchor_page) {
  g_ui_radio = radio;
  g_ui_anchor_page = anchor_page;
}

void navUiAlive() { g_ui_alive_ms = millis(); }

}  // namespace ui

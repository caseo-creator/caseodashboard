// GNSS debug page, opened from the settings page: the LC76G receiver on the board I2C bus (gnss.cpp). Fix, position,
// altitude, speed and course, UTC, the sources the dashboard uses for position and clock; satellites used and in
// view per constellation, dilutions of precision and estimated errors, data counters; the satellites in view as a
// sky view (polar plot: north up, horizon outside, zenith in the centre) or, after a tap, as a list of the signals
// with elevation, azimuth and signal strength; and the list of the NMEA sentences received.

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gnss.h"
#include "n2k_time.h"

namespace ui {
namespace {

lv_obj_t *s_module = nullptr, *s_fix = nullptr, *s_lat = nullptr, *s_lon = nullptr, *s_alt = nullptr;
lv_obj_t *s_motion = nullptr, *s_utc = nullptr, *s_pos_src = nullptr, *s_clock_src = nullptr;
DebugCounter s_sats, s_dop, s_error, s_data;
DebugList s_sat_list, s_types;
DebugRate s_byte_rate;
lv_obj_t *s_sky = nullptr;      // sky view, in the satellite panel (shown by default)
bool s_sky_shown = true;

// One point per satellite (its signals merged): strongest signal, used if any signal is.
struct SkySat {
  char sys;
  uint16_t prn;
  int16_t elev, az, snr;
  bool used;
};
SkySat s_sky_sats[kGnssMaxSats];
int s_sky_count = 0;

uint32_t sysColor(char sys) {
  const Palette &p = palette();
  switch (sys) {
    case 'G': return p.awa;
    case 'E': return p.twa;
    case 'R': return p.port;
    case 'C': return p.stbd;
    case 'J': return p.text;
    default: return p.muted;
  }
}

const char *sysShort(char sys) {
  switch (sys) {
    case 'G': return "GPS";
    case 'E': return "GAL";
    case 'R': return "GLO";
    case 'C': return "BDS";
    case 'J': return "QZS";
    case 'I': return "NAV";
    default: return "?";
  }
}

void onSkyDraw(lv_event_t *e) {
  lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
  lv_layer_t *layer = lv_event_get_layer(e);
  const Palette &pal = palette();
  lv_area_t c;
  lv_obj_get_content_coords(obj, &c);
  const float cx = 0.5f * (c.x1 + c.x2), cy = 0.5f * (c.y1 + c.y2);
  const float r = 0.5f * fminf((float)(c.y2 - c.y1), (float)(c.x2 - c.x1)) - 16;  // room for N / E / S / W
  if (r < 20) return;

  lv_draw_label_dsc_t t;
  lv_draw_label_dsc_init(&t);
  t.font = &ui_f16;
  t.color = lv_color_hex(pal.muted);
  t.align = LV_TEXT_ALIGN_CENTER;

  // Elevation rings 0°, 30°, 60° and the axes.
  lv_draw_arc_dsc_t a;
  lv_draw_arc_dsc_init(&a);
  a.start_angle = 0;
  a.end_angle = 360;
  a.color = lv_color_hex(pal.border);
  a.center.x = (int32_t)cx;
  a.center.y = (int32_t)cy;
  for (int k = 3; k >= 1; k--) {
    a.width = k == 3 ? 2 : 1;
    a.radius = (uint16_t)lroundf(r * k / 3.0f);
    lv_draw_arc(layer, &a);
  }
  lv_draw_line_dsc_t l;
  lv_draw_line_dsc_init(&l);
  l.color = lv_color_hex(pal.border);
  l.width = 1;
  l.p1.x = l.p2.x = cx;
  l.p1.y = cy - r;
  l.p2.y = cy + r;
  lv_draw_line(layer, &l);
  l.p1.y = l.p2.y = cy;
  l.p1.x = cx - r;
  l.p2.x = cx + r;
  lv_draw_line(layer, &l);
  static const char *const kCard[] = {"N", "E", "S", "O"};
  for (int i = 0; i < 4; i++) {
    const float s = sinf(i * (float)M_PI / 2), co = cosf(i * (float)M_PI / 2);
    const int32_t x = (int32_t)(cx + (r + 9) * s), y = (int32_t)(cy - (r + 9) * co);
    t.text = kCard[i];
    lv_area_t ta = {x - 10, y - 9, x + 10, y + 9};
    lv_draw_label(layer, &t, &ta);
  }
  static const char *const kRing[] = {"60°", "30°"};
  for (int k = 1; k <= 2; k++) {
    const int32_t y = (int32_t)(cy - r * k / 3.0f);
    t.text = kRing[k - 1];
    lv_area_t ta = {(int32_t)cx + 3, y + 1, (int32_t)cx + 43, y + 19};
    t.align = LV_TEXT_ALIGN_LEFT;
    lv_draw_label(layer, &t, &ta);
  }

  // Satellites: filled when used in the fix, outlined otherwise (dimmed when not tracked).
  lv_draw_rect_dsc_t d;
  lv_draw_rect_dsc_init(&d);
  d.radius = LV_RADIUS_CIRCLE;
  char buf[8];
  t.align = LV_TEXT_ALIGN_CENTER;
  t.text = buf;
  t.text_local = 1;
  bool present[6] = {};
  static const char kSys[] = "GERCJI";
  for (int pass = 0; pass < 2; pass++) {  // used ones drawn last, on top
    for (int i = 0; i < s_sky_count; i++) {
      const SkySat &s = s_sky_sats[i];
      if (s.used != (pass == 1)) continue;
      const char *p = strchr(kSys, s.sys);
      if (p != nullptr) present[p - kSys] = true;
      const float rr = r * (90 - s.elev) / 90.0f;
      const float az = s.az * (float)M_PI / 180.0f;
      const int32_t x = (int32_t)lroundf(cx + rr * sinf(az)), y = (int32_t)lroundf(cy - rr * cosf(az));
      const lv_color_t col = lv_color_hex(sysColor(s.sys));
      d.bg_color = s.used ? col : lv_color_hex(pal.card);
      d.bg_opa = LV_OPA_COVER;
      d.border_color = s.snr >= 0 ? col : lv_color_hex(pal.muted);
      d.border_width = 2;
      lv_area_t da = {x - 13, y - 11, x + 13, y + 11};
      lv_draw_rect(layer, &d, &da);
      snprintf(buf, sizeof(buf), "%02u", s.prn % 100);
      t.color = s.used ? lv_color_hex(pal.bg) : (s.snr >= 0 ? col : lv_color_hex(pal.muted));
      lv_area_t ta = {x - 13, y - 9, x + 13, y + 9};
      lv_draw_label(layer, &t, &ta);
    }
  }

  // Legend (constellations seen), top left; hint, bottom right.
  t.align = LV_TEXT_ALIGN_LEFT;
  int32_t y = c.y1;
  for (int i = 0; kSys[i]; i++) {
    if (!present[i]) continue;
    t.color = lv_color_hex(sysColor(kSys[i]));
    t.text = sysShort(kSys[i]);
    t.text_local = 0;
    lv_area_t ta = {c.x1, y, c.x1 + 44, y + 18};
    lv_draw_label(layer, &t, &ta);
    y += 20;
  }
  t.color = lv_color_hex(pal.muted);
  t.text = "plein : fix";
  lv_area_t ha = {c.x2 - 90, c.y2 - 38, c.x2, c.y2 - 20};
  t.align = LV_TEXT_ALIGN_RIGHT;
  lv_draw_label(layer, &t, &ha);
  t.text = "toucher : liste";
  lv_area_t la = {c.x2 - 120, c.y2 - 18, c.x2, c.y2};
  lv_draw_label(layer, &t, &la);
}

// Sky view or list in the satellite panel.
void showSky(bool sky) {
  s_sky_shown = sky;
  lv_obj_t *panel = lv_obj_get_parent(s_sky);
  lv_obj_set_hidden(lv_obj_get_child(panel, 1), sky);  // list header
  lv_obj_set_hidden(lv_obj_get_child(panel, 2), sky);  // list rows
  lv_obj_set_hidden(s_sky, !sky);
  lv_label_set_text(lv_obj_get_child(lv_obj_get_child(panel, 0), 0), sky ? "Ciel" : "Satellites");
}

void onSatPanel(lv_event_t *) {
  beep();
  showSky(!s_sky_shown);
}
uint32_t s_last_refresh_ms = 0;
GnssInfo s_info;  // ~2.5 kB: not on the LVGL task stack

// NMEA 4.11 signal IDs.
void signalName(char *out, size_t cap, char sys, uint8_t id) {
  const char *n = nullptr;
  switch (sys) {
    case 'G':
    case 'J': {
      static const char *const k[] = {nullptr, "L1", "L1P", "L1M", "L2P", "L2CM", "L2CL", "L5I", "L5Q"};
      if (id < 9) n = k[id];
      break;
    }
    case 'E': {
      static const char *const k[] = {nullptr, "E5a", "E5b", "E5ab", "E6A", "E6BC", "E1A", "E1BC"};
      if (id < 8) n = k[id];
      break;
    }
    case 'C': {
      static const char *const k[] = {nullptr, "B1I", "B1Q", "B1C", "B1A", "B2a", "B2b", "B2ab", "B3I"};
      if (id < 9) n = k[id];
      break;
    }
    case 'R':
      if (id == 1) n = "G1";
      else if (id == 3) n = "G2";
      break;
    default: break;
  }
  if (n != nullptr) snprintf(out, cap, "%s", n);
  else if (id == 0) snprintf(out, cap, "-");
  else snprintf(out, cap, "#%u", id);
}

const char *fixText(const GnssInfo &g) {
  if (!g.fix) return "Aucun";
  switch (g.quality) {
    case 2: return g.mode == 2 ? "2D DGPS" : "3D DGPS";
    case 4: return "RTK";
    case 5: return "RTK flottant";
    case 6: return "Estimé";
    default: return g.mode == 2 ? "2D" : "3D";
  }
}

int satOrder(const void *a, const void *b) {
  const GnssSat &x = *static_cast<const GnssSat *>(a);
  const GnssSat &y = *static_cast<const GnssSat *>(b);
  if (x.used != y.used) return x.used ? -1 : 1;
  if (x.snr != y.snr) return y.snr - x.snr;
  if (x.sys != y.sys) return x.sys - y.sys;
  return x.prn - y.prn;
}

void onBack(lv_event_t *) {
  beep();
  showSettingsPage();
}

}  // namespace

void gnssBuild(lv_obj_t *tile) {
  lv_obj_t *left = debugLeftPanel(tile, "GNSS");
  s_module = debugInfo(left, "Module");
  s_fix = debugInfo(left, "Fix");
  s_lat = debugInfo(left, "Latitude");
  s_lon = debugInfo(left, "Longitude");
  s_alt = debugInfo(left, "Altitude");
  s_motion = debugInfo(left, "SOG / COG");
  s_utc = debugInfo(left, "UTC");
  s_pos_src = debugInfo(left, "Position");
  s_clock_src = debugInfo(left, "Horloge");
  lv_obj_t *buttons = debugButtons(left);
  lv_obj_set_size(makeButton(buttons, LV_SYMBOL_LEFT " Réglages", onBack, nullptr), LV_PCT(100), 54);

  lv_obj_t *right = debugRight(tile);
  s_sats = debugCounter(right, "Satellites");
  s_dop = debugCounter(right, "HDOP");
  s_error = debugCounter(right, "Erreur");
  s_data = debugCounter(right, "Phrases");
  {
    const char *h[] = {"Sat", "Signal", "Élév.", "Azim.", "SNR", "Fix"};
    const int32_t w[] = {64, 60, 56, 60, 48, 34};
    const bool r[] = {false, false, true, true, true, false};
    s_sat_list = debugList(right, "Satellites", 6, h, w, r);
  }
  {
    const char *h[] = {"Phrase", "Nb", "Vu"};
    const int32_t w[] = {70, 44, 46};
    const bool r[] = {false, true, true};
    s_types = debugList(right, "Phrases", 3, h, w, r);
  }
  const int32_t panel_w[] = {420, 218};
  const DebugList *lists[] = {&s_sat_list, &s_types};
  for (int i = 0; i < 2; i++) {
    lv_obj_t *panel = lv_obj_get_parent(lists[i]->box);
    lv_obj_set_flex_grow(panel, 0);
    lv_obj_set_width(panel, panel_w[i]);
  }
  // Sky view, in the satellite panel; a tap anywhere in the panel switches between it and the list.
  lv_obj_t *panel = lv_obj_get_parent(s_sat_list.box);
  s_sky = lv_obj_create(panel);
  lv_obj_remove_style_all(s_sky);
  lv_obj_set_width(s_sky, LV_PCT(100));
  lv_obj_set_flex_grow(s_sky, 1);
  lv_obj_add_event_cb(s_sky, onSkyDraw, LV_EVENT_DRAW_MAIN_END, nullptr);
  lv_obj_t *const targets[] = {panel, lv_obj_get_child(panel, 0), lv_obj_get_child(panel, 1), s_sat_list.box, s_sky};
  for (lv_obj_t *o : targets) {
    lv_obj_set_clickable(o, true);
    lv_obj_add_event_cb(o, onSatPanel, LV_EVENT_CLICKED, nullptr);
  }
  showSky(true);
}

void gnssShow() { s_last_refresh_ms = 0; }

void gnssRefresh() {
  const uint32_t now = millis();
  if (s_last_refresh_ms != 0 && now - s_last_refresh_ms < 500) return;
  s_last_refresh_ms = now;
  Gnss_Get(&s_info);
  const GnssInfo &g = s_info;
  s_byte_rate.update(now, g.bytes);
  char buf[64];

  if (!g.present) snprintf(buf, sizeof(buf), "Absent");
  else if (g.last_data_ms == 0 || now - g.last_data_ms > 5000) snprintf(buf, sizeof(buf), "Muet");
  else snprintf(buf, sizeof(buf), "LC76G I2C");
  setText(s_module, buf);
  lv_obj_set_style_text_color(s_module, lv_color_hex(g.present ? palette().text : palette().port), 0);
  setText(s_fix, fixText(g));
  if (g.fix) {
    formatPosition(buf, sizeof(buf), g.lat, true, g_settings.position);
    setText(s_lat, buf);
    formatPosition(buf, sizeof(buf), g.lon, false, g_settings.position);
    setText(s_lon, buf);
    if (isnan(g.alt)) snprintf(buf, sizeof(buf), "---");
    else snprintf(buf, sizeof(buf), "%.1f m", g.alt);
    setText(s_alt, buf);
    if (isnan(g.sog)) snprintf(buf, sizeof(buf), "---");
    else if (isnan(g.cog)) snprintf(buf, sizeof(buf), "%.1f nd", g.sog);
    else snprintf(buf, sizeof(buf), "%.1f nd  %03.0f°", g.sog, g.cog);
    setText(s_motion, buf);
  } else {
    setText(s_lat, "---");
    setText(s_lon, "---");
    setText(s_alt, "---");
    setText(s_motion, "---");
  }
  if (g.time_ok) {
    snprintf(buf, sizeof(buf), "%02d/%02d %02d:%02d:%02d", g.day, g.month, g.hour, g.minute, (int)g.second);
  } else {
    snprintf(buf, sizeof(buf), "---");
  }
  setText(s_utc, buf);
  setText(s_pos_src, g_pos_source == PosSource::kN2k    ? "NMEA2000"
                     : g_pos_source == PosSource::kGnss ? "GNSS interne"
                                                        : "Aucune");
  const uint32_t clock = N2kTime_SourcePgn();
  if (clock == 0) snprintf(buf, sizeof(buf), "Aucune");
  else if (clock == kN2kTimeLocalGnss) snprintf(buf, sizeof(buf), "GNSS interne");
  else snprintf(buf, sizeof(buf), "PGN %lu", (unsigned long)clock);
  setText(s_clock_src, buf);

  // Satellites: used / in view (distinct satellites; a satellite has one entry per signal)
  {
    static const char kSys[] = "GERCJI";
    int in_view = 0, used = 0, per_sys[sizeof(kSys)] = {};
    for (int i = 0; i < g.sat_count; i++) {
      bool seen = false;
      for (int j = 0; j < i && !seen; j++) seen = g.sats[j].sys == g.sats[i].sys && g.sats[j].prn == g.sats[i].prn;
      if (seen) continue;
      in_view++;
      used += g.sats[i].used;
      const char *p = strchr(kSys, g.sats[i].sys);
      if (p != nullptr) per_sys[p - kSys]++;
    }
    snprintf(buf, sizeof(buf), "%d / %d", used, in_view);
    setText(s_sats.value, buf);
    int n = 0;
    buf[0] = '\0';
    for (int i = 0; kSys[i]; i++) {
      if (per_sys[i] > 0) n += snprintf(buf + n, sizeof(buf) - n, "%s%c%d", n ? " " : "", kSys[i], per_sys[i]);
    }
    setText(s_sats.detail, n ? buf : "utilisés / en vue");
  }
  if (isnan(g.hdop)) snprintf(buf, sizeof(buf), "---");
  else snprintf(buf, sizeof(buf), "%.2f", g.hdop);
  setText(s_dop.value, buf);
  if (isnan(g.pdop)) snprintf(buf, sizeof(buf), "P --  V --");
  else snprintf(buf, sizeof(buf), "P %.2f  V %.2f", g.pdop, g.vdop);
  setText(s_dop.detail, buf);
  if (isnan(g.err_lat) || isnan(g.err_lon)) {
    snprintf(buf, sizeof(buf), "---");
  } else {
    snprintf(buf, sizeof(buf), "%.1f m", sqrtf(g.err_lat * g.err_lat + g.err_lon * g.err_lon));
  }
  setText(s_error.value, buf);
  if (isnan(g.err_alt)) snprintf(buf, sizeof(buf), "horizontale (1 σ)");
  else snprintf(buf, sizeof(buf), "altitude %.1f m", g.err_alt);
  setText(s_error.detail, buf);
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)g.sentences);
  setText(s_data.value, buf);
  snprintf(buf, sizeof(buf), "%.0f o/s  err. %lu / %lu", s_byte_rate.rate, (unsigned long)g.bad_checksum,
           (unsigned long)g.i2c_errors);
  setText(s_data.detail, buf);

  // Sky view: one point per satellite with a known position
  {
    int k = 0;
    for (int i = 0; i < g.sat_count; i++) {
      const GnssSat &s = g.sats[i];
      if (s.elev < 0 || s.az < 0) continue;
      int j = 0;
      while (j < k && !(s_sky_sats[j].sys == s.sys && s_sky_sats[j].prn == s.prn)) j++;
      if (j == k) s_sky_sats[k++] = {s.sys, s.prn, s.elev, s.az, s.snr, s.used};
      else {
        if (s.snr > s_sky_sats[j].snr) s_sky_sats[j].snr = s.snr;
        s_sky_sats[j].used |= s.used;
      }
    }
    s_sky_count = k;
    if (s_sky_shown) lv_obj_invalidate(s_sky);
  }

  // Satellite list: used first, then by signal strength
  static GnssSat sats[kGnssMaxSats];
  const int n = g.sat_count;
  memcpy(sats, g.sats, n * sizeof(sats[0]));
  qsort(sats, n, sizeof(sats[0]), satOrder);
  char c0[12], c1[12], c2[12], c3[12], c4[12], c5[8];
  const char *cells[] = {c0, c1, c2, c3, c4, c5};
  for (int i = 0; i < n; i++) {
    const GnssSat &s = sats[i];
    snprintf(c0, sizeof(c0), "%c%02u", s.sys, s.prn);
    signalName(c1, sizeof(c1), s.sys, s.signal);
    if (s.elev >= 0) snprintf(c2, sizeof(c2), "%d°", s.elev);
    else snprintf(c2, sizeof(c2), "-");
    if (s.az >= 0) snprintf(c3, sizeof(c3), "%d°", s.az);
    else snprintf(c3, sizeof(c3), "-");
    if (s.snr >= 0) snprintf(c4, sizeof(c4), "%d", s.snr);
    else snprintf(c4, sizeof(c4), "-");
    snprintf(c5, sizeof(c5), "%s", s.used ? LV_SYMBOL_OK : "");
    const lv_color_t col = lv_color_hex(s.snr >= 0 ? sysColor(s.sys) : palette().muted);  // as the sky view
    debugListRow(s_sat_list, i, cells, &col);
  }
  debugListEnd(s_sat_list, n);
  if (s_sky_shown) {  // sky view: satellites, not signals
    snprintf(buf, sizeof(buf), "%d", s_sky_count);
    setText(s_sat_list.count, buf);
  }

  for (int i = 0; i < g.type_count; i++) {
    const GnssType &t = g.types[i];
    snprintf(c0, sizeof(c0), "%s", t.id);
    snprintf(c1, sizeof(c1), "%lu", (unsigned long)t.count);
    debugAge(c2, sizeof(c2), now - t.last_ms);
    debugListRow(s_types, i, cells);
  }
  debugListEnd(s_types, g.type_count);
}

}  // namespace ui

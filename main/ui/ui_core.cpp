// Widget UI core: palettes, styles, data acquisition (N2K or demo), settings, shared widgets, top bar, tiles and
// refresh timer. The pages live in ui_page_*.cpp.

#include "ui.h"
#include "ui_internal.h"

#include "nvs_store.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "n2k_data.h"
#include "lcd7b_board.h"
#include "lvgl_port.h"
#include "n2k_time.h"
#include "n2k_extra.h"
#include "bgnet.h"
#include "trip.h"
#include "wind_history.h"
#include "anchor.h"
#include "net_link.h"
#include "anchor_web.h"
#include "gnss.h"

extern "C" const lv_font_t ui_font_fr_16, ui_font_fr_22, ui_font_fr_26, ui_font_fr_36, ui_font_fr_48;  // ui_font_fr.c (tools/gen_fonts.py)

LV_FONT_DECLARE(ui_font_big90);  // Montserrat ExtraBold 90 (ui_font_big90.c)

#ifndef UI_DEMO_DEFAULT
#define UI_DEMO_DEFAULT 0  // 1: demo mode (simulated values) on a fresh flash; then the settings page choice, saved
#endif

namespace ui {

// ---------------------------------------------------------------------------------------------------------------
// Palettes: Dark (default), Sun (light, for daylight), Night (red, keeps night vision). The top-bar button cycles.
// ---------------------------------------------------------------------------------------------------------------
const Palette kPalettes[kPaletteCount] = {
    // Dark: cards clearly lighter than the background with a visible outline, values off-white rather than pure white.
    {"Sombre", 0x080C10, 0x1E2935, 0x3E5064, 0xE2E9F0, 0xA0AFBE, 0x2EC5FF, 0xFFB020, 0xF0525A, 0x3CC07A, 0x3CC07A},
    {"Soleil", 0xE9EEF3, 0xFFFFFF, 0xC3CDD8, 0x0A0F14, 0x52606E, 0x0070C0, 0xD06A00, 0xD0262D, 0x168048, 0x168048},
    {"Nuit", 0x000000, 0x0E0000, 0x2A0505, 0xD02020, 0x701010, 0xFF3030, 0xA01818, 0x901010, 0x601010, 0x902020},
};
int g_palette = 0;

Data g_data = {};
bool g_demo = UI_DEMO_DEFAULT;
PosSource g_pos_source = PosSource::kNone;
Settings g_settings = {0, 0, 0, 0, 0, 50, 50, 255, 0};

// ---------------------------------------------------------------------------------------------------------------
// Data acquisition
// ---------------------------------------------------------------------------------------------------------------
namespace {

void readN2k(Data &d) {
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

}  // namespace

// ---------------------------------------------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------------------------------------------
void beep() { Lcd7bBoard::BeepShort(); }

void settingsLoad() {
  NvsStore prefs("Units_Space", false);
  if (!prefs.ok()) return;  // never saved: defaults
  if (prefs.getInt("Unit_Initialise", 0) == 444) {
    g_settings.speed = prefs.getInt("Unit_Speed", 0);
    g_settings.position = prefs.getInt("Unit_Position", 0);
    g_settings.distance = prefs.getInt("Unit_Distance", 0);
    g_settings.wind = prefs.getInt("Unit_Wind", 0);
    g_settings.depth = prefs.getInt("Unit_Depth", 0);
    g_settings.wind_damping = prefs.getInt("Unit_Wnd_Damp", 50);
    g_settings.heading_damping = prefs.getInt("Unit_Hdng_Damp", 50);
  }
  g_settings.backlight = prefs.getInt("Ui_Backlight", 255);
  g_settings.palette = prefs.getInt("Ui_Palette", 0);
  g_demo = prefs.getBool("Ui_Demo", UI_DEMO_DEFAULT != 0);
  if (g_settings.palette < 0 || g_settings.palette >= kPaletteCount) g_settings.palette = 0;
  if (g_settings.backlight < 50 || g_settings.backlight > 255) g_settings.backlight = 255;
}

void settingsSave() {
  NvsStore prefs("Units_Space", true);
  if (!prefs.ok()) return;
  prefs.putInt("Unit_Initialise", 444);
  prefs.putInt("Unit_Speed", g_settings.speed);
  prefs.putInt("Unit_Position", g_settings.position);
  prefs.putInt("Unit_Distance", g_settings.distance);
  prefs.putInt("Unit_Wind", g_settings.wind);
  prefs.putInt("Unit_Depth", g_settings.depth);
  prefs.putInt("Unit_Wnd_Damp", g_settings.wind_damping);
  prefs.putInt("Unit_Hdng_Damp", g_settings.heading_damping);
  prefs.putInt("Ui_Backlight", g_settings.backlight);
  prefs.putInt("Ui_Palette", g_settings.palette);
  lvgl_port_panel_restart();  // a flash write stalls PSRAM access and can leave the RGB panel shifted
}

void settingsApply() {
  N2K::A_HDG = g_settings.heading_damping / 1000.0f + 0.01f;  // damping 0..100 -> filter coefficient
  N2K::A_WIND = g_settings.wind_damping / 1000.0f + 0.01f;
  Lcd7bBoard::SetBacklightPwm(Lcd7bBoard::SliderValueToBacklightPwm(g_settings.backlight));
}

// ---------------------------------------------------------------------------------------------------------------
// Units and formatting
// ---------------------------------------------------------------------------------------------------------------
const char *speedUnit(int unit) {
  switch (unit) {
    case 1: return "m/s";
    case 2: return "km/h";
    case 3: return "Bft";
    default: return "nd";
  }
}

const char *distanceUnit(int unit) {
  switch (unit) {
    case 1: return "km";
    case 2: return "mi";
    default: return "M";
  }
}

const char *depthUnit(int unit) { return unit == 1 ? "ft" : "m"; }

void formatSpeed(char *out, size_t cap, float kn, int unit) {
  switch (unit) {
    case 1: snprintf(out, cap, "%.1f", kn * 0.5144444f); break;
    case 2: snprintf(out, cap, "%.0f", kn * 1.852f); break;
    case 3: snprintf(out, cap, "%.0f", powf(kn / 1.625f, 0.6667f)); break;
    default: snprintf(out, cap, kn < 20 ? "%.1f" : "%.0f", kn); break;
  }
}

void formatDepth(char *out, size_t cap, float m, int unit) {
  if (unit == 1) snprintf(out, cap, "%.0f", m * 3.2808f);
  else snprintf(out, cap, m < 50 ? "%.1f" : "%.0f", m);
}

void formatDistance(char *out, size_t cap, float nm, int unit) {
  const float v = unit == 1 ? nm * 1.852f : unit == 2 ? nm * 1.1508f : nm;
  snprintf(out, cap, fabsf(v) < 100 ? "%.2f" : "%.0f", v);
}

// Position formats: 0 = DD°MM.mm', 1 = DD.dddd°, 2 = DD°MM'SS".
void formatPosition(char *out, size_t cap, double deg, bool latitude, int unit) {
  static const char *DEG = "\xC2\xB0";
  const int digits = latitude ? 2 : 3;
  const char hemi = latitude ? (deg < 0 ? 'S' : 'N') : (deg < 0 ? 'W' : 'E');
  double a = fabs(deg);
  switch (unit) {
    case 1:
      snprintf(out, cap, "%0*.4f%s%c", digits + 5, a, DEG, hemi);
      break;
    case 2: {
      int d = (int)floor(a);
      const double tm = (a - d) * 60.0;
      int m = (int)floor(tm);
      int s = (int)llround((tm - m) * 60.0);
      if (s >= 60) { s = 0; m++; }
      if (m >= 60) { m = 0; d++; }
      snprintf(out, cap, "%0*d%s%02d'%02d\"%c", digits, d, DEG, m, s, hemi);
      break;
    }
    default: {
      int d = (int)floor(a);
      double m = round((a - d) * 6000.0) / 100.0;
      if (m >= 60.0) { m = 0; d++; }
      snprintf(out, cap, "%0*d%s%05.2f'%c", digits, d, DEG, m, hemi);
      break;
    }
  }
}

void formatSide(char *val, size_t cap, const char **side, float angle) {
  float a = fmodf(angle, 360.0f);
  if (a < 0) a += 360.0f;
  if (a <= 180.0f) {
    snprintf(val, cap, "%.0f\xC2\xB0", a);
    *side = "Td";
  } else {
    snprintf(val, cap, "%.0f\xC2\xB0", 360.0f - a);
    *side = "Bd";
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Styles
// ---------------------------------------------------------------------------------------------------------------
lv_style_t st_screen, st_card, st_title, st_value, st_unit, st_big, st_mid;
lv_style_t st_scale_main, st_scale_ticks, st_scale_major, st_sec_port, st_sec_stbd;
lv_style_t st_bar_bg, st_bar_ind_port, st_bar_ind_stbd;
// Built-in Montserrat fonts (ASCII only) completed with the accented characters of ui_font_fr.c.
lv_font_t ui_f16, ui_f22, ui_f26, ui_f36, ui_f48;

void initFonts() {
  ui_f16 = lv_font_montserrat_16;
  ui_f16.fallback = &ui_font_fr_16;
  ui_f22 = lv_font_montserrat_22;
  ui_f22.fallback = &ui_font_fr_22;
  ui_f26 = lv_font_montserrat_26;
  ui_f26.fallback = &ui_font_fr_26;
  ui_f36 = lv_font_montserrat_36;
  ui_f36.fallback = &ui_font_fr_36;
  ui_f48 = lv_font_montserrat_48;
  ui_f48.fallback = &ui_font_fr_48;
}

lv_style_t st_btn, st_btn_checked, st_btn_disabled, st_btn_port, st_btn_stbd, st_btn_nav;
static lv_style_t st_topbar;

static void initStyles() {
  lv_style_init(&st_screen);
  lv_style_set_bg_opa(&st_screen, LV_OPA_COVER);
  lv_style_set_pad_all(&st_screen, 0);
  lv_style_set_border_width(&st_screen, 0);

  lv_style_init(&st_topbar);
  lv_style_set_bg_opa(&st_topbar, LV_OPA_COVER);
  lv_style_set_radius(&st_topbar, 0);
  lv_style_set_border_side(&st_topbar, LV_BORDER_SIDE_BOTTOM);
  lv_style_set_border_width(&st_topbar, 2);
  lv_style_set_pad_hor(&st_topbar, 16);
  lv_style_set_pad_ver(&st_topbar, 0);

  lv_style_init(&st_card);
  lv_style_set_bg_opa(&st_card, LV_OPA_COVER);
  lv_style_set_radius(&st_card, 14);
  lv_style_set_border_width(&st_card, 2);
  lv_style_set_pad_all(&st_card, 12);
  lv_style_set_shadow_width(&st_card, 0);

  lv_style_init(&st_title);
  lv_style_set_text_font(&st_title, &ui_f26);
  lv_style_init(&st_value);
  lv_style_set_text_font(&st_value, &ui_f48);
  lv_style_init(&st_mid);
  lv_style_set_text_font(&st_mid, &ui_f48);
  lv_style_init(&st_unit);
  lv_style_set_text_font(&st_unit, &ui_f26);
  lv_style_init(&st_big);
  lv_style_set_text_font(&st_big, &ui_font_big90);

  lv_style_init(&st_scale_main);
  lv_style_set_arc_width(&st_scale_main, 2);
  lv_style_set_arc_rounded(&st_scale_main, false);
  lv_style_init(&st_scale_ticks);
  lv_style_set_length(&st_scale_ticks, 10);
  lv_style_set_line_width(&st_scale_ticks, 2);
  lv_style_init(&st_scale_major);
  lv_style_set_length(&st_scale_major, 22);
  lv_style_set_line_width(&st_scale_major, 3);
  lv_style_set_text_font(&st_scale_major, &ui_f26);
  lv_style_init(&st_sec_port);
  lv_style_set_arc_width(&st_sec_port, 12);
  lv_style_init(&st_sec_stbd);
  lv_style_set_arc_width(&st_sec_stbd, 12);

  lv_style_init(&st_bar_bg);
  lv_style_set_radius(&st_bar_bg, 6);
  lv_style_set_bg_opa(&st_bar_bg, LV_OPA_COVER);
  lv_style_init(&st_bar_ind_port);
  lv_style_set_radius(&st_bar_ind_port, 6);
  lv_style_set_bg_opa(&st_bar_ind_port, LV_OPA_COVER);
  lv_style_init(&st_bar_ind_stbd);
  lv_style_set_radius(&st_bar_ind_stbd, 6);
  lv_style_set_bg_opa(&st_bar_ind_stbd, LV_OPA_COVER);

  lv_style_init(&st_btn);
  lv_style_set_radius(&st_btn, 12);
  lv_style_set_bg_opa(&st_btn, LV_OPA_COVER);
  lv_style_set_border_width(&st_btn, 2);
  lv_style_set_shadow_width(&st_btn, 0);
  lv_style_set_text_font(&st_btn, &ui_f26);
  lv_style_set_pad_hor(&st_btn, 14);
  lv_style_set_pad_ver(&st_btn, 6);
  lv_style_init(&st_btn_checked);   // selected mode / pressed
  lv_style_init(&st_btn_disabled);
  lv_style_set_opa(&st_btn_disabled, LV_OPA_40);
  lv_style_init(&st_btn_port);
  lv_style_init(&st_btn_stbd);
  lv_style_init(&st_btn_nav);  // link to another page: accent outline and text, pill shape
  lv_style_set_radius(&st_btn_nav, LV_RADIUS_CIRCLE);
  lv_style_set_border_width(&st_btn_nav, 2);
  lv_style_set_bg_opa(&st_btn_nav, LV_OPA_TRANSP);
}

static void setStyleColors(const Palette &p) {
  const lv_color_t bg = lv_color_hex(p.bg), card = lv_color_hex(p.card), border = lv_color_hex(p.border);
  const lv_color_t text = lv_color_hex(p.text), muted = lv_color_hex(p.muted);
  const lv_color_t port = lv_color_hex(p.port), stbd = lv_color_hex(p.stbd), accent = lv_color_hex(p.awa);

  lv_style_set_bg_color(&st_screen, bg);
  lv_style_set_text_color(&st_screen, text);
  lv_style_set_bg_color(&st_topbar, card);
  lv_style_set_border_color(&st_topbar, border);
  lv_style_set_text_color(&st_topbar, text);
  lv_style_set_bg_color(&st_card, card);
  lv_style_set_border_color(&st_card, border);
  lv_style_set_text_color(&st_title, muted);
  lv_style_set_text_color(&st_unit, muted);
  lv_style_set_text_color(&st_value, text);
  lv_style_set_text_color(&st_mid, text);
  lv_style_set_text_color(&st_big, text);

  lv_style_set_arc_color(&st_scale_main, border);
  lv_style_set_line_color(&st_scale_ticks, muted);
  lv_style_set_line_color(&st_scale_major, text);
  lv_style_set_text_color(&st_scale_major, text);
  lv_style_set_arc_color(&st_sec_port, port);
  lv_style_set_line_color(&st_sec_port, port);
  lv_style_set_arc_color(&st_sec_stbd, stbd);
  lv_style_set_line_color(&st_sec_stbd, stbd);

  lv_style_set_bg_color(&st_bar_bg, border);
  lv_style_set_bg_color(&st_bar_ind_port, port);
  lv_style_set_bg_color(&st_bar_ind_stbd, stbd);

  lv_style_set_bg_color(&st_btn, card);
  lv_style_set_border_color(&st_btn, border);
  lv_style_set_text_color(&st_btn, text);
  lv_style_set_bg_color(&st_btn_checked, accent);
  lv_style_set_border_color(&st_btn_checked, accent);
  lv_style_set_text_color(&st_btn_checked, bg);
  lv_style_set_bg_color(&st_btn_port, port);
  lv_style_set_border_color(&st_btn_port, port);
  lv_style_set_text_color(&st_btn_port, lv_color_hex(0xFFFFFF));
  lv_style_set_bg_color(&st_btn_stbd, stbd);
  lv_style_set_border_color(&st_btn_stbd, stbd);
  lv_style_set_text_color(&st_btn_stbd, lv_color_hex(0xFFFFFF));
  lv_style_set_border_color(&st_btn_nav, accent);
  lv_style_set_text_color(&st_btn_nav, accent);
}

// ---------------------------------------------------------------------------------------------------------------
// Shared widgets
// ---------------------------------------------------------------------------------------------------------------
void setText(lv_obj_t *label, const char *txt) {
  const char *cur = lv_label_get_text(label);
  if (cur == nullptr || strcmp(cur, txt) != 0) lv_label_set_text(label, txt);
}

lv_obj_t *makePanel(lv_obj_t *parent) {
  lv_obj_t *p = lv_obj_create(parent);
  lv_obj_remove_style_all(p);
  lv_obj_add_style(p, &st_card, 0);
  lv_obj_set_scrollable(p, false);
  return p;
}

ValueCard makeCard(lv_obj_t *parent, const char *title, const char *unit) {
  ValueCard c;
  c.card = makePanel(parent);
  lv_obj_set_flex_flow(c.card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(c.card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

  lv_obj_t *t = lv_label_create(c.card);
  lv_obj_add_style(t, &st_title, 0);
  lv_label_set_text(t, title);

  lv_obj_t *row = lv_obj_create(c.card);
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_column(row, 8, 0);

  c.value = lv_label_create(row);
  lv_obj_add_style(c.value, &st_value, 0);
  lv_label_set_text(c.value, "---");

  c.unit = lv_label_create(row);
  lv_obj_add_style(c.unit, &st_unit, 0);
  lv_obj_set_style_pad_bottom(c.unit, 6, 0);
  lv_label_set_text(c.unit, unit);
  return c;
}

lv_obj_t *makeButton(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user_data) {
  lv_obj_t *b = lv_button_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_add_style(b, &st_btn, 0);
  lv_obj_add_style(b, &st_btn_checked, LV_STATE_CHECKED);
  lv_obj_add_style(b, &st_btn_checked, LV_STATE_PRESSED);
  lv_obj_add_style(b, &st_btn_disabled, LV_STATE_DISABLED);
  if (cb != nullptr) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
  lv_obj_t *l = lv_label_create(b);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  return b;
}

lv_obj_t *makeSideBar(lv_obj_t *parent, int32_t range) {
  lv_obj_t *bar = lv_bar_create(parent);
  lv_obj_remove_style_all(bar);
  lv_obj_add_style(bar, &st_bar_bg, LV_PART_MAIN);
  lv_obj_add_style(bar, &st_bar_ind_stbd, LV_PART_INDICATOR);
  lv_obj_set_user_data(bar, (void *)(intptr_t)1);  // current side: 1 stbd, -1 port
  lv_bar_set_mode(bar, LV_BAR_MODE_SYMMETRICAL);
  lv_bar_set_range(bar, -range, range);
  lv_bar_set_value(bar, 0, LV_ANIM_OFF);
  return bar;
}

void setSideBar(lv_obj_t *bar, int32_t value) {
  if (lv_bar_get_value(bar) != value) lv_bar_set_value(bar, value, LV_ANIM_OFF);
  const intptr_t side = value < 0 ? -1 : 1;
  if ((intptr_t)lv_obj_get_user_data(bar) != side) {  // swap the indicator colour only when crossing the centre
    lv_obj_remove_style(bar, side < 0 ? &st_bar_ind_stbd : &st_bar_ind_port, LV_PART_INDICATOR);
    lv_obj_add_style(bar, side < 0 ? &st_bar_ind_port : &st_bar_ind_stbd, LV_PART_INDICATOR);
    lv_obj_set_user_data(bar, (void *)side);
  }
}

lv_draw_buf_t *renderDial(lv_obj_t *parent, const DialSpec &s, const Palette &pal) {
  lv_obj_t *scale = lv_scale_create(parent);
  lv_obj_set_size(scale, s.size, s.size);
  lv_obj_set_pos(scale, 0, 0);
  lv_scale_set_mode(scale, LV_SCALE_MODE_ROUND_INNER);
  lv_scale_set_range(scale, s.min, s.max);
  lv_scale_set_angle_range(scale, s.angle_range);
  lv_scale_set_rotation(scale, s.rotation);
  lv_scale_set_total_tick_count(scale, s.ticks);
  lv_scale_set_major_tick_every(scale, s.major_every);
  lv_scale_set_label_show(scale, true);
  lv_scale_set_text_src(scale, s.labels);
  lv_obj_add_style(scale, &st_scale_main, LV_PART_MAIN);
  lv_obj_add_style(scale, &st_scale_ticks, LV_PART_ITEMS);
  lv_obj_add_style(scale, &st_scale_major, LV_PART_INDICATOR);
  lv_obj_set_style_pad_all(scale, 6, LV_PART_MAIN);
  // Opaque background in the screen colour, so the RGB565 snapshot needs no alpha.
  lv_obj_set_style_bg_color(scale, lv_color_hex(pal.bg), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(scale, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(scale, 0, LV_PART_MAIN);

  if (s.stbd_min != s.stbd_max) {
    lv_scale_section_t *sec = lv_scale_add_section(scale);
    lv_scale_set_section_range(scale, sec, s.stbd_min, s.stbd_max);
    lv_scale_set_section_style_main(scale, sec, &st_sec_stbd);
    lv_scale_set_section_style_indicator(scale, sec, &st_sec_stbd);
    lv_scale_set_section_style_items(scale, sec, &st_sec_stbd);
  }
  if (s.port_min != s.port_max) {
    lv_scale_section_t *sec = lv_scale_add_section(scale);
    lv_scale_set_section_range(scale, sec, s.port_min, s.port_max);
    lv_scale_set_section_style_main(scale, sec, &st_sec_port);
    lv_scale_set_section_style_indicator(scale, sec, &st_sec_port);
    lv_scale_set_section_style_items(scale, sec, &st_sec_port);
  }

  lv_obj_update_layout(scale);
  lv_draw_buf_t *square = lv_snapshot_take(scale, LV_COLOR_FORMAT_RGB565);
  lv_obj_delete(scale);
  lv_draw_buf_t *buf = nullptr;
  if (square != nullptr) {
    // Second pass, once: squeeze the square rendering horizontally (linear resampling of each row) so the dial
    // looks round on the panel.
    const int32_t w = aspectW(s.size), h = s.size;
    buf = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    // The snapshot includes the scale's extra draw area around it: start from the scale's own square.
    const int32_t ox = ((int32_t)square->header.w - s.size) / 2, oy = ((int32_t)square->header.h - s.size) / 2;
    if (buf != nullptr && ox >= 0 && oy >= 0) {
      const float step = (float)s.size / (float)w;  // source pixels per destination pixel
      for (int32_t y = 0; y < h; y++) {
        const uint16_t *src = static_cast<const uint16_t *>(lv_draw_buf_goto_xy(square, ox, oy + y));
        uint16_t *dst = static_cast<uint16_t *>(lv_draw_buf_goto_xy(buf, 0, y));
        for (int32_t x = 0; x < w; x++) {
          float sx = (x + 0.5f) * step - 0.5f;
          if (sx < 0) sx = 0;
          int32_t x0 = (int32_t)sx;
          if (x0 > s.size - 2) x0 = s.size - 2;
          const uint32_t f = (uint32_t)((sx - x0) * 256.0f + 0.5f);  // weight of the right pixel, 0..256
          const uint16_t p0 = src[x0], p1 = src[x0 + 1];
          const uint32_t r = (((p0 >> 11) & 0x1F) * (256 - f) + ((p1 >> 11) & 0x1F) * f + 128) >> 8;
          const uint32_t g = (((p0 >> 5) & 0x3F) * (256 - f) + ((p1 >> 5) & 0x3F) * f + 128) >> 8;
          const uint32_t b = ((p0 & 0x1F) * (256 - f) + (p1 & 0x1F) * f + 128) >> 8;
          dst[x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
      }
    }
    lv_draw_buf_destroy(square);
  }
  if (buf == nullptr) printf("[UI] dial snapshot failed for palette %s (out of memory?)\n", pal.name);
  return buf;
}

// ---------------------------------------------------------------------------------------------------------------
// Markers
// ---------------------------------------------------------------------------------------------------------------
namespace {
constexpr int32_t kMarkerBox = 72;
constexpr float kMarkerTip = 30.0f;   // centre -> tip
constexpr float kMarkerBase = 18.0f;  // centre -> base
constexpr float kMarkerHalf = 27.0f;  // half base width

void markerDraw(lv_event_t *e) {
  const Marker *m = static_cast<const Marker *>(lv_event_get_user_data(e));
  if (m->shown == INT32_MIN) return;
  lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
  lv_area_t a;
  lv_obj_get_coords(obj, &a);
  const float cx = (a.x1 + a.x2) / 2.0f, cy = (a.y1 + a.y2) / 2.0f;
  const float rad = m->shown * (float)M_PI / 180.0f;
  // Unit vectors in round (millimetre) space, x squeezed into pixels at the end.
  const float ux = sinf(rad) * kPixelAspectX, uy = -cosf(rad);  // outwards
  const float vx = cosf(rad) * kPixelAspectX, vy = sinf(rad);   // across

  lv_draw_triangle_dsc_t dsc;
  lv_draw_triangle_dsc_init(&dsc);
  dsc.color = lv_color_hex(m->apparent ? palette().awa : palette().twa);
  dsc.opa = LV_OPA_COVER;
  dsc.p[0].x = cx + ux * kMarkerTip;
  dsc.p[0].y = cy + uy * kMarkerTip;
  dsc.p[1].x = cx - ux * kMarkerBase + vx * kMarkerHalf;
  dsc.p[1].y = cy - uy * kMarkerBase + vy * kMarkerHalf;
  dsc.p[2].x = cx - ux * kMarkerBase - vx * kMarkerHalf;
  dsc.p[2].y = cy - uy * kMarkerBase - vy * kMarkerHalf;
  lv_draw_triangle(lv_event_get_layer(e), &dsc);
}
}  // namespace

namespace {
Marker *g_markers[8];
int g_marker_count = 0;
}  // namespace

// The letters are drawn in the background colour: recolour them after a palette change.
static void markersRecolor() {
  for (int i = 0; i < g_marker_count; i++) {
    lv_obj_set_style_text_color(g_markers[i]->label, lv_color_hex(palette().bg), 0);
  }
}

void createMarker(lv_obj_t *dial, Marker &m, const char *letter) {
  if (g_marker_count < (int)(sizeof(g_markers) / sizeof(g_markers[0]))) g_markers[g_marker_count++] = &m;
  m.obj = lv_obj_create(dial);
  lv_obj_remove_style_all(m.obj);
  lv_obj_set_size(m.obj, kMarkerBox, kMarkerBox);
  lv_obj_set_scrollable(m.obj, false);
  lv_obj_set_clickable(m.obj, false);
  lv_obj_set_hidden(m.obj, true);
  lv_obj_add_event_cb(m.obj, markerDraw, LV_EVENT_DRAW_MAIN, &m);

  m.label = lv_label_create(m.obj);
  lv_obj_set_style_text_font(m.label, &ui_f26, 0);
  lv_obj_set_style_text_color(m.label, lv_color_hex(palette().bg), 0);
  lv_label_set_text(m.label, letter);
  lv_obj_center(m.label);
  lv_obj_set_style_transform_pivot_x(m.label, LV_PCT(50), 0);  // the letter turns with the triangle
  lv_obj_set_style_transform_pivot_y(m.label, LV_PCT(50), 0);
}

void setMarker(Marker &m, bool visible, float screen_angle) {
  if (!visible) {
    if (m.shown != INT32_MIN) {
      lv_obj_set_hidden(m.obj, true);
      m.shown = INT32_MIN;
    }
    return;
  }
  int32_t a = (int32_t)lroundf(screen_angle) % 360;
  if (a < 0) a += 360;
  if (a == m.shown) return;
  const float rad = a * (float)M_PI / 180.0f;
  const int32_t x = (int32_t)lroundf(m.cx + m.radius * kPixelAspectX * sinf(rad)) - kMarkerBox / 2;
  const int32_t y = (int32_t)lroundf(m.cy - m.radius * cosf(rad)) - kMarkerBox / 2;
  if (m.shown == INT32_MIN) lv_obj_set_hidden(m.obj, false);
  m.shown = a;
  lv_obj_set_pos(m.obj, x, y);
  lv_obj_set_style_transform_rotation(m.label, a * 10, 0);  // 0.1 deg units, clockwise
  lv_obj_invalidate(m.obj);  // the triangle orientation changes even when the box barely moves
}

// ---------------------------------------------------------------------------------------------------------------
// Top bar, tiles, refresh
// ---------------------------------------------------------------------------------------------------------------
namespace {

enum Page { kWind, kTrend, kPerf, kPilot, kAnchor, kTides, kTrip, kSettings, kPageCount };
constexpr int kDebugPage = kPageCount;  // bus debug pages, tile (kSettings, 1): reached from the settings page only
// The debug tile holds the NMEA2000 and the B&G Network pages, one of them hidden.
lv_obj_t *g_debug_view[kDebugViewCount] = {};
DebugPage g_debug_page = DebugPage::kN2k;
const char *const kTitle = "Cas\xC3\xA9o";  // same title on every page

lv_obj_t *g_title = nullptr;
constexpr int kBusCount = 2;  // NMEA2000, B&G Network
lv_obj_t *g_bus_led[kBusCount] = {};
int g_bus_state[kBusCount] = {-1, -1};
lv_obj_t *g_source_label = nullptr;
lv_obj_t *g_palette_btn = nullptr;
lv_obj_t *g_tiles = nullptr;
lv_obj_t *g_prev_btn = nullptr;
lv_obj_t *g_next_btn = nullptr;
lv_obj_t *g_clock = nullptr;
lv_obj_t *g_zone = nullptr;
int g_clock_minute = -2;
int g_page = kWind;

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

void updateSourceLabel() {
  lv_label_set_text(g_source_label, g_demo ? "DÉMO" : "");
  lv_obj_set_style_text_color(g_source_label, lv_color_hex(palette().twa), 0);
}

void updateArrows() {
  if (g_prev_btn != nullptr) lv_obj_set_state(g_prev_btn, LV_STATE_DISABLED, g_page == 0);
  if (g_next_btn != nullptr) {
    lv_obj_set_state(g_next_btn, LV_STATE_DISABLED, g_page == kPageCount - 1 || g_page == kDebugPage);
  }
}

// A full-screen restyle is a heavy PSRAM burst that can leave the RGB panel shifted: the backlight is switched off
// meanwhile, the screen is redrawn at once, the panel DMA is resynchronised, and the backlight comes back.
// The backlight comes back on even if an I2C write to the expander fails: retried every 100 ms for 3 s.
lv_timer_t *g_backlight_timer = nullptr;
int g_backlight_tries = 0;

void backlightOnTimer(lv_timer_t *t) {
  // Only the enable bit: the brightness (PWM register) is unchanged, and chained expander writes without a pause
  // can leave its outputs wrong (see Lcd7bBoard::StartupPrepare).
  const bool ok = Lcd7bBoard::SetBacklight(true);
  if (ok || ++g_backlight_tries >= 30) {
    if (!ok) LV_LOG_WARN("backlight: expander write failed");
    lv_timer_delete(t);
    g_backlight_timer = nullptr;
  } else {
    lv_timer_set_period(t, 100);
  }
}

void applyPalette() {
  Lcd7bBoard::SetBacklight(false);
  setStyleColors(palette());
  windShowPalette();
  markersRecolor();
  g_bus_state[0] = g_bus_state[1] = -1;
  updateSourceLabel();
  // Only colours changed: one pass from the screen, each widget notified once. lv_obj_report_style_change(nullptr)
  // refreshes every widget with its whole subtree (labels re-measured thousands of times): 2-3 s.
  lv_display_t *disp = lv_display_get_default();
  lv_display_enable_invalidation(disp, false);  // the whole screen is invalidated below
  lv_obj_refresh_style(lv_screen_active(), LV_PART_ANY, LV_STYLE_PROP_ANY);
  lv_obj_refresh_style(lv_layer_top(), LV_PART_ANY, LV_STYLE_PROP_ANY);
  lv_display_enable_invalidation(disp, true);
  lv_obj_invalidate(lv_screen_active());
  lv_refr_now(nullptr);
  lvgl_port_panel_restart();
  g_backlight_tries = 0;
  if (g_backlight_timer == nullptr) g_backlight_timer = lv_timer_create(backlightOnTimer, 150, nullptr);
  else lv_timer_set_period(g_backlight_timer, 150);
  lv_timer_reset(g_backlight_timer);
}

// Shown debug page: prepared (Show), then filled at once (Refresh).
void debugShow() {
  if (g_debug_page == DebugPage::kN2k) n2kDebugShow();
  else if (g_debug_page == DebugPage::kBgNet) bgnetShow();
  else if (g_debug_page == DebugPage::kGnss) gnssShow();
  else netShow();
}

void debugRefresh() {
  if (g_debug_page == DebugPage::kN2k) n2kDebugRefresh();
  else if (g_debug_page == DebugPage::kBgNet) bgnetRefresh();
  else if (g_debug_page == DebugPage::kGnss) gnssRefresh();
  else netRefresh();
}

void onTileChanged(lv_event_t *e) {
  lv_obj_t *tv = static_cast<lv_obj_t *>(lv_event_get_target(e));
  lv_obj_t *tile = lv_tileview_get_tile_active(tv);
  const int32_t col = lv_obj_get_x(tile) / lv_obj_get_width(tv);
  const int32_t row = lv_obj_get_y(tile) / lv_obj_get_height(tv);
  if (col < 0 || col >= kPageCount) return;
  g_page = row == 1 ? kDebugPage : col;
  updateArrows();
  if (g_page == kSettings) settingsShow();
  if (g_page == kDebugPage) debugShow();
}

// End of a tile slide: resynchronise the panel in case the full-screen animation left the image shifted.
void onScrollEnd(lv_event_t *) {
  lvgl_port_panel_restart();
}

// Title "Caséo": one tap goes to the home page (wind), a double tap to the settings. The single tap waits for the
// LVGL double-click delay (400 ms) so that a double tap does not start a slide home first.
lv_timer_t *g_title_tap_timer = nullptr;

void goToPage(int col) {
  if (g_page == col) return;
  beep();
  lv_tileview_set_tile_by_index(g_tiles, col, 0, LV_ANIM_ON);  // VALUE_CHANGED -> onTileChanged at the end
}

void titleTapTimer(lv_timer_t *) {
  g_title_tap_timer = nullptr;
  goToPage(kWind);
}

void onTitleClicked(lv_event_t *e) {
  if (lv_event_get_code(e) == LV_EVENT_DOUBLE_CLICKED) {
    if (g_title_tap_timer != nullptr) {
      lv_timer_delete(g_title_tap_timer);
      g_title_tap_timer = nullptr;
    }
    goToPage(kSettings);
    return;
  }
  if (g_title_tap_timer != nullptr) return;
  g_title_tap_timer = lv_timer_create(titleTapTimer, 400, nullptr);
  lv_timer_set_repeat_count(g_title_tap_timer, 1);
  lv_timer_set_auto_delete(g_title_tap_timer, true);
}

#ifdef ESP_PLATFORM
// CPU load of the LVGL task (time spent in lv_timer_handler), bottom-right corner, refreshed every second.
extern "C" uint32_t lv_timer_get_idle(void);  // lv_timer.c, not declared in the public headers

void cpuLoadTimer(lv_timer_t *t) {
  lv_label_set_text_fmt(static_cast<lv_obj_t *>(lv_timer_get_user_data(t)), "CPU %u %%",
                        (unsigned)(100 - lv_timer_get_idle()));
}

void cpuLoadInit() {
  lv_obj_t *l = lv_label_create(lv_layer_top());
  lv_obj_set_style_text_font(l, &ui_f16, 0);
  lv_obj_set_style_text_color(l, lv_color_white(), 0);
  lv_obj_set_style_bg_color(l, lv_color_black(), 0);
  lv_obj_set_style_bg_opa(l, LV_OPA_50, 0);
  lv_obj_set_style_pad_hor(l, 6, 0);
  lv_obj_set_style_pad_ver(l, 2, 0);
  lv_obj_align(l, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  lv_label_set_text(l, "CPU --");
  lv_timer_create(cpuLoadTimer, 1000, l);
}
#endif

// Settings web page access asked from a phone or a computer: question over every page, until answered or given up.
lv_obj_t *g_access_box = nullptr;
lv_obj_t *g_access_text = nullptr;

void onAccessAnswer(lv_event_t *e) {
  beep();
  Net_AccessAnswer(lv_event_get_user_data(e) != nullptr);
  lv_obj_set_hidden(g_access_box, true);
}

void accessPromptUpdate() {
  char ip[16];
  bool local = false;
  const bool ask = Net_AccessRequest(ip, sizeof(ip), &local);
  if (!ask) {
    if (g_access_box != nullptr) lv_obj_set_hidden(g_access_box, true);
    return;
  }
  if (g_access_box == nullptr) {
    g_access_box = lv_obj_create(lv_layer_top());  // full-screen shade: nothing underneath can be touched
    lv_obj_remove_style_all(g_access_box);
    lv_obj_set_size(g_access_box, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_color(g_access_box, lv_color_black(), 0);
    lv_obj_set_style_bg_opa(g_access_box, LV_OPA_60, 0);
    lv_obj_set_clickable(g_access_box, true);
    lv_obj_t *card = lv_obj_create(g_access_box);
    lv_obj_remove_style_all(card);
    lv_obj_add_style(card, &st_card, 0);
    lv_obj_set_size(card, 620, LV_SIZE_CONTENT);
    lv_obj_center(card);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(card, 24, 0);
    lv_obj_set_style_pad_row(card, 20, 0);
    lv_obj_t *t = lv_label_create(card);
    lv_obj_set_style_text_font(t, &ui_f26, 0);
    lv_label_set_text(t, "Acc\xC3\xA8s aux r\xC3\xA9glages");
    g_access_text = lv_label_create(card);
    lv_obj_set_style_text_font(g_access_text, &ui_f22, 0);
    lv_obj_set_width(g_access_text, LV_PCT(100));
    lv_label_set_long_mode(g_access_text, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_t *row = lv_obj_create(card);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *no = makeButton(row, "Refuser", onAccessAnswer, nullptr);
    lv_obj_set_size(no, 200, 64);
    lv_obj_t *yes = makeButton(row, "Autoriser", onAccessAnswer, (void *)1);
    lv_obj_set_size(yes, 200, 64);
    lv_obj_add_style(yes, &st_btn_nav, 0);
  }
  if (lv_obj_is_hidden(g_access_box)) beep();
  lv_label_set_text_fmt(g_access_text,
                        "Quelqu'un demande \xC3\xA0 ouvrir la page des r\xC3\xA9glages (Pushover, healthchecks) "
                        "depuis %s, adresse %s.\n\nAutoriser pendant 10 minutes ?",
                        local ? "le r\xC3\xA9seau du bord" : "internet", ip);
  lv_obj_set_hidden(g_access_box, false);
  lv_obj_move_foreground(g_access_box);
}

// Top-bar arrows: slide to the previous / next page (no wrap-around).
void onPageArrow(lv_event_t *e) {
  const int step = (int)(intptr_t)lv_event_get_user_data(e);
  if (g_page == kDebugPage) {  // the left arrow goes back up to the settings
    if (step < 0) {
      beep();
      showSettingsPage();
    }
    return;
  }
  const int target = g_page + step;
  if (target < 0 || target >= kPageCount) return;
  beep();
  lv_tileview_set_tile_by_index(g_tiles, target, 0, LV_ANIM_ON);  // VALUE_CHANGED -> onTileChanged at the end
}

lv_obj_t *makeArrow(lv_obj_t *parent, const char *symbol, int step) {
  lv_obj_t *b = makeButton(parent, symbol, onPageArrow, (void *)(intptr_t)step);
  lv_obj_set_size(b, 64, 44);
  lv_obj_set_ext_click_area(b, 4);
  return b;
}

// Theme button icon, for the mode the button switches to: contrast disc (Dark), sun (Sun), crescent moon (Night).
void fillCircle(lv_layer_t *layer, float x, float y, float r, uint32_t color) {
  lv_draw_arc_dsc_t a;
  lv_draw_arc_dsc_init(&a);
  a.center.x = (int32_t)lroundf(x);
  a.center.y = (int32_t)lroundf(y);
  a.radius = (uint16_t)lroundf(r);
  a.width = a.radius;
  a.start_angle = 0;
  a.end_angle = 360;
  a.color = lv_color_hex(color);
  lv_draw_arc(layer, &a);
}

void paletteIconDraw(lv_event_t *e) {
  lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
  lv_layer_t *layer = lv_event_get_layer(e);
  lv_area_t c;
  lv_obj_get_coords(obj, &c);
  const float cx = (c.x1 + c.x2) / 2.0f, cy = (c.y1 + c.y2) / 2.0f;
  const Palette &p = palette();
  const int next = (g_palette + 1) % kPaletteCount;
  if (next == 1) {  // Sun: disc + 8 rays
    fillCircle(layer, cx, cy, 6.5f, p.twa);
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(p.twa);
    l.width = 3;
    l.round_start = l.round_end = 1;
    for (int i = 0; i < 8; i++) {
      const float a = i * (float)M_PI / 4;
      l.p1.x = cx + 10.0f * cosf(a) * kPixelAspectX;
      l.p1.y = cy + 10.0f * sinf(a);
      l.p2.x = cx + 15.0f * cosf(a) * kPixelAspectX;
      l.p2.y = cy + 15.0f * sinf(a);
      lv_draw_line(layer, &l);
    }
  } else if (next == 2) {  // Night: crescent (disc minus an offset disc in the button colour)
    fillCircle(layer, cx, cy, 13.0f, p.port);
    fillCircle(layer, cx + 7.0f, cy - 5.0f, 11.0f, p.card);
  } else {  // Dark: ring with the right half filled
    lv_draw_arc_dsc_t a;
    lv_draw_arc_dsc_init(&a);
    a.center.x = (int32_t)lroundf(cx);
    a.center.y = (int32_t)lroundf(cy);
    a.radius = 13;
    a.width = 2;
    a.start_angle = 0;
    a.end_angle = 360;
    a.color = lv_color_hex(p.text);
    lv_draw_arc(layer, &a);
    a.width = 13;
    a.start_angle = 270;  // LVGL angles: 0 = right, clockwise
    a.end_angle = 90;
    lv_draw_arc(layer, &a);
  }
}

void onPaletteButton(lv_event_t *) {
  g_palette = (g_palette + 1) % kPaletteCount;
  applyPalette();
  lv_obj_invalidate(g_palette_btn);  // icon of the next mode
  g_settings.palette = g_palette;
  settingsSave();
}


void buildTopBar(lv_obj_t *scr) {
  lv_obj_t *bar = lv_obj_create(scr);
  lv_obj_remove_style_all(bar);
  lv_obj_add_style(bar, &st_topbar, 0);
  lv_obj_set_size(bar, LV_PCT(100), 52);
  lv_obj_set_scrollable(bar, false);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(bar, 14, 0);

  g_prev_btn = makeArrow(bar, LV_SYMBOL_LEFT, -1);

  g_title = lv_label_create(bar);
  lv_obj_set_style_text_font(g_title, &ui_f26, 0);
  lv_obj_set_width(g_title, 260);
  lv_label_set_text(g_title, kTitle);
  lv_obj_set_width(g_title, LV_SIZE_CONTENT);
  lv_obj_set_clickable(g_title, true);
  lv_obj_set_ext_click_area(g_title, 12);
  lv_obj_add_event_cb(g_title, onTitleClicked, LV_EVENT_SINGLE_CLICKED, nullptr);
  lv_obj_add_event_cb(g_title, onTitleClicked, LV_EVENT_DOUBLE_CLICKED, nullptr);
  g_source_label = lv_label_create(bar);  // "DÉMO", shown only in demo mode
  lv_obj_add_style(g_source_label, &st_title, 0);


  lv_obj_t *spacer = lv_obj_create(bar);  // pushes the source / palette / arrow to the right end
  lv_obj_remove_style_all(spacer);
  lv_obj_set_height(spacer, 1);
  lv_obj_set_flex_grow(spacer, 1);

  // Local time, centred on the bar whatever the widths on each side.
  lv_obj_t *clock = lv_obj_create(bar);
  lv_obj_remove_style_all(clock);
  lv_obj_set_ignore_layout(clock, true);
  lv_obj_set_scrollable(clock, false);
  lv_obj_set_size(clock, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(clock, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(clock, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_column(clock, 8, 0);
  lv_obj_align(clock, LV_ALIGN_CENTER, 0, 0);
  g_clock = lv_label_create(clock);
  lv_obj_set_style_text_font(g_clock, &ui_f36, 0);
  lv_label_set_text(g_clock, "--:--");
  g_zone = lv_label_create(clock);  // time zone abbreviation (CET / CEST), smaller, on the same baseline
  lv_obj_add_style(g_zone, &st_title, 0);
  lv_obj_set_style_pad_bottom(g_zone, 3, 0);
  lv_label_set_text(g_zone, "");

  // Bus LEDs (NMEA2000, B&G Network) and the demo mode marker.
  lv_obj_t *src = lv_obj_create(bar);
  lv_obj_remove_style_all(src);
  lv_obj_set_size(src, LV_SIZE_CONTENT, LV_PCT(100));
  lv_obj_set_flex_flow(src, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(src, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(src, 8, 0);
  lv_obj_set_style_pad_hor(src, 6, 0);
  // One badge per bus, its name in the middle: filled green (receiving), blinking red (error), outlined grey (no traffic).
  static const char *const kBusNames[kBusCount] = {"N2", "BG"};
  for (int i = 0; i < kBusCount; i++) {
    g_bus_led[i] = lv_obj_create(src);
    lv_obj_remove_style_all(g_bus_led[i]);
    lv_obj_set_size(g_bus_led[i], 52, 32);
    lv_obj_set_style_radius(g_bus_led[i], 16, 0);
    lv_obj_set_style_border_width(g_bus_led[i], 2, 0);
    lv_obj_set_scrollable(g_bus_led[i], false);
    lv_obj_set_clickable(g_bus_led[i], false);
    lv_obj_t *l = lv_label_create(g_bus_led[i]);
    lv_obj_set_style_text_font(l, &ui_f26, 0);
    lv_label_set_text(l, kBusNames[i]);
    lv_obj_center(l);
  }

  updateSourceLabel();

  g_palette_btn = makeButton(bar, "", onPaletteButton, nullptr);
  lv_obj_set_size(g_palette_btn, 64, 44);
  lv_obj_add_event_cb(g_palette_btn, paletteIconDraw, LV_EVENT_DRAW_MAIN_END, nullptr);

  g_next_btn = makeArrow(bar, LV_SYMBOL_RIGHT, +1);
  updateArrows();
}

}  // namespace

// Demo: arbitrary date, 29 November 2026 10:47 local time (CET, 09:47 UTC) at boot, running at real speed.
constexpr time_t kDemoStartUtc = 1795945620;

void setDemo(bool on) {
  if (on == g_demo) return;
  g_demo = on;
  updateSourceLabel();
  NvsStore prefs("Units_Space", true);  // saved at once (the checkbox acts immediately, outside the settings OK / Cancel)
  if (prefs.ok()) {
    prefs.putBool("Ui_Demo", on);
    lvgl_port_panel_restart();  // a flash write stalls PSRAM access and can leave the RGB panel shifted
  }
}

bool nowUtc(time_t *utc) {
  if (g_demo) {
    *utc = kDemoStartUtc + (time_t)(millis() / 1000);
    return true;
  }
  if (!N2kTime_IsSet()) return false;
  *utc = time(nullptr);
  return true;
}

namespace {

void refreshClock() {
  struct tm t;
  time_t now;
  const bool ok = nowUtc(&now);
  if (ok) localtime_r(&now, &t);  // France time zone (set by N2kTime_Attach)
  const int minute = ok ? (t.tm_hour * 60 + t.tm_min) * 2 + (t.tm_isdst > 0 ? 1 : 0) : -1;
  if (minute == g_clock_minute) return;
  g_clock_minute = minute;
  char buf[8];
  if (ok) snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);
  else strcpy(buf, "--:--");
  lv_label_set_text(g_clock, buf);
  lv_label_set_text(g_zone, !ok ? "" : (t.tm_isdst > 0 ? "CEST" : "CET"));  // France: Central European (Summer) Time
}

void refreshLed() {
  int state[kBusCount] = {(int)N2kExtra_Link(), BgNet_Link()};  // 0 idle, 1 ok, 2 error
  if (g_demo) state[0] = state[1] = 1;  // demo: simulated buses both receiving
  if (BgNet_TxError()) state[1] = 2;    // our wind frame not read back correctly (demo too, to try it)
  const bool blink_off = (millis() / 500) % 2;  // errors blink (needed in the all-red night palette)
  const Palette &p = palette();
  for (int i = 0; i < kBusCount; i++) {
    const int key = state[i] * 2 + (state[i] == 2 && blink_off ? 1 : 0);
    if (key == g_bus_state[i]) continue;
    g_bus_state[i] = key;
    const bool filled = state[i] == 1 || (state[i] == 2 && !blink_off);
    const uint32_t c = state[i] == 1 ? p.led : state[i] == 2 ? p.port : p.muted;
    lv_obj_set_style_bg_color(g_bus_led[i], lv_color_hex(c), 0);
    lv_obj_set_style_bg_opa(g_bus_led[i], filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(g_bus_led[i], lv_color_hex(c), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(g_bus_led[i], 0), lv_color_hex(filled ? p.bg : c), 0);
  }
}

void refreshTimer(lv_timer_t *) {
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
  switch (g_page) {  // only the visible page is refreshed
    case kWind: windRefresh(); break;
    case kTrend: trendRefresh(); break;
    case kPerf: perfRefresh(); break;
    case kPilot: pilotRefresh(); break;
    case kAnchor: anchorRefresh(); break;
    case kTrip: tripRefresh(); break;
    case kTides: tidesRefresh(); break;
    case kDebugPage: debugRefresh(); break;
    default: break;
  }
  {
    time_t utc = 0;
    const bool utc_ok = nowUtc(&utc);
    tripUpdate(g_data, millis(), utc_ok, utc);  // every page: the trip is followed in the background
    windHistoryUpdate(g_data, millis());       // and the wind history (trend and performance pages)
  }
  {
    // Anchor watch, in the background; an alarm brings its page up. The WiFi radio only runs for it: anchor page,
    // watch armed, or network settings view.
    const AnchorState before = anchorStatus().state;
    anchorUpdate(g_data, millis());
    const AnchorState now = anchorStatus().state;
    if (now == AnchorState::Alarm && before != AnchorState::Alarm) goToPage(kAnchor);
    Net_SetWanted(now != AnchorState::Off || g_page == kAnchor ||
                  (g_page == kDebugPage && g_debug_page == DebugPage::kNet));
    // healthchecks.io sentinel: only while the watch is armed AND its page is shown (paused on leaving the page, so
    // the board can be switched off from another page without a "board down" alert). Demo included, to try it.
    Net_SentinelSet(now != AnchorState::Off && g_page == kAnchor);
    publishAnchorWeb();
  }
  accessPromptUpdate();
  refreshLed();
  refreshClock();
}

}  // namespace

void showDebugPage(DebugPage page) {
  g_debug_page = page;
  for (int i = 0; i < kDebugViewCount; i++) lv_obj_set_hidden(g_debug_view[i], i != (int)page);
  // Filled before the slide: its image shows the current values, not those of the last visit.
  debugShow();
  debugRefresh();
  lv_tileview_set_tile_by_index(g_tiles, kSettings, 1, LV_ANIM_ON);
}
void showSettingsPage() { lv_tileview_set_tile_by_index(g_tiles, kSettings, 0, LV_ANIM_ON); }

}  // namespace ui

using namespace ui;

void Ui_Init() {
  initFonts();
  tripInit();
  settingsLoad();
  anchorInit();  // after settingsLoad: needs the demo flag
  g_palette = g_settings.palette;
  settingsApply();
  initStyles();
  setStyleColors(palette());

  lv_display_t *disp = lv_display_get_default();
  lv_theme_t *theme = lv_theme_default_init(disp, lv_color_hex(kPalettes[0].awa), lv_color_hex(kPalettes[0].twa), true,
                                            &ui_f26);
  lv_display_set_theme(disp, theme);

  lv_obj_t *scr = lv_obj_create(nullptr);
  lv_obj_add_style(scr, &st_screen, 0);
  lv_obj_set_scrollable(scr, false);
  lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);

  buildTopBar(scr);

  g_tiles = lv_tileview_create(scr);
  lv_obj_set_width(g_tiles, LV_PCT(100));
  lv_obj_set_flex_grow(g_tiles, 1);
  lv_obj_set_style_bg_opa(g_tiles, LV_OPA_TRANSP, 0);
  lv_obj_set_scrollbar_mode(g_tiles, LV_SCROLLBAR_MODE_OFF);
  lv_obj_add_event_cb(g_tiles, onTileChanged, LV_EVENT_VALUE_CHANGED, nullptr);
  lv_obj_add_event_cb(g_tiles, onScrollEnd, LV_EVENT_SCROLL_END, nullptr);

  lv_obj_t *tiles[kPageCount];
  for (int i = 0; i < kPageCount; i++) {
    const lv_dir_t dir = i == 0 ? LV_DIR_RIGHT : i == kPageCount - 1 ? LV_DIR_LEFT : (lv_dir_t)(LV_DIR_LEFT | LV_DIR_RIGHT);
    tiles[i] = lv_tileview_add_tile(g_tiles, i, 0, dir);
    lv_obj_set_scrollable(tiles[i], false);
  }
  windBuild(tiles[kWind]);
  trendBuild(tiles[kTrend]);
  perfBuild(tiles[kPerf]);
  pilotBuild(tiles[kPilot]);
  anchorBuild(tiles[kAnchor]);
  tidesBuild(tiles[kTides]);
  tripBuild(tiles[kTrip]);
  settingsBuild(tiles[kSettings]);
  // Debug pages: left by sliding down to the settings (or with their "Retour" button). Not reached by sliding up:
  // the settings page picks which one is shown.
  lv_obj_t *debug_tile = lv_tileview_add_tile(g_tiles, kSettings, 1, LV_DIR_TOP);
  lv_obj_set_scrollable(debug_tile, false);
  for (int i = 0; i < kDebugViewCount; i++) {
    g_debug_view[i] = lv_obj_create(debug_tile);
    lv_obj_remove_style_all(g_debug_view[i]);
    lv_obj_set_size(g_debug_view[i], LV_PCT(100), LV_PCT(100));
    lv_obj_set_scrollable(g_debug_view[i], false);
  }
  n2kDebugBuild(g_debug_view[(int)DebugPage::kN2k]);
  bgnetBuild(g_debug_view[(int)DebugPage::kBgNet]);
  netBuild(g_debug_view[(int)DebugPage::kNet]);
  gnssBuild(g_debug_view[(int)DebugPage::kGnss]);
  for (int i = 1; i < kDebugViewCount; i++) lv_obj_set_hidden(g_debug_view[i], true);

  lv_screen_load(scr);
  lv_obj_update_layout(scr);
  slideInit(g_tiles);
#ifdef ESP_PLATFORM
  cpuLoadInit();
#endif
  for (int i = 0; i < kPaletteCount; i++) {  // pre-render the dial images of every palette (start-up only)
    setStyleColors(kPalettes[i]);
    windRenderDial(i);
  }
  applyPalette();
  lv_timer_create(refreshTimer, 100, nullptr);
}

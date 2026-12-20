// User settings ("Units_Space" flash namespace) and unit formatting.

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "lcd7b_board.h"
#include "lvgl_port.h"
#include "n2k_data.h"
#include "nvs_store.h"

#ifndef UI_DEMO_DEFAULT
#define UI_DEMO_DEFAULT 0  // keep in sync with nav_data.cpp
#endif

namespace ui {

Settings g_settings = {0, 0, 0, 0, 0, 50, 50, 255, 0};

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

}  // namespace ui

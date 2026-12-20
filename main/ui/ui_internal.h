#pragma once

// Internal interface shared by the widget UI files (ui_core.cpp = core, ui_page_*.cpp = pages).

#include <stdint.h>
#include <stdio.h>

#include "sys_time.h"
#include <lvgl.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define EXT_RAM_BSS_ATTR
#endif
#include <time.h>
#include "bgnet.h"

namespace ui {

// ---------------------------------------------------------------------------------------------------------------
// Palettes
// ---------------------------------------------------------------------------------------------------------------
struct Palette {
  const char *name;
  uint32_t bg;       // screen background
  uint32_t card;     // card / panel background
  uint32_t border;   // card outline, scale arc
  uint32_t text;     // values
  uint32_t muted;    // titles, units, minor ticks
  uint32_t awa;      // apparent wind / accent
  uint32_t twa;      // true wind / secondary accent
  uint32_t port;     // port side (red)
  uint32_t stbd;     // starboard side (green)
  uint32_t led;      // data OK indicator
};
constexpr int kPaletteCount = 3;
extern const Palette kPalettes[kPaletteCount];
extern int g_palette;
inline const Palette &palette() { return kPalettes[g_palette]; }

// ---------------------------------------------------------------------------------------------------------------
// Instrument data, refreshed at 10 Hz from the N2K library or from the demo simulation
// ---------------------------------------------------------------------------------------------------------------
struct Data {
  bool awa_ok, aws_ok, twa_ok, tws_ok, stw_ok, sog_ok, cog_ok, depth_ok, hdg_ok, rudder_ok;
  float awa, aws, twa, tws, stw, sog, cog, depth, hdg, rudder;  // deg 0..360 from the bow / north, kn, m
  bool sea_temp_ok;
  float sea_temp;  // deg C
  bool lat_ok, lon_ok;
  double lat, lon;
  bool btw_ok, dtw_ok, xte_ok, etw_ok;
  float btw, dtw, xte;  // deg, nm, nm (signed: - port, + stbd)
  int etw_days, etw_hours, etw_minutes;
  bool pilot_ok;     // autopilot status received from the B&G Network
  BgNetPilot pilot;
};
extern Data g_data;
extern bool g_demo;  // true: simulated values
enum class PosSource { kNone, kN2k, kGnss };  // where g_data.lat / lon come from
extern PosSource g_pos_source;

void beep();  // short touch feedback (if a buzzer is fitted)

// ---------------------------------------------------------------------------------------------------------------
// Settings ("Units_Space" flash namespace)
// ---------------------------------------------------------------------------------------------------------------
struct Settings {
  int speed;          // 0 kn, 1 m/s, 2 km/h
  int position;       // 0 DDM, 1 DD, 2 DMS
  int distance;       // 0 nm, 1 km, 2 mi
  int wind;           // 0 kn, 1 m/s, 2 km/h, 3 Bft
  int depth;          // 0 m, 1 ft
  int wind_damping;   // 0..100
  int heading_damping;// 0..100
  int backlight;      // 50..255 (slider value, 255 = brightest)
  int palette;        // index in kPalettes
};
extern Settings g_settings;
void settingsLoad();
void settingsSave();
void settingsApply();  // damping factors + backlight

const char *speedUnit(int unit);
const char *distanceUnit(int unit);
const char *depthUnit(int unit);
void formatSpeed(char *out, size_t cap, float kn, int unit);
void formatDepth(char *out, size_t cap, float m, int unit);
void formatDistance(char *out, size_t cap, float nm, int unit);
void formatPosition(char *out, size_t cap, double deg, bool latitude, int unit);
// "35°" in val and "Stbd"/"Port" in *side, for an angle 0..360 clockwise from the bow.
void formatSide(char *val, size_t cap, const char **side, float angle);

// ---------------------------------------------------------------------------------------------------------------
// Styles and widget helpers
// ---------------------------------------------------------------------------------------------------------------
extern lv_font_t ui_f16, ui_f22, ui_f26, ui_f36, ui_f48;  // Montserrat 16 / 22 / 26 / 36 / 48 with French accents
void initFonts();
extern lv_style_t st_screen, st_card, st_title, st_value, st_unit, st_big, st_mid;
extern lv_style_t st_scale_main, st_scale_ticks, st_scale_major, st_sec_port, st_sec_stbd;
extern lv_style_t st_bar_bg, st_bar_ind_port, st_bar_ind_stbd;
extern lv_style_t st_btn, st_btn_checked, st_btn_disabled, st_btn_port, st_btn_stbd;
extern lv_style_t st_btn_nav;  // button opening another page (accent outline, pill)

struct ValueCard {
  lv_obj_t *card;
  lv_obj_t *value;
  lv_obj_t *unit;
};

// Only touches the label (and so only invalidates it) when the text really changes.
void setText(lv_obj_t *label, const char *txt);
ValueCard makeCard(lv_obj_t *parent, const char *title, const char *unit);
lv_obj_t *makePanel(lv_obj_t *parent);
lv_obj_t *makeButton(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user_data);
// Symmetrical bar (port red to the left, starboard green to the right).
lv_obj_t *makeSideBar(lv_obj_t *parent, int32_t range);
void setSideBar(lv_obj_t *bar, int32_t value);
// "Barre" card: title, angle text and side bar; refreshRudder() shows g_data.rudder in it.
lv_obj_t *makeRudderCard(lv_obj_t *parent, lv_obj_t **bar, lv_obj_t **value);
void refreshRudder(lv_obj_t *bar, lv_obj_t *value);

// The 7" panel has non-square pixels: 1024 x 600 on a 154.2 x 85.9 mm active area, i.e. 0.1506 mm wide for
// 0.1432 mm high. Round shapes are drawn this much narrower in pixels so that they look round on the glass.
constexpr float kPixelAspectX = 0.951f;
inline int32_t aspectW(int32_t h) { return (int32_t)(h * kPixelAspectX + 0.5f); }

// Round scale rendered once per palette into an RGB565 image (static part of a dial).
struct DialSpec {
  int32_t size;
  int32_t min, max;
  uint32_t angle_range;
  int32_t rotation;
  uint32_t ticks, major_every;
  const char **labels;
  int32_t stbd_min, stbd_max;  // coloured sectors (min == max: none)
  int32_t port_min, port_max;
};
// The image is aspectW(size) x size pixels (circle corrected for the pixel aspect).
lv_draw_buf_t *renderDial(lv_obj_t *parent, const DialSpec &spec, const Palette &pal);

// Triangle marker with a letter, pointing outwards on a dial ring; only its small box is redrawn when it moves.
struct Marker {
  lv_obj_t *obj;
  lv_obj_t *label;
  int32_t cx, cy;    // dial centre (dial coordinates)
  int32_t radius;    // ring radius of the marker centre (vertical pixels; horizontal ones scaled by kPixelAspectX)
  bool apparent;     // colour: palette awa (true) or twa (false)
  int32_t shown;     // displayed screen angle (deg, 0 = up, clockwise), INT32_MIN = hidden
};
void createMarker(lv_obj_t *dial, Marker &m, const char *letter);
void setMarker(Marker &m, bool visible, float screen_angle);

// ---------------------------------------------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------------------------------------------
// Current UTC: the bus GNSS time, or a simulated date in demo mode. False while the clock was never set.
bool nowUtc(time_t *utc);

// Demo mode (simulated data) on / off.
void setDemo(bool on);

void tidesBuild(lv_obj_t *tile);
void tidesRefresh();
void pilotBuild(lv_obj_t *tile);
// Page slides with frozen images of the two pages (ui_slide.cpp); call once the tileview is built.
void slideInit(lv_obj_t *tileview);
void pilotRefresh();
void windBuild(lv_obj_t *tile);
void windRefresh();
void trendBuild(lv_obj_t *tile);
void trendRefresh();
void perfBuild(lv_obj_t *tile);
void perfRefresh();
void anchorBuild(lv_obj_t *tile);
void anchorRefresh();
void tripBuild(lv_obj_t *tile);
void tripRefresh();
void settingsBuild(lv_obj_t *tile);
void settingsShow();       // called when the settings page becomes visible
// Bus debug pages, below the settings page (opened from the settings buttons, not by swiping).
void bgnetBuild(lv_obj_t *tile);
void bgnetShow();
void bgnetRefresh();
void n2kDebugBuild(lv_obj_t *tile);
void n2kDebugShow();
void n2kDebugRefresh();
// Network settings view (ui_page_net.cpp), on the same tile.
void netBuild(lv_obj_t *tile);
void netShow();
void netRefresh();
// Board GNSS receiver (ui_page_gnss.cpp).
void gnssBuild(lv_obj_t *tile);
void gnssShow();
void gnssRefresh();
enum class DebugPage { kN2k, kBgNet, kNet, kGnss };
constexpr int kDebugViewCount = 4;
void showDebugPage(DebugPage page);
void showSettingsPage();

// Debug page building blocks (ui_debug_widgets.cpp). Layout: left panel (title, settings, buttons), right column with
// a row of counter tiles and a row of lists.
constexpr int32_t kDebugLeftW = 330;
lv_obj_t *debugLeftPanel(lv_obj_t *tile, const char *title);
lv_obj_t *debugDropdown(lv_obj_t *parent, const char *title, const char *options);
lv_obj_t *debugInfo(lv_obj_t *parent, const char *title);  // "title   value" row, returns the value label
lv_obj_t *debugSwitch(lv_obj_t *parent, const char *title, lv_event_cb_t on_change);  // "title  [switch]" row
lv_obj_t *debugButtons(lv_obj_t *left);                    // wrapping row for the buttons
lv_obj_t *debugRight(lv_obj_t *tile);
struct DebugCounter {
  lv_obj_t *value;
  lv_obj_t *detail;
};
DebugCounter debugCounter(lv_obj_t *right, const char *title);
struct DebugList {
  lv_obj_t *box;    // scrollable rows
  lv_obj_t *count;  // number of entries, next to the title
  int cols, rows;
  int32_t widths[6];
  bool right[6];
};
DebugList debugList(lv_obj_t *right, const char *title, int cols, const char *const *headers, const int32_t *widths,
                    const bool *right_aligned);
// color: text color of the row (nullptr: the theme's).
void debugListRow(DebugList &list, int index, const char *const *cells, const lv_color_t *color = nullptr);
void debugListEnd(DebugList &list, int count);  // hides the rows from `count` on
void debugAge(char *out, size_t cap, uint32_t age_ms);  // "0.4 s", "12 s", "5 min", "2 h"
struct DebugRate {  // per second rate of a counter, over 2 s windows
  uint32_t last_ms = 0, last_count = 0;
  float rate = 0;
  void update(uint32_t now, uint32_t count);
};
// Dial images: rendered once per palette at start-up (styles already set to palette `pal`), then swapped.
void windRenderDial(int pal);
void windShowPalette();

}  // namespace ui

// Widget UI core: top bar, tiles (page navigation), palette switching, refresh timer and Ui_Init. Palettes and
// styles: ui_theme.cpp; settings and units: ui_settings.cpp; shared widgets: ui_widgets.cpp; pages: ui_page_*.cpp;
// the data and the background watch: nav/nav_data.cpp.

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




namespace ui {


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
lv_obj_t *g_anchor_badge = nullptr;  // top bar: shown while the anchor watch is armed
int g_anchor_badge_key = -1;         // last drawn state (-1: to redraw)
lv_obj_t *g_source_label = nullptr;
lv_obj_t *g_palette_btn = nullptr;
lv_obj_t *g_tiles = nullptr;
lv_obj_t *g_prev_btn = nullptr;
lv_obj_t *g_next_btn = nullptr;
lv_obj_t *g_clock = nullptr;
lv_obj_t *g_zone = nullptr;
int g_clock_minute = -2;
int g_page = kWind;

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
// The backlight comes back on even if an I2C write to the expander fails: retried every 100 ms until it works.
lv_timer_t *g_backlight_timer = nullptr;
int g_backlight_tries = 0;

void backlightOnTimer(lv_timer_t *t) {
  // Only the enable bit: the brightness (PWM register) is unchanged, and chained expander writes without a pause
  // can leave its outputs wrong (see Lcd7bBoard::StartupPrepare).
  const bool ok = Lcd7bBoard::SetBacklight(true);
  if (ok) {
    lv_timer_delete(t);
    g_backlight_timer = nullptr;
  } else {
    if (++g_backlight_tries == 30) LV_LOG_WARN("backlight: expander writes failing for 3 s, still trying");
    lv_timer_set_period(t, 100);  // never given up: a black screen is not an option
  }
}

void applyPalette() {
  Lcd7bBoard::SetBacklight(false);
  setStyleColors(palette());
  windShowPalette();
  markersRecolor();
  g_bus_state[0] = g_bus_state[1] = -1;
  g_anchor_badge_key = -1;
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

// Anchor drawn in the top bar badge, in the label colour of the badge: ring, shank, stock, arms and flukes.
void anchorIconDraw(lv_event_t *e) {
  lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
  lv_layer_t *layer = lv_event_get_layer(e);
  lv_area_t c;
  lv_obj_get_coords(obj, &c);
  const float cx = (c.x1 + c.x2) / 2.0f, cy = (c.y1 + c.y2) / 2.0f;
  const lv_color_t color = lv_obj_get_style_text_color(obj, LV_PART_MAIN);
  const float ax = kPixelAspectX;
  lv_draw_arc_dsc_t a;
  lv_draw_arc_dsc_init(&a);
  a.color = color;
  a.width = 2;
  a.center.x = (int32_t)lroundf(cx);
  a.center.y = (int32_t)lroundf(cy - 9.0f);
  a.radius = 3;
  a.start_angle = 0;
  a.end_angle = 360;
  lv_draw_arc(layer, &a);  // ring
  a.width = 3;
  a.center.y = (int32_t)lroundf(cy - 1.0f);
  a.radius = 11;
  a.start_angle = 20;  // LVGL angles: 0 = right, clockwise: the lower half
  a.end_angle = 160;
  a.rounded = 1;
  lv_draw_arc(layer, &a);  // arms
  lv_draw_line_dsc_t l;
  lv_draw_line_dsc_init(&l);
  l.color = color;
  l.width = 3;
  l.round_start = l.round_end = 1;
  auto line = [&](float x1, float y1, float x2, float y2) {
    l.p1.x = cx + x1 * ax;
    l.p1.y = cy + y1;
    l.p2.x = cx + x2 * ax;
    l.p2.y = cy + y2;
    lv_draw_line(layer, &l);
  };
  line(0, -6, 0, 10);       // shank
  line(-6, -3, 6, -3);      // stock
  line(10.3f, 2.8f, 12, -2);   // flukes, at the ends of the arms
  line(10.3f, 2.8f, 6, 1.5f);
  line(-10.3f, 2.8f, -12, -2);
  line(-10.3f, 2.8f, -6, 1.5f);
}

void onAnchorBadge(lv_event_t *) { goToPage(kAnchor); }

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
  // Anchor watch badge, before the bus badges: hidden when the anchor is raised; a tap opens the anchor page.
  g_anchor_badge = lv_obj_create(src);
  lv_obj_remove_style_all(g_anchor_badge);
  lv_obj_set_size(g_anchor_badge, 52, 32);
  lv_obj_set_style_radius(g_anchor_badge, 16, 0);
  lv_obj_set_style_border_width(g_anchor_badge, 2, 0);
  lv_obj_set_scrollable(g_anchor_badge, false);
  lv_obj_set_ext_click_area(g_anchor_badge, 8);
  lv_obj_add_flag(g_anchor_badge, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(g_anchor_badge, anchorIconDraw, LV_EVENT_DRAW_MAIN_END, nullptr);
  lv_obj_add_event_cb(g_anchor_badge, onAnchorBadge, LV_EVENT_CLICKED, nullptr);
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


void setDemo(bool on) {
  if (on == g_demo) return;
  {
    NavLock l;
    g_demo = on;
  }
  updateSourceLabel();
  NvsStore prefs("Units_Space", true);  // saved at once (the checkbox acts immediately, outside the settings OK / Cancel)
  if (prefs.ok()) prefs.putBool("Ui_Demo", on);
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

// Anchor badge: filled green while the watch is armed, blinking red on alarm, hidden otherwise. Called under NavLock.
void refreshAnchorBadge() {
  const AnchorState st = anchorStatus().state;
  const bool blink_off = (millis() / 500) % 2;
  const int key = st == AnchorState::Off ? 0 : st == AnchorState::Armed ? 1 : blink_off ? 3 : 2;
  if (key == g_anchor_badge_key) return;
  g_anchor_badge_key = key;
  if (key == 0) {
    lv_obj_add_flag(g_anchor_badge, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  const Palette &p = palette();
  const uint32_t c = key == 1 ? p.led : p.port;
  const bool filled = key != 3;
  lv_obj_set_style_bg_color(g_anchor_badge, lv_color_hex(c), 0);
  lv_obj_set_style_bg_opa(g_anchor_badge, filled ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_color(g_anchor_badge, lv_color_hex(c), 0);
  lv_obj_set_style_text_color(g_anchor_badge, lv_color_hex(filled ? p.bg : c), 0);  // icon colour
  lv_obj_remove_flag(g_anchor_badge, LV_OBJ_FLAG_HIDDEN);
  lv_obj_invalidate(g_anchor_badge);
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
  navUiAlive();
  {
    NavLock l;  // g_data and the anchor / trip / wind history state, updated by the nav task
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
    // An alarm brings the anchor page up.
    const AnchorState state = anchorStatus().state;
    static AnchorState s_last = AnchorState::Off;
    if (state == AnchorState::Alarm && s_last != AnchorState::Alarm) goToPage(kAnchor);
    s_last = state;
    refreshAnchorBadge();
  }
  navSetUiWants(g_page == kAnchor || (g_page == kDebugPage && g_debug_page == DebugPage::kNet));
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
  navInit();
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
  navStart();  // data, anchor watch, trip and wind history in their own task from here on
}

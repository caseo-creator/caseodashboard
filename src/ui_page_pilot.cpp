// Autopilot page: pilot mode and alarm, heading, locked heading and off-course from the B&G Network pilot computer,
// route data (BTW, XTE, DTW) from the NMEA2000 bus, pilot controls (standby / auto, -10 -1 +1 +10, steering mode),
// rudder angle. The controls stay disabled while BgNet_PilotCommandsAvailable() is false.

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace ui {
namespace {

lv_obj_t *s_mode = nullptr, *s_info = nullptr, *s_alarm = nullptr;
ValueCard s_hdg, s_locked, s_off, s_btw, s_xte, s_dtw;
lv_obj_t *s_rudder_bar = nullptr, *s_rudder_value = nullptr;
lv_obj_t *s_cmd[kBgNetCmdCount] = {};

void onCommand(lv_event_t *e) {
  beep();
  BgNet_SendPilotCommand((BgNetPilotCommand)(intptr_t)lv_event_get_user_data(e));
}

// Buttons in screen order; -10 / -1 in the port colour, +1 / +10 in the starboard colour.
struct CommandButton {
  BgNetPilotCommand cmd;
  const char *text;
  lv_style_t *style;
};
const CommandButton kButtons[] = {
    {kBgNetCmdPort10, "-10", &st_btn_port}, {kBgNetCmdPort1, "-1", &st_btn_port},
    {kBgNetCmdStandby, "VEILLE", nullptr},  {kBgNetCmdAuto, "AUTO", nullptr},
    {kBgNetCmdStbd1, "+1", &st_btn_stbd},   {kBgNetCmdStbd10, "+10", &st_btn_stbd},
    {kBgNetCmdCompass, "COMP", nullptr},    {kBgNetCmdVane, "VENT", nullptr},
    {kBgNetCmdNav, "NAV", nullptr},
};

void refreshCommands(const Data &d) {
  const bool enabled = d.pilot_ok && BgNet_PilotCommandsAvailable();
  const BgNetPilot &p = d.pilot;
  for (const CommandButton &b : kButtons) {
    lv_obj_t *o = s_cmd[b.cmd];
    lv_obj_set_state(o, LV_STATE_DISABLED, !enabled);
    bool checked = false;
    if (d.pilot_ok) {
      switch (b.cmd) {
        case kBgNetCmdStandby: checked = p.mode == kBgNetPilotStandby; break;
        case kBgNetCmdAuto: checked = p.mode == kBgNetPilotAuto; break;
        case kBgNetCmdCompass: checked = p.steer == kBgNetSteerCompass; break;
        case kBgNetCmdVane: checked = p.steer == kBgNetSteerVane; break;
        case kBgNetCmdNav: checked = p.steer == kBgNetSteerNav; break;
        default: break;
      }
    }
    lv_obj_set_state(o, LV_STATE_CHECKED, checked);
  }
}

void showDegrees(const ValueCard &c, bool ok, float deg) {
  char buf[16];
  if (ok) snprintf(buf, sizeof(buf), "%03d", (int)lroundf(deg) % 360);
  else strcpy(buf, "---");
  setText(c.value, buf);
}

// Absolute value in the card, side ("Bd" / "Td") in the unit, coloured by side.
void showSided(const ValueCard &c, bool ok, float v, const char *value_text, const char *unit) {
  char buf[24];
  if (!ok) {
    setText(c.value, "---");
    setText(c.unit, unit);
    lv_obj_remove_local_style_prop(c.value, LV_STYLE_TEXT_COLOR, 0);
    return;
  }
  setText(c.value, value_text);
  const bool stbd = v > 0, port = v < 0;
  snprintf(buf, sizeof(buf), "%s%s", unit, port ? " Bd" : stbd ? " Td" : "");
  setText(c.unit, buf);
  if (port || stbd) lv_obj_set_style_text_color(c.value, lv_color_hex(stbd ? palette().stbd : palette().port), 0);
  else lv_obj_remove_local_style_prop(c.value, LV_STYLE_TEXT_COLOR, 0);
}

}  // namespace

void pilotBuild(lv_obj_t *tile) {
  lv_obj_t *g = lv_obj_create(tile);
  lv_obj_remove_style_all(g);
  lv_obj_set_size(g, 992, 512);
  lv_obj_center(g);
  lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE);
  static const int32_t cols[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  static const int32_t rows[] = {80, LV_GRID_FR(1), LV_GRID_FR(1), 76, 84, LV_GRID_TEMPLATE_LAST};
  lv_obj_set_grid_dsc_array(g, cols, rows);
  lv_obj_set_style_pad_column(g, 12, 0);
  lv_obj_set_style_pad_row(g, 12, 0);

  // Mode banner: mode, pilot status, alarm.
  lv_obj_t *head = makePanel(g);
  lv_obj_set_grid_cell(head, LV_GRID_ALIGN_STRETCH, 0, 3, LV_GRID_ALIGN_STRETCH, 0, 1);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(head, 24, 0);
  s_mode = lv_label_create(head);
  lv_obj_add_style(s_mode, &st_value, 0);
  lv_obj_set_width(s_mode, 250);
  lv_label_set_text(s_mode, "---");
  s_info = lv_label_create(head);
  lv_obj_add_style(s_info, &st_title, 0);
  lv_label_set_text(s_info, "");
  s_alarm = lv_label_create(head);
  lv_obj_set_flex_grow(s_alarm, 1);
  lv_obj_set_style_text_font(s_alarm, &ui_f36, 0);
  lv_obj_set_style_text_align(s_alarm, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_long_mode(s_alarm, LV_LABEL_LONG_MODE_DOTS);
  lv_label_set_text(s_alarm, "");

  s_hdg = makeCard(g, "HDG", "\xC2\xB0");
  s_locked = makeCard(g, "Cap pilote", "\xC2\xB0");
  s_off = makeCard(g, "Écart de cap", "\xC2\xB0");
  s_btw = makeCard(g, "BTW", "\xC2\xB0");
  s_xte = makeCard(g, "XTE", "");
  s_dtw = makeCard(g, "DTW", "");
  ValueCard *cards[] = {&s_hdg, &s_locked, &s_off, &s_btw, &s_xte, &s_dtw};
  for (int i = 0; i < 6; i++) {
    lv_obj_set_grid_cell(cards[i]->card, LV_GRID_ALIGN_STRETCH, i % 3, 1, LV_GRID_ALIGN_STRETCH, 1 + i / 3, 1);
  }
  lv_obj_t *ctl = lv_obj_create(g);
  lv_obj_remove_style_all(ctl);
  lv_obj_set_grid_cell(ctl, LV_GRID_ALIGN_STRETCH, 0, 3, LV_GRID_ALIGN_STRETCH, 3, 1);
  lv_obj_remove_flag(ctl, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(ctl, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(ctl, 8, 0);
  for (size_t i = 0; i < sizeof(kButtons) / sizeof(kButtons[0]); i++) {
    const CommandButton &b = kButtons[i];
    lv_obj_t *o = makeButton(ctl, b.text, onCommand, (void *)(intptr_t)b.cmd);
    if (b.style != nullptr) lv_obj_add_style(o, b.style, 0);
    lv_obj_set_size(o, 10, LV_PCT(100));  // equal widths: all from flex_grow
    lv_obj_set_flex_grow(o, 1);
    lv_obj_set_style_pad_hor(o, 2, 0);
    s_cmd[b.cmd] = o;
  }
  lv_obj_t *rc = makeRudderCard(g, &s_rudder_bar, &s_rudder_value);
  lv_obj_set_grid_cell(rc, LV_GRID_ALIGN_STRETCH, 0, 3, LV_GRID_ALIGN_STRETCH, 4, 1);
}

void pilotRefresh() {
  const Data &d = g_data;
  const BgNetPilot &p = d.pilot;
  const Palette &pal = palette();
  char buf[64], val[16];

  // Banner
  if (!d.pilot_ok) {
    setText(s_mode, "---");
    lv_obj_set_style_text_color(s_mode, lv_color_hex(pal.muted), 0);
    setText(s_info, "Pas de pilote sur le B&G Network");
    setText(s_alarm, "");
  } else {
    const bool autopilot = p.mode == kBgNetPilotAuto;
    setText(s_mode, autopilot ? "AUTO" : "VEILLE");
    lv_obj_set_style_text_color(s_mode, lv_color_hex(autopilot ? pal.awa : pal.text), 0);
    snprintf(buf, sizeof(buf), "%s  %s%sÉtat %04X%s", BgNet_SteerModeName(p.steer),
             p.engaging ? "Engagement…  " : "", p.adjusting ? "Cap modifié  " : "", p.status,
             BgNet_PilotCommandsAvailable() ? "" : "\nCommandes pas encore actives");
    setText(s_info, buf);
    if (p.alarm != 0) {
      const char *text = BgNet_PilotAlarmText(p.alarm);
      if (text[0] != '\0') snprintf(buf, sizeof(buf), "%s (%u)", text, p.alarm);
      else snprintf(buf, sizeof(buf), "Alarme %u %s", p.alarm, p.alarm_text);
      setText(s_alarm, buf);
      lv_obj_set_style_text_color(s_alarm, lv_color_hex(pal.port), 0);
    } else {
      setText(s_alarm, "");
    }
  }

  // Headings: the pilot's own compass first, the NMEA2000 heading otherwise.
  const bool hdg_ok = (d.pilot_ok && p.heading >= 0) || d.hdg_ok;
  const float hdg = d.pilot_ok && p.heading >= 0 ? p.heading : d.hdg;
  showDegrees(s_hdg, hdg_ok, hdg);
  const bool locked_ok = d.pilot_ok && p.locked_heading >= 0;
  showDegrees(s_locked, locked_ok, p.locked_heading);
  {
    float off = 0;
    if (hdg_ok && locked_ok) {
      off = fmodf(hdg - p.locked_heading + 540.0f, 360.0f) - 180.0f;  // + : bow to starboard of the course
    }
    snprintf(val, sizeof(val), "%d", (int)lroundf(fabsf(off)));
    showSided(s_off, hdg_ok && locked_ok, off, val, "\xC2\xB0");
  }

  // Route (NMEA2000)
  showDegrees(s_btw, d.btw_ok, d.btw);
  formatDistance(val, sizeof(val), fabsf(d.xte), g_settings.distance);
  showSided(s_xte, d.xte_ok, d.xte, val, distanceUnit(g_settings.distance));
  if (d.dtw_ok) formatDistance(val, sizeof(val), d.dtw, g_settings.distance);
  else strcpy(val, "---");
  setText(s_dtw.value, val);
  setText(s_dtw.unit, distanceUnit(g_settings.distance));

  refreshCommands(d);
  refreshRudder(s_rudder_bar, s_rudder_value);
}

}  // namespace ui

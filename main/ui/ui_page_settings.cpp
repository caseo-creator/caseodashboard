// Settings page: units, damping, backlight, demo mode, and the button to the B&G Network debug page. Saved in the
// "Units_Space" flash namespace (demo mode: saved at once by setDemo). The backlight slider acts live; Cancel restores it.

#include "ui_internal.h"

#include <stdio.h>

namespace ui {
namespace {

lv_obj_t *s_speed = nullptr, *s_wind = nullptr, *s_depth = nullptr, *s_distance = nullptr, *s_position = nullptr;
lv_obj_t *s_wind_damp = nullptr, *s_hdg_damp = nullptr, *s_backlight = nullptr;
lv_obj_t *s_wind_damp_lbl = nullptr, *s_hdg_damp_lbl = nullptr, *s_backlight_lbl = nullptr;
lv_obj_t *s_demo = nullptr;
lv_obj_t *s_status = nullptr;

lv_obj_t *row(lv_obj_t *parent, const char *title) {
  lv_obj_t *r = lv_obj_create(parent);
  lv_obj_remove_style_all(r);
  lv_obj_set_size(r, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_t *l = lv_label_create(r);
  lv_obj_add_style(l, &st_title, 0);
  lv_label_set_text(l, title);
  return r;
}

lv_obj_t *dropdown(lv_obj_t *parent, const char *title, const char *options) {
  lv_obj_t *dd = lv_dropdown_create(row(parent, title));
  lv_dropdown_set_options(dd, options);
  lv_obj_set_width(dd, 268);
  lv_obj_add_style(dd, &st_btn, 0);
  lv_obj_t *list = lv_dropdown_get_list(dd);
  lv_obj_add_style(list, &st_btn, 0);  // card colours + text colour of the current palette
  lv_obj_set_style_text_font(list, &ui_f26, 0);
  return dd;
}

// Slider with its title and live value; horizontal drags must move the slider, not the tiles.
lv_obj_t *slider(lv_obj_t *parent, const char *title, int32_t min, int32_t max, lv_obj_t **value_label,
                 lv_event_cb_t cb) {
  lv_obj_t *r = row(parent, title);
  *value_label = lv_label_create(r);
  lv_obj_add_style(*value_label, &st_title, 0);
  lv_obj_t *s = lv_slider_create(parent);
  lv_obj_set_width(s, LV_PCT(94));
  lv_obj_set_height(s, 18);
  lv_obj_set_style_margin_hor(s, 12, 0);
  lv_slider_set_range(s, min, max);
  lv_obj_set_scroll_chain_hor(s, false);
  lv_obj_set_scroll_chain_ver(s, false);
  lv_obj_set_gesture_bubble(s, false);
  lv_obj_set_ext_click_area(s, 16);
  lv_obj_add_event_cb(s, cb, LV_EVENT_VALUE_CHANGED, nullptr);
  return s;
}

void showSliderValues() {
  char buf[16];
  snprintf(buf, sizeof(buf), "%ld", (long)lv_slider_get_value(s_wind_damp));
  lv_label_set_text(s_wind_damp_lbl, buf);
  snprintf(buf, sizeof(buf), "%ld", (long)lv_slider_get_value(s_hdg_damp));
  lv_label_set_text(s_hdg_damp_lbl, buf);
  snprintf(buf, sizeof(buf), "%ld%%", (long)((lv_slider_get_value(s_backlight) - 50) * 100 / 205));
  lv_label_set_text(s_backlight_lbl, buf);
}

void onSlider(lv_event_t *) {
  showSliderValues();
  lv_label_set_text(s_status, "");
}

void onBacklight(lv_event_t *e) {
  onSlider(e);
  const Settings saved = g_settings;
  g_settings.backlight = lv_slider_get_value(s_backlight);  // live preview
  settingsApply();
  g_settings = saved;
}

void onDebugPage(lv_event_t *e) {
  beep();
  showDebugPage((DebugPage)(intptr_t)lv_event_get_user_data(e));
}

// Link to a debug page: accent pill with a chevron, so that it does not look like the dropdowns above.
lv_obj_t *debugLink(lv_obj_t *parent, const char *text, DebugPage page) {
  lv_obj_t *b = makeButton(parent, "", onDebugPage, (void *)(intptr_t)page);
  lv_obj_add_style(b, &st_btn_nav, 0);
  lv_obj_set_size(b, 216, 56);
  lv_obj_t *l = lv_obj_get_child(b, 0);
  lv_label_set_text_fmt(l, "%s " LV_SYMBOL_RIGHT, text);
  lv_obj_set_style_text_font(l, &ui_f22, 0);
  return b;
}

void onDemo(lv_event_t *) { setDemo(lv_obj_has_state(s_demo, LV_STATE_CHECKED)); }

void loadWidgets() {
  lv_dropdown_set_selected(s_speed, g_settings.speed);
  lv_dropdown_set_selected(s_wind, g_settings.wind);
  lv_dropdown_set_selected(s_depth, g_settings.depth);
  lv_dropdown_set_selected(s_distance, g_settings.distance);
  lv_dropdown_set_selected(s_position, g_settings.position);
  lv_slider_set_value(s_wind_damp, g_settings.wind_damping, LV_ANIM_OFF);
  lv_slider_set_value(s_hdg_damp, g_settings.heading_damping, LV_ANIM_OFF);
  lv_slider_set_value(s_backlight, g_settings.backlight, LV_ANIM_OFF);
  if (g_demo) lv_obj_add_state(s_demo, LV_STATE_CHECKED);
  else lv_obj_remove_state(s_demo, LV_STATE_CHECKED);
  showSliderValues();
}

void onSave(lv_event_t *) {
  beep();
  g_settings.speed = lv_dropdown_get_selected(s_speed);
  g_settings.wind = lv_dropdown_get_selected(s_wind);
  g_settings.depth = lv_dropdown_get_selected(s_depth);
  g_settings.distance = lv_dropdown_get_selected(s_distance);
  g_settings.position = lv_dropdown_get_selected(s_position);
  g_settings.wind_damping = lv_slider_get_value(s_wind_damp);
  g_settings.heading_damping = lv_slider_get_value(s_hdg_damp);
  g_settings.backlight = lv_slider_get_value(s_backlight);
  settingsSave();
  settingsApply();
  lv_label_set_text(s_status, "Enregistré");
}

void onCancel(lv_event_t *) {
  beep();
  loadWidgets();
  settingsApply();  // restores the saved backlight after a live preview
  lv_label_set_text(s_status, "Restauré");
}

}  // namespace

void settingsBuild(lv_obj_t *tile) {
  lv_obj_t *left = makePanel(tile);
  lv_obj_set_size(left, 484, 512);
  lv_obj_align(left, LV_ALIGN_LEFT_MID, 16, 0);
  lv_obj_set_flex_flow(left, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(left, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_all(left, 16, 0);

  s_speed = dropdown(left, "Vitesse", "Nœuds\nm/s\nkm/h");
  s_wind = dropdown(left, "Vent", "Nœuds\nm/s\nkm/h\nBeaufort");
  s_depth = dropdown(left, "Profondeur", "Mètres\nPieds");
  s_distance = dropdown(left, "Distance", "Milles marins\nKilomètres\nMilles terr.");
  s_position = dropdown(left, "Position", "DD MM.mm'\nDD.dddd\nDD MM' SS\"");
  lv_obj_t *diag = lv_obj_create(left);  // "Diagnostic" title above the two links
  lv_obj_remove_style_all(diag);
  lv_obj_set_size(diag, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(diag, LV_FLEX_FLOW_ROW_WRAP);
  lv_obj_set_flex_align(diag, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(diag, 10, 0);
  lv_obj_t *diag_title = lv_label_create(diag);
  lv_obj_add_style(diag_title, &st_title, 0);
  lv_obj_set_width(diag_title, LV_PCT(100));
  lv_label_set_text(diag_title, "Bus et r\xC3\xA9seau");
  debugLink(diag, "NMEA2000", DebugPage::kN2k);
  debugLink(diag, "B&G Network", DebugPage::kBgNet);
  lv_obj_t *net = debugLink(diag, "R\xC3\xA9seau et alertes", DebugPage::kNet);
  lv_obj_set_width(net, LV_PCT(100));

  lv_obj_t *right = makePanel(tile);
  lv_obj_set_size(right, 484, 512);
  lv_obj_align(right, LV_ALIGN_RIGHT_MID, -16, 0);
  lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(right, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_all(right, 16, 0);

  s_wind_damp = slider(right, "Amortissement vent", 0, 100, &s_wind_damp_lbl, onSlider);
  s_hdg_damp = slider(right, "Amortissement cap", 0, 100, &s_hdg_damp_lbl, onSlider);
  s_backlight = slider(right, "Rétroéclairage", 50, 255, &s_backlight_lbl, onBacklight);


  s_demo = lv_checkbox_create(right);  // immediate and saved at once, outside OK / Cancel
  lv_checkbox_set_text(s_demo, "Mode démo");
  lv_obj_add_style(s_demo, &st_title, 0);
  lv_obj_add_event_cb(s_demo, onDemo, LV_EVENT_VALUE_CHANGED, nullptr);

  lv_obj_t *buttons = lv_obj_create(right);
  lv_obj_remove_style_all(buttons);
  lv_obj_set_size(buttons, LV_PCT(100), 70);
  lv_obj_set_flex_flow(buttons, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(buttons, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(buttons, 12, 0);
  s_status = lv_label_create(buttons);
  lv_obj_add_style(s_status, &st_title, 0);
  lv_obj_set_flex_grow(s_status, 1);
  lv_label_set_text(s_status, "");
  lv_obj_t *cancel = makeButton(buttons, "Annuler", onCancel, nullptr);
  lv_obj_t *save = makeButton(buttons, "Enregistrer", onSave, nullptr);
  lv_obj_set_size(cancel, 140, 60);
  lv_obj_set_size(save, 180, 60);
  lv_obj_add_state(save, LV_STATE_CHECKED);  // primary action in the accent colour

  loadWidgets();
}

void settingsShow() {
  loadWidgets();
  lv_label_set_text(s_status, "");
}

}  // namespace ui

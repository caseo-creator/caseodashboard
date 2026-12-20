// Network settings view ("Réseau et alertes", below the settings page like the bus debug pages): WiFi state, the
// hotspot name and password typed on the screen keyboard (or the name picked from a scan), test alert, and the
// address of the web page where the Pushover and healthchecks.io keys are pasted from a phone.

#include "ui_internal.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

#include <stdio.h>
#include <string.h>
#include "net_link.h"

namespace ui {
namespace {

lv_obj_t *s_state = nullptr, *s_ip = nullptr, *s_rssi = nullptr, *s_po = nullptr, *s_hc = nullptr, *s_last = nullptr;
lv_obj_t *s_ram = nullptr;
lv_obj_t *s_ssid = nullptr, *s_pass = nullptr, *s_kb = nullptr, *s_found = nullptr, *s_scan_btn = nullptr;
lv_obj_t *s_hint = nullptr;
bool s_scanning = false;
char s_found_list[12][33];

void onFocus(lv_event_t *e) { lv_keyboard_set_textarea(s_kb, static_cast<lv_obj_t *>(lv_event_get_target(e))); }

void onScan(lv_event_t *) {
  beep();
  Net_StartScan();
  s_scanning = true;
  setText(lv_obj_get_child(s_scan_btn, 0), "\xE2\x80\xA6");
}

void onFound(lv_event_t *) {
  const uint32_t i = lv_dropdown_get_selected(s_found);
  if (i < 12 && s_found_list[i][0] != '\0') lv_textarea_set_text(s_ssid, s_found_list[i]);
}

void onConnect(lv_event_t *) {
  beep();
  Net_SetWifi(lv_textarea_get_text(s_ssid), lv_textarea_get_text(s_pass));
  lv_textarea_set_text(s_pass, "");
}

void onTest(lv_event_t *) {
  beep();
  Net_Test();
}

lv_obj_t *field(lv_obj_t *parent, const char *placeholder, bool password) {
  lv_obj_t *ta = lv_textarea_create(parent);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_placeholder_text(ta, placeholder);
  lv_textarea_set_password_mode(ta, password);
  lv_obj_set_style_text_font(ta, &ui_f26, 0);
  lv_obj_add_event_cb(ta, onFocus, LV_EVENT_FOCUSED, nullptr);
  lv_obj_add_event_cb(ta, onFocus, LV_EVENT_CLICKED, nullptr);
  return ta;
}

}  // namespace

void netBuild(lv_obj_t *tile) {
  lv_obj_t *left = debugLeftPanel(tile, "R\xC3\xA9seau");
  s_state = debugInfo(left, "WiFi");
  s_ip = debugInfo(left, "Adresse");
  s_rssi = debugInfo(left, "Signal");
  s_po = debugInfo(left, "Pushover");
  s_hc = debugInfo(left, "Sentinelle");
  s_ram = debugInfo(left, "RAM");  // internal RAM, free now / lowest since start-up: WiFi and TLS need ~40 KB
  s_last = lv_label_create(left);
  lv_obj_add_style(s_last, &st_title, 0);
  lv_obj_set_style_text_font(s_last, &ui_f22, 0);
  lv_obj_set_width(s_last, LV_PCT(100));
  lv_label_set_text(s_last, "");
  lv_obj_t *test = makeButton(debugButtons(left), "Alerte test", onTest, nullptr);
  lv_obj_set_size(test, LV_PCT(100), 56);

  const int32_t w = 1024 - 16 - kDebugLeftW - 12 - 16;
  lv_obj_t *right = makePanel(tile);
  lv_obj_set_size(right, w, 516);
  lv_obj_align(right, LV_ALIGN_RIGHT_MID, -16, 0);
  lv_obj_set_flex_flow(right, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(right, 14, 0);
  lv_obj_set_style_pad_row(right, 8, 0);

  lv_obj_t *r1 = lv_obj_create(right);
  lv_obj_remove_style_all(r1);
  lv_obj_set_size(r1, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r1, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r1, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(r1, 8, 0);
  s_ssid = field(r1, "Nom du WiFi (hotspot)", false);
  lv_obj_set_flex_grow(s_ssid, 1);
  s_found = lv_dropdown_create(r1);
  lv_obj_add_style(s_found, &st_btn, 0);
  lv_obj_set_width(s_found, 56);
  lv_dropdown_set_text(s_found, "");
  lv_dropdown_set_options(s_found, "");
  lv_obj_t *list = lv_dropdown_get_list(s_found);
  lv_obj_add_style(list, &st_btn, 0);
  lv_obj_set_style_text_font(list, &ui_f26, 0);
  lv_obj_set_width(list, 420);
  lv_obj_add_event_cb(s_found, onFound, LV_EVENT_VALUE_CHANGED, nullptr);
  s_scan_btn = makeButton(r1, "Rechercher", onScan, nullptr);
  lv_obj_set_size(s_scan_btn, 176, 52);

  lv_obj_t *r2 = lv_obj_create(right);
  lv_obj_remove_style_all(r2);
  lv_obj_set_size(r2, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(r2, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(r2, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(r2, 8, 0);
  s_pass = field(r2, "Mot de passe", true);
  lv_obj_set_flex_grow(s_pass, 1);
  lv_obj_t *connect = makeButton(r2, "Connecter", onConnect, nullptr);
  lv_obj_set_size(connect, 176, 52);
  lv_obj_add_state(connect, LV_STATE_CHECKED);

  s_hint = lv_label_create(right);
  lv_obj_add_style(s_hint, &st_title, 0);
  lv_obj_set_style_text_font(s_hint, &ui_f22, 0);
  lv_obj_set_width(s_hint, LV_PCT(100));
  lv_label_set_text(s_hint, "");

  s_kb = lv_keyboard_create(right);
  lv_obj_set_size(s_kb, LV_PCT(100), 250);
  lv_obj_set_flex_grow(s_kb, 1);
  lv_obj_set_style_text_font(s_kb, &ui_f22, 0);
  lv_keyboard_set_textarea(s_kb, s_ssid);
}

void netShow() {
  NetStatus ns;
  Net_GetStatus(&ns);
  lv_textarea_set_text(s_ssid, ns.ssid);
  lv_textarea_set_text(s_pass, "");
}

void netRefresh() {
  NetStatus ns;
  Net_GetStatus(&ns);
  const Palette &pal = palette();
  static const char *const kState[] = {"arr\xC3\xAAt\xC3\xA9", "non configur\xC3\xA9", "connexion\xE2\x80\xA6",
                                       "connect\xC3\xA9"};
  setText(s_state, kState[ns.state]);
  lv_obj_set_style_text_color(s_state, lv_color_hex(ns.state == kNetConnected ? pal.stbd : pal.text), 0);
  setText(s_ip, ns.ip[0] ? ns.ip : "---");
  char buf[160];
  if (ns.rssi != 0) snprintf(buf, sizeof(buf), "%d dBm", ns.rssi);
  else strcpy(buf, "---");
  setText(s_rssi, buf);
  setText(s_po, ns.pushover_cfg ? "configur\xC3\xA9" : "\xC3\xA0 configurer");
  setText(s_hc, ns.sentinel_cfg ? (ns.sentinel_on ? "active" : "configur\xC3\xA9" "e") : "\xC3\xA0 configurer");
  setText(s_last, ns.last);
#ifdef ESP_PLATFORM
  snprintf(buf, sizeof(buf), "%u Ko (min %u)", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024));
#else
  strcpy(buf, "58 Ko (min 41)");
#endif
  setText(s_ram, buf);

  if (ns.ip[0]) {
    snprintf(buf, sizeof(buf), "Cl\xC3\xA9s Pushover et healthchecks.io : http://%s/\ndepuis un t\xC3\xA9l\xC3\xA9phone "
             "sur ce WiFi.", ns.ip);
  } else {
    strcpy(buf, "Une fois connect\xC3\xA9, l'adresse de la page des cl\xC3\xA9s s'affiche ici.");
  }
  setText(s_hint, buf);

  if (s_scanning) {
    const int n = Net_ScanResults(s_found_list, 12);
    if (n >= 0) {
      s_scanning = false;
      setText(lv_obj_get_child(s_scan_btn, 0), "Rechercher");
      static char opts[12 * 34];
      opts[0] = '\0';
      for (int i = 0; i < n; i++) {
        if (i) strcat(opts, "\n");
        strcat(opts, s_found_list[i]);
      }
      if (n == 0) s_found_list[0][0] = '\0';
      lv_dropdown_set_options(s_found, n ? opts : "(aucun)");
      lv_dropdown_set_text(s_found, "");
      if (n) lv_dropdown_open(s_found);
    }
  }
}

}  // namespace ui

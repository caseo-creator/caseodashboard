// B&G Network debug page, opened from the settings page: line settings (baud rate, parity, stop bits, RX / TX
// polarity; applied at once and saved), frame and error counters, the decoded autopilot state, and the lists of the
// source addresses, message types (command byte) and data channels (with their last value) seen on the bus.

#include "ui_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include "bgnet.h"

namespace ui {
namespace {

const uint32_t kBauds[] = {4800, 9600, 11000, 19200, 28800, 38400, 57600, 115200};
constexpr int kBaudCount = sizeof(kBauds) / sizeof(kBauds[0]);
const char *const kBaudOptions = "4800\n9600\n11000\n19200\n28800\n38400\n57600\n115200";

lv_obj_t *s_baud = nullptr, *s_parity = nullptr, *s_stop = nullptr, *s_rx = nullptr, *s_tx = nullptr;
DebugCounter s_frames, s_pilot, s_checksum, s_uart;
DebugList s_sources, s_types, s_channels;
DebugRate s_frame_rate, s_byte_rate;
uint32_t s_last_refresh_ms = 0;
bool s_loading = false;  // widgets being set from the configuration: no VALUE_CHANGED action

void loadConfig() {
  const BgNetConfig c = BgNet_GetConfig();
  int baud = 0;  // nearest listed rate
  for (int i = 1; i < kBaudCount; i++) {
    if (labs((long)kBauds[i] - (long)c.baud) < labs((long)kBauds[baud] - (long)c.baud)) baud = i;
  }
  s_loading = true;
  lv_dropdown_set_selected(s_baud, baud);
  lv_dropdown_set_selected(s_parity, c.parity);
  lv_dropdown_set_selected(s_stop, c.stop_bits == 1 ? 0 : 1);
  lv_dropdown_set_selected(s_rx, c.rx_inverted ? 1 : 0);
  lv_dropdown_set_selected(s_tx, c.tx_inverted ? 1 : 0);
  s_loading = false;
}

void onConfig(lv_event_t *) {
  if (s_loading) return;
  BgNetConfig c;
  c.baud = kBauds[lv_dropdown_get_selected(s_baud)];
  c.parity = (uint8_t)lv_dropdown_get_selected(s_parity);
  c.stop_bits = lv_dropdown_get_selected(s_stop) == 0 ? 1 : 2;
  c.rx_inverted = lv_dropdown_get_selected(s_rx) == 1;
  c.tx_inverted = lv_dropdown_get_selected(s_tx) == 1;
  BgNet_SetConfig(c);  // applied and saved by the main loop, counters cleared
}

void onDefaults(lv_event_t *) {
  beep();
  BgNet_SetConfig(kBgNetDefaultConfig);
  loadConfig();  // BgNet_GetConfig returns the requested settings
}

void onReset(lv_event_t *) {
  beep();
  BgNet_ResetStats();
}

void onBack(lv_event_t *) {
  beep();
  showSettingsPage();
}

}  // namespace

void bgnetBuild(lv_obj_t *tile) {
  lv_obj_t *left = debugLeftPanel(tile, "B&G Network");
  s_baud = debugDropdown(left, "Débit", kBaudOptions);
  s_parity = debugDropdown(left, "Parité", "Aucune\nPaire\nImpaire");
  s_stop = debugDropdown(left, "Stop", "1 bit\n2 bits");
  s_rx = debugDropdown(left, "RX", "Normale\nInversée");
  s_tx = debugDropdown(left, "TX", "Normale\nInversée");
  lv_obj_t *const dropdowns[] = {s_baud, s_parity, s_stop, s_rx, s_tx};
  for (lv_obj_t *dd : dropdowns) {
    lv_obj_add_event_cb(dd, onConfig, LV_EVENT_VALUE_CHANGED, nullptr);
  }
  lv_obj_t *buttons = debugButtons(left);
  lv_obj_set_size(makeButton(buttons, LV_SYMBOL_LEFT " Réglages", onBack, nullptr), LV_PCT(100), 54);
  lv_obj_set_size(makeButton(buttons, "Défaut", onDefaults, nullptr), 142, 54);
  lv_obj_set_size(makeButton(buttons, "RAZ", onReset, nullptr), 142, 54);

  lv_obj_t *right = debugRight(tile);
  s_frames = debugCounter(right, "Trames");
  s_pilot = debugCounter(right, "Pilote");
  s_checksum = debugCounter(right, "Err. somme");
  s_uart = debugCounter(right, "Err. UART");
  {
    const char *h[] = {"Adr", "Nb", "Vu"};
    const int32_t w[] = {28, 56, 50};
    const bool r[] = {false, true, true};
    s_sources = debugList(right, "Émetteurs", 3, h, w, r);
  }
  {
    const char *h[] = {"Cmd", "Nom", "Nb"};
    const int32_t w[] = {36, 48, 36};
    const bool r[] = {false, false, true};
    s_types = debugList(right, "Types", 3, h, w, r);
  }
  {
    const char *h[] = {"Ch", "Nom", "Valeur", "Nb"};
    const int32_t w[] = {26, 80, 78, 44};
    const bool r[] = {false, false, true, true};
    s_channels = debugList(right, "Canaux", 4, h, w, r);
  }
  const int32_t panel_w[] = {184, 156, 286};  // 626 px: the channel list is wider (values)
  const DebugList *lists[] = {&s_sources, &s_types, &s_channels};
  for (int i = 0; i < 3; i++) {
    lv_obj_t *panel = lv_obj_get_parent(lists[i]->box);
    lv_obj_set_flex_grow(panel, 0);
    lv_obj_set_width(panel, panel_w[i]);
  }
  loadConfig();
}

void bgnetShow() {
  loadConfig();
  s_last_refresh_ms = 0;
}

void bgnetRefresh() {
  const uint32_t now = millis();
  if (s_last_refresh_ms != 0 && now - s_last_refresh_ms < 500) return;
  s_last_refresh_ms = now;

  static BgNetStats st;  // ~1.6 kB: not on the LVGL task stack
  BgNet_GetStats(&st);
  s_frame_rate.update(now, st.frames_ok);
  s_byte_rate.update(now, st.bytes);
  BgNetPilot pilot;
  const bool pilot_ok = BgNet_GetPilot(&pilot);

  char buf[48];
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)st.frames_ok);
  setText(s_frames.value, buf);
  snprintf(buf, sizeof(buf), "%.1f /s  %.0f o/s", s_frame_rate.rate, s_byte_rate.rate);
  setText(s_frames.detail, buf);
  if (!pilot_ok) {
    setText(s_pilot.value, "---");
    setText(s_pilot.detail, "");
  } else {
    snprintf(buf, sizeof(buf), "%s%s", pilot.mode == kBgNetPilotAuto ? "AUTO" : "STBY", pilot.engaging ? ".." : "");
    setText(s_pilot.value, buf);
    size_t n = 0;
    if (pilot.alarm != 0) {
      n += snprintf(buf + n, sizeof(buf) - n, "ALARME %u %s", pilot.alarm, pilot.alarm_text);
    } else {
      if (pilot.heading >= 0) n += snprintf(buf + n, sizeof(buf) - n, "HDG %d°  ", pilot.heading);
      if (pilot.locked_heading >= 0) n += snprintf(buf + n, sizeof(buf) - n, "cap %d°  ", pilot.locked_heading);
      snprintf(buf + n, sizeof(buf) - n, "%04X", pilot.status);
    }
    setText(s_pilot.detail, buf);
    if (pilot.alarm != 0) lv_obj_set_style_text_color(s_pilot.detail, lv_color_hex(palette().port), 0);
    else lv_obj_remove_local_style_prop(s_pilot.detail, LV_STYLE_TEXT_COLOR, 0);
  }
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)st.bad_checksum);
  setText(s_checksum.value, buf);
  snprintf(buf, sizeof(buf), "resync %lu", (unsigned long)st.resync_bytes);
  setText(s_checksum.detail, buf);
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)(st.err_parity + st.err_frame + st.err_overflow + st.err_break));
  setText(s_uart.value, buf);
  snprintf(buf, sizeof(buf), "P%lu F%lu O%lu B%lu", (unsigned long)st.err_parity, (unsigned long)st.err_frame,
           (unsigned long)st.err_overflow, (unsigned long)st.err_break);
  setText(s_uart.detail, buf);

  char c0[8], c1[24], c2[16], c3[16];
  const char *cells[] = {c0, c1, c2, c3};
  for (int i = 0; i < st.source_count; i++) {
    const BgNetCounter &c = st.sources[i];
    snprintf(c0, sizeof(c0), "%02X", c.id);
    snprintf(c1, sizeof(c1), "%lu", (unsigned long)c.count);
    debugAge(c2, sizeof(c2), now - c.last_ms);
    debugListRow(s_sources, i, cells);
  }
  debugListEnd(s_sources, st.source_count);
  for (int i = 0; i < st.command_count; i++) {
    const BgNetCounter &c = st.commands[i];
    const char *name = BgNet_CommandName(c.id);
    snprintf(c0, sizeof(c0), "%02X", c.id);
    snprintf(c1, sizeof(c1), "%s", name[0] != '\0' ? name : "?");
    snprintf(c2, sizeof(c2), "%lu", (unsigned long)c.count);
    debugListRow(s_types, i, cells);
  }
  debugListEnd(s_types, st.command_count);
  for (int i = 0; i < st.channel_count; i++) {
    const BgNetCounter &c = st.channels[i];
    snprintf(c0, sizeof(c0), "%02X", c.id);
    snprintf(c1, sizeof(c1), "%s", BgNet_ChannelName(c.id));
    BgNet_FormatValue(c, c2, sizeof(c2));
    snprintf(c3, sizeof(c3), "%lu", (unsigned long)c.count);
    debugListRow(s_channels, i, cells);
  }
  debugListEnd(s_channels, st.channel_count);
}

}  // namespace ui

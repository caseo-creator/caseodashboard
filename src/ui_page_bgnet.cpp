// B&G Network debug page, opened from the settings page: line settings (baud rate, parity, stop bits, RX / TX
// polarity; applied at once and saved), frame and error counters, and the lists of the source addresses, message
// types (command byte) and data channels seen on the bus, with their counters.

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
DebugCounter s_frames, s_bytes, s_checksum, s_uart;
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
  for (lv_obj_t *dd : {s_baud, s_parity, s_stop, s_rx, s_tx}) {
    lv_obj_add_event_cb(dd, onConfig, LV_EVENT_VALUE_CHANGED, nullptr);
  }
  lv_obj_t *buttons = debugButtons(left);
  lv_obj_set_size(makeButton(buttons, LV_SYMBOL_LEFT " Réglages", onBack, nullptr), LV_PCT(100), 54);
  lv_obj_set_size(makeButton(buttons, "Défaut", onDefaults, nullptr), 142, 54);
  lv_obj_set_size(makeButton(buttons, "RAZ", onReset, nullptr), 142, 54);

  lv_obj_t *right = debugRight(tile);
  s_frames = debugCounter(right, "Trames");
  s_bytes = debugCounter(right, "Octets");
  s_checksum = debugCounter(right, "Err. somme");
  s_uart = debugCounter(right, "Err. UART");
  {
    const char *h[] = {"Adr", "Trames", "Vu"};
    const int32_t w[] = {40, 70, 62};
    const bool r[] = {false, true, true};
    s_sources = debugList(right, "Émetteurs", 3, h, w, r);
  }
  {
    const char *h[] = {"Cmd", "Nom", "Nb"};
    const int32_t w[] = {40, 86, 46};
    const bool r[] = {false, false, true};
    s_types = debugList(right, "Types", 3, h, w, r);
    h[0] = "Ch";
    s_channels = debugList(right, "Canaux", 3, h, w, r);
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

  char buf[48];
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)st.frames_ok);
  setText(s_frames.value, buf);
  snprintf(buf, sizeof(buf), "%.1f /s", s_frame_rate.rate);
  setText(s_frames.detail, buf);
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)st.bytes);
  setText(s_bytes.value, buf);
  snprintf(buf, sizeof(buf), "%.0f /s", s_byte_rate.rate);
  setText(s_bytes.detail, buf);
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)st.bad_checksum);
  setText(s_checksum.value, buf);
  snprintf(buf, sizeof(buf), "resync %lu", (unsigned long)st.resync_bytes);
  setText(s_checksum.detail, buf);
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)(st.err_parity + st.err_frame + st.err_overflow + st.err_break));
  setText(s_uart.value, buf);
  snprintf(buf, sizeof(buf), "P%lu F%lu O%lu B%lu", (unsigned long)st.err_parity, (unsigned long)st.err_frame,
           (unsigned long)st.err_overflow, (unsigned long)st.err_break);
  setText(s_uart.detail, buf);

  char c0[8], c1[24], c2[16];
  const char *cells[] = {c0, c1, c2};
  for (int i = 0; i < st.source_count; i++) {
    const BgNetCounter &c = st.sources[i];
    snprintf(c0, sizeof(c0), "%02X", c.id);
    snprintf(c1, sizeof(c1), "%lu", (unsigned long)c.count);
    debugAge(c2, sizeof(c2), now - c.last_ms);
    debugListRow(s_sources, i, cells);
  }
  debugListEnd(s_sources, st.source_count);
  for (int k = 0; k < 2; k++) {
    DebugList &L = k == 0 ? s_types : s_channels;
    const BgNetCounter *items = k == 0 ? st.commands : st.channels;
    const int n = k == 0 ? st.command_count : st.channel_count;
    for (int i = 0; i < n; i++) {
      const char *name = k == 0 ? BgNet_CommandName(items[i].id) : BgNet_ChannelName(items[i].id);
      snprintf(c0, sizeof(c0), "%02X", items[i].id);
      snprintf(c1, sizeof(c1), "%s", name[0] != '\0' ? name : "?");
      snprintf(c2, sizeof(c2), "%lu", (unsigned long)items[i].count);
      debugListRow(L, i, cells);
    }
    debugListEnd(L, n);
  }
}

}  // namespace ui

// NMEA2000 debug page, opened from the settings page: CAN controller state and error counters, this node's address,
// frame and message counters, and the lists of the devices (source address, model) and PGNs seen on the bus, with
// their counters. Also the switch of the experimental B&G Network -> NMEA2000 transmission (off at start-up) with the
// state of each transmitted PGN, and the transmission counters.

#include "ui_internal.h"

#include <stdio.h>
#include "bus_bridge.h"
#include "n2k_stats.h"
#include "n2k_time.h"

namespace ui {
namespace {

lv_obj_t *s_state = nullptr, *s_address = nullptr, *s_errors = nullptr, *s_clock = nullptr;
DebugCounter s_frames, s_messages, s_bus_errors, s_lost, s_sent;
lv_obj_t *s_tx = nullptr, *s_tx_pgn[kBridgePgnCount] = {};
DebugList s_devices, s_pgns;
DebugRate s_frame_rate, s_msg_rate;
uint32_t s_last_refresh_ms = 0;

const char *stateText(uint8_t state, uint32_t tec, uint32_t rec, bool *error) {
  *error = true;
  switch (state) {
    case kN2kCanRunning:
      if (tec >= 128 || rec >= 128) return "Erreur passive";
      *error = false;
      return tec >= 96 || rec >= 96 ? "Actif (alerte)" : "Actif";
    case kN2kCanBusOff: return "Bus off";
    case kN2kCanRecovering: return "Reprise";
    case kN2kCanStopped: return "Arrêté";
    default: return "Pas de pilote";
  }
}

void onTx(lv_event_t *) {
  beep();
  Bridge_SetN2kTx(lv_obj_has_state(s_tx, LV_STATE_CHECKED));
}

// Messages sent, "autre source 35", "pas de donnée"...
void pgnStateText(const BridgePgnStats &p, char *out, size_t cap, bool *error) {
  *error = false;
  switch (p.state) {
    case kBridgeOff: snprintf(out, cap, "arrêt"); break;
    case kBridgeNoData: snprintf(out, cap, "pas de donnée"); break;
    case kBridgeOther: snprintf(out, cap, "autre source %u", p.other); break;  // not sent
    case kBridgeSending: snprintf(out, cap, "%lu", (unsigned long)p.sent); break;
    default:
      snprintf(out, cap, "échec %lu", (unsigned long)p.failed);
      *error = true;
      break;
  }
}

void onReset(lv_event_t *) {
  beep();
  N2kStats_Reset();
}

void onBack(lv_event_t *) {
  beep();
  showSettingsPage();
}

}  // namespace

void n2kDebugBuild(lv_obj_t *tile) {
  lv_obj_t *left = debugLeftPanel(tile, "NMEA2000");
  s_state = debugInfo(left, "État");
  s_address = debugInfo(left, "Adresse");
  lv_label_set_text(debugInfo(left, "Débit"), "250 kbit/s");
  s_errors = debugInfo(left, "TEC / REC");
  s_clock = debugInfo(left, "Heure");
  s_tx = debugSwitch(left, "Émission B&G", onTx);
  static const char *const kPgnTitles[kBridgePgnCount] = {"Barre", "Pilote", "Cap"};
  for (int i = 0; i < kBridgePgnCount; i++) s_tx_pgn[i] = debugInfo(left, kPgnTitles[i]);
  lv_obj_t *buttons = debugButtons(left);
  lv_obj_set_size(makeButton(buttons, LV_SYMBOL_LEFT " Réglages", onBack, nullptr), 180, 54);
  lv_obj_set_size(makeButton(buttons, "RAZ", onReset, nullptr), 104, 54);

  lv_obj_t *right = debugRight(tile);
  s_frames = debugCounter(right, "Trames");
  s_messages = debugCounter(right, "Messages");
  s_bus_errors = debugCounter(right, "Err. bus");
  s_lost = debugCounter(right, "Perdues");
  s_sent = debugCounter(right, "Émis");
  {
    const char *h[] = {"Adr", "Modèle", "Msg", "Vu"};
    const int32_t w[] = {32, 132, 54, 54};
    const bool r[] = {false, false, true, true};
    s_devices = debugList(right, "Appareils", 4, h, w, r);
  }
  {
    const char *h[] = {"PGN", "Nom", "Nb"};
    const int32_t w[] = {66, 146, 62};
    const bool r[] = {false, false, true};
    s_pgns = debugList(right, "PGN", 3, h, w, r);
  }
}

void n2kDebugShow() {
  lv_obj_set_state(s_tx, LV_STATE_CHECKED, Bridge_N2kTxEnabled());
  s_last_refresh_ms = 0;
}

void n2kDebugRefresh() {
  const uint32_t now = millis();
  if (s_last_refresh_ms != 0 && now - s_last_refresh_ms < 500) return;
  s_last_refresh_ms = now;

  static N2kStats st;  // ~2.5 kB: not on the LVGL task stack
  N2kStats_Get(&st);
  s_frame_rate.update(now, st.frames);
  s_msg_rate.update(now, st.messages);

  char buf[48];
  bool error;
  setText(s_state, stateText(st.state, st.tec, st.rec, &error));
  lv_obj_set_style_text_color(s_state, lv_color_hex(error ? palette().port : palette().text), 0);
  snprintf(buf, sizeof(buf), "%u", st.own_address);
  setText(s_address, buf);
  snprintf(buf, sizeof(buf), "%lu / %lu", (unsigned long)st.tec, (unsigned long)st.rec);
  setText(s_errors, buf);
  const uint32_t clock_pgn = N2kTime_SourcePgn();
  if (clock_pgn == 0) snprintf(buf, sizeof(buf), "Aucune");
  else if (clock_pgn == kN2kTimeLocalGnss) snprintf(buf, sizeof(buf), "GNSS interne");
  else snprintf(buf, sizeof(buf), "PGN %lu", (unsigned long)clock_pgn);
  setText(s_clock, buf);

  snprintf(buf, sizeof(buf), "%lu", (unsigned long)st.frames);
  setText(s_frames.value, buf);
  snprintf(buf, sizeof(buf), "%.1f /s", s_frame_rate.rate);
  setText(s_frames.detail, buf);
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)st.messages);
  setText(s_messages.value, buf);
  snprintf(buf, sizeof(buf), "%.1f /s", s_msg_rate.rate);
  setText(s_messages.detail, buf);
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)st.bus_errors);
  setText(s_bus_errors.value, buf);
  snprintf(buf, sizeof(buf), "arb. %lu  TX %lu", (unsigned long)st.arb_lost, (unsigned long)st.tx_failed);
  setText(s_bus_errors.detail, buf);
  snprintf(buf, sizeof(buf), "%lu", (unsigned long)(st.rx_missed + st.rx_overrun));
  setText(s_lost.value, buf);
  snprintf(buf, sizeof(buf), "file %lu  déb. %lu", (unsigned long)st.rx_missed, (unsigned long)st.rx_overrun);
  setText(s_lost.detail, buf);

  // Transmission (B&G Network -> NMEA2000)
  {
    BridgePgnStats tx[kBridgePgnCount];
    Bridge_GetN2kStats(tx);
    uint32_t sent = 0, failed = 0, last = 0;
    for (int i = 0; i < kBridgePgnCount; i++) {
      bool err;
      pgnStateText(tx[i], buf, sizeof(buf), &err);
      setText(s_tx_pgn[i], buf);
      if (err) lv_obj_set_style_text_color(s_tx_pgn[i], lv_color_hex(palette().port), 0);
      else lv_obj_remove_local_style_prop(s_tx_pgn[i], LV_STYLE_TEXT_COLOR, 0);
      sent += tx[i].sent;
      failed += tx[i].failed;
      if (tx[i].last_ms != 0 && (last == 0 || (int32_t)(tx[i].last_ms - last) > 0)) last = tx[i].last_ms;
    }
    snprintf(buf, sizeof(buf), "%lu", (unsigned long)sent);
    setText(s_sent.value, buf);
    size_t n = snprintf(buf, sizeof(buf), "éch. %lu", (unsigned long)failed);
    if (last != 0) {
      char age[16];
      debugAge(age, sizeof(age), now - last);
      snprintf(buf + n, sizeof(buf) - n, "  %s", age);
    }
    setText(s_sent.detail, buf);
  }

  char c0[12], c1[24], c2[16], c3[16];
  {
    const char *cells[] = {c0, c1, c2, c3};
    for (int i = 0; i < st.source_count; i++) {
      const N2kSourceCounter &s = st.sources[i];
      snprintf(c0, sizeof(c0), "%u", s.address);
      snprintf(c1, sizeof(c1), "%s", s.model[0] != '\0' ? s.model : "?");
      snprintf(c2, sizeof(c2), "%lu", (unsigned long)s.count);
      debugAge(c3, sizeof(c3), now - s.last_ms);
      debugListRow(s_devices, i, cells);
    }
    debugListEnd(s_devices, st.source_count);
  }
  {
    const char *cells[] = {c0, c1, c2};
    for (int i = 0; i < st.pgn_count; i++) {
      const N2kPgnCounter &p = st.pgns[i];
      const char *name = N2kStats_PgnName(p.pgn);
      snprintf(c0, sizeof(c0), "%lu", (unsigned long)p.pgn);
      snprintf(c1, sizeof(c1), "%s", name[0] != '\0' ? name : "?");
      snprintf(c2, sizeof(c2), "%lu", (unsigned long)p.count);
      debugListRow(s_pgns, i, cells);
    }
    debugListEnd(s_pgns, st.pgn_count);
  }
}

}  // namespace ui

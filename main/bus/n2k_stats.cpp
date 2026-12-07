#include "n2k_stats.h"

#include <atomic>

#include <stdint.h>
#include <stdio.h>

#include "sys_time.h"
#include <NMEA2000.h>
#include <N2kDeviceList.h>
#include <NMEA2000_esp32_twai.h>
#include <string.h>
#include "driver/twai.h"
#include "freertos/FreeRTOS.h"

namespace {

portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
tNMEA2000 *g_bus = nullptr;
tN2kDeviceList *g_devices = nullptr;

std::atomic<uint32_t> g_frames{0};
uint32_t g_messages = 0;
N2kSourceCounter g_sources[kN2kMaxSources];
N2kPgnCounter g_pgns[kN2kMaxPgns];
uint8_t g_pgn_source[kN2kMaxPgns];  // last source of each g_pgns entry
int g_source_count = 0, g_pgn_count = 0;
volatile bool g_reset_pending = false;
bool g_names_dirty = false;

// Raw CAN frames (called by the TWAI driver wrapper for every received frame).
class FrameCounter : public TwaiBusListener {
 public:
  void onTwaiFrameReceived(unsigned long, unsigned char, const unsigned char *) override { g_frames++; }
  void onTwaiFrameTransmit(unsigned long, unsigned char, const unsigned char *) override {}
};

N2kSourceCounter *findSource(uint8_t address, bool create) {
  int i = 0;
  while (i < g_source_count && g_sources[i].address < address) i++;
  if (i < g_source_count && g_sources[i].address == address) return &g_sources[i];
  if (!create || g_source_count == kN2kMaxSources) return nullptr;
  memmove(g_sources + i + 1, g_sources + i, (g_source_count - i) * sizeof(g_sources[0]));
  g_sources[i] = {};
  g_sources[i].address = address;
  g_source_count++;
  g_names_dirty = true;  // a new source: look up its name
  return &g_sources[i];
}

void bumpPgn(uint32_t pgn, uint8_t source, uint32_t now) {
  int i = 0;
  while (i < g_pgn_count && g_pgns[i].pgn < pgn) i++;
  if (i == g_pgn_count || g_pgns[i].pgn != pgn) {
    if (g_pgn_count == kN2kMaxPgns) return;
    memmove(g_pgns + i + 1, g_pgns + i, (g_pgn_count - i) * sizeof(g_pgns[0]));
    memmove(g_pgn_source + i + 1, g_pgn_source + i, (g_pgn_count - i) * sizeof(g_pgn_source[0]));
    g_pgns[i] = {pgn, 0, 0};
    g_pgn_count++;
  }
  g_pgns[i].count++;
  g_pgns[i].last_ms = now;
  g_pgn_source[i] = source;
}

// Every complete message (called from NMEA2000.ParseMessages() in the main loop).
class MsgCounter : public tNMEA2000::tMsgHandler {
 public:
  MsgCounter() : tNMEA2000::tMsgHandler(0, nullptr) {}

 protected:
  void HandleMsg(const tN2kMsg &msg) override {
    const uint32_t now = millis();
    portENTER_CRITICAL(&g_mux);
    g_messages++;
    if (N2kSourceCounter *s = findSource(msg.Source, true)) {
      s->count++;
      s->last_ms = now;
    }
    bumpPgn(msg.PGN, msg.Source, now);
    portEXIT_CRITICAL(&g_mux);
  }
};

FrameCounter g_frame_counter;
MsgCounter g_msg_counter;

// Model IDs from the device list (it requests the product information of every new address).
void copyNames() {
  if (g_devices == nullptr) return;
  if (!g_devices->ReadResetIsListUpdated() && !g_names_dirty) return;
  g_names_dirty = false;
  uint8_t addresses[kN2kMaxSources];
  portENTER_CRITICAL(&g_mux);
  const int n = g_source_count;
  for (int i = 0; i < n; i++) addresses[i] = g_sources[i].address;
  portEXIT_CRITICAL(&g_mux);
  for (int i = 0; i < n; i++) {
    const tNMEA2000::tDevice *d = g_devices->FindDeviceBySource(addresses[i]);
    const char *model = d != nullptr ? d->GetModelID() : nullptr;
    if (model == nullptr || model[0] == '\0') continue;
    portENTER_CRITICAL(&g_mux);
    if (N2kSourceCounter *s = findSource(addresses[i], false)) {
      strncpy(s->model, model, sizeof(s->model) - 1);
      s->model[sizeof(s->model) - 1] = '\0';
    }
    portEXIT_CRITICAL(&g_mux);
  }
}

}  // namespace

void N2kStats_Attach(NMEA2000_esp32_twai &bus) {
  g_bus = &bus;
  bus.addBusListener(&g_frame_counter);
  bus.AttachMsgHandler(&g_msg_counter);
  g_devices = new tN2kDeviceList(&bus);
}

void N2kStats_Loop() {
  if (g_reset_pending) {
    g_reset_pending = false;
    portENTER_CRITICAL(&g_mux);
    g_frames = 0;
    g_messages = 0;
    g_source_count = g_pgn_count = 0;
    portEXIT_CRITICAL(&g_mux);
  }
  copyNames();
}

void N2kStats_Reset() { g_reset_pending = true; }

void N2kStats_Get(N2kStats *out) {
  twai_status_info_t st;
  if (twai_get_status_info(&st) == ESP_OK) {
    switch (st.state) {
      case TWAI_STATE_RUNNING: out->state = kN2kCanRunning; break;
      case TWAI_STATE_BUS_OFF: out->state = kN2kCanBusOff; break;
      case TWAI_STATE_RECOVERING: out->state = kN2kCanRecovering; break;
      default: out->state = kN2kCanStopped; break;
    }
    out->tec = st.tx_error_counter;
    out->rec = st.rx_error_counter;
    out->bus_errors = st.bus_error_count;
    out->arb_lost = st.arb_lost_count;
    out->tx_failed = st.tx_failed_count;
    out->rx_missed = st.rx_missed_count;
    out->rx_overrun = st.rx_overrun_count;
  } else {
    out->state = kN2kCanNoDriver;
    out->tec = out->rec = out->bus_errors = out->arb_lost = out->tx_failed = out->rx_missed = out->rx_overrun = 0;
  }
  out->own_address = g_bus != nullptr ? g_bus->GetN2kSource() : 0;
  portENTER_CRITICAL(&g_mux);
  out->frames = g_frames;
  out->messages = g_messages;
  out->source_count = g_source_count;
  out->pgn_count = g_pgn_count;
  memcpy(out->sources, g_sources, g_source_count * sizeof(g_sources[0]));
  memcpy(out->pgns, g_pgns, g_pgn_count * sizeof(g_pgns[0]));
  portEXIT_CRITICAL(&g_mux);
}

int N2kStats_PgnSource(uint32_t pgn, uint32_t within_ms) {
  const uint32_t now = millis();
  int source = -1;
  portENTER_CRITICAL(&g_mux);
  for (int i = 0; i < g_pgn_count; i++) {
    if (g_pgns[i].pgn == pgn) {
      if (now - g_pgns[i].last_ms < within_ms) source = g_pgn_source[i];
      break;
    }
  }
  portEXIT_CRITICAL(&g_mux);
  return source;
}

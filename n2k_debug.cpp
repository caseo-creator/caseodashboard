#include "n2k_debug.h"

#include <Arduino.h>
#include "driver/twai.h"
#include "lcd7b_board.h"

namespace {

volatile uint32_t g_frames = 0;        // raw CAN frames read from the controller
volatile uint32_t g_msgs = 0;          // complete NMEA2000 messages (after fast-packet reassembly)
volatile uint32_t g_err_alerts = 0;
uint32_t g_frames_printed_this_s = 0;
uint32_t g_frames_suppressed = 0;
uint32_t g_print_window_ms = 0;
uint32_t g_last_report_ms = 0;
uint32_t g_last_frames = 0;
uint32_t g_last_msgs = 0;

const char *stateName(twai_state_t s) {
  switch (s) {
    case TWAI_STATE_STOPPED:    return "STOPPED";
    case TWAI_STATE_RUNNING:    return "RUNNING";
    case TWAI_STATE_BUS_OFF:    return "BUS_OFF";
    case TWAI_STATE_RECOVERING: return "RECOVERING";
    default:                    return "?";
  }
}

bool printStatus(const char *prefix) {
  twai_status_info_t st;
  if (twai_get_status_info(&st) != ESP_OK) {
    Serial.printf("%s TWAI driver not installed\n", prefix);
    return false;
  }
  Serial.printf("%s state=%s rxQ=%lu txQ=%lu TEC=%lu REC=%lu txFail=%lu rxMiss=%lu rxOvr=%lu arbLost=%lu busErr=%lu\n",
                prefix, stateName(st.state), (unsigned long)st.msgs_to_rx, (unsigned long)st.msgs_to_tx,
                (unsigned long)st.tx_error_counter, (unsigned long)st.rx_error_counter,
                (unsigned long)st.tx_failed_count, (unsigned long)st.rx_missed_count,
                (unsigned long)st.rx_overrun_count, (unsigned long)st.arb_lost_count,
                (unsigned long)st.bus_error_count);
  return true;
}

class FrameListener : public TwaiBusListener {
 public:
  void onTwaiFrameReceived(unsigned long id, unsigned char len, const unsigned char *buf) override {
    g_frames++;
#if N2K_DEBUG_PRINT_FRAMES
    const uint32_t now = millis();
    if (now - g_print_window_ms >= 1000) {
      g_print_window_ms = now;
      g_frames_printed_this_s = 0;
    }
    if (g_frames_printed_this_s >= N2K_DEBUG_MAX_FRAMES_PER_S) {
      g_frames_suppressed++;
      return;
    }
    g_frames_printed_this_s++;
    // 29-bit id: priority(3) | DP+PF+PS (PGN) | source(8)
    const unsigned long src = id & 0xFF;
    const unsigned long pf = (id >> 16) & 0xFF;
    unsigned long pgn = (id >> 8) & 0x3FFFF;
    if (pf < 240) pgn &= 0x3FF00;  // PDU1: PS is the destination, not part of the PGN
    char line[96];
    int n = snprintf(line, sizeof(line), "[CAN RX] id=%08lX pgn=%6lu src=%3lu len=%u :", id, pgn, src, len);
    for (unsigned i = 0; i < len && i < 8 && n < (int)sizeof(line) - 4; i++) {
      n += snprintf(line + n, sizeof(line) - n, " %02X", buf[i]);
    }
    Serial.println(line);
#endif
  }
  void onTwaiFrameTransmit(unsigned long, unsigned char, const unsigned char *) override {}
};

class AlertListener : public TwaiBusAlertListener {
 public:
  void onAlert(uint32_t alerts, bool isError) override {
    if (!isError) return;  // RX_DATA / TX_SUCCESS fire on every frame
    g_err_alerts++;
    Serial.printf("[CAN ALERT] 0x%08lX%s%s%s\n", (unsigned long)alerts,
                  (alerts & TWAI_ALERT_ABOVE_ERR_WARN) ? " ERR_WARN" : "",
                  (alerts & TWAI_ALERT_ERR_PASS) ? " ERR_PASSIVE" : "",
                  (alerts & TWAI_ALERT_BUS_OFF) ? " BUS_OFF" : "");
  }
};

class MsgCounter : public tNMEA2000::tMsgHandler {
 public:
  MsgCounter() : tNMEA2000::tMsgHandler(0, nullptr) {}
 protected:
  void HandleMsg(const tN2kMsg &) override { g_msgs++; }
};

FrameListener g_frame_listener;
AlertListener g_alert_listener;
MsgCounter g_msg_counter;

}  // namespace

void N2kDebug_Attach(NMEA2000_esp32_twai &bus) {
  Serial.printf("[N2K] CAN TX=GPIO%d RX=GPIO%d, 250 kbit/s\n", (int)Lcd7bBoard::kCanTx, (int)Lcd7bBoard::kCanRx);
  if (!bus.addBusListener(&g_frame_listener)) {
    Serial.println("[N2K] addBusListener failed (too many listeners)");
  }
  bus.setBusEventListener(&g_alert_listener);
  bus.AttachMsgHandler(&g_msg_counter);
}

void N2kDebug_AfterOpen() {
  printStatus("[N2K] after Open():");
  g_last_report_ms = millis();
}

void N2kDebug_Loop(tNMEA2000 &bus) {
  const uint32_t now = millis();
  const uint32_t dt = now - g_last_report_ms;
  if (dt < N2K_DEBUG_REPORT_MS) return;
  g_last_report_ms = now;

  const uint32_t frames = g_frames;
  const uint32_t msgs = g_msgs;
  const float fps = (frames - g_last_frames) * 1000.0f / dt;
  const float mps = (msgs - g_last_msgs) * 1000.0f / dt;
  g_last_frames = frames;
  g_last_msgs = msgs;

  Serial.printf("[N2K] frames=%lu (%.1f/s) msgs=%lu (%.1f/s) errAlerts=%lu printSuppressed=%lu myAddr=%u\n",
                (unsigned long)frames, fps, (unsigned long)msgs, mps, (unsigned long)g_err_alerts,
                (unsigned long)g_frames_suppressed, bus.GetN2kSource());
  printStatus("[TWAI]");

  if (frames == 0) {
    twai_status_info_t st;
    if (twai_get_status_info(&st) == ESP_OK && st.tx_error_counter >= 128 && st.bus_error_count > 0) {
      Serial.println("[N2K] transmitting but nobody acknowledges (TEC=128, busErr rising): the CAN path works, "
                     "this node is alone on the bus. Connect another powered NMEA2000 device.");
    } else {
      Serial.println("[N2K] no frame received yet: check 12V on the bus (pin 2/3), CAN H=pin 4, CAN L=pin 5, "
                     "common ground");
    }
  }
}

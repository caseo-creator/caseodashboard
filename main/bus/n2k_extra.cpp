#include "n2k_extra.h"

#include <stdint.h>
#include <stdio.h>

#include "sys_time.h"
#include <NMEA2000.h>
#include <N2kMessages.h>
#include "driver/twai.h"

namespace {

constexpr uint32_t kLinkTimeoutMs = 2000;
constexpr uint32_t kTempTimeoutMs = 10000;

volatile uint32_t g_last_msg_ms = 0;
volatile bool g_any_msg = false;
volatile float g_sea_temp = 0;
volatile uint32_t g_sea_temp_ms = 0;
volatile bool g_sea_temp_ok = false;

void setSeaTemp(double kelvin) {
  if (N2kIsNA(kelvin) || kelvin < 250 || kelvin > 330) return;
  g_sea_temp = (float)KelvinToC(kelvin);
  g_sea_temp_ms = millis();
  g_sea_temp_ok = true;
}

class ExtraHandler : public tNMEA2000::tMsgHandler {
 public:
  ExtraHandler() : tNMEA2000::tMsgHandler(0, nullptr) {}  // PGN 0: every message

 protected:
  void HandleMsg(const tN2kMsg &msg) override {
    g_last_msg_ms = millis();
    g_any_msg = true;
    unsigned char sid, instance;
    tN2kTempSource source;
    double t, t2, t3;
    switch (msg.PGN) {
      case 130310L:
        if (ParseN2kPGN130310(msg, sid, t, t2, t3)) setSeaTemp(t);
        break;
      case 130311L: {
        tN2kHumiditySource hs;
        double hum, pressure;
        if (ParseN2kPGN130311(msg, sid, source, t, hs, hum, pressure) && source == N2kts_SeaTemperature) setSeaTemp(t);
        break;
      }
      case 130312L:
        if (ParseN2kPGN130312(msg, sid, instance, source, t, t2) && source == N2kts_SeaTemperature) setSeaTemp(t);
        break;
      case 130316L:
        if (ParseN2kPGN130316(msg, sid, instance, source, t, t2) && source == N2kts_SeaTemperature) setSeaTemp(t);
        break;
      default:
        break;
    }
  }
};

ExtraHandler g_handler;

}  // namespace

void N2kExtra_Attach(tNMEA2000 &bus) { bus.AttachMsgHandler(&g_handler); }

LinkState N2kExtra_Link() {
  twai_status_info_t st;
  if (twai_get_status_info(&st) != ESP_OK) return LinkState::Error;  // driver not running
  if (st.state != TWAI_STATE_RUNNING || st.tx_error_counter >= 128 || st.rx_error_counter >= 128) {
    return LinkState::Error;
  }
  if (g_any_msg && millis() - g_last_msg_ms < kLinkTimeoutMs) return LinkState::Ok;
  return LinkState::Idle;
}

bool N2kExtra_SeaTemp(float *celsius) {
  if (!g_sea_temp_ok || millis() - g_sea_temp_ms > kTempTimeoutMs) return false;
  *celsius = g_sea_temp;
  return true;
}

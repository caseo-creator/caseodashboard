#include <Arduino.h>
#include "n2k_data.h"
#include <time.h>
#include "n2k_time.h"
#include "n2k_extra.h"
#include "bgnet.h"
#include "n2k_stats.h"
#include <string.h>
LinkState N2kExtra_Link() { return LinkState::Error; }  // alone on the PC: shows the red LED
bool N2kExtra_SeaTemp(float *) { return false; }
int BgNet_Link() { return 1; }  // receiving (green); N2K above shows the error state
static BgNetConfig g_bg_cfg = kBgNetDefaultConfig;
BgNetConfig BgNet_GetConfig() { return g_bg_cfg; }
void BgNet_SetConfig(const BgNetConfig &c) { g_bg_cfg = c; }
void BgNet_ResetStats() {}
extern uint32_t g_host_ms;
void BgNet_GetStats(BgNetStats *s) {  // plausible bus: wind, depth and speed sensors plus a display
  *s = {};
  const uint32_t f = g_host_ms / 50;
  s->frames_ok = f; s->bytes = f * 14; s->resync_bytes = 37; s->bad_checksum = 2; s->err_parity = 1;
  const uint8_t src[] = {0x01, 0x05, 0x10, 0x16, 0x20};
  for (uint8_t a : src) s->sources[s->source_count++] = {a, f / 5, g_host_ms - 120u * a};
  const uint8_t cmd[] = {0x01, 0x0C, 0x68, 0x6A};
  for (uint8_t c : cmd) s->commands[s->command_count++] = {c, c == 1 ? f * 3 / 4 : f / 12, g_host_ms};
  const uint8_t ch[] = {0x41, 0x49, 0x4D, 0x51, 0x55, 0x59, 0xC1, 0xCD, 0xCF, 0xDC};
  for (uint8_t c : ch) s->channels[s->channel_count++] = {c, f / 4, g_host_ms};
}
#include "lvgl_arduino_lcd7b.h"
HostSerial Serial;
uint32_t g_host_ms = 0;
uint32_t millis() { return g_host_ms; }
extern "C" void lvgl_port_panel_restart(void) {}
void N2kTime_Attach(tNMEA2000 &) {}
bool N2kTime_IsSet() { return false; }
bool N2kTime_Local(struct tm *) { return false; }
namespace N2K {
float A_HDG = 0.2f, A_WIND = 0.2f;
float hdgMagSmoothed() { return 0; } float cogSmoothed() { return 0; } float sogSmoothed() { return 0; }
float stwSmoothed() { return 0; } float awsSmoothed() { return 0; } float awaSmoothed() { return 0; }
float twsSmoothed() { return 0; } float twaSmoothed() { return 0; } float rdrSmoothed() { return 0; }
float dtwNmSmoothed() { return 0; } float btwSmoothed() { return 0; } float xtcNmSmoothed() { return 0; }
int16_t etwDays() { return -1; } int8_t etwHours() { return -1; } int8_t etwMinutes() { return -1; }
float depth() { return 0; } double latitude() { return 0; } double longitude() { return 0; }
bool hasFreshHDG() { return false; } bool hasFreshCOG() { return false; } bool hasFreshSOG() { return false; }
bool hasFreshSTW() { return false; } bool hasFreshAWS() { return false; } bool hasFreshAWA() { return false; }
bool hasFreshTWS() { return false; } bool hasFreshTWA() { return false; } bool hasFreshDepth() { return false; }
bool hasFreshLatitude() { return false; } bool hasFreshLongitude() { return false; } bool hasFreshRDR() { return false; }
bool hasFreshDTW() { return false; } bool hasFreshBTW() { return false; } bool hasFreshXTC() { return false; }
bool hasFreshETW() { return false; }
}
void N2kStats_Reset() {}
void N2kStats_Get(N2kStats *s) {  // plausible bus: GNSS, wind, depth / speed, a display, the gateway
  memset(s, 0, sizeof(*s));
  s->state = kN2kCanRunning;
  s->own_address = 51;
  const uint32_t m = g_host_ms / 40;
  s->frames = m * 3; s->messages = m; s->bus_errors = 3; s->arb_lost = 1;
  struct { uint8_t a; const char *model; } dev[] = {{2, "GPS 160"}, {10, "WS320"}, {17, "DST810"}, {35, "Triton2"},
                                                     {44, "NMEA 0183 GW"}};
  for (auto &d : dev) {
    N2kSourceCounter &c = s->sources[s->source_count++];
    c.address = d.a; c.count = m / 5; c.last_ms = g_host_ms - 37u * d.a;
    strncpy(c.model, d.model, sizeof(c.model) - 1);
  }
  const uint32_t pgn[] = {59904, 60928, 126992, 126996, 127250, 128259, 128267, 129025, 129026, 129029, 129283,
                          129540, 130306, 130310, 130312, 65311};
  for (uint32_t p : pgn) s->pgns[s->pgn_count++] = {p, m / 10, g_host_ms};
}

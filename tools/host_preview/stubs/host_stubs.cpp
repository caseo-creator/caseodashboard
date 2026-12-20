#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include "sys_time.h"
#include "n2k_data.h"
#include <time.h>
#include "n2k_time.h"
#include "n2k_extra.h"
#include "bgnet.h"
#include "bus_bridge.h"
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
void BgNet_GetStats(BgNetStats *s) {  // the traces of the real bus: an ACP2 pilot computer (0x12) and a controller
  *s = {};
  const uint32_t f = g_host_ms / 300;
  s->frames_ok = f; s->bytes = f * 21; s->resync_bytes = 1446; s->err_parity = 348;
  s->sources[s->source_count++] = {0x12, f, g_host_ms - 120};
  s->commands[s->command_count++] = {0x01, f - 2, g_host_ms - 120};
  s->commands[s->command_count++] = {0xFD, 2, g_host_ms - 41000, 0, 1, {0x08}};
  const struct { uint8_t ch, fmt, len, d[6]; } rec[] = {
      {0x07, 0x0F, 0, {}}, {0x0B, 0x01, 2, {0x00, 0x0A}},
      {0x49, 0x08, 2, {0x00, 0x1B}}, {0x4A, 0x08, 2, {0x12, 0xD7}}, {0xA6, 0x08, 2, {0x00, 0x1B}},
      {0xA7, 0x08, 2, {0x00, 0x1A}}, {0xB5, 0x08, 2, {0x15, 0x01}}};
  for (const auto &r : rec) {
    BgNetCounter &c = s->channels[s->channel_count++];
    c = {r.ch, f / 3, g_host_ms - 200, r.fmt, r.len, {}};
    memcpy(c.data, r.d, r.len);
  }
}
bool BgNet_Rudder(float *) { return false; }
// Transmissions shown as running (debug page captures).
void BgNet_SetWind(const BgNetWind &) {}
void BgNet_SetDemoWind(const BgNetWind &) {}
void BgNet_SetWindTx(bool) {}
bool BgNet_WindTxEnabled() { return true; }
bool BgNet_TxError() { return false; }
void BgNet_GetTxStats(BgNetTxStats *t) {
  *t = {};
  t->sent = 1234;
  t->echo_ok = 1230;
  t->errors = 4;
  t->last_sent_ms = millis();
}
void Bridge_SetN2kTx(bool) {}
bool Bridge_N2kTxEnabled() { return true; }
void Bridge_GetN2kStats(BridgePgnStats out[kBridgePgnCount]) {
  out[0] = {127245, kBridgeSending, 0, 4812, 0, millis()};
  out[1] = {127237, kBridgeSending, 0, 1203, 0, millis()};
  out[2] = {127250, kBridgeOther, 35, 0, 0, 0};
}
bool BgNet_PilotCommandsAvailable() { return false; }
bool BgNet_SendPilotCommand(BgNetPilotCommand) { return false; }
bool BgNet_GetPilot(BgNetPilot *p) {
  *p = {kBgNetPilotAuto, 0x12, 0x1101, 27, 27, g_host_ms, false, 0, 0, "", false};
  return true;
}
#include "lvgl_port.h"
uint32_t g_host_ms = 0;
extern "C" uint32_t millis(void) { return g_host_ms; }
extern "C" void lvgl_port_panel_restart(void) {}
extern "C" bool lvgl_port_copy_area(const lv_area_t *, void *, uint32_t) { return false; }
extern "C" void lvgl_port_slide_start(const lv_area_t *, uint16_t) {}
extern "C" void lvgl_port_slide_set(const void *, const void *, uint32_t, int32_t, int32_t, int32_t, int32_t) {}
extern "C" void lvgl_port_slide_stop(void) {}
void N2kTime_Attach(tNMEA2000 &) {}
bool N2kTime_IsSet() { return false; }
uint32_t N2kTime_SourcePgn() { return 129033; }
bool N2kTime_Local(struct tm *) { return false; }
void N2kTime_SetFromGnss(uint16_t, double) {}

// Board GNSS receiver: a plausible fix, for the debug page picture.
#include <math.h>
#include "gnss.h"
void Gnss_Begin() {}
void Gnss_Get(GnssInfo *g) {
  *g = {};
  g->present = true;
  g->bytes = 183245;
  g->sentences = 2861;
  g->bad_checksum = 2;
  g->last_data_ms = millis();
  g->fix = true;
  g->quality = 1;
  g->mode = 3;
  g->sats_used = 18;
  g->lat = 49.37712;
  g->lon = -1.79043;
  g->alt = 14.2f;
  g->geoid = 47.1f;
  g->hdop = 0.72f;
  g->pdop = 1.21f;
  g->vdop = 0.97f;
  g->sog = 6.3f;
  g->cog = 218.0f;
  g->magvar = NAN;
  g->err_lat = 1.1f;
  g->err_lon = 0.9f;
  g->err_alt = 2.4f;
  g->time_ok = true;
  g->year = 2026, g->month = 12, g->day = 19, g->hour = 9, g->minute = 47, g->second = 12;
  const struct { char sys; uint8_t sig; uint16_t prn; int16_t el, az, snr; bool used; } k[] = {
      {'G', 1, 5, 62, 118, 44, true},  {'G', 7, 5, 62, 118, 41, true},  {'G', 1, 13, 48, 251, 42, true},
      {'G', 1, 15, 33, 67, 39, true},  {'G', 7, 15, 33, 67, 37, true},  {'G', 1, 24, 21, 305, 35, true},
      {'G', 1, 29, 8, 164, 27, false}, {'E', 7, 4, 55, 92, 43, true},   {'E', 1, 4, 55, 92, 40, true},
      {'E', 7, 11, 39, 203, 40, true}, {'E', 7, 19, 27, 318, 36, true}, {'E', 7, 36, 12, 40, -1, false},
      {'C', 1, 21, 44, 140, 41, true}, {'C', 5, 21, 44, 140, 38, true}, {'C', 1, 26, 30, 271, 38, true},
      {'C', 1, 45, 17, 59, 33, true},  {'R', 1, 7, 51, 300, 38, true},  {'R', 1, 8, 36, 22, 36, true},
      {'R', 1, 22, 9, 190, 24, false}, {'J', 1, 3, 18, 110, 34, true},
  };
  for (const auto &s : k) {
    GnssSat &o = g->sats[g->sat_count++];
    o = {s.sys, s.sig, s.prn, s.el, s.az, s.snr, s.used, 0};
  }
  const char *const types[] = {"GNRMC", "GNGGA", "GNGSA", "GPGSV", "GLGSV", "GAGSV", "GBGSV", "GQGSV", "GNVTG",
                               "GNGLL", "GNGST", "GNZDA"};
  for (const char *t : types) {
    GnssType &o = g->types[g->type_count++];
    snprintf(o.id, sizeof(o.id), "%s", t);
    o.count = 238;
    o.last_ms = millis() - 400;
  }
}
bool Gnss_Position(double *, double *) { return false; }
bool Gnss_Motion(float *, float *) { return false; }
namespace N2K {
void lock() {}
void unlock() {}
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

// WiFi link and phone alerts (net_link.h): connected, keys set.
#include "net_link.h"
void Net_Init() {}
void Net_SetWanted(bool) {}
void Net_GetStatus(NetStatus *s) {
  *s = {};
  s->state = kNetConnected;
  strcpy(s->ssid, "Caseo-4G");
  strcpy(s->ip, "192.168.43.17");
  s->rssi = -58;
  s->pushover_cfg = s->sentinel_cfg = true;
  strcpy(s->last, "Pushover : envoy\xC3\xA9");
}
void Net_SetWifi(const char *, const char *) {}
void Net_StartScan() {}
int Net_ScanResults(char (*)[33], int) { return 0; }
void Net_AlarmRaise(const char *, const char *, const char *) {}
void Net_AlarmCancel() {}
void Net_Notify(const char *, const char *, const char *) {}
void Net_Test() {}
void Net_SentinelSet(bool) {}
void Net_SentinelAlive() {}
bool Net_AccessRequest(char *, size_t, bool *) { return false; }
void Net_AccessAnswer(bool) {}

// Anchor web page (anchor_web.h): no web server on the host.
#include "anchor_web.h"
void AnchorWeb_Init() {}
void AnchorWeb_SetInfo(const AnchorWebInfo &) {}
void AnchorWeb_SetTrack(int, bool (*)(int, float *, float *)) {}
void AnchorWeb_Register(void *) {}

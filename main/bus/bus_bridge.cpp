#include "bus_bridge.h"

#include <atomic>

#include <math.h>
#include <stdint.h>

#include <N2kMessages.h>
#include <NMEA2000.h>
#include "bgnet.h"
#include "freertos/FreeRTOS.h"
#include "n2k_data.h"
#include "n2k_stats.h"
#include "sys_time.h"

namespace {

tNMEA2000 *g_bus = nullptr;
std::atomic<bool> g_n2k_tx{false};
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
uint8_t g_sid = 0;

constexpr uint32_t kOtherSourceMs = 5000;  // a PGN seen from another device within this time is not sent

struct Slot {
  uint32_t pgn;
  uint32_t period_ms;
  uint32_t next_ms;
  BridgePgnStats stats;
};
enum { kRudder, kPilot, kHeading };
Slot g_slots[kBridgePgnCount] = {
    {127245, 250, 0, {127245, kBridgeOff, 0, 0, 0, 0}},
    {127237, 1000, 0, {127237, kBridgeOff, 0, 0, 0, 0}},
    {127250, 250, 0, {127250, kBridgeOff, 0, 0, 0, 0}},
};

const unsigned long kTransmitPgns[] = {127245L, 127237L, 127250L, 0};

constexpr double kDegToRad = M_PI / 180.0;

void setState(Slot &s, uint8_t state, uint8_t other = 0) {
  portENTER_CRITICAL(&g_mux);
  s.stats.state = state;
  s.stats.other = other;
  portEXIT_CRITICAL(&g_mux);
}

// Sends one message when due; `build` returns false when there is no fresh value.
template <typename Build>
void serve(Slot &s, uint32_t now, Build build) {
  if ((int32_t)(now - s.next_ms) < 0) return;
  s.next_ms = now + s.period_ms;
  const int other = N2kStats_PgnSource(s.pgn, kOtherSourceMs);
  if (other >= 0) {
    setState(s, kBridgeOther, (uint8_t)other);
    return;
  }
  tN2kMsg msg;
  if (!build(msg)) {
    setState(s, kBridgeNoData);
    return;
  }
  const bool ok = g_bus->SendMsg(msg);
  portENTER_CRITICAL(&g_mux);
  if (ok) {
    s.stats.sent++;
    s.stats.last_ms = now;
    s.stats.state = kBridgeSending;
  } else {
    s.stats.failed++;
    s.stats.state = kBridgeFailed;
  }
  portEXIT_CRITICAL(&g_mux);
}

// Pilot steering mode -> PGN 127237 steering mode (no wind mode in the standard: the vane mode is a heading control).
tN2kSteeringMode steeringMode(const BgNetPilot &p) {
  if (p.mode != kBgNetPilotAuto) return N2kSM_MainSteering;  // standby: steered by hand
  switch (p.steer) {
    case kBgNetSteerNav: return N2kSM_TrackControl;
    case kBgNetSteerPower: return N2kSM_NonFollowUpDevice;
    default: return N2kSM_HeadingControl;
  }
}

void n2kTx(uint32_t now) {
  BgNetPilot pilot;
  const bool pilot_ok = BgNet_GetPilot(&pilot);

  serve(g_slots[kRudder], now, [](tN2kMsg &m) {
    float deg;
    if (!BgNet_Rudder(&deg)) return false;
    SetN2kRudder(m, deg * kDegToRad);  // + = starboard, as BgNet_Rudder
    return true;
  });

  serve(g_slots[kPilot], now, [&](tN2kMsg &m) {
    if (!pilot_ok) return false;
    const double locked = pilot.locked_heading >= 0 ? pilot.locked_heading * kDegToRad : N2kDoubleNA;
    const double heading = pilot.heading >= 0 ? pilot.heading * kDegToRad : N2kDoubleNA;
    SetN2kHeadingTrackControl(m, N2kOnOff_Unavailable, N2kOnOff_Unavailable, N2kOnOff_Unavailable,
                              N2kOnOff_Unavailable, steeringMode(pilot), N2kTM_Unavailable, N2khr_magnetic,
                              N2kRDO_Unavailable, N2kDoubleNA, locked, N2kDoubleNA, N2kDoubleNA, N2kDoubleNA,
                              N2kDoubleNA, N2kDoubleNA, N2kDoubleNA, heading);
    return true;
  });

  serve(g_slots[kHeading], now, [&](tN2kMsg &m) {
    if (!pilot_ok || pilot.heading < 0) return false;
    SetN2kMagneticHeading(m, g_sid++, pilot.heading * kDegToRad);
    return true;
  });
}

// -180..180, negative = port (the NMEA2000 module gives 0..360).
float signedAngle(float a) {
  if (isnan(a)) return NAN;
  a = fmodf(a, 360.0f);
  if (a < 0) a += 360.0f;
  return a > 180.0f ? a - 360.0f : a;
}

void windToBgNet() {
  BgNetWind w;
  w.awa = signedAngle(N2K::awaSmoothed());
  w.aws = N2K::awsSmoothed();
  w.twa = signedAngle(N2K::twaSmoothed());
  w.tws = N2K::twsSmoothed();
  const float hdg = N2K::hdgMagSmoothed();
  w.twd = !isnan(hdg) && !isnan(w.twa) ? fmodf(hdg + w.twa + 720.0f, 360.0f) : NAN;
  BgNet_SetWind(w);
}

}  // namespace

void Bridge_Attach(tNMEA2000 &bus) {
  g_bus = &bus;
  bus.ExtendTransmitMessages(kTransmitPgns);
}

void Bridge_Loop() {
  if (g_bus == nullptr) return;
  const uint32_t now = millis();
  windToBgNet();
  if (g_n2k_tx) n2kTx(now);
}

void Bridge_SetN2kTx(bool on) {
  g_n2k_tx = on;
  for (Slot &s : g_slots) setState(s, on ? kBridgeNoData : kBridgeOff);
}

bool Bridge_N2kTxEnabled() { return g_n2k_tx; }

void Bridge_GetN2kStats(BridgePgnStats out[kBridgePgnCount]) {
  portENTER_CRITICAL(&g_mux);
  for (int i = 0; i < kBridgePgnCount; i++) out[i] = g_slots[i].stats;
  portEXIT_CRITICAL(&g_mux);
}

#pragma once

// Navigation data and background watch: the instrument data (NMEA2000, board GNSS or demo simulation) fused at
// 10 Hz into one Data snapshot, and the things that must go on whatever the screen does: anchor watch (phone
// alarm), trip statistics, wind history, anchor web page.
//
// They run in their own task ("nav", core 1), not in the display task: a stalled or busy display does not stop
// the anchor watch. The state they share with the UI (g_data, anchor / trip / wind history) is guarded by one
// recursive lock: the nav task holds it while it updates, the UI while it reads (page refresh, plot drawing) or
// acts (buttons). Hold it briefly, never while waiting on something else.
//
// Liveness: the nav task and the UI each report a heartbeat; the healthchecks.io sentinel is only pinged while
// both are fresh (net_link.cpp), so a frozen board or display is reported. The bus, nav and display tasks are
// also watched by the task watchdog (restart after 10 s without progress; the anchor watch survives a restart).

#include <stdint.h>
#include <time.h>

#include "bgnet.h"

namespace ui {

// Instrument data, refreshed at 10 Hz.
struct Data {
  bool awa_ok, aws_ok, twa_ok, tws_ok, stw_ok, sog_ok, cog_ok, depth_ok, hdg_ok, rudder_ok;
  float awa, aws, twa, tws, stw, sog, cog, depth, hdg, rudder;  // deg 0..360 from the bow / north, kn, m
  bool sea_temp_ok;
  float sea_temp;  // deg C
  bool lat_ok, lon_ok;
  double lat, lon;
  bool btw_ok, dtw_ok, xte_ok, etw_ok;
  float btw, dtw, xte;  // deg, nm, nm (signed: - port, + stbd)
  int etw_days, etw_hours, etw_minutes;
  bool pilot_ok;     // autopilot status received from the B&G Network
  BgNetPilot pilot;
};
extern Data g_data;  // under NavLock
extern bool g_demo;  // true: simulated values (changed under NavLock)
enum class PosSource { kNone, kN2k, kGnss };  // where g_data.lat / lon come from
extern PosSource g_pos_source;

// Guards the navigation state shared with the UI (recursive).
void navLock();
void navUnlock();
struct NavLock {
  NavLock() { navLock(); }
  ~NavLock() { navUnlock(); }
  NavLock(const NavLock &) = delete;
  NavLock &operator=(const NavLock &) = delete;
};

// Creates the lock: first thing at start-up, before any NavLock.
void navInit();
// Starts the nav task (after the UI is built: it reads the settings). Host preview: an LVGL timer instead.
void navStart();

// What the UI wants from the network, set at each UI refresh: the radio (anchor or network page shown). The anchor
// watch itself keeps the radio and the healthchecks.io sentinel on while armed, whatever the page.
void navSetUiWants(bool radio);

// UI heartbeat: call at each UI refresh.
void navUiAlive();

// Current UTC: the bus / GNSS time, or a simulated date in demo mode. False while the clock was never set.
bool nowUtc(time_t *utc);

}  // namespace ui

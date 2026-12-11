// Anchor watch ("Mouillage"): the anchor position (the boat position when "Mouiller ici" is pressed) and a swing
// radius; the alarm goes off when the boat stays outside the circle for 10 s (GPS jumps are ignored), or when the
// position is lost for 60 s. The alarm is sent to the phone (Pushover emergency message, net_link.h) and the
// healthchecks.io sentinel runs while the watch is armed and its page shown (ui_core.cpp). Acknowledging stops the phone repetitions; the alarm comes
// back if the boat is still outside 10 minutes later, or leaves the circle again after coming back.
// Armed state, anchor position and radius are kept in flash (NVS "Anchor"): the watch survives a restart.
#pragma once

#include <stdint.h>

namespace ui {

struct Data;

enum class AnchorState : uint8_t { Off, Armed, Alarm };

struct AnchorStatus {
  AnchorState state;
  double lat, lon;     // anchor
  float radius_m;
  bool pos_ok;         // boat position fresh
  float dist_m;        // boat to anchor
  float bearing;       // deg, from the anchor to the boat
  float max_dist_m;    // since armed
  bool gps_lost;       // alarm cause
  bool silenced;       // alarm acknowledged, waiting
  uint32_t armed_ms;   // millis() when armed (0 after a restart: unknown)
};

constexpr float kAnchorRadiusMin = 10.0f, kAnchorRadiusMax = 300.0f, kAnchorRadiusDefault = 40.0f;
constexpr int kAnchorTrackLen = 1440;   // one point every 10 s: 4 h

void anchorInit();
void anchorUpdate(const Data &d, uint32_t now_ms);  // 10 Hz
void anchorDrop(const Data &d);                     // arms the watch at the boat position
void anchorRaise();                                 // disarms
void anchorSetRadius(float m);
void anchorAck();
const AnchorStatus &anchorStatus();

// Track, metres east / north of the anchor; age 0 = newest.
int anchorTrackCount();
bool anchorTrackGet(int age, float *east, float *north);
uint32_t anchorTrackVersion();

}  // namespace ui

// Anchor watch web page (MIT licence): http://<board IP>/mouillage shows the swing circle, the track and the useful
// figures, refreshed every 5 s from /mouillage.json. The link is added to the Pushover messages (net_link.cpp).
// The UI task publishes a snapshot once a second; the web server task reads it. Both under a lock.
#pragma once

#include <stdint.h>

struct AnchorWebInfo {
  uint8_t state;           // 0 off, 1 armed, 2 alarm
  bool silenced, gps_lost, pos_ok, demo;
  double lat, lon;         // anchor
  double boat_lat, boat_lon;
  float radius_m, dist_m, bearing, max_dist_m;
  uint32_t armed_s;        // since armed; UINT32_MAX: unknown (restarted while armed)
  float tws, twd, aws, depth, sog, cog, hdg;  // NAN when unknown; kn, deg, m
};

void AnchorWeb_Init();
void AnchorWeb_SetInfo(const AnchorWebInfo &info);
// Track, metres east / north of the anchor: `get(age, ...)` for age 0 (newest) .. n-1.
void AnchorWeb_SetTrack(int n, bool (*get)(int age, float *east, float *north));
void AnchorWeb_Register(void *server);  // httpd_handle_t (kept out of this header: the host preview has no ESP-IDF)

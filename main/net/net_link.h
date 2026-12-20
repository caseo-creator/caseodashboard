// WiFi link and remote alerts (MIT licence).
//  - WiFi station on the boat hotspot, started only while something needs it (Net_SetWanted: anchor page shown,
//    anchor watch armed, network settings view) and while requests are still waiting to be sent; stopped otherwise.
//  - Pushover notifications: the anchor alarm is an emergency message (repeated every minute on the phone until
//    acknowledged or cancelled, tag "anchor"); information messages at low priority.
//  - healthchecks.io sentinel ("dead man's switch"): while on, the check is resumed and pinged every minute; if the
//    pings stop (power lost, crash, no internet), healthchecks.io alerts the phone itself. Paused when switched off.
//  - Small web page on http://<board IP>/ to paste the Pushover and healthchecks.io keys from a phone; the keys are
//    kept in flash (NVS namespace "Net") and never shown back in full.
// Every function can be called from any task: the requests are done by the network task.
#pragma once

#include <stdint.h>

enum NetState : uint8_t {
  kNetOff,         // radio stopped
  kNetNoConfig,    // wanted but no WiFi network set
  kNetConnecting,
  kNetConnected,
};

struct NetStatus {
  NetState state;
  char ssid[33];
  char ip[16];           // "" until connected
  int rssi;              // dBm, 0 if unknown
  bool pushover_cfg;     // user key and app token set
  bool sentinel_cfg;     // check UUID and API key set
  bool sentinel_on;      // asked by the UI: watch armed and anchor page shown
  bool sentinel_ok;      // last ping accepted
  uint32_t ping_ms;      // millis() of the last accepted ping, 0: never
  char last[128];        // last request result, for the status lines ("Pushover : envoyé", "Erreur HTTP 401"...)
  int pending;           // requests waiting for the link
};

void Net_Init();                         // loads the settings; the radio stays off
void Net_SetWanted(bool on);             // call often (10 Hz): starts / stops the radio
void Net_GetStatus(NetStatus *out);

void Net_SetWifi(const char *ssid, const char *password);  // saved, then (re)connects if wanted
void Net_StartScan();                    // asynchronous; results with Net_ScanResults
int Net_ScanResults(char (*ssids)[33], int max);  // -1 while scanning; strongest first

void Net_AlarmRaise(const char *title, const char *message, const char *url);  // Pushover emergency (tag "anchor")
void Net_AlarmCancel();                  // stops the repetitions on the phone
void Net_Notify(const char *title, const char *message, const char *url = nullptr);  // Pushover, low priority
void Net_Test();                         // test message (normal priority)
void Net_SentinelSet(bool on);           // resumes (true) / pauses (false) the healthchecks.io check
void Net_SentinelAlive();                // the board works (nav task and display): call every few seconds; without
                                         // it for 10 s the pings stop, and healthchecks.io reports the board down

// Settings web page: open only to the client addresses approved on the screen, for 10 min after their last request
// (the /mouillage tracking page stays open). A request waits up to a minute for the answer.
bool Net_AccessRequest(char *ip, size_t cap, bool *local);  // true: a request waits; its address, private network?
void Net_AccessAnswer(bool allow);

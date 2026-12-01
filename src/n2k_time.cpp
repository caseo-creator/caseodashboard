#include "n2k_time.h"

#include <Arduino.h>
#include <NMEA2000.h>
#include <N2kMessages.h>
#include <stdlib.h>
#include <sys/time.h>

namespace {

// Paris: UTC+1, UTC+2 from the last Sunday of March 02:00 to the last Sunday of October 03:00.
constexpr const char *kTzFrance = "CET-1CEST,M3.5.0,M10.5.0/3";
constexpr time_t kMinValidUtc = 1704067200;     // 2024-01-01: rejects GNSS receivers without a fix (1970, 1980...)
constexpr uint32_t kResyncPeriodMs = 600000;    // re-set the clock every 10 min at most
constexpr double kMaxDriftS = 2.0;              // ... or at once if it is more than 2 s off

volatile bool g_set = false;
uint32_t g_last_sync_ms = 0;

void setUtc(uint16_t days, double seconds) {
  if (N2kIsNA(days) || N2kIsNA(seconds) || seconds < 0 || seconds >= 86400.0) return;
  const double utc = (double)days * 86400.0 + seconds;
  if (utc < (double)kMinValidUtc) return;

  struct timeval now;
  gettimeofday(&now, nullptr);
  const double drift = utc - ((double)now.tv_sec + now.tv_usec / 1e6);
  if (g_set && millis() - g_last_sync_ms < kResyncPeriodMs && drift < kMaxDriftS && drift > -kMaxDriftS) return;

  struct timeval tv;
  tv.tv_sec = (time_t)utc;
  tv.tv_usec = (suseconds_t)((utc - (double)tv.tv_sec) * 1e6);
  settimeofday(&tv, nullptr);
  g_last_sync_ms = millis();
  g_set = true;
}

class TimeHandler : public tNMEA2000::tMsgHandler {
 public:
  TimeHandler() : tNMEA2000::tMsgHandler(0, nullptr) {}  // PGN 0: sees every message, filtered below

 protected:
  void HandleMsg(const tN2kMsg &msg) override {
    unsigned char sid;
    uint16_t days;
    double seconds;
    if (msg.PGN == 126992L) {
      tN2kTimeSource source;
      if (ParseN2kPGN126992(msg, sid, days, seconds, source)) setUtc(days, seconds);
    } else if (msg.PGN == 129029L) {
      double lat, lon, alt, hdop, pdop, geoid, age;
      tN2kGNSStype type, ref_type;
      tN2kGNSSmethod method;
      unsigned char sats, nref;
      uint16_t ref_id;
      if (ParseN2kPGN129029(msg, sid, days, seconds, lat, lon, alt, type, method, sats, hdop, pdop, geoid, nref,
                            ref_type, ref_id, age) &&
          method != N2kGNSSm_noGNSS) {
        setUtc(days, seconds);
      }
    }
  }
};

TimeHandler g_handler;

}  // namespace

void N2kTime_Attach(tNMEA2000 &bus) {
  setenv("TZ", kTzFrance, 1);
  tzset();
  bus.AttachMsgHandler(&g_handler);
}

bool N2kTime_IsSet() { return g_set; }

bool N2kTime_Local(struct tm *out) {
  if (!g_set) return false;
  const time_t now = time(nullptr);
  localtime_r(&now, out);
  return true;
}

#include "n2k_time.h"

#include <stdint.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sys_time.h"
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
constexpr uint32_t kSourceTimeoutMs = 60000;    // a better source silent this long gives way to the next one

// Sources, best first (kN2kTimeLocalGnss: the board receiver).
constexpr uint32_t kPgns[] = {126992, 129029, 129033, kN2kTimeLocalGnss, 129793};
constexpr int kRankLocalGnss = 3;
constexpr int kSourceCount = sizeof(kPgns) / sizeof(kPgns[0]);

volatile bool g_set = false;
volatile uint32_t g_source_pgn = 0;
uint32_t g_last_sync_ms = 0;
uint32_t g_heard_ms[kSourceCount] = {};  // last valid time from each source (0: never)

// True if a better source than `rank` gave a valid time in the last minute.
bool betterSourceAlive(int rank, uint32_t now) {
  for (int i = 0; i < rank; i++) {
    if (g_heard_ms[i] != 0 && now - g_heard_ms[i] < kSourceTimeoutMs) return true;
  }
  return false;
}

// Called from the bus task (NMEA2000) and the gnss task; created by N2kTime_Attach.
SemaphoreHandle_t g_mutex = nullptr;

void setUtcLocked(int rank, uint16_t days, double seconds);

void setUtc(int rank, uint16_t days, double seconds) {
  if (g_mutex != nullptr) xSemaphoreTake(g_mutex, portMAX_DELAY);
  setUtcLocked(rank, days, seconds);
  if (g_mutex != nullptr) xSemaphoreGive(g_mutex);
}

void setUtcLocked(int rank, uint16_t days, double seconds) {
  if (N2kIsNA(days) || N2kIsNA(seconds) || seconds < 0 || seconds >= 86400.0) return;
  const double utc = (double)days * 86400.0 + seconds;
  if (utc < (double)kMinValidUtc) return;

  const uint32_t now_ms = millis();
  g_heard_ms[rank] = now_ms != 0 ? now_ms : 1;
  if (betterSourceAlive(rank, now_ms)) return;

  struct timeval now;
  gettimeofday(&now, nullptr);
  const double drift = utc - ((double)now.tv_sec + now.tv_usec / 1e6);
  const bool same_source = g_source_pgn == kPgns[rank];
  if (g_set && same_source && now_ms - g_last_sync_ms < kResyncPeriodMs && drift < kMaxDriftS && drift > -kMaxDriftS) {
    return;
  }

  struct timeval tv;
  tv.tv_sec = (time_t)utc;
  tv.tv_usec = (suseconds_t)((utc - (double)tv.tv_sec) * 1e6);
  settimeofday(&tv, nullptr);
  g_last_sync_ms = now_ms;
  g_source_pgn = kPgns[rank];
  g_set = true;
}

// PGN 129793 AIS UTC and Date Report: no parser in the NMEA2000 library.
bool parse129793(const tN2kMsg &msg, uint16_t &days, double &seconds) {
  if (msg.PGN != 129793L) return false;
  int i = 0;
  msg.GetByte(i);                          // message ID, repeat indicator
  msg.Get4ByteUInt(i);                     // MMSI of the base station
  msg.Get4ByteDouble(1e-07, i);            // longitude
  msg.Get4ByteDouble(1e-07, i);            // latitude
  msg.GetByte(i);                          // position accuracy, RAIM
  seconds = msg.Get4ByteUDouble(0.0001, i);
  days = msg.Get2ByteUInt(i);
  return true;
}

class TimeHandler : public tNMEA2000::tMsgHandler {
 public:
  TimeHandler() : tNMEA2000::tMsgHandler(0, nullptr) {}  // PGN 0: sees every message, filtered below

 protected:
  void HandleMsg(const tN2kMsg &msg) override {
    unsigned char sid;
    uint16_t days;
    double seconds;
    switch (msg.PGN) {
      case 126992L: {
        tN2kTimeSource source;
        if (ParseN2kPGN126992(msg, sid, days, seconds, source)) setUtc(0, days, seconds);
        break;
      }
      case 129029L: {
        double lat, lon, alt, hdop, pdop, geoid, age;
        tN2kGNSStype type, ref_type;
        tN2kGNSSmethod method;
        unsigned char sats, nref;
        uint16_t ref_id;
        if (ParseN2kPGN129029(msg, sid, days, seconds, lat, lon, alt, type, method, sats, hdop, pdop, geoid, nref,
                              ref_type, ref_id, age) &&
            method != N2kGNSSm_noGNSS) {
          setUtc(1, days, seconds);
        }
        break;
      }
      case 129033L: {
        int16_t offset;  // minutes: ignored, the time zone is set locally
        if (ParseN2kPGN129033(msg, days, seconds, offset)) setUtc(2, days, seconds);
        break;
      }
      case 129793L:
        if (parse129793(msg, days, seconds)) setUtc(4, days, seconds);
        break;
      default:
        break;
    }
  }
};

TimeHandler g_handler;

}  // namespace

void N2kTime_Attach(tNMEA2000 &bus) {
  if (g_mutex == nullptr) g_mutex = xSemaphoreCreateMutex();
  setenv("TZ", kTzFrance, 1);
  tzset();
  bus.AttachMsgHandler(&g_handler);
}

bool N2kTime_IsSet() { return g_set; }

void N2kTime_SetFromGnss(uint16_t days, double seconds) { setUtc(kRankLocalGnss, days, seconds); }

uint32_t N2kTime_SourcePgn() { return g_source_pgn; }

bool N2kTime_Local(struct tm *out) {
  if (!g_set) return false;
  const time_t now = time(nullptr);
  localtime_r(&now, out);
  return true;
}

#include "gnss.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lcd7b_board.h"
#include "n2k_time.h"
#include "sys_time.h"

namespace {

const char *const kTag = "gnss";

constexpr uint8_t kCtrlAddr = 0x50;
constexpr uint8_t kReadAddr = 0x54;
constexpr uint8_t kWriteAddr = 0x58;
constexpr uint32_t kRegLength = 0xAA510008;
constexpr uint32_t kRegRead = 0xAA512000;
constexpr uint32_t kRegFree = 0xAA510004;
constexpr uint32_t kRegWrite = 0xAA531000;
constexpr uint32_t kI2cHz = 100000;      // 400 kHz: the module never answers
constexpr int kI2cTimeoutMs = 100;
constexpr uint32_t kStepMs = 1;         // pause between two protocol steps
constexpr uint32_t kPollMs = 200;        // the module sends about 1.2 kB a second: about 250 bytes a poll
constexpr uint32_t kChunk = 256;         // read in pieces: the bus is shared with the touch panel
constexpr uint32_t kMaxWaiting = 35 * 1024;  // more than that: garbage length
constexpr int kEmptyBeforeWake = 30;     // empty polls before the wake-up write (as the demo)
constexpr int kFailsBeforeAbsent = 50;  // failed polls in a row (about 10 s: the module has busy spells of a few seconds)
constexpr int kRetries = 3;             // the module NACKs while busy: each step is tried again (as the demo)
constexpr uint32_t kFixHoldMs = 3000;
constexpr uint32_t kSatHoldMs = 5000;

SemaphoreHandle_t g_mutex = nullptr;
GnssInfo g_info = {};
// Satellites used in the fix, per system (GSA), and when the list was given.
struct UsedList {
  char sys;
  uint8_t n;
  uint16_t prn[24];
  uint32_t ms;
};
UsedList g_used[8] = {};

i2c_master_dev_handle_t g_ctrl = nullptr, g_rd = nullptr, g_wr = nullptr;

struct Lock {
  Lock() { xSemaphoreTake(g_mutex, portMAX_DELAY); }
  ~Lock() { xSemaphoreGive(g_mutex); }
};

// ---------------------------------------------------------------------------------------------------------------
// I2C protocol
// ---------------------------------------------------------------------------------------------------------------
void put32(uint8_t *b, uint32_t v) {
  b[0] = v;
  b[1] = v >> 8;
  b[2] = v >> 16;
  b[3] = v >> 24;
}

bool busTx(i2c_master_dev_handle_t dev, const uint8_t *data, size_t len) {
  if (!Lcd7bBoard::I2cLock(pdMS_TO_TICKS(200))) return false;
  const bool ok = i2c_master_transmit(dev, data, len, kI2cTimeoutMs) == ESP_OK;
  Lcd7bBoard::I2cUnlock();
  return ok;
}

bool busRx(i2c_master_dev_handle_t dev, uint8_t *data, size_t len) {
  if (!Lcd7bBoard::I2cLock(pdMS_TO_TICKS(200))) return false;
  const bool ok = i2c_master_receive(dev, data, len, kI2cTimeoutMs) == ESP_OK;
  Lcd7bBoard::I2cUnlock();
  return ok;
}

// One step, tried again every 10 ms while the module NACKs (it does when busy).
template <typename F>
bool retry(F step) {
  for (int i = 0; i < kRetries; i++) {
    if (i > 0) delayMs(kStepMs);
    if (step()) return true;
  }
  return false;
}

bool control(uint32_t reg, uint32_t len) {
  uint8_t b[8];
  put32(b, reg);
  put32(b + 4, len);
  return retry([&] { return busTx(g_ctrl, b, sizeof(b)); });
}

bool receive(uint8_t *data, size_t len) {
  return retry([&] { return busRx(g_rd, data, len); });
}

// Control write to 0x50 then read from 0x54, the bus held in between: a touch panel transfer slipped between
// the two makes the module drop the request (it then NACKs 0x54 and stops filling its output buffer).
bool exchange(const uint8_t ctrl[8], uint8_t *data, size_t len) {
  if (!Lcd7bBoard::I2cLock(pdMS_TO_TICKS(200))) return false;
  bool ok = busTx(g_ctrl, ctrl, 8);
  if (ok) {
    delayMs(kStepMs);
    ok = busRx(g_rd, data, len);
  }
  Lcd7bBoard::I2cUnlock();
  return ok;
}

// Register then a 32-bit answer from 0x54; the pair is tried again as a whole.
bool query(uint32_t reg, uint32_t *value) {
  uint8_t b[4];
  uint8_t c[8];
  put32(c, reg);
  put32(c + 4, 4);
  const bool ok = retry([&] { return exchange(c, b, sizeof(b)); });
  if (!ok) return false;
  *value = b[0] | (b[1] << 8) | (b[2] << 16) | ((uint32_t)b[3] << 24);
  return true;
}

bool writeData(const uint8_t *data, uint32_t len) {
  uint32_t room = 0;
  if (!query(kRegFree, &room) || room < len) return false;
  delayMs(kStepMs);
  if (!control(kRegWrite, len)) return false;
  delayMs(kStepMs);
  return retry([&] { return busTx(g_wr, data, len); });
}

// A one-byte write to 0x50 before each poll (the demo's "alive" check: it wakes the I2C side).
bool alive() {
  const uint8_t zero = 0;
  return retry([&] { return busTx(g_ctrl, &zero, 1); });
}

bool attach() {
  if (g_ctrl == nullptr) g_ctrl = Lcd7bBoard::I2cDevice(kCtrlAddr, kI2cHz);
  if (g_rd == nullptr) g_rd = Lcd7bBoard::I2cDevice(kReadAddr, kI2cHz);
  if (g_wr == nullptr) g_wr = Lcd7bBoard::I2cDevice(kWriteAddr, kI2cHz);
  return g_ctrl != nullptr && g_rd != nullptr && g_wr != nullptr;
}

// Gets the module's I2C side out of a half-done request (as the demo's Recovery_I2C): a one-byte write to the
// control address, else to the read address, else to the write address. True if one of them answered.
int recover() {
  const uint8_t zero = 0;
  if (!Lcd7bBoard::I2cLock(pdMS_TO_TICKS(200))) return -1;
  int which = -1;
  if (busTx(g_ctrl, &zero, 1)) which = 0;
  else if (busTx(g_rd, &zero, 1)) which = 1;
  else if (busTx(g_wr, &zero, 1)) which = 2;
  Lcd7bBoard::I2cUnlock();
  return which;
}

bool probe() { return recover() >= 0; }

// ---------------------------------------------------------------------------------------------------------------
// NMEA decoding (under g_mutex)
// ---------------------------------------------------------------------------------------------------------------
constexpr int kMaxFields = 24;

char talkerSys(const char *t) {
  if (t[0] == 'G' && t[1] == 'P') return 'G';
  if (t[0] == 'G' && t[1] == 'L') return 'R';
  if (t[0] == 'G' && t[1] == 'A') return 'E';
  if ((t[0] == 'G' && t[1] == 'B') || (t[0] == 'B' && t[1] == 'D')) return 'C';
  if (t[0] == 'G' && t[1] == 'Q') return 'J';
  if (t[0] == 'G' && t[1] == 'I') return 'I';
  return '?';
}

char sysFromId(int id) {
  static const char kSys[] = "?GRECJI";
  return id >= 1 && id <= 6 ? kSys[id] : '?';
}

float num(const char *f) { return f[0] ? strtof(f, nullptr) : NAN; }
int inum(const char *f, int def = -1) { return f[0] ? atoi(f) : def; }

// ddmm.mmmm + hemisphere -> signed degrees.
bool coord(const char *v, const char *h, double *out) {
  if (!v[0] || !h[0]) return false;
  const double raw = strtod(v, nullptr);
  const int deg = (int)(raw / 100);
  double d = deg + (raw - deg * 100) / 60.0;
  if (h[0] == 'S' || h[0] == 'W') d = -d;
  *out = d;
  return true;
}

void utcTime(const char *f) {
  if (strlen(f) < 6) return;
  g_info.hour = (f[0] - '0') * 10 + (f[1] - '0');
  g_info.minute = (f[2] - '0') * 10 + (f[3] - '0');
  g_info.second = strtof(f + 4, nullptr);
}

void countType(const char *id, uint32_t now) {
  for (int i = 0; i < g_info.type_count; i++) {
    if (strcmp(g_info.types[i].id, id) == 0) {
      g_info.types[i].count++;
      g_info.types[i].last_ms = now;
      return;
    }
  }
  if (g_info.type_count == kGnssMaxTypes) return;
  GnssType &t = g_info.types[g_info.type_count++];
  memcpy(t.id, id, sizeof(t.id));
  t.count = 1;
  t.last_ms = now;
}

void onRmc(char **f, int n, uint32_t now) {
  if (n < 10) return;
  utcTime(f[1]);
  const bool valid = f[2][0] == 'A';
  if (strlen(f[9]) == 6) {
    g_info.day = (f[9][0] - '0') * 10 + (f[9][1] - '0');
    g_info.month = (f[9][2] - '0') * 10 + (f[9][3] - '0');
    g_info.year = 2000 + (f[9][4] - '0') * 10 + (f[9][5] - '0');
    g_info.time_ok = g_info.year >= 2024;
  }
  if (!valid) return;
  double lat, lon;
  if (!coord(f[3], f[4], &lat) || !coord(f[5], f[6], &lon)) return;
  g_info.lat = lat;
  g_info.lon = lon;
  g_info.sog = num(f[7]);
  g_info.cog = num(f[8]);
  if (n > 11 && f[10][0]) g_info.magvar = num(f[10]) * (f[11][0] == 'W' ? -1 : 1);
  g_info.fix_ms = now != 0 ? now : 1;
}

void onGga(char **f, int n) {
  if (n < 12) return;
  g_info.quality = (uint8_t)inum(f[6], 0);
  g_info.sats_used = (uint8_t)inum(f[7], 0);
  g_info.hdop = num(f[8]);
  g_info.alt = num(f[9]);
  g_info.geoid = num(f[11]);
}

void onGsa(const char *talker, char **f, int n, uint32_t now) {
  if (n < 18) return;
  g_info.mode = (uint8_t)inum(f[2], 0);
  g_info.pdop = num(f[15]);
  g_info.hdop = num(f[16]);
  g_info.vdop = num(f[17]);
  const char sys = n > 18 && f[18][0] ? sysFromId(atoi(f[18])) : talkerSys(talker);
  UsedList *u = nullptr;
  for (UsedList &l : g_used) {
    if (l.sys == sys) {
      u = &l;
      break;
    }
  }
  if (u == nullptr) {
    for (UsedList &l : g_used) {
      if (l.sys == 0 || now - l.ms > kSatHoldMs) {
        u = &l;
        break;
      }
    }
  }
  if (u == nullptr) return;
  u->sys = sys;
  u->n = 0;
  u->ms = now;
  for (int i = 3; i < 15 && u->n < 24; i++) {
    if (f[i][0]) u->prn[u->n++] = (uint16_t)atoi(f[i]);
  }
}

void onGsv(const char *talker, char **f, int n, uint32_t now) {
  if (n < 4) return;
  const int msg = inum(f[2], 0);
  const char sys = talkerSys(talker);
  // Fields: total, number, in view, then 4 x (prn, elevation, azimuth, snr), then the signal ID (NMEA 4.11).
  const int blocks = (n - 4) / 4;
  const uint8_t signal = (n - 4) % 4 == 1 ? (uint8_t)inum(f[n - 1], 0) : 0;
  if (msg == 1) {  // new cycle for this system and signal: forget its previous list
    int k = 0;
    for (int i = 0; i < g_info.sat_count; i++) {
      const GnssSat &s = g_info.sats[i];
      if (!(s.sys == sys && s.signal == signal)) g_info.sats[k++] = s;
    }
    g_info.sat_count = k;
  }
  for (int b = 0; b < blocks; b++) {
    char **p = f + 4 + b * 4;
    if (!p[0][0] || g_info.sat_count == kGnssMaxSats) continue;
    GnssSat &s = g_info.sats[g_info.sat_count++];
    s.sys = sys;
    s.signal = signal;
    s.prn = (uint16_t)atoi(p[0]);
    s.elev = (int16_t)inum(p[1]);
    s.az = (int16_t)inum(p[2]);
    s.snr = (int16_t)inum(p[3]);
    s.used = false;
    s.ms = now;
  }
}

void onGst(char **f, int n) {
  if (n < 9) return;
  g_info.err_lat = num(f[6]);
  g_info.err_lon = num(f[7]);
  g_info.err_alt = num(f[8]);
}

void onZda(char **f, int n) {
  if (n < 5 || !f[2][0]) return;
  utcTime(f[1]);
  g_info.day = atoi(f[2]);
  g_info.month = atoi(f[3]);
  g_info.year = atoi(f[4]);
  g_info.time_ok = g_info.year >= 2024;
}

// Days since 1970-01-01 (civil calendar).
int32_t daysFromCivil(int y, int m, int d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const int yoe = y - era * 400;
  const int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return era * 146097 + doe - 719468;
}

// One sentence, between '$' and '*' (checksum already checked).
void sentence(char *s, uint32_t now) {
  char *f[kMaxFields];
  int n = 0;
  f[n++] = s;
  for (char *p = s; *p && n < kMaxFields; p++) {
    if (*p == ',') {
      *p = '\0';
      f[n++] = p + 1;
    }
  }
  char id[9];
  strncpy(id, f[0], sizeof(id) - 1);  // "GNRMC", "PAIR001"...: longer ids are cut
  id[sizeof(id) - 1] = '\0';
  bool rmc_time = false;
  int y = 0, mo = 0, d = 0, h = 0, mi = 0;
  float sec = 0;
  {
    Lock l;
    g_info.sentences++;
    g_info.last_data_ms = now;
    countType(id, now);
    if (strlen(id) == 5) {
      const char *type = id + 2;
      if (strcmp(type, "RMC") == 0) {
        onRmc(f, n, now);
        rmc_time = g_info.fix_ms == now && g_info.time_ok;
        y = g_info.year, mo = g_info.month, d = g_info.day, h = g_info.hour, mi = g_info.minute;
        sec = g_info.second;
      } else if (strcmp(type, "GGA") == 0) {
        onGga(f, n);
      } else if (strcmp(type, "GSA") == 0) {
        onGsa(id, f, n, now);
      } else if (strcmp(type, "GSV") == 0) {
        onGsv(id, f, n, now);
      } else if (strcmp(type, "GST") == 0) {
        onGst(f, n);
      } else if (strcmp(type, "ZDA") == 0) {
        onZda(f, n);
      } else if (strcmp(type, "TXT") == 0 && n >= 5) {
        snprintf(g_info.last_txt, sizeof(g_info.last_txt), "%s", f[4]);
      }
    }
  }
  if (rmc_time) {  // clock: valid fix only (the receiver's own clock can be wrong before)
    N2kTime_SetFromGnss((uint16_t)daysFromCivil(y, mo, d), h * 3600.0 + mi * 60.0 + sec);
  }
}

int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

char g_line[120];
size_t g_line_len = 0;

void feed(const uint8_t *data, size_t len, uint32_t now) {
  for (size_t i = 0; i < len; i++) {
    const char c = (char)data[i];
    if (c == '$') {
      g_line_len = 0;
      g_line[g_line_len++] = c;
      continue;
    }
    if (g_line_len == 0) continue;
    if (c == '\r' || c == '\n') {
      g_line[g_line_len] = '\0';
      g_line_len = 0;
      char *star = strrchr(g_line, '*');
      if (star == nullptr || hexDigit(star[1]) < 0 || hexDigit(star[2]) < 0) continue;
      uint8_t sum = 0;
      for (char *p = g_line + 1; p < star; p++) sum ^= (uint8_t)*p;
      if (sum != (uint8_t)(hexDigit(star[1]) * 16 + hexDigit(star[2]))) {
        Lock l;
        g_info.bad_checksum++;
        continue;
      }
      *star = '\0';
      sentence(g_line + 1, now);
      continue;
    }
    if (g_line_len < sizeof(g_line) - 1) g_line[g_line_len++] = c;
    else g_line_len = 0;  // too long: dropped
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Task
// ---------------------------------------------------------------------------------------------------------------
void setPresent(bool on) {
  Lock l;
  if (g_info.present != on) ESP_LOGI(kTag, "LC76G %s", on ? "found" : "not answering");
  g_info.present = on;
}

void countError() {
  Lock l;
  g_info.i2c_errors++;
}

// One poll: number of bytes waiting, then read them. False on an I2C error.
bool poll(int *empty) {
  uint32_t waiting = 0;
  if (!alive()) return false;
  delayMs(kStepMs);
  if (!query(kRegLength, &waiting)) return false;
  if (waiting == 0) {
    if (++*empty >= kEmptyBeforeWake) {
      *empty = 0;
      const uint8_t zero = 0;
      writeData(&zero, 1);
      Lock l;
      g_info.wakeups++;
    }
    return true;
  }
  *empty = 0;
  if (waiting > kMaxWaiting) return false;
  static uint8_t buf[kChunk];
  while (waiting > 0) {
    const uint32_t n = waiting > kChunk ? kChunk : waiting;
    delayMs(kStepMs);
    uint8_t c[8];
    put32(c, kRegRead);
    put32(c + 4, n);
    if (!retry([&] { return exchange(c, buf, n); })) return false;
    {
      Lock l;
      g_info.bytes += n;
    }
    feed(buf, n, millis());
    waiting -= n;
  }
  return true;
}

// Addresses answering on the I2C bus, on the console (start-up, to check the wiring).
void scanBus() {
  i2c_master_bus_handle_t bus = Lcd7bBoard::I2cBus();
  if (bus == nullptr) return;
  char line[160];
  int n = snprintf(line, sizeof(line), "I2C devices:");
  for (uint8_t a = 0x08; a < 0x78; a++) {
    if (!Lcd7bBoard::I2cLock(pdMS_TO_TICKS(200))) continue;
    const bool ok = i2c_master_probe(bus, a, 20) == ESP_OK;
    Lcd7bBoard::I2cUnlock();
    if (ok && n < (int)sizeof(line) - 6) n += snprintf(line + n, sizeof(line) - n, " %02X", a);
  }
  ESP_LOGI(kTag, "%s", line);
}

void gnssTask(void *) {
  int empty = 0, errors = 0;
  bool present = false;
  scanBus();
  for (;;) {
    if (!present) {
      present = attach() && probe();
      setPresent(present);
      static bool reported = false;
      if (!present && !reported) ESP_LOGI(kTag, "no LC76G at 0x%02X (looked for every 5 s)", kCtrlAddr);
      reported = true;
      if (!present) {
        delayMs(5000);  // not connected: looked for again now and then
        continue;
      }
      errors = 0;
    }
    bool polled = false;
    if (Lcd7bBoard::I2cLock(pdMS_TO_TICKS(200))) {  // the whole poll without touch panel traffic in between
      polled = poll(&empty);
      Lcd7bBoard::I2cUnlock();
    }
    if (polled) {
      errors = 0;
    } else {
      countError();
      recover();
      if (++errors >= kFailsBeforeAbsent) {  // gone (unplugged, powered off)
        present = false;
        setPresent(false);
      }
    }
    delayMs(kPollMs);
  }
}

}  // namespace

void Gnss_Begin() {
  if (g_mutex != nullptr) return;
  g_mutex = xSemaphoreCreateMutex();
  g_info.alt = g_info.geoid = g_info.hdop = g_info.pdop = g_info.vdop = NAN;
  g_info.sog = g_info.cog = g_info.magvar = NAN;
  g_info.err_lat = g_info.err_lon = g_info.err_alt = NAN;
  xTaskCreatePinnedToCore(gnssTask, "gnss", 4096, nullptr, 2, nullptr, 1);
}

void Gnss_Get(GnssInfo *out) {
  if (g_mutex == nullptr) {
    *out = {};
    return;
  }
  const uint32_t now = millis();
  Lock l;
  *out = g_info;
  out->fix = g_info.fix_ms != 0 && now - g_info.fix_ms < kFixHoldMs;
  int k = 0;  // drop the satellites no longer reported, mark the ones used in the fix
  for (int i = 0; i < out->sat_count; i++) {
    GnssSat s = out->sats[i];
    if (now - s.ms > kSatHoldMs) continue;
    for (const UsedList &u : g_used) {
      if (u.sys != s.sys || now - u.ms > kSatHoldMs) continue;
      for (int j = 0; j < u.n; j++) s.used |= u.prn[j] == s.prn;
    }
    out->sats[k++] = s;
  }
  out->sat_count = k;
}

bool Gnss_Position(double *lat, double *lon) {
  if (g_mutex == nullptr) return false;
  Lock l;
  if (g_info.fix_ms == 0 || millis() - g_info.fix_ms >= kFixHoldMs) return false;
  *lat = g_info.lat;
  *lon = g_info.lon;
  return true;
}

bool Gnss_Motion(float *sog, float *cog) {
  if (g_mutex == nullptr) return false;
  Lock l;
  if (g_info.fix_ms == 0 || millis() - g_info.fix_ms >= kFixHoldMs || isnan(g_info.sog)) return false;
  *sog = g_info.sog;
  *cog = g_info.cog;
  return true;
}

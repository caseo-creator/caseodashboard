// Quectel LC76G GNSS receiver on the board I2C bus (GPS, GLONASS, Galileo, BeiDou, QZSS; L1 + L5), read by its own
// task. The module speaks NMEA 0183 over a Quectel register protocol (Waveshare LC76G_RPI_I2C demo):
//   0x50 control: 8 bytes, register then length (both 32-bit little endian)
//     0xAA510008 + 4: next read from 0x54 gives the number of bytes waiting
//     0xAA512000 + n: next read of n bytes from 0x54 gives the data
//     0xAA510004 + 4: next read from 0x54 gives the free room for a write
//     0xAA531000 + n: the next n bytes written to 0x58 go to the module
// with about 10 ms between the steps. After a long silence the demo wakes the I2C side up with a one-byte write.
// The decoded fix is a fallback source of position, speed and time when the NMEA2000 bus gives none (ui_core.cpp,
// n2k_time.cpp); the debug page shows all of it.
#pragma once

#include <stdbool.h>
#include <stdint.h>

constexpr int kGnssMaxSats = 96;
constexpr int kGnssMaxTypes = 16;

struct GnssSat {
  char sys;         // G GPS, R GLONASS, E Galileo, C BeiDou, J QZSS, I NavIC, ? unknown
  uint8_t signal;   // NMEA 4.11 signal ID (0: not given)
  uint16_t prn;
  int16_t elev;     // degrees, -1: unknown
  int16_t az;       // degrees, -1: unknown
  int16_t snr;      // dB-Hz, -1: not tracked
  bool used;        // in the fix (GSA)
  uint32_t ms;      // last GSV
};

struct GnssType {
  char id[9];       // "GNRMC", "GPGSV", "PAIR001"...
  uint32_t count;
  uint32_t last_ms;
};

struct GnssInfo {
  bool present;               // module answering on I2C
  uint32_t bytes, sentences, bad_checksum, i2c_errors, wakeups;
  uint32_t last_data_ms;      // 0: never
  // Fix (RMC, GGA, GSA)
  bool fix;                   // RMC status A, younger than 3 s (see Gnss_Get)
  uint32_t fix_ms;            // last valid RMC
  uint8_t quality;            // GGA: 0 none, 1 GPS, 2 DGPS, 4 RTK, 5 float RTK, 6 dead reckoning
  uint8_t mode;               // GSA: 1 none, 2 2D, 3 3D (0: unknown)
  uint8_t sats_used;          // GGA
  double lat, lon;            // degrees
  float alt, geoid;           // m above mean sea level, geoid separation (NAN: unknown)
  float hdop, pdop, vdop;     // NAN: unknown
  float sog, cog, magvar;     // kn, degrees true, degrees (+ east)
  float err_lat, err_lon, err_alt;  // GST standard deviations, m
  // UTC (RMC / ZDA)
  bool time_ok;
  int year, month, day, hour, minute;
  float second;
  // Satellites in view (GSV), one entry per satellite and signal
  int sat_count;
  GnssSat sats[kGnssMaxSats];
  // Sentence counters
  int type_count;
  GnssType types[kGnssMaxTypes];
  char last_txt[72];          // last $xxTXT text (module messages)
};

void Gnss_Begin();               // starts the reading task (core 1)
void Gnss_Get(GnssInfo *out);    // copy of the latest state
// Fresh fix (valid RMC in the last 3 s).
bool Gnss_Position(double *lat, double *lon);
bool Gnss_Motion(float *sog, float *cog);  // kn, degrees true

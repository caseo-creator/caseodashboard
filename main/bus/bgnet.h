#pragma once

// B&G Network listener on the on-board RS485 port (SP3485, terminals A1 = TX+ / B1 = TX-), with console debug traces.
// Every frame is printed with a millisecond timestamp: time since boot, plus the local time once the clock has been
// set from the NMEA2000 GNSS (time of reception of the frame's last byte, a few ms after it went on the wire).
// The SP3485 is used for reception only: GPIO16 (its DI input, which also drives the board's automatic direction
// circuit) is held high as a plain GPIO, so its driver is never enabled and its receiver listens all the time, also
// while this board transmits (read-back of its own bytes, collision detection).
// Transmission goes out on GPIO6 through the CaseoDashExtension interface board: a non-inverting open-collector
// comparator (LM393) pulls the bus line to 0 V when GPIO6 is low, the bus pull-up gives the high level. The UART TX
// is therefore NOT inverted by default (BGNET_TX_INVERTED 0): the idle UART (high) leaves the line released. Set
// BGNET_TX_INVERTED to 1 for an inverting stage (NPN / N-MOSFET driven directly by GPIO6). Only the wind is
// transmitted, when enabled on the debug page (see below).
//
// Frame: TO, FROM, SIZE, COMMAND, HEADER_CS, then SIZE body bytes, then BODY_CS.
// HEADER_CS makes the 5 header bytes sum to 0 (mod 256); BODY_CS likewise for the body (some sources seed it with 0x56,
// both variants are accepted and reported).

#include <stddef.h>
#include <stdint.h>

// Default line settings (the debug page can change them at run time, saved in the "BgNet" flash namespace).
// H2000/H3000: 28800 baud. Network Quad / Network Wind: 11000 baud. 8 data bits, odd parity, 2 stop bits.
#ifndef BGNET_BAUD
#define BGNET_BAUD 11000
#endif
// Schematic: SP3485 RO -> net "RS485_TXD" -> GPIO15 (ESP32 receives here), DI <- "RS485_RXD" <- GPIO16.
#ifndef BGNET_RX_PIN
#define BGNET_RX_PIN 15
#endif
#ifndef BGNET_TX_PIN
#define BGNET_TX_PIN 6  // expansion header, to the open-collector transistor
#endif
#ifndef BGNET_TX_INVERTED
#define BGNET_TX_INVERTED 0  // 0: non-inverting stage (LM393 comparator), 1: inverting stage (transistor)
#endif
#ifndef BGNET_RS485_DI_PIN
#define BGNET_RS485_DI_PIN 16  // held high: SP3485 always receiving
#endif
// 1 = also hex-dump every received byte (rate limited), useful when no frame is recognised.
#ifndef BGNET_PRINT_RAW
#define BGNET_PRINT_RAW 0
#endif
// Print limit (frames per second), 0 = print every frame. At 115200 baud the console carries about 11 kB/s: a busy
// bus with record decoding can exceed it, the loop then waits on the console (the UART keeps 2 kB of B&G Network input).
#ifndef BGNET_MAX_FRAMES_PER_S
#define BGNET_MAX_FRAMES_PER_S 0
#endif
#ifndef BGNET_REPORT_MS
#define BGNET_REPORT_MS 2000
#endif

// Holds the SP3485 in reception (GPIO16 high). Call first thing at start-up, BgNet_Begin() calls it again.
void BgNet_KeepTransceiverReceiving();

// Opens the UART. Call once at start-up. traces: print the frames and the periodic report on the console.
void BgNet_Begin(bool traces);

// Link state for the top-bar LED: 0 = no traffic, 1 = valid frames in the last 2 s, 2 = only errors (bad checksums,
// parity / framing errors: wrong baud rate or A/B swapped) in the last 2 s.
int BgNet_Link();

// Call from the main loop: reads the UART, decodes frames and prints them, plus a status report every BGNET_REPORT_MS.
// Also applies the configuration changes and counter resets requested by the UI.
void BgNet_Loop();

// ---------------------------------------------------------------------------------------------------------------
// Line configuration (debug page)
// ---------------------------------------------------------------------------------------------------------------
enum BgNetParity : uint8_t { kBgNetParityNone = 0, kBgNetParityEven = 1, kBgNetParityOdd = 2 };
struct BgNetConfig {
  uint32_t baud;
  uint8_t parity;     // BgNetParity
  uint8_t stop_bits;  // 1 or 2
  bool rx_inverted;   // RX line inverted (as if A / B were swapped)
  bool tx_inverted;   // true for an inverting output stage (transistor), false for the LM393 comparator
};
constexpr BgNetConfig kBgNetDefaultConfig = {BGNET_BAUD, kBgNetParityOdd, 2, false, BGNET_TX_INVERTED != 0};

BgNetConfig BgNet_GetConfig();
// Applied and saved by BgNet_Loop() (UART reprogrammed, counters cleared). Safe to call from the UI task.
void BgNet_SetConfig(const BgNetConfig &config);

// ---------------------------------------------------------------------------------------------------------------
// Statistics (debug page)
// ---------------------------------------------------------------------------------------------------------------
struct BgNetCounter {
  uint8_t id;        // source address, command or channel
  uint32_t count;    // frames (records for the channels)
  uint32_t last_ms;  // millis() of the last one
  uint8_t fmt;       // channels: format byte of the last record
  uint8_t len;       // channels: data bytes of the last record; commands: body bytes of the last frame (max 6 kept)
  uint8_t data[6];   // those bytes
};
constexpr int kBgNetMaxSources = 32;
constexpr int kBgNetMaxCommands = 32;
constexpr int kBgNetMaxChannels = 64;
struct BgNetStats {
  uint32_t bytes;
  uint32_t frames_ok;
  uint32_t frames_seeded;  // body checksum only valid with the 0x56 seed
  uint32_t bad_checksum;   // header found but body checksum wrong
  uint32_t resync_bytes;   // bytes skipped while looking for a header
  uint32_t err_parity, err_frame, err_overflow, err_break;
  int source_count, command_count, channel_count;
  BgNetCounter sources[kBgNetMaxSources];    // FROM address of the valid frames
  BgNetCounter commands[kBgNetMaxCommands];  // COMMAND byte of the valid frames
  BgNetCounter channels[kBgNetMaxChannels];  // channel of the records in the data (0x01) frames
};
// Consistent copy of the statistics, safe from the UI task. Tables are sorted by id.
void BgNet_GetStats(BgNetStats *out);
// Clears every counter (applied by BgNet_Loop()).
void BgNet_ResetStats();

// Last value of a channel as text (decoded number, or hex when the format is unknown or the channel is a bit field).
void BgNet_FormatValue(const BgNetCounter &channel, char *out, size_t cap);

// ---------------------------------------------------------------------------------------------------------------
// Autopilot (pilot computer data, decoded from the traces of an ACP2, source 0x12 = "ACP gyro" address, the controller
// 0x51 being in the pilot display range 0x50-0x5F). Cross-checked with github.com/ghotihook/pyfastnet (fastnet.json:
// 0x0B rudder angle, 0xA6 autopilot compass target, 0xAF autopilot off course, 0xB5 autopilot mode) and
// github.com/timmathews/bg-fastnet-driver (addresses, command codes: 0xFD = acknowledgement with a sequence byte).
// None of them documents the pilot command frames.
//   ch 0x49 fmt 08: heading (degrees), sent all the time
//   ch 0xA6 fmt 08: locked heading (degrees), sent while in auto (and once when going back to standby); follows the
//                   +1 / -1 course changes at once
//   ch 0xA7 fmt 08: heading when auto was engaged (does not follow the +1 / -1 changes)
//   ch 0xB5 fmt 08: status. Seen: 1001 standby, 1501 for ~4 s while auto engages, 1101 and 1901 auto, 1921 for
//                   ~4 s after a course change, 1103 when nav steering is engaged, 1004 / 1003 in standby after
//                   choosing the vane / nav mode on the controller.
//                   Low nibble = steering mode: 1 compass ("COMP"), 2 power steer, 3 navigation ("NAV"), 4 wind vane
//                   ("VANE"). pyfastnet documents the same modes (0x13 for NAV) and high bytes 0x50 standby / 0x51
//                   engaged / 0x59 compass steering for other pilots.
//                   0x0100 = auto, 0x0400 = auto engaging, 0x0020 = course just changed, 0x0800 = not known yet
//   (ch 0xA6 and 0xA7 are sent as 0 when the steering mode is changed in standby)
//   ch 0x07: pilot alarm. fmt 0F (blank) = none; fmt 08 / 18 = alarm code (3: rudder drive fault, "RUD DRV" on the
//            B&G display; 6: GPS steering requested without NMEA navigation data, "no nmea" on the controller; 12: network
//            error, "NET ERR" on the B&G display); fmt 17 = 8 character text, alternating
//            " PILOT " / " FAULT " every second until the alarm is acknowledged
//   ch 0x0B fmt 01: signed, 10..11 at rest: taken as the rudder angle (degrees, to be confirmed by moving the rudder)
//   ch 0xAF: autopilot off course (pyfastnet), blank so far; ch 0xBA, 0x76: unknown, always blank (fmt 0F) so far
//   cmd 0xFD from the pilot to the controller (0x51) after each of its commands: one byte, most likely a sequence
//            number (0E then 0F for two successive +1 / -1 presses; 08, 09, 0C, 0D, 0B, 0E seen otherwise)
// Format byte: bits 7-6 = divisor (1, 10, 100, 1000), bits 5-4 = display width, low nibble = layout: 1 signed
// 16-bit, 8 = 7-bit segment code + 9-bit unsigned value. Seen here only (not in the sources): 7 with 8 characters
// of text (the sources give x7 4 bytes), F = no value (2-byte record).
// ---------------------------------------------------------------------------------------------------------------
#ifndef BGNET_RUDDER_CHANNEL
#define BGNET_RUDDER_CHANNEL 0x0B
#endif
#ifndef BGNET_RUDDER_SIGN
#define BGNET_RUDDER_SIGN 1  // -1 if the angle comes out on the wrong side (+ = starboard on the display)
#endif
enum BgNetSteerMode : uint8_t { kBgNetSteerCompass = 1, kBgNetSteerPower = 2, kBgNetSteerNav = 3, kBgNetSteerVane = 4 };
enum BgNetPilotMode : uint8_t { kBgNetPilotUnknown = 0, kBgNetPilotStandby = 1, kBgNetPilotAuto = 2 };
struct BgNetPilot {
  uint8_t mode;            // BgNetPilotMode, from the status bit field
  uint8_t source;          // address of the pilot computer
  uint16_t status;         // raw status bit field (ch 0xB5)
  int16_t heading;         // degrees, -1 when unknown
  int16_t locked_heading;  // degrees, -1 when unknown or in standby
  uint32_t last_ms;        // millis() of the last status
  bool engaging;           // auto being engaged (0x0400)
  uint8_t steer;           // steering mode (BgNetSteerMode, status low nibble)
  uint16_t alarm;          // alarm code (ch 0x07), 0 = none
  char alarm_text[9];      // last alarm word ("PILOT", "FAULT"...) trimmed, "" when none
  bool adjusting;          // locked heading changed in the last seconds (0x0020)
};
// True while a pilot status was received in the last 5 s.
bool BgNet_GetPilot(BgNetPilot *out);
// Pilot commands (autopilot page). The frames the controller sends to the pilot are not decoded yet (they arrive with
// parity errors, see the "[BG CMD]" traces), so nothing is sent: BgNet_PilotCommandsAvailable() returns false and the
// buttons stay disabled.
enum BgNetPilotCommand : uint8_t {
  kBgNetCmdStandby, kBgNetCmdAuto,
  kBgNetCmdPort10, kBgNetCmdPort1, kBgNetCmdStbd1, kBgNetCmdStbd10,
  kBgNetCmdCompass, kBgNetCmdVane, kBgNetCmdNav,
  kBgNetCmdCount
};
bool BgNet_PilotCommandsAvailable();
bool BgNet_SendPilotCommand(BgNetPilotCommand command);  // false: not sent

// Short French name of a steering mode ("Compas", "Nav", "Vent"; "Mode n" when unknown).
const char *BgNet_SteerModeName(uint8_t steer);
// Short French text of a pilot alarm code ("" when unknown).
const char *BgNet_PilotAlarmText(uint16_t code);
// Rudder angle (degrees, + starboard) from BGNET_RUDDER_CHANNEL; false when not received in the last 3 s.
bool BgNet_Rudder(float *deg);

// ---------------------------------------------------------------------------------------------------------------
// Wind transmission (experimental, off at start-up): the NMEA2000 wind is sent on the B&G Network as a wind processor
// would (FROM 0x05 "wind CPU", TO 0xFF broadcast, command 0x01), so that the pilot can use it (vane mode) and the B&G
// displays can show it. Encoding from github.com/ghotihook/pyfastnet (captured frames of a B&G wind processor):
//   ch 0x4D AWS kn, 0x4F AWS m/s, 0x55 TWS kn, 0x56 TWS m/s: format 0x61 / 0x51, signed 16-bit / 10
//   ch 0x51 AWA, 0x59 TWA: format 0x13, segment byte (0xA0 / 0xA8 "-" before the digits = port, 0x20 / 0x28 after =
//                          starboard) then the angle 0..180 on one byte
//   ch 0x6D TWD: format 0x08, segment 0x66 ("°M") and 9-bit value (magnetic)
// Bus access: a frame only starts after BGNET_TX_IDLE_MS without any received byte; the receiver reads every frame
// back (SP3485 always receiving): a matching read-back counts as an echo, a missing or corrupted one as a collision.
// A frame from 0x05 that is not our echo means that a real wind processor is on the bus: transmission stops at once.
// ---------------------------------------------------------------------------------------------------------------
#ifndef BGNET_WIND_ADDRESS
#define BGNET_WIND_ADDRESS 0x05
#endif
#ifndef BGNET_WIND_PERIOD_MS
#define BGNET_WIND_PERIOD_MS 500
#endif
#ifndef BGNET_TX_IDLE_MS
#define BGNET_TX_IDLE_MS 6
#endif
struct BgNetWind {  // NAN = not available
  float awa;  // degrees, -180..180, negative = port
  float aws;  // knots
  float twa;  // degrees, -180..180, negative = port
  float tws;  // knots
  float twd;  // degrees magnetic, 0..360
};
// Latest wind to send (called from the bus task with the NMEA2000 values).
void BgNet_SetWind(const BgNetWind &wind);
// Demo wind (UI, demo mode, called often): replaces the NMEA2000 values for 2 s after each call, so that the
// transmission and its read-back can be tried without wind instruments.
void BgNet_SetDemoWind(const BgNetWind &wind);
void BgNet_SetWindTx(bool on);  // UI; refused (stays off) while another wind processor is on the bus
bool BgNet_WindTxEnabled();
bool BgNet_TxError();  // a frame was not read back correctly in the last 5 s (header B&G indicator in error)
struct BgNetTxStats {
  uint32_t sent;        // frames written to the UART
  uint32_t echo_ok;     // read back identical
  uint32_t errors;      // read back missing or corrupted (transmission errors)
  uint32_t last_error_ms;  // millis() of the last one, 0: none
  uint32_t deferred;    // send time reached while the bus was busy (sent a little later)
  uint32_t no_data;     // send time reached without any fresh wind value
  uint32_t last_sent_ms;
  bool conflict;        // another unit sends from BGNET_WIND_ADDRESS (transmission stopped)
};
void BgNet_GetTxStats(BgNetTxStats *out);

// Names of the known commands and data channels ("" / "?" when unknown).
const char *BgNet_CommandName(uint8_t command);
const char *BgNet_ChannelName(uint8_t channel);

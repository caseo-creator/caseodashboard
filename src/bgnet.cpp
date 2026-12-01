#include "bgnet.h"

#include <HardwareSerial.h>
#include "driver/uart.h"
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "n2k_time.h"

namespace {

HardwareSerial &g_uart = Serial1;

constexpr size_t kBufSize = 300;  // 5 header + up to 255 body + 1 checksum
uint8_t g_buf[kBufSize];
uint32_t g_ms[kBufSize];      // millis() when each byte was read
int64_t g_us[kBufSize];       // wall clock (us since 1970) when each byte was read
size_t g_len = 0;

// Statistics (error counters are bumped from the UART event task).
uint32_t g_bytes = 0;
uint32_t g_frames_ok = 0;
uint32_t g_frames_seeded = 0;  // body checksum only valid with the 0x56 seed
uint32_t g_bad_body = 0;
uint32_t g_resync_bytes = 0;   // bytes discarded while hunting for a valid header
volatile uint32_t g_err_parity = 0;
volatile uint32_t g_err_frame = 0;
volatile uint32_t g_err_overflow = 0;
volatile uint32_t g_err_break = 0;

bool g_traces = false;
volatile uint32_t g_last_frame_ms = 0;
volatile uint32_t g_last_error_ms = 0;
uint32_t g_errors_seen = 0;  // parity + frame + bad body at the last check
uint32_t g_print_window_ms = 0;
uint32_t g_printed_this_s = 0;
uint32_t g_suppressed = 0;
uint32_t g_last_report_ms = 0;
uint32_t g_last_bytes = 0;
uint32_t g_last_frames = 0;

// Raw sample of the bytes received since the last report (shown while no frame is recognised).
uint8_t g_sample[24];
size_t g_sample_len = 0;

struct ChannelName {
  uint8_t id;
  const char *name;
};
// Names cross-checked between the Oppedijk and Yachtd write-ups; others vary between sources.
const ChannelName kChannels[] = {
    {0x01, "Rudder"},     {0x1C, "AirTemp F"},  {0x1D, "AirTemp C"},  {0x1E, "SeaTemp C"},
    {0x1F, "SeaTemp C?"}, {0x27, "OffCourse"},  {0x33, "Heel"},       {0x41, "BSP kn"},
    {0x42, "BSP raw"},    {0x44, "YawRate"},    {0x49, "Heading"},    {0x4A, "Hdg raw"},
    {0x4D, "AWS kn"},     {0x4E, "AWS raw"},    {0x4F, "AWS m/s"},    {0x50, "AWS NMEA"},
    {0x51, "AWA"},        {0x52, "AWA raw"},    {0x53, "TargetTWA"},  {0x55, "TWS kn"},
    {0x56, "TWS m/s"},    {0x57, "TWA?"},       {0x59, "TWA"},        {0x64, "AvgSpd kn"},
    {0x65, "AvgSpd raw"}, {0x69, "Course"},     {0x6A, "TWD"},        {0x75, "Timer"},
    {0x77, "Polar%"},     {0x7C, "TargetBSP"},  {0x7D, "VMG?"},       {0x7F, "VMG kn"},
    {0x81, "DR dist?"},   {0x82, "TideDrift"},  {0x83, "TideSet"},    {0x86, "BaroTrend"},
    {0x87, "Baro"},       {0x8D, "Battery V"},  {0x9B, "Trim"},       {0x9C, "MastAngle"},
    {0xC1, "Depth m"},    {0xC2, "Depth ft"},   {0xC3, "Depth fm"},   {0xCD, "Log NM"},
    {0xCF, "Trip NM"},    {0xD3, "DR course"},  {0xDB, "LocalTime"},  {0xDC, "UTC"},
    {0xE8, "COG T"},      {0xE9, "COG M"},      {0xEA, "SOG"},        {0xED, "XTE"},
};

const char *channelName(uint8_t id) {
  for (const ChannelName &c : kChannels) {
    if (c.id == id) return c.name;
  }
  return "?";
}

const char *commandName(uint8_t cmd) {
  switch (cmd) {
    case 0x00: return "probe/reset";
    case 0x01: return "data";
    case 0x03: return "NMEA FFD";
    case 0x0B: case 0x0C: return "keep-alive";
    case 0x20: case 0x21: case 0x22: return "alarm";
    case 0x68: return "data req";
    case 0x6A: return "data reply";
    case 0xC8: return "FFD off";
    case 0xC9: return "light";
    case 0xCD: case 0xCE: return "damping";
    case 0xFC: return "chan assign";
    case 0xFD: return "assign ack";
    case 0xFF: return "FFD startup";
    default:   return "";
  }
}

// Total record length (channel + format + data) from the low nibble of the format byte; 0 = unknown.
size_t recordLength(uint8_t fmt) {
  switch (fmt & 0x0F) {
    case 0x1: case 0x2: case 0x8: return 4;
    case 0x3: return 5;
    case 0x4: return 6;
    case 0x5: return 4;   // timer mm:ss
    case 0x6: return 6;   // 4 segment characters
    case 0xB: return 6;
    default:  return 0;
  }
}

uint8_t sum8(const uint8_t *p, size_t n) {
  uint8_t s = 0;
  for (size_t i = 0; i < n; i++) s += p[i];
  return s;
}

bool allowPrint() {
  if (!g_traces) return false;
  if (BGNET_MAX_FRAMES_PER_S == 0) return true;
  const uint32_t now = millis();
  if (now - g_print_window_ms >= 1000) {
    g_print_window_ms = now;
    g_printed_this_s = 0;
  }
  if (g_printed_this_s >= BGNET_MAX_FRAMES_PER_S) {
    g_suppressed++;
    return false;
  }
  g_printed_this_s++;
  return true;
}

void printHex(char *out, size_t cap, size_t &n, const uint8_t *p, size_t len) {
  for (size_t i = 0; i < len && n + 4 < cap; i++) {
    n += snprintf(out + n, cap - n, " %02X", p[i]);
  }
}

// Decodes the channel records of a 0x01 data frame, one line per record.
void printRecords(const uint8_t *body, size_t size) {
  size_t i = 0;
  while (i + 2 <= size) {
    const uint8_t ch = body[i];
    const uint8_t fmt = body[i + 1];
    const size_t rec = recordLength(fmt);
    char line[96];
    size_t n = 0;
    if (rec == 0 || i + rec > size) {
      n += snprintf(line, sizeof(line), "      ch %02X fmt %02X: unknown layout, rest:", ch, fmt);
      printHex(line, sizeof(line), n, body + i, size - i);
      Serial.println(line);
      return;
    }
    const uint8_t *d = body + i + 2;
    static const uint16_t kDiv[4] = {1, 10, 100, 1000};
    const uint16_t div = kDiv[(fmt >> 6) & 3];
    n += snprintf(line, sizeof(line), "      ch %02X %-11s fmt %02X:", ch, channelName(ch), fmt);
    switch (fmt & 0x0F) {
      case 0x1: {  // signed 16-bit
        const int16_t v = (int16_t)((d[0] << 8) | d[1]);
        n += snprintf(line + n, sizeof(line) - n, " %.3g", (double)v / div);
        break;
      }
      case 0x8: {  // unsigned 16-bit
        const uint16_t v = (uint16_t)((d[0] << 8) | d[1]);
        n += snprintf(line + n, sizeof(line) - n, " %.3g", (double)v / div);
        break;
      }
      case 0x5:  // timer
        n += snprintf(line + n, sizeof(line) - n, " timer %02u:%02u", d[0], d[1]);
        break;
      default:
        n += snprintf(line + n, sizeof(line) - n, " raw");
        printHex(line, sizeof(line), n, d, rec - 2);
        break;
    }
    Serial.println(line);
    i += rec;
  }
}

// "[BG 1234.567 10:47:12.345]": seconds since boot, then local time when the clock is set.
size_t printStamp(char *out, size_t cap, uint32_t ms, int64_t us) {
  size_t n = snprintf(out, cap, "[BG %lu.%03lu", (unsigned long)(ms / 1000), (unsigned long)(ms % 1000));
  if (N2kTime_IsSet()) {
    const time_t sec = (time_t)(us / 1000000);
    struct tm t;
    localtime_r(&sec, &t);
    n += snprintf(out + n, cap - n, " %02d:%02d:%02d.%03d", t.tm_hour, t.tm_min, t.tm_sec, (int)((us / 1000) % 1000));
  }
  n += snprintf(out + n, cap - n, "]");
  return n;
}

void printFrame(const uint8_t *f, size_t size, bool seeded, uint32_t ms, int64_t us) {
  if (!allowPrint()) return;
  char line[1024];  // up to 256 bytes in hex
  size_t n = printStamp(line, sizeof(line), ms, us);
  n += snprintf(line + n, sizeof(line) - n, " to=%02X from=%02X cmd=%02X %-11s len=%3u%s |", f[0], f[1], f[3],
                commandName(f[3]), (unsigned)size, seeded ? " (cs seed 56)" : "");
  printHex(line, sizeof(line), n, f + 5, size + 1);
  Serial.println(line);
  if (f[3] == 0x01) printRecords(f + 5, size);
}

void drop(size_t k) {
  memmove(g_buf, g_buf + k, g_len - k);
  memmove(g_ms, g_ms + k, (g_len - k) * sizeof(g_ms[0]));
  memmove(g_us, g_us + k, (g_len - k) * sizeof(g_us[0]));
  g_len -= k;
}

// Consumes as many complete frames as possible from g_buf.
void parse() {
  while (g_len >= 5) {
    if (sum8(g_buf, 5) != 0) {  // not a header: slide one byte
      drop(1);
      g_resync_bytes++;
      continue;
    }
    const size_t size = g_buf[2];
    const size_t total = 5 + size + 1;
    if (total > kBufSize) {
      drop(1);
      g_resync_bytes++;
      continue;
    }
    if (g_len < total) return;  // wait for the rest
    const uint8_t body_sum = sum8(g_buf + 5, size + 1);
    if (body_sum == 0 || (uint8_t)(body_sum + 0x56) == 0) {
      const bool seeded = body_sum != 0;
      g_frames_ok++;
      g_last_frame_ms = millis();
      if (seeded) g_frames_seeded++;
      printFrame(g_buf, size, seeded, g_ms[total - 1], g_us[total - 1]);
      drop(total);
    } else {
      g_bad_body++;
      drop(1);  // header checksum matched by chance, or corrupted body: resync
      g_resync_bytes++;
    }
  }
}

void report() {
  const uint32_t now = millis();
  const uint32_t errors = g_err_parity + g_err_frame + g_bad_body;
  if (errors != g_errors_seen) {
    g_errors_seen = errors;
    g_last_error_ms = now;
  }
  if (!g_traces) return;
  const uint32_t dt = now - g_last_report_ms;
  if (dt < BGNET_REPORT_MS) return;
  g_last_report_ms = now;

  const float bps = (g_bytes - g_last_bytes) * 1000.0f / dt;
  const float fps = (g_frames_ok - g_last_frames) * 1000.0f / dt;
  const bool frames_this_period = g_frames_ok != g_last_frames;
  g_last_bytes = g_bytes;
  g_last_frames = g_frames_ok;

  Serial.printf("[BG] %u baud 8O2 RX=GPIO%d | bytes=%lu (%.0f/s) frames=%lu (%.1f/s, %lu seeded) badBody=%lu "
                "resync=%lu | parityErr=%lu frameErr=%lu overflow=%lu break=%lu suppressed=%lu\n",
                (unsigned)BGNET_BAUD, BGNET_RX_PIN, (unsigned long)g_bytes, bps, (unsigned long)g_frames_ok, fps,
                (unsigned long)g_frames_seeded, (unsigned long)g_bad_body, (unsigned long)g_resync_bytes,
                (unsigned long)g_err_parity, (unsigned long)g_err_frame, (unsigned long)g_err_overflow,
                (unsigned long)g_err_break, (unsigned long)g_suppressed);

  if (g_bytes == 0) {
    Serial.println("[BG] no byte received: check B&G Network wiring (White=Data+ -> A1/TX+, Green=Data- -> B1/TX-, "
                   "common 0V) and that the bus is powered");
  } else if (!frames_this_period && g_sample_len > 0) {
    char line[128];
    size_t n = snprintf(line, sizeof(line), "[BG] no valid frame, raw sample:");
    printHex(line, sizeof(line), n, g_sample, g_sample_len);
    Serial.println(line);
    if (g_err_parity + g_err_frame > 0) {
      Serial.println("[BG] parity/framing errors: wrong baud (try 11000 for Network Quad/Wind) or A/B swapped");
    }
  }
  g_sample_len = 0;
}

}  // namespace

void BgNet_KeepTransceiverReceiving() {
  digitalWrite(BGNET_RS485_DI_PIN, HIGH);  // level set before the pin becomes an output: no glitch
  pinMode(BGNET_RS485_DI_PIN, OUTPUT);
  digitalWrite(BGNET_RS485_DI_PIN, HIGH);
}

void BgNet_Begin(bool traces) {
  g_traces = traces;
  BgNet_KeepTransceiverReceiving();
  g_uart.setRxBufferSize(2048);  // must precede begin()
  g_uart.onReceiveError([](hardwareSerial_error_t err) {
    switch (err) {
      case UART_PARITY_ERROR:      g_err_parity++; break;
      case UART_FRAME_ERROR:       g_err_frame++; break;
      case UART_BUFFER_FULL_ERROR:
      case UART_FIFO_OVF_ERROR:    g_err_overflow++; break;
      case UART_BREAK_ERROR:       g_err_break++; break;
      default: break;
    }
  });
  g_uart.begin(BGNET_BAUD, SERIAL_8O2, BGNET_RX_PIN, BGNET_TX_PIN);
  uart_set_line_inverse(UART_NUM_1, UART_SIGNAL_TXD_INV);  // Serial1; TX idle low = open-collector transistor off
  if (traces) {
    Serial.printf("[BG] B&G Network started: %u baud 8O2, RX=GPIO%d (SP3485 RO), TX=GPIO%d inverted (open collector), "
                  "GPIO%d held high (SP3485 receive only)\n",
                  (unsigned)BGNET_BAUD, BGNET_RX_PIN, BGNET_TX_PIN, BGNET_RS485_DI_PIN);
  }
  g_last_report_ms = millis();
}

void BgNet_Loop() {
  int avail = g_uart.available();
  const uint32_t ms = millis();
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  const int64_t us = (int64_t)tv.tv_sec * 1000000 + tv.tv_usec;
  while (avail-- > 0) {
    const int c = g_uart.read();
    if (c < 0) break;
    g_bytes++;
    if (g_sample_len < sizeof(g_sample)) g_sample[g_sample_len++] = (uint8_t)c;
#if BGNET_PRINT_RAW
    if (allowPrint()) Serial.printf("[BG RAW] %02X\n", c);
#endif
    if (g_len == kBufSize) {  // cannot happen with a 255 byte max frame, but stay safe
      drop(1);
      g_resync_bytes++;
    }
    g_ms[g_len] = ms;
    g_us[g_len] = us;
    g_buf[g_len++] = (uint8_t)c;
  }
  parse();
  report();
}

int BgNet_Link() {
  const uint32_t now = millis();
  if (g_frames_ok > 0 && now - g_last_frame_ms < 2000) return 1;
  if (g_last_error_ms != 0 && now - g_last_error_ms < 2000) return 2;
  return 0;
}

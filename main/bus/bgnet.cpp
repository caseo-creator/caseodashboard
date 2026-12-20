#include "trace_log.h"
#include "bgnet.h"

#include <atomic>

#include "nvs_store.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "hal/uart_ll.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include "n2k_time.h"
#include "sys_time.h"

namespace {

constexpr uart_port_t kUart = UART_NUM_1;
constexpr int kUartRxBufSize = 2048;  // about 1.6 s of input at 11000 baud
QueueHandle_t g_uart_queue = nullptr;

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
std::atomic<uint32_t> g_err_parity{0};
std::atomic<uint32_t> g_err_frame{0};
std::atomic<uint32_t> g_err_overflow{0};
std::atomic<uint32_t> g_err_break{0};

// Line configuration: g_cfg is the one in use; the UI posts a new one in g_pending_cfg (applied by BgNet_Loop).
BgNetConfig g_cfg = kBgNetDefaultConfig;
BgNetConfig g_pending_cfg = kBgNetDefaultConfig;
volatile bool g_cfg_pending = false;
volatile bool g_reset_pending = false;

// Per source / command / channel counters, sorted by id; written by BgNet_Loop, copied by the UI (g_mux).
portMUX_TYPE g_mux = portMUX_INITIALIZER_UNLOCKED;
BgNetCounter g_sources[kBgNetMaxSources];
BgNetCounter g_commands[kBgNetMaxCommands];
BgNetCounter g_channels[kBgNetMaxChannels];
int g_source_count = 0, g_command_count = 0, g_channel_count = 0;

bool g_traces = false;
std::atomic<uint32_t> g_last_frame_ms{0};
std::atomic<uint32_t> g_last_error_ms{0};
uint32_t g_errors_seen = 0;  // parity + frame + bad body at the last check
#if BGNET_MAX_FRAMES_PER_S > 0
uint32_t g_print_window_ms = 0;
uint32_t g_printed_this_s = 0;
#endif
uint32_t g_suppressed = 0;

// Wind transmission (see bgnet.h). g_wind and g_tx under g_mux.
BgNetWind g_wind = {NAN, NAN, NAN, NAN, NAN};
std::atomic<bool> g_wind_tx{false};
uint32_t g_demo_wind_ms = 0;  // last BgNet_SetDemoWind, 0: never
constexpr uint32_t kDemoWindHoldMs = 2000;
BgNetTxStats g_tx = {};
int64_t g_last_rx_us = 0;       // esp_timer time of the last received byte
uint8_t g_echo[64];             // last frame sent, waiting for its read-back
size_t g_echo_len = 0;
uint32_t g_echo_ms = 0;
constexpr uint32_t kEchoTimeoutMs = 200;
uint32_t g_next_tx_ms = 0;
bool g_deferring = false;
uint32_t g_other_wind_ms = 0;   // last frame from BGNET_WIND_ADDRESS that was not our echo
constexpr uint32_t kOtherWindHoldMs = 10000;
uint32_t g_last_report_ms = 0;
uint32_t g_last_bytes = 0;
uint32_t g_last_frames = 0;

// Raw history of the last received bytes, printed around each pilot acknowledgement (cmd 0xFD): the command that
// caused it was sent by another unit just before, and is not decoded (parity errors), so it is shown raw.
struct RawByte {
  uint8_t b;
  bool parity;  // a parity error was reported while this byte was read (approximate)
  bool frame;   // a framing error (stop bit at 0) was reported while this byte was read (approximate)
  uint32_t ms;
};
constexpr size_t kRawRing = 96;
RawByte g_raw[kRawRing];
size_t g_raw_count = 0;  // total bytes pushed
uint32_t g_raw_parity_seen = 0;
uint32_t g_raw_frame_seen = 0;
constexpr uint32_t kCmdWindowMs = 400;  // bytes shown before the acknowledgement

void rawPush(uint8_t b, uint32_t ms) {
  const uint32_t parity = g_err_parity, frame = g_err_frame;
  g_raw[g_raw_count % kRawRing] = {b, parity != g_raw_parity_seen, frame != g_raw_frame_seen, ms};
  g_raw_parity_seen = parity;
  g_raw_frame_seen = frame;
  g_raw_count++;
}

// "[BG CMD] before ack 0E (to 51): 51 12 03 ..." with "!" after the bytes read with a parity error and "~" after
// those read with a framing error. With the line set to no parity and 1 stop bit, the 9th bit of an 8051-style
// 9-bit UART is read as the stop bit: "~" then marks the bytes sent with a 9th bit at 0.
void printCommandContext(const uint8_t *f, uint32_t start_ms) {
  if (!g_traces) return;
  char line[800];
  size_t n = snprintf(line, sizeof(line), "[BG CMD] raw bytes in the %lu ms before ack %02X (pilot %02X -> %02X):",
                      (unsigned long)kCmdWindowMs, f[5], f[1], f[0]);
  const size_t first = g_raw_count > kRawRing ? g_raw_count - kRawRing : 0;
  for (size_t i = first; i < g_raw_count && n + 6 < sizeof(line); i++) {
    const RawByte &r = g_raw[i % kRawRing];
    if (start_ms - r.ms > kCmdWindowMs) continue;
    n += snprintf(line + n, sizeof(line) - n, " %02X%s%s", r.b, r.parity ? "!" : "", r.frame ? "~" : "");
  }
  tracePuts(line);
}

// Raw sample of the bytes received since the last report (shown while no frame is recognised).
uint8_t g_sample[24];
size_t g_sample_len = 0;

// Total record length (channel + format + data) from the low nibble of the format byte; 0 = unknown.
size_t recordLength(uint8_t fmt) {
  switch (fmt & 0x0F) {
    case 0x1: case 0x2: case 0x3: case 0x8: return 4;  // x3: segment + 8-bit value (pyfastnet captures: AWA, TWA)
    case 0x4: return 6;
    case 0x5: return 4;   // timer mm:ss
    case 0x6: return 6;   // 4 segment characters
    case 0x7: return 10;  // 8 ASCII characters (pilot alarm text, NUL padded)
    case 0xA: return 6;   // two signed 16-bit values (pyfastnet)
    case 0xB: return 6;
    case 0xF: return 2;   // no value (channel blanked)
    default:  return 0;
  }
}

// Adds one to the counter of `id` (inserted in id order; nullptr when the table is full). Called under g_mux.
BgNetCounter *bump(BgNetCounter *table, int &count, int cap, uint8_t id, uint32_t now) {
  int i = 0;
  while (i < count && table[i].id < id) i++;
  if (i == count || table[i].id != id) {
    if (count == cap) return nullptr;
    memmove(table + i + 1, table + i, (count - i) * sizeof(table[0]));
    table[i] = {};
    table[i].id = id;
    count++;
  }
  table[i].count++;
  table[i].last_ms = now;
  return &table[i];
}

void keep(BgNetCounter *c, uint8_t fmt, const uint8_t *d, size_t len) {
  if (c == nullptr) return;
  c->fmt = fmt;
  c->len = (uint8_t)(len < sizeof(c->data) ? len : sizeof(c->data));
  memcpy(c->data, d, c->len);
}

uint16_t u16(const uint8_t *d) { return (uint16_t)((d[0] << 8) | d[1]); }
// Format x8: 7-bit display segment code (unit sign, e.g. 0x66 = "°M") then a 9-bit unsigned value (pyfastnet).
uint16_t value9(const uint8_t *d) { return (uint16_t)(((d[0] & 1) << 8) | d[1]); }

// Autopilot state (see bgnet.h), written under g_mux.
const BgNetPilot kPilotReset = {kBgNetPilotUnknown, 0, 0, -1, -1, 0, false, 0, 0, "", false};
float g_rudder = 0;
uint32_t g_rudder_ms = 0;
constexpr uint32_t kRudderTimeoutMs = 3000;
BgNetPilot g_pilot = kPilotReset;
constexpr uint32_t kPilotTimeoutMs = 5000;
constexpr uint32_t kLockedTimeoutMs = 3000;  // the locked heading stops when the pilot leaves auto
uint32_t g_locked_ms = 0;
uint32_t g_alarm_text_ms = 0;
constexpr uint32_t kAlarmTextTimeoutMs = 3000;  // the text is repeated every second while the alarm is not acknowledged

void decodeRecord(uint8_t src, uint8_t ch, uint8_t fmt, const uint8_t *d, size_t len, uint32_t now) {
  if (ch == 0x07) {  // pilot alarm: code (fmt 08 / 18), text (fmt 17, alternating words), blank (fmt 0F) when cleared
    switch (fmt & 0x0F) {
      case 0x8:
        if (len >= 2) g_pilot.alarm = u16(d);
        break;
      case 0x7: {
        size_t a = 0, b = len;  // trimmed copy
        while (a < b && (d[a] == ' ' || d[a] == 0)) a++;
        while (b > a && (d[b - 1] == ' ' || d[b - 1] == 0)) b--;
        const size_t n = b - a < sizeof(g_pilot.alarm_text) - 1 ? b - a : sizeof(g_pilot.alarm_text) - 1;
        memcpy(g_pilot.alarm_text, d + a, n);
        g_pilot.alarm_text[n] = '\0';
        g_alarm_text_ms = now;
        break;
      }
      case 0xF:
        g_pilot.alarm = 0;
        g_pilot.alarm_text[0] = '\0';
        break;
      default:
        break;
    }
    return;
  }
  if (ch == BGNET_RUDDER_CHANNEL && (fmt & 0x0F) == 0x01 && len >= 2) {
    static const float kDiv[4] = {1, 10, 100, 1000};
    g_rudder = BGNET_RUDDER_SIGN * (int16_t)u16(d) / kDiv[(fmt >> 6) & 3];
    g_rudder_ms = now != 0 ? now : 1;
    return;
  }
  if ((fmt & 0x0F) != 0x08 || len < 2) return;
  const uint16_t v = ch == 0xB5 ? u16(d) : value9(d);  // the pilot status uses the 16 bits as flags
  switch (ch) {
    case 0x49:
      if (v < 360) g_pilot.heading = (int16_t)v;
      break;
    case 0xA6:
      if (v < 360) {
        g_pilot.locked_heading = (int16_t)v;
        g_locked_ms = now;
      }
      break;
    case 0xB5:
      g_pilot.status = v;
      g_pilot.source = src;
      g_pilot.mode = (v & 0x0500) ? kBgNetPilotAuto : kBgNetPilotStandby;
      g_pilot.engaging = (v & 0x0400) != 0;
      g_pilot.steer = (uint8_t)(v & 0x0F);
      g_pilot.adjusting = (v & 0x0020) != 0;
      g_pilot.last_ms = now;
      break;
    default:
      break;
  }
}

// Statistics of a valid frame: source address, command and, for the data frames, the channel of each record (with
// its last value). A record of unknown layout is counted, then takes the rest of the frame.
void countFrame(const uint8_t *f, size_t size) {
  const uint32_t now = millis();
  const uint8_t *body = f + 5;
  portENTER_CRITICAL(&g_mux);
  bump(g_sources, g_source_count, kBgNetMaxSources, f[1], now);
  keep(bump(g_commands, g_command_count, kBgNetMaxCommands, f[3], now), 0, body, size);
  if (f[3] == 0x01) {
    size_t i = 0;
    while (i + 2 <= size) {
      size_t rec = recordLength(body[i + 1]);
      const bool known = rec != 0 && i + rec <= size;
      if (!known) rec = size - i;
      keep(bump(g_channels, g_channel_count, kBgNetMaxChannels, body[i], now), body[i + 1], body + i + 2, rec - 2);
      if (known) decodeRecord(f[1], body[i], body[i + 1], body + i + 2, rec - 2, now);
      i += rec;
    }
  }
  if (g_pilot.locked_heading >= 0 &&
      (now - g_locked_ms > kLockedTimeoutMs || g_pilot.mode == kBgNetPilotStandby)) {
    g_pilot.locked_heading = -1;  // the standby status can come after the last A6 of the auto period
  }
  if (g_pilot.alarm_text[0] != '\0' && now - g_alarm_text_ms > kAlarmTextTimeoutMs) g_pilot.alarm_text[0] = '\0';
  portEXIT_CRITICAL(&g_mux);
}

void resetStats() {
  portENTER_CRITICAL(&g_mux);
  g_source_count = g_command_count = g_channel_count = 0;
  g_pilot = kPilotReset;
  g_rudder_ms = 0;
  {
    const bool conflict = g_tx.conflict;
    g_tx = {};
    g_tx.conflict = conflict;
  }
  g_bytes = g_frames_ok = g_frames_seeded = g_bad_body = g_resync_bytes = 0;
  g_err_parity = g_err_frame = g_err_overflow = g_err_break = 0;
  portEXIT_CRITICAL(&g_mux);
  g_errors_seen = 0;
  g_last_frame_ms = g_last_error_ms = 0;
  g_last_bytes = g_last_frames = 0;
  g_sample_len = 0;
  g_len = 0;
}

const char *parityText(uint8_t p) { return p == kBgNetParityNone ? "N" : p == kBgNetParityEven ? "E" : "O"; }

// Line errors reported by the UART driver, counted (the bytes stay readable: no flush).
void uartEventTask(void *) {
  uart_event_t event;
  for (;;) {
    if (xQueueReceive(g_uart_queue, &event, portMAX_DELAY) != pdTRUE) continue;
    switch (event.type) {
      case UART_PARITY_ERR: g_err_parity++; break;
      case UART_FRAME_ERR: g_err_frame++; break;
      case UART_BUFFER_FULL:
      case UART_FIFO_OVF: g_err_overflow++; break;
      case UART_BREAK: g_err_break++; break;
      default: break;
    }
  }
}

// Installs the UART driver (8 data bits; parity, stop bits and polarities set by applyConfig).
bool uartInstall() {
  uart_config_t c = {};
  c.baud_rate = static_cast<int>(g_cfg.baud);
  c.data_bits = UART_DATA_8_BITS;
  c.parity = UART_PARITY_ODD;
  c.stop_bits = UART_STOP_BITS_2;
  c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
  c.source_clk = UART_SCLK_DEFAULT;
  if (uart_driver_install(kUart, kUartRxBufSize, 0, 20, &g_uart_queue, 0) != ESP_OK) return false;
  if (uart_param_config(kUart, &c) != ESP_OK) return false;
  if (uart_set_pin(kUart, BGNET_TX_PIN, BGNET_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE) != ESP_OK) return false;
  gpio_pullup_en(static_cast<gpio_num_t>(BGNET_RX_PIN));
  // Bytes reach the driver buffer after 1 idle symbol or 120 bytes in the FIFO.
  uart_set_rx_timeout(kUart, 1);
  uart_set_rx_full_threshold(kUart, 120);
  return xTaskCreate(uartEventTask, "bgnet_uart", 3072, nullptr, 4, nullptr) == pdPASS;
}

// Programs the UART with g_cfg and drops pending input.
void applyConfig() {
  uart_set_baudrate(kUart, g_cfg.baud);
  uart_set_parity(kUart, g_cfg.parity == kBgNetParityNone   ? UART_PARITY_DISABLE
                              : g_cfg.parity == kBgNetParityEven ? UART_PARITY_EVEN
                                                                 : UART_PARITY_ODD);
  uart_set_stop_bits(kUart, g_cfg.stop_bits == 1 ? UART_STOP_BITS_1 : UART_STOP_BITS_2);
  uint32_t inv = 0;
  if (g_cfg.rx_inverted) inv |= UART_SIGNAL_RXD_INV;
  if (g_cfg.tx_inverted) inv |= UART_SIGNAL_TXD_INV;
  uart_set_line_inverse(kUart, inv);
  // Keep the bytes received with a parity / frame error in the RX FIFO (ERR_WR_MASK = 0, the reset value, forced in
  // case a driver changed it): a unit using the 9th bit differently must still be seen, only counted as an error.
  uart_ll_discard_error_data(UART_LL_GET_HW(kUart), false);
  uart_flush_input(kUart);
  if (g_traces) {
    tracef("[BG] line: %lu baud 8%s%u, RX %s, TX %s\n", (unsigned long)g_cfg.baud, parityText(g_cfg.parity),
           (unsigned)g_cfg.stop_bits, g_cfg.rx_inverted ? "inverted" : "normal",
           g_cfg.tx_inverted ? "inverted" : "normal");
  }
}

void loadConfig() {
  NvsStore prefs("BgNet", false);
  if (!prefs.ok()) return;  // never saved: defaults
  BgNetConfig c = kBgNetDefaultConfig;
  c.baud = prefs.getUInt("baud", c.baud);
  c.parity = (uint8_t)prefs.getUInt("parity", c.parity);
  c.stop_bits = (uint8_t)prefs.getUInt("stop", c.stop_bits);
  c.rx_inverted = prefs.getBool("rxinv", c.rx_inverted);
  c.tx_inverted = prefs.getBool("txinv", c.tx_inverted);
  if (c.baud < 300 || c.baud > 1000000) c.baud = kBgNetDefaultConfig.baud;
  if (c.parity > kBgNetParityOdd) c.parity = kBgNetDefaultConfig.parity;
  if (c.stop_bits != 1 && c.stop_bits != 2) c.stop_bits = kBgNetDefaultConfig.stop_bits;
  g_cfg = c;
}

void saveConfig() {
  NvsStore prefs("BgNet", true);
  if (!prefs.ok()) return;
  prefs.putUInt("baud", g_cfg.baud);
  prefs.putUInt("parity", g_cfg.parity);
  prefs.putUInt("stop", g_cfg.stop_bits);
  prefs.putBool("rxinv", g_cfg.rx_inverted);
  prefs.putBool("txinv", g_cfg.tx_inverted);
}

uint8_t sum8(const uint8_t *p, size_t n) {
  uint8_t s = 0;
  for (size_t i = 0; i < n; i++) s += p[i];
  return s;
}

bool allowPrint() {
  if (!g_traces) return false;
#if BGNET_MAX_FRAMES_PER_S == 0
  return true;
#else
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
#endif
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
      tracePuts(line);
      return;
    }
    const uint8_t *d = body + i + 2;
    static const uint16_t kDiv[4] = {1, 10, 100, 1000};
    const uint16_t div = kDiv[(fmt >> 6) & 3];
    n += snprintf(line, sizeof(line), "      ch %02X %-11s fmt %02X:", ch, BgNet_ChannelName(ch), fmt);
    switch (fmt & 0x0F) {
      case 0x1: {  // signed 16-bit
        const int16_t v = (int16_t)u16(d);
        n += snprintf(line + n, sizeof(line) - n, " %g (%04X)", (double)v / div, (unsigned)u16(d));
        break;
      }
      case 0x8: {  // segment code + unsigned 9-bit (the pilot status: 16 flag bits)
        const uint16_t v = u16(d);
        if (ch == 0xB5) n += snprintf(line + n, sizeof(line) - n, " %04X", (unsigned)v);
        else n += snprintf(line + n, sizeof(line) - n, " %g (seg %02X, %04X)", (double)value9(d) / div, d[0] >> 1, v);
        if (ch == 0xB5) {
          static const char *const kSteer[] = {"?", "COMP", "POWER", "NAV", "VANE"};
          n += snprintf(line + n, sizeof(line) - n, " %s %s%s%s", (v & 0x0500) ? "AUTO" : "STANDBY",
                        (v & 0x0F) <= 4 ? kSteer[v & 0x0F] : "?", (v & 0x0400) ? " engaging" : "",
                        (v & 0x0020) ? " course-changed" : "");
        }
        break;
      }
      case 0x3:  // segment + 8-bit value; segment bit 7 = "-" before the digits = port (negative)
        n += snprintf(line + n, sizeof(line) - n, " %g (seg %02X)", (double)((d[0] & 0x80) ? -d[1] : d[1]) / div, d[0]);
        break;
      case 0x5:  // timer
        n += snprintf(line + n, sizeof(line) - n, " timer %02u:%02u", d[0], d[1]);
        break;
      case 0x7: {  // text
        n += snprintf(line + n, sizeof(line) - n, " \"");
        for (size_t k = 0; k < rec - 2 && n + 3 < sizeof(line); k++) {
          line[n++] = d[k] >= 0x20 && d[k] < 0x7F ? (char)d[k] : '.';
        }
        n += snprintf(line + n, sizeof(line) - n, "\"");
        break;
      }
      case 0xF:
        n += snprintf(line + n, sizeof(line) - n, " (blank)");
        break;
      default:
        n += snprintf(line + n, sizeof(line) - n, " raw");
        printHex(line, sizeof(line), n, d, rec - 2);
        break;
    }
    tracePuts(line);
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
                BgNet_CommandName(f[3]), (unsigned)size, seeded ? " (cs seed 56)" : "");
  printHex(line, sizeof(line), n, f + 5, size + 1);
  tracePuts(line);
  if (f[3] == 0x01) printRecords(f + 5, size);
}

// Our frame not read back, or read back corrupted. Under g_mux.
void txFailed(uint32_t now) {
  g_tx.errors++;
  g_tx.last_error_ms = now != 0 ? now : 1;
  g_echo_len = 0;
}

// A frame from the wind processor address: our own read-back, or another wind processor (transmission stopped).
void checkWindFrame(const uint8_t *f, size_t total) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&g_mux);
  if (g_echo_len == total && memcmp(f, g_echo, total) == 0) {
    g_tx.echo_ok++;
    g_echo_len = 0;
  } else {
    g_other_wind_ms = now != 0 ? now : 1;
    g_tx.conflict = true;
    g_wind_tx = false;
  }
  portEXIT_CRITICAL(&g_mux);
}

// Wind data frame, returns its length (0: no fresh value).
size_t buildWindFrame(const BgNetWind &w, uint8_t *f, size_t cap) {
  size_t n = 5;
  auto speed = [&](uint8_t ch, uint8_t fmt, float v) {  // signed 16-bit / 10
    if (isnan(v) || n + 4 > cap - 1) return;
    long x = lroundf(v * 10.0f);
    if (x < -32768) x = -32768;
    if (x > 32767) x = 32767;
    f[n++] = ch;
    f[n++] = fmt;
    f[n++] = (uint8_t)((x >> 8) & 0xFF);
    f[n++] = (uint8_t)(x & 0xFF);
  };
  auto angle = [&](uint8_t ch, float a, uint8_t port_seg, uint8_t stbd_seg) {  // side in the segment byte
    if (isnan(a) || n + 4 > cap - 1) return;
    long m = lroundf(fabsf(a));
    if (m > 180) m = 180;
    f[n++] = ch;
    f[n++] = 0x13;
    f[n++] = a < 0 && m != 0 ? port_seg : stbd_seg;
    f[n++] = (uint8_t)m;
  };
  constexpr float kMsPerKn = 0.514444f;
  speed(0x4D, 0x61, w.aws);
  speed(0x4F, 0x61, w.aws * kMsPerKn);
  angle(0x51, w.awa, 0xA0, 0x20);
  speed(0x55, 0x51, w.tws);
  speed(0x56, 0x61, w.tws * kMsPerKn);
  angle(0x59, w.twa, 0xA8, 0x28);
  if (!isnan(w.twd) && n + 4 <= cap - 1) {  // 9-bit value with the "°M" segment code
    const long v = ((lroundf(w.twd) % 360) + 360) % 360;
    f[n++] = 0x6D;
    f[n++] = 0x08;
    f[n++] = (uint8_t)((0x66 << 1) | ((v >> 8) & 1));
    f[n++] = (uint8_t)(v & 0xFF);
  }
  if (n == 5) return 0;
  f[0] = 0xFF;  // broadcast
  f[1] = BGNET_WIND_ADDRESS;
  f[2] = (uint8_t)(n - 5);
  f[3] = 0x01;  // data
  f[4] = (uint8_t)(0 - (f[0] + f[1] + f[2] + f[3]));
  f[n] = (uint8_t)(0 - sum8(f + 5, n - 5));
  return n + 1;
}

// Sends the wind every BGNET_WIND_PERIOD_MS, once the bus has been idle for BGNET_TX_IDLE_MS.
void windTx() {
  const uint32_t now = millis();
  portENTER_CRITICAL(&g_mux);
  if (g_echo_len != 0 && now - g_echo_ms > kEchoTimeoutMs) txFailed(now);  // no read-back: collision, no driver
  const bool waiting_echo = g_echo_len != 0;
  const BgNetWind w = g_wind;
  portEXIT_CRITICAL(&g_mux);
  if (!g_wind_tx || g_cfg_pending || waiting_echo || (int32_t)(now - g_next_tx_ms) < 0) return;
  if (esp_timer_get_time() - g_last_rx_us < (int64_t)BGNET_TX_IDLE_MS * 1000) {
    if (!g_deferring) {
      g_deferring = true;
      portENTER_CRITICAL(&g_mux);
      g_tx.deferred++;
      portEXIT_CRITICAL(&g_mux);
    }
    return;
  }
  g_deferring = false;
  g_next_tx_ms = now + BGNET_WIND_PERIOD_MS;
  uint8_t f[sizeof(g_echo)];
  const size_t len = buildWindFrame(w, f, sizeof(f));
  portENTER_CRITICAL(&g_mux);
  if (len == 0) {
    g_tx.no_data++;
  } else {
    memcpy(g_echo, f, len);
    g_echo_len = len;
    g_echo_ms = now;
    g_tx.sent++;
    g_tx.last_sent_ms = now;
  }
  portEXIT_CRITICAL(&g_mux);
  if (len != 0) uart_write_bytes(kUart, f, len);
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
      if (g_buf[1] == BGNET_WIND_ADDRESS) checkWindFrame(g_buf, total);
      countFrame(g_buf, size);
      printFrame(g_buf, size, seeded, g_ms[total - 1], g_us[total - 1]);
      if (g_buf[3] == 0xFD) printCommandContext(g_buf, g_ms[0]);
      drop(total);
    } else {
      g_bad_body++;
      if (g_buf[1] == BGNET_WIND_ADDRESS) {  // our frame read back corrupted (collision)
        portENTER_CRITICAL(&g_mux);
        if (g_echo_len != 0) txFailed(millis());
        portEXIT_CRITICAL(&g_mux);
      }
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

  tracef("[BG] %lu baud 8%s%u RX=GPIO%d | bytes=%lu (%.0f/s) frames=%lu (%.1f/s, %lu seeded) badBody=%lu "
         "resync=%lu | parityErr=%lu frameErr=%lu overflow=%lu break=%lu suppressed=%lu\n",
         (unsigned long)g_cfg.baud, parityText(g_cfg.parity), (unsigned)g_cfg.stop_bits, BGNET_RX_PIN,
         (unsigned long)g_bytes, bps, (unsigned long)g_frames_ok, fps,
         (unsigned long)g_frames_seeded, (unsigned long)g_bad_body, (unsigned long)g_resync_bytes,
         (unsigned long)g_err_parity, (unsigned long)g_err_frame, (unsigned long)g_err_overflow,
         (unsigned long)g_err_break, (unsigned long)g_suppressed);

  if (g_bytes == 0) {
    tracePuts("[BG] no byte received: check B&G Network wiring (White=Data+ -> A1/TX+, Green=Data- -> B1/TX-, "
         "common 0V) and that the bus is powered");
  } else if (!frames_this_period && g_sample_len > 0) {
    char line[128];
    size_t n = snprintf(line, sizeof(line), "[BG] no valid frame, raw sample:");
    printHex(line, sizeof(line), n, g_sample, g_sample_len);
    tracePuts(line);
    if (g_err_parity + g_err_frame > 0) {
      tracePuts("[BG] parity/framing errors: wrong baud (try 11000 for Network Quad/Wind) or A/B swapped");
    }
  }
  g_sample_len = 0;
}

}  // namespace

void BgNet_KeepTransceiverReceiving() {
  const gpio_num_t di = static_cast<gpio_num_t>(BGNET_RS485_DI_PIN);
  gpio_set_level(di, 1);  // level set before the pin becomes an output: no glitch
  gpio_set_direction(di, GPIO_MODE_OUTPUT);
  gpio_set_level(di, 1);
}

void BgNet_Begin(bool traces) {
  g_traces = traces;
  BgNet_KeepTransceiverReceiving();
  loadConfig();
  if (!uartInstall()) {
    ESP_LOGE("bgnet", "UART%d init failed", (int)kUart);
    return;
  }
  if (traces) {
    tracef("[BG] B&G Network started: RX=GPIO%d (SP3485 RO), TX=GPIO%d (open collector), "
           "GPIO%d held high (SP3485 receive only)\n",
           BGNET_RX_PIN, BGNET_TX_PIN, BGNET_RS485_DI_PIN);
  }
  applyConfig();  // parity, stop bits, polarities (TX normal by default: idle UART high = bus line released)
  g_last_report_ms = millis();
}

void BgNet_Loop() {
  if (g_cfg_pending) {
    portENTER_CRITICAL(&g_mux);
    g_cfg = g_pending_cfg;
    g_cfg_pending = false;
    portEXIT_CRITICAL(&g_mux);
    applyConfig();
    saveConfig();
    resetStats();
  }
  if (g_reset_pending) {
    g_reset_pending = false;
    resetStats();
  }
  if (g_uart_queue == nullptr) return;  // UART not installed
  uint8_t chunk[128];
  size_t avail = 0;
  uart_get_buffered_data_len(kUart, &avail);
  if (avail > sizeof(chunk)) avail = sizeof(chunk);  // the rest at the next call
  const int got = avail > 0 ? uart_read_bytes(kUart, chunk, avail, 0) : 0;
  if (got > 0) g_last_rx_us = esp_timer_get_time();
  const uint32_t ms = millis();
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  const int64_t us = (int64_t)tv.tv_sec * 1000000 + tv.tv_usec;
  for (int i = 0; i < got; i++) {
    const uint8_t c = chunk[i];
    g_bytes++;
    if (g_sample_len < sizeof(g_sample)) g_sample[g_sample_len++] = (uint8_t)c;
    rawPush((uint8_t)c, ms);
#if BGNET_PRINT_RAW
    if (allowPrint()) tracef("[BG RAW] %02X\n", c);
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
  windTx();
  report();
}

int BgNet_Link() {
  const uint32_t now = millis();
  if (g_frames_ok > 0 && now - g_last_frame_ms < 2000) return 1;
  if (g_last_error_ms != 0 && now - g_last_error_ms < 2000) return 2;
  return 0;
}

BgNetConfig BgNet_GetConfig() {
  portENTER_CRITICAL(&g_mux);
  const BgNetConfig c = g_cfg_pending ? g_pending_cfg : g_cfg;
  portEXIT_CRITICAL(&g_mux);
  return c;
}

void BgNet_SetConfig(const BgNetConfig &config) {
  portENTER_CRITICAL(&g_mux);
  g_pending_cfg = config;
  g_cfg_pending = true;
  portEXIT_CRITICAL(&g_mux);
}

void BgNet_ResetStats() { g_reset_pending = true; }

bool BgNet_PilotCommandsAvailable() { return false; }

bool BgNet_SendPilotCommand(BgNetPilotCommand) { return false; }  // frame format not known yet

bool BgNet_Rudder(float *deg) {
  portENTER_CRITICAL(&g_mux);
  const float r = g_rudder;
  const uint32_t ms = g_rudder_ms;
  portEXIT_CRITICAL(&g_mux);
  if (ms == 0 || millis() - ms > kRudderTimeoutMs) return false;
  *deg = r;
  return true;
}

bool BgNet_GetPilot(BgNetPilot *out) {
  portENTER_CRITICAL(&g_mux);
  *out = g_pilot;
  portEXIT_CRITICAL(&g_mux);
  return out->last_ms != 0 && millis() - out->last_ms < kPilotTimeoutMs;
}

void BgNet_GetStats(BgNetStats *out) {
  portENTER_CRITICAL(&g_mux);
  out->bytes = g_bytes;
  out->frames_ok = g_frames_ok;
  out->frames_seeded = g_frames_seeded;
  out->bad_checksum = g_bad_body;
  out->resync_bytes = g_resync_bytes;
  out->err_parity = g_err_parity;
  out->err_frame = g_err_frame;
  out->err_overflow = g_err_overflow;
  out->err_break = g_err_break;
  out->source_count = g_source_count;
  out->command_count = g_command_count;
  out->channel_count = g_channel_count;
  memcpy(out->sources, g_sources, g_source_count * sizeof(g_sources[0]));
  memcpy(out->commands, g_commands, g_command_count * sizeof(g_commands[0]));
  memcpy(out->channels, g_channels, g_channel_count * sizeof(g_channels[0]));
  portEXIT_CRITICAL(&g_mux);
}

void BgNet_SetWind(const BgNetWind &wind) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&g_mux);
  if (g_demo_wind_ms == 0 || now - g_demo_wind_ms > kDemoWindHoldMs) g_wind = wind;
  portEXIT_CRITICAL(&g_mux);
}

void BgNet_SetDemoWind(const BgNetWind &wind) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&g_mux);
  g_wind = wind;
  g_demo_wind_ms = now == 0 ? 1 : now;
  portEXIT_CRITICAL(&g_mux);
}

void BgNet_SetWindTx(bool on) {
  portENTER_CRITICAL(&g_mux);
  if (on && g_other_wind_ms != 0 && millis() - g_other_wind_ms < kOtherWindHoldMs) {
    on = false;  // a real wind processor is still talking
  } else if (on) {
    g_tx.conflict = false;
  }
  g_wind_tx = on;
  g_echo_len = 0;
  portEXIT_CRITICAL(&g_mux);
}

bool BgNet_WindTxEnabled() { return g_wind_tx; }

bool BgNet_TxError() {
  portENTER_CRITICAL(&g_mux);
  const uint32_t ms = g_tx.last_error_ms;
  portEXIT_CRITICAL(&g_mux);
  return ms != 0 && millis() - ms < 5000;
}

void BgNet_GetTxStats(BgNetTxStats *out) {
  portENTER_CRITICAL(&g_mux);
  *out = g_tx;
  portEXIT_CRITICAL(&g_mux);
}

#include "wind_history.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "nav_data.h"
#include "sys_time.h"
#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#endif

namespace ui {
namespace {

constexpr float kSteadySpanDeg = 20.0f;
constexpr float kDegToRad = (float)M_PI / 180.0f;

WindSample *g_buf = nullptr;  // ring buffer, in PSRAM on the board (40 KB)
int g_head = 0;               // next slot to write
int g_count = 0;
uint32_t g_version = 0;
uint32_t g_next_ms = 0;
int g_demo_state = -1;  // demo flag of the current history: a change clears it

struct Accum {
  int n_wind, n_twd, n_boat;
  double tws_sum, twd_sin, twd_cos, stw_sum, twa_sum, vmg_sum;
  float tws_max, twa_min, twa_max;
};
Accum g_acc;

void accReset() {
  memset(&g_acc, 0, sizeof(g_acc));
  g_acc.twa_min = 1e9f;
  g_acc.twa_max = -1e9f;
}

void push(const WindSample &s) {
  g_buf[g_head] = s;
  g_head = (g_head + 1) % kWindHistoryLen;
  if (g_count < kWindHistoryLen) g_count++;
  g_version++;
}

WindSample closeSample() {
  WindSample s = {};
  const Accum &a = g_acc;
  if (a.n_wind > 0) {
    s.flags |= kWsWind;
    s.tws = (float)(a.tws_sum / a.n_wind);
    s.gust = a.tws_max;
  }
  if (a.n_twd > 0) {
    s.flags |= kWsTwd;
    float twd = atan2f((float)a.twd_sin, (float)a.twd_cos) / kDegToRad;
    s.twd = twd < 0 ? twd + 360.0f : twd;
  }
  if (a.n_boat > 0) {
    s.flags |= kWsBoat;
    s.stw = (float)(a.stw_sum / a.n_boat);
    s.twa = (float)(a.twa_sum / a.n_boat);
    s.vmg = (float)(a.vmg_sum / a.n_boat);
    // Steady: enough of the 5 s with data, the TWA within a few degrees and on one side.
    const bool one_side = (a.twa_min > 0) == (a.twa_max > 0);
    if (a.n_boat >= 30 && one_side && a.twa_max - a.twa_min < kSteadySpanDeg) s.flags |= kWsSteady;
  }
  return s;
}

// Demo: two hours of plausible past samples, so that the pages show something at once. Wind oscillating around
// 12 kn from 260°, the boat close-hauled with a tack every 10 minutes, its speed from a simple polar model.
uint32_t g_rand = 12345;
float noise() {  // -1..1
  g_rand = g_rand * 1103515245u + 12345u;
  return ((g_rand >> 16) & 0x7FFF) / 16383.5f - 1.0f;
}

float demoStw(float twa_abs, float tws) {
  const float k = 1.0f - expf(-(twa_abs - 28.0f) / 14.0f);
  return 8.0f * (k > 0 ? k : 0) * fminf(1.0f, tws / 12.0f);
}

void demoFill() {
  for (int i = kWindHistoryLen; i > 0; i--) {
    const float t = -(float)i * kWindSampleMs / 1000.0f;
    auto wave = [t](float period, float phase) { return sinf(2.0f * (float)M_PI * (t / period + phase)); };
    WindSample s = {};
    s.flags = kWsWind | kWsTwd | kWsBoat;
    s.tws = 12.0f + 2.5f * wave(2400, 0.1f) + 1.2f * wave(700, 0.4f) + 0.4f * noise();
    s.gust = s.tws + 1.2f + 0.8f * fabsf(noise()) + 0.6f * wave(300, 0.0f);
    s.twd = 258.0f + 12.0f * wave(3000, 0.2f) + 5.0f * wave(900, 0.6f) + 1.5f * noise();
    const int leg = (int)floorf(t / 600.0f);
    const float in_leg = t - leg * 600.0f;
    const bool port = (leg & 1) != 0;
    const float twa_abs = 48.0f + 7.0f * wave(170, 0.3f) + 1.5f * noise();
    s.stw = demoStw(twa_abs, s.tws) * (1.0f + 0.03f * noise());
    if (in_leg < 25.0f) s.stw *= 0.6f + 0.4f * in_leg / 25.0f;  // speed lost in the tack
    s.twa = port ? -twa_abs : twa_abs;
    s.vmg = s.stw * cosf(twa_abs * kDegToRad);
    if (in_leg >= 10.0f) s.flags |= kWsSteady;
    push(s);
  }
}

}  // namespace

void windHistoryUpdate(const Data &d, uint32_t now_ms) {
  if (g_buf == nullptr) {
#ifdef ESP_PLATFORM
    g_buf = static_cast<WindSample *>(heap_caps_malloc(sizeof(WindSample) * kWindHistoryLen, MALLOC_CAP_SPIRAM));
#else
    g_buf = static_cast<WindSample *>(malloc(sizeof(WindSample) * kWindHistoryLen));
#endif
    if (g_buf == nullptr) return;
    accReset();
    g_next_ms = now_ms + kWindSampleMs;
  }
  if (g_demo_state != (int)g_demo) {  // demo on / off: the history of the other source is meaningless
    g_demo_state = g_demo;
    g_head = g_count = 0;
    g_version++;
    accReset();
    g_next_ms = now_ms + kWindSampleMs;
    if (g_demo) demoFill();
  }

  if (d.tws_ok && isfinite(d.tws)) {
    g_acc.n_wind++;
    g_acc.tws_sum += d.tws;
    if (d.tws > g_acc.tws_max) g_acc.tws_max = d.tws;
  }
  if (d.twa_ok && d.hdg_ok && isfinite(d.twa) && isfinite(d.hdg)) {
    const float twd = (d.hdg + d.twa) * kDegToRad;
    g_acc.n_twd++;
    g_acc.twd_sin += sinf(twd);
    g_acc.twd_cos += cosf(twd);
  }
  if (d.twa_ok && d.stw_ok && isfinite(d.twa) && isfinite(d.stw)) {
    const float twa = signedTwa(d.twa);
    g_acc.n_boat++;
    g_acc.stw_sum += d.stw;
    g_acc.twa_sum += twa;
    g_acc.vmg_sum += d.stw * cosf(twa * kDegToRad);
    if (twa < g_acc.twa_min) g_acc.twa_min = twa;
    if (twa > g_acc.twa_max) g_acc.twa_max = twa;
  }

  if ((int32_t)(now_ms - g_next_ms) < 0) return;
  g_next_ms += kWindSampleMs;
  if ((int32_t)(now_ms - g_next_ms) > 0) g_next_ms = now_ms + kWindSampleMs;  // late (stall): no burst of samples
  push(closeSample());
  accReset();
}

int windHistoryCount() { return g_count; }

bool windHistoryGet(int age, WindSample *out) {
  if (age < 0 || age >= g_count) return false;
  *out = g_buf[(g_head - 1 - age + kWindHistoryLen) % kWindHistoryLen];
  return true;
}

uint32_t windHistoryVersion() { return g_version; }

}  // namespace ui

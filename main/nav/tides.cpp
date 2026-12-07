// Harmonic tide prediction: h(t) = Z0 + sum f.H.cos(V0 + u + w.t - G)
//  - V0: equilibrium argument from the Doodson numbers and the mean astronomical longitudes (Meeus, J2000);
//  - f, u: nodal corrections (Doodson / IHO simplified formulas, from the longitude of the lunar node);
//  - H, G: amplitude and Greenwich phase lag of the port (TICON-3, tides_data.h).
// f, u and V0 are evaluated once per call at the start time: over the 2.5 days searched their change is negligible.
//
// Ports without a tide gauge use the SHOM secondary-port method on Saint-Malo (harmonic): each Saint-Malo high / low
// water is shifted in time and height by differences interpolated between springs (VE) and neaps (ME), according to
// the Saint-Malo time (UT+1) and height of that high / low water. Heights between two events follow the usual cosine.
// Check (tools/): St Helier by this method agrees with its own harmonic prediction within 5 min and 5 cm.
// Coefficient: from the Brest constants; gives 111/115, 118/119, 118/115 for 20-22 March 2015 (SHOM: the same).

#include "tides.h"

#include <math.h>
#include <stdint.h>
#include "tides_data.h"

namespace tides {
namespace {

using namespace tides_data;

constexpr double kDeg = M_PI / 180.0;
constexpr time_t kJ2000 = 946728000;  // 2000-01-01 12:00 UTC

struct Secondary {
  int16_t hw_ve, hw_me, lw_me, lw_ve;    // time differences (min)
  float pm_ve, pm_me, bm_me, bm_ve;      // height differences (m)
};

struct PortDef {
  const char *name;
  const float (*consts)[2];  // harmonic port: constants, else nullptr
  float z0;                  // harmonic port: mean level above chart datum (m)
  Secondary sec;             // secondary port on Saint-Malo
};

// Saint-Malo reference values (SHOM): hours of springs / neaps (UT+1) and mean heights.
constexpr float kSmHwVeH = 8.0f, kSmHwMeH = 1.0f + 25 / 60.0f;  // + 12 h
constexpr float kSmLwVeH = 2.0f + 50 / 60.0f, kSmLwMeH = 8.0f;  // + 12 h
constexpr float kSmPmVe = 12.20f, kSmPmMe = 9.30f, kSmBmMe = 4.30f, kSmBmVe = 1.50f;

// Differences from the SHOM table (Saint-Malo standard port).
const PortDef kPorts[kPortCount] = {
    {"Carteret", nullptr, 0, {25, 30, 35, 20, -1.50f, -1.20f, -0.55f, -0.20f}},
    {"St Peter Port", nullptr, 0, {25, 35, 20, 10, -2.95f, -2.20f, -0.85f, -0.35f}},
    {"St Helier", tides_data::kStHelier, kZ0StHelier, {}},  // own tide gauge
    {"Aurigny (Braye)", nullptr, 0, {45, 70, 60, 30, -6.00f, -4.55f, -1.95f, -0.65f}},
};

struct Astro {
  double a[6];  // tau, s, h, p, N', p1 (deg)
  double n;     // longitude of the lunar ascending node (deg)
};

// Mean longitudes and their rates (deg / hour).
Astro astroAt(time_t utc) {
  const double days = (double)(utc - kJ2000) / 86400.0;
  const double T = days / 36525.0;
  const double s = 218.3164477 + 481267.88123421 * T;
  const double h = 280.46646 + 36000.76983 * T;
  const double p = 83.3532465 + 4069.0137287 * T;
  const double n = 125.04452 - 1934.136261 * T;
  const double p1 = 282.94 + 1.7192 * T;
  long sec_of_day = (long)(utc % 86400);
  if (sec_of_day < 0) sec_of_day += 86400;
  const double tau = 15.0 * (sec_of_day / 3600.0) + h - s;
  return {{tau, s, h, p, -n, p1}, n};
}

constexpr double kRate[6] = {
    15.0 + 36000.76983 / 876600.0 - 481267.88123421 / 876600.0,  // tau
    481267.88123421 / 876600.0,                                  // s
    36000.76983 / 876600.0,                                      // h
    4069.0137287 / 876600.0,                                     // p
    1934.136261 / 876600.0,                                      // N'
    1.7192 / 876600.0,                                           // p1
};

void nodal(Family fam, double n_deg, double *f, double *u) {
  const double n = n_deg * kDeg;
  const double c1 = cos(n), c2 = cos(2 * n), c3 = cos(3 * n), s1 = sin(n), s2 = sin(2 * n), s3 = sin(3 * n);
  const double fM2 = 1.0004 - 0.0373 * c1 + 0.0002 * c2, uM2 = -2.14 * s1;
  const double fK2 = 1.0241 + 0.2863 * c1 + 0.0083 * c2 - 0.0015 * c3, uK2 = -17.74 * s1 + 0.68 * s2 - 0.04 * s3;
  switch (fam) {
    case kF_1: *f = 1; *u = 0; break;
    case kF_M2: case kF_L2: *f = fM2; *u = uM2; break;
    case kF_M2p2: *f = fM2 * fM2; *u = 2 * uM2; break;
    case kF_M2p3: *f = fM2 * fM2 * fM2; *u = 3 * uM2; break;
    case kF_M2p4: *f = fM2 * fM2 * fM2 * fM2; *u = 4 * uM2; break;
    case kF_M3: *f = pow(fM2, 1.5); *u = 1.5 * uM2; break;
    case kF_K1: *f = 1.0060 + 0.1150 * c1 - 0.0088 * c2 + 0.0006 * c3; *u = -8.86 * s1 + 0.68 * s2 - 0.07 * s3; break;
    case kF_O1: *f = 1.0089 + 0.1871 * c1 - 0.0147 * c2 + 0.0014 * c3; *u = 10.80 * s1 - 1.34 * s2 + 0.19 * s3; break;
    case kF_K2: *f = fK2; *u = uK2; break;
    case kF_J1: *f = 1.0129 + 0.1676 * c1 - 0.0170 * c2 + 0.0016 * c3; *u = -12.94 * s1 + 1.34 * s2 - 0.19 * s3; break;
    case kF_OO1: *f = 1.1027 + 0.6504 * c1 + 0.0317 * c2 - 0.0014 * c3; *u = -36.68 * s1 + 4.02 * s2 - 0.57 * s3; break;
    case kF_MM: *f = 1.0 - 0.1300 * c1 + 0.0013 * c2; *u = 0; break;
    case kF_MF: *f = 1.043 + 0.414 * c1; *u = -23.7 * s1 + 2.7 * s2 - 0.4 * s3; break;
    case kF_MSF: *f = fM2; *u = -uM2; break;
    case kF_MKS: *f = fM2 * fK2; *u = uM2 + uK2; break;
  }
}

// Series ready for fast evaluation around t0: z(t0 + x hours) = z0 + sum amp.cos(phase + speed.x).
struct Series {
  time_t t0;
  float z0;
  float amp[kConstituents];
  float phase[kConstituents];  // rad
  float speed[kConstituents];  // rad / hour
};

bool prepare(const float (*consts)[2], float z0, time_t t0, Series *s) {
  const Astro a = astroAt(t0);
  s->t0 = t0;
  s->z0 = z0;
  for (int k = 0; k < kConstituents; k++) {
    const ConstituentDef &d = kDefs[k];
    double v = d.offset, w = 0;
    for (int i = 0; i < 6; i++) {
      v += d.d[i] * a.a[i];
      w += d.d[i] * kRate[i];
    }
    double f = 1, u = 0;
    nodal(d.family, a.n, &f, &u);
    s->amp[k] = (float)(f * consts[k][0]);
    s->phase[k] = (float)(fmod(v + u - consts[k][1], 360.0) * kDeg);
    s->speed[k] = (float)(w * kDeg);
  }
  return true;
}

float z(const Series &s, float x) {
  float sum = s.z0;
  for (int k = 0; k < kConstituents; k++) sum += s.amp[k] * cosf(s.phase[k] + s.speed[k] * x);
  return sum;
}

float dz(const Series &s, float x) {  // m / hour
  float sum = 0;
  for (int k = 0; k < kConstituents; k++) sum -= s.amp[k] * s.speed[k] * sinf(s.phase[k] + s.speed[k] * x);
  return sum;
}

Series g_series;  // scratch (about 400 bytes), only used from the LVGL task
Series g_coef_series;

int coefficient(time_t utc) {
  prepare(tides_data::kBrest, 0, utc, &g_coef_series);
  float re = 0, im = 0;
  for (int k = 0; k < kConstituents; k++) {
    if (kDefs[k].d[0] != 2) continue;  // semi-diurnal constituents only
    re += g_coef_series.amp[k] * cosf(g_coef_series.phase[k]);
    im += g_coef_series.amp[k] * sinf(g_coef_series.phase[k]);
  }
  return (int)lroundf(100.0f * sqrtf(re * re + im * im) / 3.05f);
}

// High / low waters of a harmonic series in [from, from + span_h].
int harmonicEvents(const Series &se, float from_h, float span_h, Event *out, int max) {
  constexpr float kStep = 1.0f / 6.0f;  // 10 min
  int n = 0;
  float x0 = from_h, d0 = dz(se, x0);
  for (float x1 = from_h + kStep; x1 <= from_h + span_h && n < max; x1 += kStep) {
    const float d1 = dz(se, x1);
    if ((d0 > 0) != (d1 > 0) && d0 != 0) {
      float lo = x0, hi = x1, dlo = d0;
      for (int i = 0; i < 12; i++) {  // bisection on the slope: ~ 0.15 s
        const float mid = 0.5f * (lo + hi);
        const float dm = dz(se, mid);
        if ((dm > 0) == (dlo > 0)) { lo = mid; dlo = dm; } else { hi = mid; }
      }
      const float x = 0.5f * (lo + hi);
      out[n].utc = se.t0 + (time_t)lroundf(x * 3600.0f);
      out[n].height = z(se, x);
      out[n].high = d0 > 0;
      out[n].coef = out[n].high ? coefficient(out[n].utc) : -1;
      n++;
    }
    x0 = x1;
    d0 = d1;
  }
  return n;
}

float lerp(float x, float x0, float x1, float y0, float y1) { return y0 + (y1 - y0) * (x - x0) / (x1 - x0); }

// Time difference (min) for a Saint-Malo event at hour h (UT+1): linear between neaps and springs, period 12 h.
float timeDiff(bool high, float h, const Secondary &c) {
  h = fmodf(h, 12.0f);
  if (high) {
    if (h < kSmHwMeH) h += 12;
    return h <= kSmHwVeH ? lerp(h, kSmHwMeH, kSmHwVeH, c.hw_me, c.hw_ve) : lerp(h, kSmHwVeH, kSmHwMeH + 12, c.hw_ve, c.hw_me);
  }
  if (h < kSmLwVeH) h += 12;
  return h <= kSmLwMeH ? lerp(h, kSmLwVeH, kSmLwMeH, c.lw_ve, c.lw_me) : lerp(h, kSmLwMeH, kSmLwVeH + 12, c.lw_me, c.lw_ve);
}

float heightDiff(bool high, float hgt, const Secondary &c) {
  return high ? lerp(hgt, kSmPmVe, kSmPmMe, c.pm_ve, c.pm_me) : lerp(hgt, kSmBmMe, kSmBmVe, c.bm_me, c.bm_ve);
}

// Events of a port, starting from_h hours after t0 (may be negative), over span_h hours.
int portEvents(int port, time_t t0, float from_h, float span_h, Event *out, int max) {
  const PortDef &p = kPorts[port];
  if (p.consts != nullptr) {
    prepare(p.consts, p.z0, t0, &g_series);
    return harmonicEvents(g_series, from_h, span_h, out, max);
  }
  // Secondary port: Saint-Malo events, started 1.5 h earlier because the differences reach +70 min.
  prepare(tides_data::kSaintMalo, kZ0SaintMalo, t0, &g_series);
  Event sm[12];
  const int m = harmonicEvents(g_series, from_h - 1.5f, span_h + 1.5f, sm, 12);
  const time_t start = t0 + (time_t)lroundf(from_h * 3600.0f);
  int n = 0;
  for (int i = 0; i < m && n < max; i++) {
    long ut1 = (long)((sm[i].utc + 3600) % 86400);
    if (ut1 < 0) ut1 += 86400;
    const time_t t = sm[i].utc + (time_t)lroundf(60.0f * timeDiff(sm[i].high, ut1 / 3600.0f, p.sec));
    if (t < start) continue;
    out[n].utc = t;
    out[n].height = sm[i].height + heightDiff(sm[i].high, sm[i].height, p.sec);
    out[n].high = sm[i].high;
    out[n].coef = sm[i].coef;
    n++;
  }
  return n;
}

}  // namespace

const char *portName(int port) { return (port >= 0 && port < kPortCount) ? kPorts[port].name : ""; }
int coefficientAt(time_t utc) { return coefficient(utc); }
bool portAvailable(int port) { return port >= 0 && port < kPortCount; }

bool heightAt(int port, time_t utc, float *height, bool *rising) {
  if (!portAvailable(port)) return false;
  const PortDef &p = kPorts[port];
  if (p.consts != nullptr) {
    prepare(p.consts, p.z0, utc, &g_series);
    *height = z(g_series, 0);
    *rising = dz(g_series, 0) > 0;
    return true;
  }
  // Cosine interpolation between the surrounding high / low waters.
  Event e[4];
  const int n = portEvents(port, utc, -8.0f, 16.0f, e, 4);
  for (int i = 0; i + 1 < n; i++) {
    if (e[i].utc <= utc && utc < e[i + 1].utc) {
      const float f = (float)(utc - e[i].utc) / (float)(e[i + 1].utc - e[i].utc);
      *height = e[i].height + (e[i + 1].height - e[i].height) * (1.0f - cosf((float)M_PI * f)) * 0.5f;
      *rising = e[i + 1].high;
      return true;
    }
  }
  return false;
}

int nextEvents(int port, time_t utc, Event *out, int max) {
  if (!portAvailable(port)) return 0;
  return portEvents(port, utc, 0.0f, 62.0f, out, max);
}

}  // namespace tides

// Wind trend page ("Tendance"): true wind speed (mean and gusts) and true wind direction over the last 10 min to
// 2 h, from the 5 s wind history (wind_history.h). The plots are drawn by hand (grid, labels, lines) and only redrawn
// when a new sample arrives or the window changes; the cards on the right follow the current values at 10 Hz.
// Direction trend: mean of the newest quarter of the window against the oldest quarter, "droite" = veering
// (clockwise), with "adonne" / "refuse" for the current tack.

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "wind_history.h"

namespace ui {
namespace {

constexpr int kMaxPoints = 240;
constexpr int kWindowCount = 4;
const int kWindowMin[kWindowCount] = {10, 30, 60, 120};
const char *const kWindowText[kWindowCount] = {"10 min", "30 min", "1 h", "2 h"};
const int kTimeStepMin[kWindowCount] = {2, 5, 10, 20};  // vertical grid lines

constexpr int32_t kAxisW = 58;   // y labels, left of the plot
constexpr int32_t kTimeH = 22;   // time labels, below the direction plot

struct Series {
  int n = 0;
  float tws[kMaxPoints], gust[kMaxPoints], twd_dev[kMaxPoints];  // NAN: no data
  float tws_lo = 0, tws_hi = 10, tws_step = 2;
  float twd_mean = 0, twd_range = 20, twd_step = 10;
  bool twd_ok = false;
  // Statistics over the window
  bool wind_ok = false;
  float tws_mean = 0, gust_max = 0, tws_trend = 0, twd_shift = 0;
  bool trend_ok = false;
};
EXT_RAM_BSS_ATTR Series s_ser;

int s_window = 1;
uint32_t s_version = UINT32_MAX;
lv_obj_t *s_plot_tws = nullptr, *s_plot_twd = nullptr;
lv_obj_t *s_btn[kWindowCount] = {};
struct StatCard {
  ValueCard c;
  lv_obj_t *line1, *line2;
};
StatCard s_tws, s_twd;

float wrap180(float a) {
  a = fmodf(a + 180.0f, 360.0f);
  if (a < 0) a += 360.0f;
  return a - 180.0f;
}

float wrap360(float a) {
  a = fmodf(a, 360.0f);
  return a < 0 ? a + 360.0f : a;
}

// Grid step for a span, about 4 lines.
float niceStep(float span, const float *steps, int n) {
  for (int i = 0; i < n; i++) {
    if (span / steps[i] <= 5.0f) return steps[i];
  }
  return steps[n - 1];
}

void circAdd(double &s, double &c, float deg) {
  s += sin(deg * M_PI / 180.0);
  c += cos(deg * M_PI / 180.0);
}
float circMean(double s, double c) { return wrap360((float)(atan2(s, c) * 180.0 / M_PI)); }

void computeSeries() {
  Series &r = s_ser;
  const int total = kWindowMin[s_window] * 60000 / (int)kWindSampleMs;
  const int group = (total + kMaxPoints - 1) / kMaxPoints;
  r.n = total / group;

  // Whole window: TWD mean (circular), TWS mean, gust max; quarters for the trends.
  double ws = 0, wc = 0, q_old_s = 0, q_old_c = 0, q_new_s = 0, q_new_c = 0, tws_sum = 0, tws_old = 0, tws_new = 0;
  int n_twd = 0, n_tws = 0, n_old = 0, n_new = 0, n_tws_old = 0, n_tws_new = 0;
  float gust_max = 0;
  const int avail = windHistoryCount() < total ? windHistoryCount() : total;
  const int quarter = avail / 4;
  WindSample w;
  for (int age = 0; age < avail; age++) {
    windHistoryGet(age, &w);
    const bool newest = age < quarter, oldest = age >= avail - quarter;
    if (w.flags & kWsTwd) {
      circAdd(ws, wc, w.twd);
      n_twd++;
      if (newest) { circAdd(q_new_s, q_new_c, w.twd); n_new++; }
      if (oldest) { circAdd(q_old_s, q_old_c, w.twd); n_old++; }
    }
    if (w.flags & kWsWind) {
      tws_sum += w.tws;
      n_tws++;
      if (w.gust > gust_max) gust_max = w.gust;
      if (newest) { tws_new += w.tws; n_tws_new++; }
      if (oldest) { tws_old += w.tws; n_tws_old++; }
    }
  }
  r.twd_ok = n_twd > 0;
  r.twd_mean = r.twd_ok ? circMean(ws, wc) : 0;
  r.wind_ok = n_tws > 0;
  r.tws_mean = r.wind_ok ? (float)(tws_sum / n_tws) : 0;
  r.gust_max = gust_max;
  r.trend_ok = quarter >= 6 && n_new > 0 && n_old > 0 && n_tws_new > 0 && n_tws_old > 0;
  if (r.trend_ok) {
    r.twd_shift = wrap180(circMean(q_new_s, q_new_c) - circMean(q_old_s, q_old_c));
    r.tws_trend = (float)(tws_new / n_tws_new - tws_old / n_tws_old);
  }

  // Plot points, oldest first; each point averages `group` samples.
  float lo = 1e9f, hi = -1e9f, dev_max = 0;
  for (int i = 0; i < r.n; i++) {
    const int age0 = (r.n - 1 - i) * group;
    double s = 0, c = 0, sum = 0;
    int nd = 0, nw = 0;
    float g = 0;
    for (int k = 0; k < group; k++) {
      if (!windHistoryGet(age0 + k, &w)) break;
      if (w.flags & kWsTwd) { circAdd(s, c, w.twd); nd++; }
      if (w.flags & kWsWind) {
        sum += w.tws;
        nw++;
        if (w.gust > g) g = w.gust;
      }
    }
    r.tws[i] = nw ? (float)(sum / nw) : NAN;
    r.gust[i] = nw ? g : NAN;
    r.twd_dev[i] = nd && r.twd_ok ? wrap180(circMean(s, c) - r.twd_mean) : NAN;
    if (nw) {
      lo = fminf(lo, r.tws[i]);
      hi = fmaxf(hi, r.gust[i]);
    }
    if (nd && r.twd_ok) dev_max = fmaxf(dev_max, fabsf(r.twd_dev[i]));
  }

  // Speed scale: around the data, at least 4 kn high; direction scale: symmetrical around the mean.
  if (lo > hi) { lo = 0; hi = 10; }
  if (hi - lo < 4.0f) {
    const float m = 0.5f * (lo + hi);
    lo = m - 2.0f;
    hi = m + 2.0f;
  }
  static const float kSpeedSteps[] = {1, 2, 5, 10};
  r.tws_step = niceStep(hi - lo, kSpeedSteps, 4);
  r.tws_lo = fmaxf(0.0f, floorf(lo / r.tws_step) * r.tws_step);
  r.tws_hi = ceilf(hi / r.tws_step) * r.tws_step;
  if (r.tws_hi <= r.tws_lo) r.tws_hi = r.tws_lo + r.tws_step;
  static const float kAngleSteps[] = {5, 10, 20, 30, 45, 90};
  r.twd_step = niceStep(2.0f * fmaxf(dev_max, 10.0f), kAngleSteps, 6);
  r.twd_range = fminf(180.0f, ceilf(fmaxf(dev_max, 10.0f) / r.twd_step) * r.twd_step);
}

// ------------------------------------------------------------------------------------------------------------
// Plot drawing
// ------------------------------------------------------------------------------------------------------------
void drawText(lv_layer_t *layer, const char *txt, int32_t x1, int32_t y1, int32_t x2, int32_t y2, uint32_t color,
              lv_text_align_t align) {
  lv_draw_label_dsc_t l;
  lv_draw_label_dsc_init(&l);
  l.font = &ui_f16;
  l.color = lv_color_hex(color);
  l.align = align;
  l.text = txt;
  l.text_local = 1;
  lv_area_t a = {x1, y1, x2, y2};
  lv_draw_label(layer, &l, &a);
}

void drawHLine(lv_layer_t *layer, int32_t x1, int32_t x2, float y, uint32_t color, int32_t width, bool dashed) {
  lv_draw_line_dsc_t l;
  lv_draw_line_dsc_init(&l);
  l.color = lv_color_hex(color);
  l.width = width;
  if (dashed) {
    l.dash_width = 8;
    l.dash_gap = 6;
  }
  l.p1.x = x1;
  l.p2.x = x2;
  l.p1.y = l.p2.y = y;
  lv_draw_line(layer, &l);
}

// Polyline of the values (NAN breaks the line).
void drawSeries(lv_layer_t *layer, const float *v, int n, int32_t x1, int32_t x2, float (*toY)(float, const lv_area_t &),
                const lv_area_t &plot, uint32_t color, lv_opa_t opa, int32_t width) {
  EXT_RAM_BSS_ATTR static lv_point_precise_t pts[kMaxPoints];
  int k = 0;
  for (int i = 0; i < n; i++) {
    pts[k].x = n > 1 ? x1 + (float)(x2 - x1) * i / (n - 1) : x2;
    if (isnan(v[i])) {
      pts[k].x = pts[k].y = LV_DRAW_LINE_POINT_NONE;
    } else {
      pts[k].y = toY(v[i], plot);
    }
    k++;
  }
  lv_draw_line_dsc_t l;
  lv_draw_line_dsc_init(&l);
  l.color = lv_color_hex(color);
  l.opa = opa;
  l.width = width;
  l.round_start = l.round_end = 1;
  l.points = pts;
  l.point_cnt = k;
  lv_draw_line(layer, &l);
}

float twsY(float v, const lv_area_t &p) {
  const Series &r = s_ser;
  return p.y2 - (v - r.tws_lo) / (r.tws_hi - r.tws_lo) * (p.y2 - p.y1);
}

float twdY(float dev, const lv_area_t &p) {
  const Series &r = s_ser;
  return 0.5f * (p.y1 + p.y2) - dev / r.twd_range * 0.5f * (p.y2 - p.y1);
}

void onPlotDraw(lv_event_t *e) {
  lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
  lv_layer_t *layer = lv_event_get_layer(e);
  const bool is_twd = obj == s_plot_twd;
  const Palette &pal = palette();
  const Series &r = s_ser;
  lv_area_t c;
  lv_obj_get_content_coords(obj, &c);
  lv_area_t p = {c.x1 + kAxisW, c.y1 + 8, c.x2 - 4, c.y2 - (is_twd ? kTimeH : 0) - 8};
  char buf[16];

  // Vertical time lines, labels under the direction plot ("-20 min" ... "0").
  const int minutes = kWindowMin[s_window], step = kTimeStepMin[s_window];
  for (int m = 0; m <= minutes; m += step) {
    const float x = p.x2 - (float)(p.x2 - p.x1) * m / minutes;
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(pal.border);
    l.width = 1;
    l.p1.x = l.p2.x = x;
    l.p1.y = p.y1;
    l.p2.y = p.y2;
    lv_draw_line(layer, &l);
    if (is_twd) {
      if (m == 0) strcpy(buf, "0");
      else if (m % 60 == 0) snprintf(buf, sizeof(buf), "-%d h", m / 60);
      else snprintf(buf, sizeof(buf), "-%d min", m);
      drawText(layer, buf, (int32_t)x - 50, p.y2 + 6, (int32_t)x + 50, c.y2, pal.muted, LV_TEXT_ALIGN_CENTER);
    }
  }

  if (!is_twd) {
    for (float v = r.tws_lo; v <= r.tws_hi + 0.01f; v += r.tws_step) {
      const float y = twsY(v, p);
      drawHLine(layer, p.x1, p.x2, y, pal.border, 1, false);
      snprintf(buf, sizeof(buf), "%.0f", v);
      drawText(layer, buf, c.x1, (int32_t)y - 9, p.x1 - 10, (int32_t)y + 10, pal.muted, LV_TEXT_ALIGN_RIGHT);
    }
    if (r.wind_ok) {
      drawHLine(layer, p.x1, p.x2, twsY(r.tws_mean, p), pal.muted, 2, true);
      drawSeries(layer, r.gust, r.n, p.x1, p.x2, twsY, p, pal.twa, LV_OPA_40, 2);
      drawSeries(layer, r.tws, r.n, p.x1, p.x2, twsY, p, pal.twa, LV_OPA_COVER, 4);
    }
  } else {
    for (float dev = -r.twd_range; dev <= r.twd_range + 0.01f; dev += r.twd_step) {
      const float y = twdY(dev, p);
      drawHLine(layer, p.x1, p.x2, y, pal.border, 1, false);
      if (r.twd_ok) {
        snprintf(buf, sizeof(buf), "%03d\xC2\xB0", (int)lroundf(wrap360(r.twd_mean + dev)) % 360);
        drawText(layer, buf, c.x1, (int32_t)y - 9, p.x1 - 8, (int32_t)y + 10, pal.muted, LV_TEXT_ALIGN_RIGHT);
      }
    }
    if (r.twd_ok) {
      drawHLine(layer, p.x1, p.x2, twdY(0, p), pal.muted, 2, true);
      drawSeries(layer, r.twd_dev, r.n, p.x1, p.x2, twdY, p, pal.twa, LV_OPA_COVER, 4);
    }
  }
  if ((is_twd && !r.twd_ok) || (!is_twd && !r.wind_ok)) {
    drawText(layer, "Pas encore de donn\xC3\xA9" "es", p.x1, (p.y1 + p.y2) / 2 - 10, p.x2, (p.y1 + p.y2) / 2 + 12,
             pal.muted, LV_TEXT_ALIGN_CENTER);
  }
}

lv_obj_t *makePlot(lv_obj_t *parent) {  // named by the card on its right
  lv_obj_t *o = makePanel(parent);
  lv_obj_add_event_cb(o, onPlotDraw, LV_EVENT_DRAW_MAIN_END, nullptr);
  return o;
}

StatCard makeStatCard(lv_obj_t *parent, const char *title, const char *unit) {
  StatCard s;
  s.c = makeCard(parent, title, unit);
  lv_obj_set_flex_align(s.c.card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_set_style_pad_row(s.c.card, 2, 0);
  lv_obj_t **lines[] = {&s.line1, &s.line2};
  for (lv_obj_t **l : lines) {
    *l = lv_label_create(s.c.card);
    lv_obj_add_style(*l, &st_title, 0);
    lv_obj_set_style_text_font(*l, &ui_f22, 0);
    lv_obj_set_width(*l, LV_PCT(100));
    lv_label_set_long_mode(*l, LV_LABEL_LONG_MODE_DOTS);
    lv_label_set_text(*l, "");
  }
  return s;
}

void selectWindow(int w) {
  NavLock nav_lock;  // nav state (nav_data.h)
  s_window = w;
  for (int i = 0; i < kWindowCount; i++) lv_obj_set_state(s_btn[i], LV_STATE_CHECKED, i == w);
  s_version = UINT32_MAX;  // recompute and redraw at the next refresh
}

void onWindow(lv_event_t *e) {
  beep();
  selectWindow((int)(intptr_t)lv_event_get_user_data(e));
}

}  // namespace

void trendBuild(lv_obj_t *tile) {
  lv_obj_t *g = lv_obj_create(tile);
  lv_obj_remove_style_all(g);
  lv_obj_set_size(g, 992, 512);
  lv_obj_center(g);
  lv_obj_set_scrollable(g, false);
  static const int32_t cols[] = {LV_GRID_FR(1), 236, LV_GRID_TEMPLATE_LAST};
  static const int32_t rows[] = {48, LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  lv_obj_set_grid_dsc_array(g, cols, rows);
  lv_obj_set_style_pad_column(g, 12, 0);
  lv_obj_set_style_pad_row(g, 12, 0);

  // Window selection
  lv_obj_t *head = lv_obj_create(g);
  lv_obj_remove_style_all(head);
  lv_obj_set_grid_cell(head, LV_GRID_ALIGN_STRETCH, 0, 2, LV_GRID_ALIGN_STRETCH, 0, 1);
  lv_obj_set_scrollable(head, false);
  lv_obj_set_flex_flow(head, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(head, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(head, 10, 0);
  lv_obj_t *t = lv_label_create(head);
  lv_obj_add_style(t, &st_title, 0);
  lv_label_set_text(t, "Tendance du vent");
  lv_obj_set_flex_grow(t, 1);
  for (int i = 0; i < kWindowCount; i++) {
    s_btn[i] = makeButton(head, kWindowText[i], onWindow, (void *)(intptr_t)i);
    lv_obj_set_size(s_btn[i], 112, 46);
  }

  s_plot_tws = makePlot(g);
  lv_obj_set_grid_cell(s_plot_tws, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_STRETCH, 1, 1);
  s_plot_twd = makePlot(g);
  lv_obj_set_grid_cell(s_plot_twd, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_STRETCH, 2, 1);
  s_tws = makeStatCard(g, "TWS", "");
  lv_obj_set_grid_cell(s_tws.c.card, LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_STRETCH, 1, 1);
  s_twd = makeStatCard(g, "TWD", "\xC2\xB0");
  lv_obj_set_grid_cell(s_twd.c.card, LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_STRETCH, 2, 1);
  selectWindow(s_window);
}

void trendRefresh() {
  const Data &d = g_data;
  const Palette &pal = palette();
  char buf[48], a[16], b[16];

  if (windHistoryVersion() != s_version) {
    s_version = windHistoryVersion();
    computeSeries();
    lv_obj_invalidate(s_plot_tws);
    lv_obj_invalidate(s_plot_twd);
  }
  const Series &r = s_ser;

  // Speed: current, window mean and gust, trend.
  const int unit = g_settings.wind == 3 ? 0 : g_settings.wind;  // Beaufort: knots here (decimals are the point)
  if (d.tws_ok) formatSpeed(buf, sizeof(buf), d.tws, unit);
  else strcpy(buf, "---");
  setText(s_tws.c.value, buf);
  setText(s_tws.c.unit, speedUnit(unit));
  if (r.wind_ok) {
    formatSpeed(a, sizeof(a), r.tws_mean, unit);
    formatSpeed(b, sizeof(b), r.gust_max, unit);
    snprintf(buf, sizeof(buf), "moy %s  raf %s", a, b);
  } else {
    strcpy(buf, "");
  }
  setText(s_tws.line1, buf);
  if (r.trend_ok && fabsf(r.tws_trend) >= 0.5f) {
    formatSpeed(a, sizeof(a), fabsf(r.tws_trend), unit);
    snprintf(buf, sizeof(buf), "%s %s%s", r.tws_trend > 0 ? "Forcit" : "Mollit", r.tws_trend > 0 ? "+" : "-", a);
  } else {
    strcpy(buf, r.trend_ok ? "Stable" : "");
  }
  setText(s_tws.line2, buf);

  // Direction: current, window mean, shift (adonne / refuse for the current tack).
  const bool twd_now = d.twa_ok && d.hdg_ok;
  if (twd_now) snprintf(buf, sizeof(buf), "%03d", (int)lroundf(wrap360(d.hdg + d.twa)) % 360);
  else strcpy(buf, "---");
  setText(s_twd.c.value, buf);
  if (r.twd_ok) snprintf(buf, sizeof(buf), "moy %03d\xC2\xB0", (int)lroundf(r.twd_mean) % 360);
  else strcpy(buf, "");
  setText(s_twd.line1, buf);
  uint32_t color = pal.text;
  if (r.trend_ok && fabsf(r.twd_shift) >= 3.0f) {
    const char *side = r.twd_shift > 0 ? "droite" : "gauche";
    int n = snprintf(buf, sizeof(buf), "%+d\xC2\xB0 %s", (int)lroundf(r.twd_shift), side);
    if (d.twa_ok) {
      const float twa = signedTwa(d.twa);
      const bool lift = twa * r.twd_shift > 0;  // the wind moves aft on this tack
      snprintf(buf + n, sizeof(buf) - n, " \xC2\xB7 %s", lift ? "adonne" : "refuse");
      color = lift ? pal.stbd : pal.port;
    }
  } else {
    strcpy(buf, r.trend_ok ? "Stable" : "");
  }
  setText(s_twd.line2, buf);
  lv_obj_set_style_text_color(s_twd.line2, lv_color_hex(color), 0);
}

}  // namespace ui

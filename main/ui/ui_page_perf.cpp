// Performance page ("Performance"): VMG (velocity made good towards or away from the true wind) and the polar the boat
// actually sails, learned from the last 30 minutes of the 5 s wind history (no polar file needed).
//  - Left: half polar diagram, wind from the top, both tacks folded on one side. Dots: steady samples (no tack) at a
//    true wind speed close to the current one, older ones fainter. A horizontal line in this diagram is a constant
//    VMG: the dashed line goes through the best VMG of the current point of sail, the solid one through the current
//    VMG, the big dot is the boat now.
//  - Right: current VMG, efficiency (current VMG / best VMG), VMC towards the active waypoint, TWA / STW / TWS, and
//    the targets: best VMG with the TWA and STW it was sailed at (mean of the 3 best samples).

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "wind_history.h"

namespace ui {
namespace {

constexpr int kSpanSamples = 30 * 60000 / (int)kWindSampleMs;  // 30 min
constexpr float kTwsTolerance = 0.25f;                          // samples within +-25 % of the reference TWS
constexpr int kMinSamples = 6;
constexpr int kBestOf = 3;
constexpr float kDegToRad = (float)M_PI / 180.0f;

struct Dot {
  float twa, stw;  // |TWA| deg, kn
  lv_opa_t opa;
};
struct Best {
  bool ok = false;
  float vmg = 0, twa = 0, stw = 0;  // vmg > 0, for its own point of sail
};
struct Polar {
  int n = 0;
  Dot dots[kSpanSamples];
  float smax = 8;         // ring scale, kn
  Best up, down;
};
EXT_RAM_BSS_ATTR Polar s_pol;
uint32_t s_version = UINT32_MAX;
float s_ref_tws = NAN;  // TWS of the selection (mean of the last minute)

lv_obj_t *s_plot = nullptr, *s_cur = nullptr, *s_cur_line = nullptr;
ValueCard s_vmg, s_eff, s_vmc, s_twa, s_stw, s_tws, s_best, s_best_twa, s_best_stw;

// Plot geometry, relative to the plot content area.
struct Geom {
  float x0, y0, r;
};
Geom geom(lv_obj_t *o) {
  const float w = (float)lv_obj_get_content_width(o), h = (float)lv_obj_get_content_height(o);
  Geom g;
  g.x0 = 6;
  g.y0 = h / 2;
  g.r = fminf(h / 2 - 14, (w - 52) / kPixelAspectX);
  return g;
}
float px(const Geom &g, float twa, float stw) { return g.x0 + stw / s_pol.smax * g.r * sinf(twa * kDegToRad) * kPixelAspectX; }
float py(const Geom &g, float twa, float stw) { return g.y0 - stw / s_pol.smax * g.r * cosf(twa * kDegToRad); }

void insertBest(Best (&top)[kBestOf], int &n, float vmg, float twa, float stw) {
  int pos = n < kBestOf ? n : kBestOf;
  while (pos > 0 && top[pos - 1].vmg < vmg) pos--;
  if (pos >= kBestOf) return;
  for (int i = (n < kBestOf ? n : kBestOf - 1); i > pos; i--) top[i] = top[i - 1];
  top[pos] = {true, vmg, twa, stw};
  if (n < kBestOf) n++;
}

Best average(const Best (&top)[kBestOf], int n) {
  Best b;
  if (n == 0) return b;
  b.ok = true;
  for (int i = 0; i < n; i++) {
    b.vmg += top[i].vmg / n;
    b.twa += top[i].twa / n;
    b.stw += top[i].stw / n;
  }
  return b;
}

void computePolar() {
  Polar &p = s_pol;
  WindSample w;
  // Reference TWS: the last minute.
  double sum = 0;
  int n = 0;
  for (int age = 0; age < 12 && windHistoryGet(age, &w); age++) {
    if (w.flags & kWsWind) {
      sum += w.tws;
      n++;
    }
  }
  s_ref_tws = n ? (float)(sum / n) : NAN;

  Best up[kBestOf], down[kBestOf];
  int n_up = 0, n_down = 0, n_steady_up = 0, n_steady_down = 0;
  p.n = 0;
  float smax = 0;
  const int avail = windHistoryCount() < kSpanSamples ? windHistoryCount() : kSpanSamples;
  for (int age = 0; age < avail; age++) {
    windHistoryGet(age, &w);
    const uint8_t need = kWsBoat | kWsSteady | kWsWind;
    if ((w.flags & need) != need || w.stw < 0.5f) continue;
    if (!isnan(s_ref_tws) && fabsf(w.tws - s_ref_tws) > kTwsTolerance * fmaxf(s_ref_tws, 4.0f)) continue;
    const float twa = fabsf(w.twa);
    Dot &d = p.dots[p.n++];
    d.twa = twa;
    d.stw = w.stw;
    d.opa = (lv_opa_t)(LV_OPA_COVER - (LV_OPA_COVER - LV_OPA_20) * age / kSpanSamples);
    smax = fmaxf(smax, w.stw);
    if (w.vmg > 0) {
      insertBest(up, n_up, w.vmg, twa, w.stw);
      n_steady_up++;
    } else {
      insertBest(down, n_down, -w.vmg, twa, w.stw);
      n_steady_down++;
    }
  }
  p.up = n_steady_up >= kMinSamples ? average(up, n_up) : Best();
  p.down = n_steady_down >= kMinSamples ? average(down, n_down) : Best();
  if (g_data.stw_ok) smax = fmaxf(smax, g_data.stw);
  p.smax = fmaxf(4.0f, ceilf((smax + 0.3f) / 2.0f) * 2.0f);
}

void drawText(lv_layer_t *layer, const char *txt, float x, float y, uint32_t color) {  // centred on x, y
  lv_draw_label_dsc_t l;
  lv_draw_label_dsc_init(&l);
  l.font = &ui_f16;
  l.color = lv_color_hex(color);
  l.align = LV_TEXT_ALIGN_CENTER;
  l.text = txt;
  l.text_local = 1;
  lv_area_t a = {(int32_t)x - 30, (int32_t)y - 9, (int32_t)x + 30, (int32_t)y + 10};
  lv_draw_label(layer, &l, &a);
}

void onPlotDraw(lv_event_t *e) {
  lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
  lv_layer_t *layer = lv_event_get_layer(e);
  const Palette &pal = palette();
  const Polar &p = s_pol;
  lv_area_t c;
  lv_obj_get_content_coords(obj, &c);
  Geom g = geom(obj);
  g.x0 += c.x1;
  g.y0 += c.y1;
  char buf[16];

  // Speed rings (half circles) every 2 kn, labelled on the upwind axis.
  const float ring_step = p.smax > 10 ? 4.0f : 2.0f;
  for (float s = ring_step; s <= p.smax + 0.01f; s += ring_step) {
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(pal.border);
    l.width = 1;
    static lv_point_precise_t pts[37];
    for (int i = 0; i <= 36; i++) {
      pts[i].x = px(g, i * 5.0f, s);
      pts[i].y = py(g, i * 5.0f, s);
    }
    l.points = pts;
    l.point_cnt = 37;
    lv_draw_line(layer, &l);
    snprintf(buf, sizeof(buf), "%.0f", s);
    drawText(layer, buf, g.x0 + 12, py(g, 0, s) + 10, pal.muted);
  }
  // Spokes every 30 degrees, labels outside the outer ring.
  for (int a = 0; a <= 180; a += 30) {
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(pal.border);
    l.width = 1;
    l.p1.x = g.x0;
    l.p1.y = g.y0;
    l.p2.x = px(g, (float)a, p.smax);
    l.p2.y = py(g, (float)a, p.smax);
    lv_draw_line(layer, &l);
    if (a > 0 && a < 180) {
      snprintf(buf, sizeof(buf), "%d\xC2\xB0", a);
      drawText(layer, buf, px(g, (float)a, p.smax * 1.13f) + 8, py(g, (float)a, p.smax * 1.13f), pal.muted);
    }
  }

  // Samples
  lv_draw_rect_dsc_t r;
  lv_draw_rect_dsc_init(&r);
  r.radius = LV_RADIUS_CIRCLE;
  r.bg_color = lv_color_hex(pal.twa);
  for (int i = 0; i < p.n; i++) {
    const Dot &d = p.dots[i];
    const int32_t x = (int32_t)lroundf(px(g, d.twa, d.stw)), y = (int32_t)lroundf(py(g, d.twa, d.stw));
    r.bg_opa = d.opa;
    lv_area_t a = {x - 3, y - 3, x + 3, y + 3};
    lv_draw_rect(layer, &r, &a);
  }

  // Best VMG of each point of sail: dashed constant-VMG line and a ring on the targets.
  const Best *bests[] = {&p.up, &p.down};
  for (int k = 0; k < 2; k++) {
    const Best &b = *bests[k];
    if (!b.ok) continue;
    const float y = g.y0 - (k == 0 ? b.vmg : -b.vmg) / p.smax * g.r;
    lv_draw_line_dsc_t l;
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(pal.text);
    l.width = 2;
    l.dash_width = 8;
    l.dash_gap = 6;
    l.p1.x = g.x0;
    l.p2.x = g.x0 + g.r * kPixelAspectX;
    l.p1.y = l.p2.y = y;
    lv_draw_line(layer, &l);
    lv_draw_arc_dsc_t ring;
    lv_draw_arc_dsc_init(&ring);
    ring.color = lv_color_hex(pal.text);
    ring.width = 2;
    ring.radius = 9;
    ring.start_angle = 0;
    ring.end_angle = 360;
    ring.center.x = (int32_t)lroundf(px(g, b.twa, b.stw));
    ring.center.y = (int32_t)lroundf(py(g, b.twa, b.stw));
    lv_draw_arc(layer, &ring);
  }

  // Wind arrow at the top.
  drawText(layer, "Vent", g.x0 + 34, c.y1 + 6, pal.muted);
  if (p.n == 0) {
    drawText(layer, "Pas encore", g.x0 + g.r * 0.5f, g.y0 - 12, pal.muted);
    drawText(layer, "de donn\xC3\xA9" "es", g.x0 + g.r * 0.5f, g.y0 + 12, pal.muted);
  }
}

void setTitle(const ValueCard &c, const char *title) { setText(lv_obj_get_child(c.card, 0), title); }

void showSpeed(const ValueCard &c, bool ok, float kn) {
  char buf[16];
  if (ok) formatSpeed(buf, sizeof(buf), kn, g_settings.speed);
  else strcpy(buf, "---");
  setText(c.value, buf);
  setText(c.unit, speedUnit(g_settings.speed));
}

void showAngle(const ValueCard &c, bool ok, float deg) {
  char buf[16];
  if (ok) snprintf(buf, sizeof(buf), "%d", (int)lroundf(deg));
  else strcpy(buf, "---");
  setText(c.value, buf);
}

}  // namespace

void perfBuild(lv_obj_t *tile) {
  lv_obj_t *g = lv_obj_create(tile);
  lv_obj_remove_style_all(g);
  lv_obj_set_size(g, 992, 512);
  lv_obj_center(g);
  lv_obj_set_scrollable(g, false);
  static const int32_t cols[] = {310, LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  static const int32_t rows[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  lv_obj_set_grid_dsc_array(g, cols, rows);
  lv_obj_set_style_pad_column(g, 12, 0);
  lv_obj_set_style_pad_row(g, 12, 0);

  s_plot = makePanel(g);
  lv_obj_set_grid_cell(s_plot, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_STRETCH, 0, 3);
  lv_obj_add_event_cb(s_plot, onPlotDraw, LV_EVENT_DRAW_MAIN_END, nullptr);
  s_cur_line = lv_obj_create(s_plot);  // current VMG line
  lv_obj_remove_style_all(s_cur_line);
  lv_obj_set_style_bg_opa(s_cur_line, LV_OPA_80, 0);
  lv_obj_set_hidden(s_cur_line, true);
  s_cur = lv_obj_create(s_plot);  // the boat now
  lv_obj_remove_style_all(s_cur);
  lv_obj_set_size(s_cur, 20, 20);
  lv_obj_set_style_radius(s_cur, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(s_cur, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(s_cur, 3, 0);
  lv_obj_set_hidden(s_cur, true);

  s_vmg = makeCard(g, "VMG", "");
  s_eff = makeCard(g, "Efficacit\xC3\xA9", "%");
  s_vmc = makeCard(g, "VMC", "");
  s_twa = makeCard(g, "TWA", "");
  s_stw = makeCard(g, "STW", "");
  s_tws = makeCard(g, "TWS", "");
  s_best = makeCard(g, "VMG max", "");
  s_best_twa = makeCard(g, "TWA cible", "\xC2\xB0");
  s_best_stw = makeCard(g, "STW cible", "");
  ValueCard *cards[] = {&s_vmg, &s_eff, &s_vmc, &s_twa, &s_stw, &s_tws, &s_best, &s_best_twa, &s_best_stw};
  for (int i = 0; i < 9; i++) {
    lv_obj_set_grid_cell(cards[i]->card, LV_GRID_ALIGN_STRETCH, 1 + i % 3, 1, LV_GRID_ALIGN_STRETCH, i / 3, 1);
  }
}

void perfRefresh() {
  const Data &d = g_data;
  const Palette &pal = palette();
  char buf[16];

  if (windHistoryVersion() != s_version) {
    s_version = windHistoryVersion();
    computePolar();
    lv_obj_invalidate(s_plot);
  }
  const Polar &p = s_pol;

  // Current point of sail: upwind below 90° of TWA.
  const bool boat_ok = d.twa_ok && d.stw_ok;
  const float twa = d.twa_ok ? signedTwa(d.twa) : 0;
  const bool upwind = !d.twa_ok || fabsf(twa) < 90.0f;
  const float vmg = boat_ok ? d.stw * cosf(twa * kDegToRad) : 0;
  const Best &best = upwind ? p.up : p.down;

  setTitle(s_vmg, upwind ? "VMG au pr\xC3\xA8s" : "VMG au portant");
  showSpeed(s_vmg, boat_ok, fabsf(vmg));
  setTitle(s_best, upwind ? "VMG max pr\xC3\xA8s" : "VMG max portant");
  showSpeed(s_best, best.ok, best.vmg);
  showAngle(s_best_twa, best.ok, best.twa);
  showSpeed(s_best_stw, best.ok, best.stw);

  // Efficiency, coloured: >= 95 % green, < 85 % red.
  const bool eff_ok = boat_ok && best.ok && best.vmg > 0.3f;
  const float eff = eff_ok ? 100.0f * fabsf(vmg) / best.vmg : 0;
  if (eff_ok) snprintf(buf, sizeof(buf), "%d", (int)lroundf(fminf(eff, 199.0f)));
  else strcpy(buf, "---");
  setText(s_eff.value, buf);
  if (eff_ok && (eff >= 95.0f || eff < 85.0f)) {
    lv_obj_set_style_text_color(s_eff.value, lv_color_hex(eff >= 95.0f ? pal.stbd : pal.port), 0);
  } else {
    lv_obj_remove_local_style_prop(s_eff.value, LV_STYLE_TEXT_COLOR, 0);
  }

  // VMC: speed made good towards the active waypoint.
  const bool vmc_ok = d.sog_ok && d.cog_ok && d.btw_ok;
  showSpeed(s_vmc, vmc_ok, vmc_ok ? d.sog * cosf((d.cog - d.btw) * kDegToRad) : 0);

  {
    char val[16];
    const char *side = "";
    if (d.twa_ok) formatSide(val, sizeof(val), &side, d.twa);
    else strcpy(val, "---");
    setText(s_twa.value, val);
    setText(s_twa.unit, side);
    if (d.twa_ok && fabsf(twa) > 0.5f) {
      lv_obj_set_style_text_color(s_twa.value, lv_color_hex(twa > 0 ? pal.stbd : pal.port), 0);
    } else {
      lv_obj_remove_local_style_prop(s_twa.value, LV_STYLE_TEXT_COLOR, 0);
    }
  }
  showSpeed(s_stw, d.stw_ok, d.stw);
  const int wind_unit = g_settings.wind == 3 ? 0 : g_settings.wind;
  if (d.tws_ok) formatSpeed(buf, sizeof(buf), d.tws, wind_unit);
  else strcpy(buf, "---");
  setText(s_tws.value, buf);
  setText(s_tws.unit, speedUnit(wind_unit));

  // The boat now on the polar, and its constant-VMG line.
  lv_obj_set_hidden(s_cur, !boat_ok);
  lv_obj_set_hidden(s_cur_line, !boat_ok);
  if (boat_ok) {
    const Geom g = geom(s_plot);
    const float stw = fminf(d.stw, p.smax);
    lv_obj_set_style_bg_color(s_cur, lv_color_hex(pal.awa), 0);
    lv_obj_set_style_border_color(s_cur, lv_color_hex(pal.card), 0);
    lv_obj_set_style_bg_color(s_cur_line, lv_color_hex(pal.awa), 0);
    lv_obj_set_pos(s_cur, (int32_t)lroundf(px(g, fabsf(twa), stw)) - 10, (int32_t)lroundf(py(g, fabsf(twa), stw)) - 10);
    lv_obj_set_size(s_cur_line, (int32_t)lroundf(g.r * kPixelAspectX), 3);
    lv_obj_set_pos(s_cur_line, (int32_t)g.x0, (int32_t)lroundf(g.y0 - fmaxf(-p.smax, fminf(p.smax, vmg)) / p.smax * g.r) - 1);
  }
}

}  // namespace ui

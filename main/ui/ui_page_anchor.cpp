// Anchor page ("Mouillage"): north-up plan around the anchor (swing circle, track of the last 4 hours, boat with its
// heading), distance and maximum distance, swing radius (- / +), depth, phone alert link state, and the buttons:
// "Mouiller ici" (arms the watch at the boat position), "Lever l'ancre" (two taps), "Acquitter" (alarm).
// The WiFi radio runs while this page is shown or the watch is armed (ui_core.cpp).

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>
#include "anchor.h"
#include "net_link.h"

namespace ui {
namespace {

lv_obj_t *s_plot = nullptr, *s_banner = nullptr, *s_banner_text = nullptr, *s_net = nullptr;
ValueCard s_dist, s_radius, s_max, s_depth;
lv_obj_t *s_main_btn = nullptr, *s_ack_btn = nullptr;
uint32_t s_confirm_until = 0;  // "Lever l'ancre": second tap expected before this time
uint32_t s_plot_ms = 0;
uint32_t s_track_version = UINT32_MAX;

// Ring spacing: 1, 2, 2.5 or 5 x 10^k metres, giving at most 4 rings whatever the distance (a watch restored far
// from the boat, e.g. after switching to demo mode, can put it hundreds of km away: fixed steps then meant
// hundreds of rings and labels per frame, and seconds per refresh).
float niceStep(float v) {
  if (!(v > 0) || !isfinite(v)) return 10;
  const float decade = powf(10.0f, floorf(log10f(v / 4.0f)));
  static const float kMul[] = {1, 2, 2.5f, 5, 10};
  for (float m : kMul) {
    if (v / (m * decade) <= 4.0f) return fmaxf(m * decade, 5.0f);
  }
  return 10 * decade;
}

void onPlotDraw(lv_event_t *e) {
  NavLock nav_lock;  // nav state (nav_data.h)
  lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
  lv_layer_t *layer = lv_event_get_layer(e);
  const Palette &pal = palette();
  const AnchorStatus &st = anchorStatus();
  lv_area_t c;
  lv_obj_get_content_coords(obj, &c);
  const float cx = 0.5f * (c.x1 + c.x2), cy = 0.5f * (c.y1 + c.y2);
  const float rpx = 0.5f * fminf((float)(c.y2 - c.y1), (c.x2 - c.x1) / kPixelAspectX) - 4;
  const bool armed = st.state != AnchorState::Off;
  const bool alarm = st.state == AnchorState::Alarm;

  // View: the circle, the track and the boat with a margin.
  float view = st.radius_m * 1.3f;
  if (armed) view = fmaxf(view, fmaxf(st.max_dist_m, st.dist_m) * 1.15f);
  const float k = rpx / view;  // px per metre (vertical)
  auto X = [&](float east) { return cx + east * k * kPixelAspectX; };
  auto Y = [&](float north) { return cy - north * k; };

  lv_draw_line_dsc_t l;
  lv_draw_label_dsc_t t;
  lv_draw_label_dsc_init(&t);
  t.font = &ui_f16;
  t.color = lv_color_hex(pal.muted);
  char buf[24];

  // Distance rings (dashed) and north axis.
  const float step = niceStep(view);
  lv_draw_arc_dsc_t a;
  lv_draw_arc_dsc_init(&a);
  a.start_angle = 0;
  a.end_angle = 360;
  a.width = 1;
  a.color = lv_color_hex(pal.border);
  a.center.x = (int32_t)cx;
  a.center.y = (int32_t)cy;
  for (float r = step; r < view && r < 5 * step; r += step) {
    a.radius = (uint16_t)lroundf(r * k);  // circles drawn round in pixels: close enough for the scale rings
    lv_draw_arc(layer, &a);
    if (r >= 10000) snprintf(buf, sizeof(buf), "%.0f km", r / 1000);
    else snprintf(buf, sizeof(buf), "%.0f m", r);
    t.text = buf;
    t.text_local = 1;
    lv_area_t ta = {(int32_t)cx + 4, (int32_t)Y(r) + 2, (int32_t)cx + 80, (int32_t)Y(r) + 22};
    lv_draw_label(layer, &t, &ta);
  }
  lv_draw_line_dsc_init(&l);
  l.color = lv_color_hex(pal.border);
  l.width = 1;
  l.p1.x = l.p2.x = cx;
  l.p1.y = c.y1 + 22;
  l.p2.y = c.y2;
  lv_draw_line(layer, &l);
  t.text = "N";
  t.align = LV_TEXT_ALIGN_CENTER;
  lv_area_t na = {(int32_t)cx - 20, c.y1, (int32_t)cx + 20, c.y1 + 20};
  lv_draw_label(layer, &t, &na);

  // Swing circle (an ellipse in pixels, round on the glass).
  {
    static lv_point_precise_t pts[73];
    for (int i = 0; i <= 72; i++) {
      const float ang = i * 5.0f * (float)M_PI / 180.0f;
      pts[i].x = X(st.radius_m * sinf(ang));
      pts[i].y = Y(st.radius_m * cosf(ang));
    }
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(alarm ? pal.port : armed ? pal.stbd : pal.muted);
    l.width = 3;
    if (!armed) {
      l.dash_width = 10;
      l.dash_gap = 8;
    }
    l.points = pts;
    l.point_cnt = 73;
    lv_draw_line(layer, &l);
  }

  // Track, oldest first.
  if (armed && anchorTrackCount() > 1) {
    EXT_RAM_BSS_ATTR static lv_point_precise_t pts[kAnchorTrackLen];
    // Points closer than 2 px to the last kept one are skipped: the plot is rendered in 16-line bands and
    // every band walks the whole polyline, so a 4 h track at anchor (mostly overlapping) cost a lot.
    const int total = anchorTrackCount();
    int n = 0;
    for (int i = 0; i < total; i++) {
      float e, no;
      anchorTrackGet(total - 1 - i, &e, &no);
      const float px = X(e), py = Y(no);
      if (n > 0 && i < total - 1 && fabsf(px - pts[n - 1].x) < 2 && fabsf(py - pts[n - 1].y) < 2) continue;
      pts[n].x = px;
      pts[n].y = py;
      n++;
    }
    lv_draw_line_dsc_init(&l);
    l.color = lv_color_hex(pal.twa);
    l.opa = LV_OPA_70;
    l.width = 2;
    l.points = pts;
    l.point_cnt = n;
    lv_draw_line(layer, &l);
  }

  // Anchor
  lv_draw_rect_dsc_t r;
  lv_draw_rect_dsc_init(&r);
  r.radius = LV_RADIUS_CIRCLE;
  r.bg_color = lv_color_hex(pal.card);
  r.border_color = lv_color_hex(pal.text);
  r.border_width = 3;
  lv_area_t aa = {(int32_t)cx - 8, (int32_t)cy - 8, (int32_t)cx + 8, (int32_t)cy + 8};
  lv_draw_rect(layer, &r, &aa);

  // Boat: triangle along the heading (COG if no heading), at its position (at the centre when not armed).
  const Data &d = g_data;
  if (st.pos_ok || !armed) {
    float bx = cx, by = cy;
    if (armed) {
      const float br = st.bearing * (float)M_PI / 180.0f;
      bx = X(st.dist_m * sinf(br));
      by = Y(st.dist_m * cosf(br));
    }
    const float h = (d.hdg_ok ? d.hdg : d.cog_ok ? d.cog : 0) * (float)M_PI / 180.0f;
    auto pt = [&](float fwd, float side) {
      lv_point_precise_t p;
      p.x = bx + (fwd * sinf(h) + side * cosf(h)) * kPixelAspectX;
      p.y = by - (fwd * cosf(h) - side * sinf(h));
      return p;
    };
    lv_draw_triangle_dsc_t tri;
    lv_draw_triangle_dsc_init(&tri);
    tri.p[0] = pt(18, 0);
    tri.p[1] = pt(-12, -10);
    tri.p[2] = pt(-12, 10);
    tri.color = lv_color_hex(alarm ? pal.port : pal.awa);
    lv_draw_triangle(layer, &tri);
  }

  if (!armed) {
    t.text = "Ancre non mouill\xC3\xA9" "e";
    t.font = &ui_f22;
    lv_area_t ta = {c.x1, c.y2 - 30, c.x2, c.y2};
    lv_draw_label(layer, &t, &ta);
  }
}

void onMain(lv_event_t *) {
  NavLock nav_lock;  // nav state (nav_data.h)
  beep();
  if (anchorStatus().state == AnchorState::Off) {
    anchorDrop(g_data);
    return;
  }
  if ((int32_t)(millis() - s_confirm_until) < 0) {  // second tap
    s_confirm_until = 0;
    anchorRaise();
  } else {
    s_confirm_until = millis() + 4000;
  }
}

void onAck(lv_event_t *) {
  NavLock nav_lock;  // nav state (nav_data.h)
  beep();
  anchorAck();
}

void onRadius(lv_event_t *e) {
  NavLock nav_lock;  // nav state (nav_data.h)
  beep();
  const int dir = (int)(intptr_t)lv_event_get_user_data(e);
  const float r = anchorStatus().radius_m;
  const float step = (dir > 0 ? r >= 100 : r > 100) ? 10.0f : 5.0f;
  anchorSetRadius(roundf((r + dir * step) / step) * step);
  lv_obj_invalidate(s_plot);
}

lv_obj_t *smallButton(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user) {
  lv_obj_t *b = makeButton(parent, text, cb, user);
  lv_obj_set_size(b, 54, 44);
  return b;
}

}  // namespace

void anchorBuild(lv_obj_t *tile) {
  lv_obj_t *g = lv_obj_create(tile);
  lv_obj_remove_style_all(g);
  lv_obj_set_size(g, 992, 512);
  lv_obj_center(g);
  lv_obj_set_scrollable(g, false);
  static const int32_t cols[] = {aspectW(512), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  static const int32_t rows[] = {64, LV_GRID_FR(1), LV_GRID_FR(1), 52, 72, LV_GRID_TEMPLATE_LAST};
  lv_obj_set_grid_dsc_array(g, cols, rows);
  lv_obj_set_style_pad_column(g, 12, 0);
  lv_obj_set_style_pad_row(g, 10, 0);

  s_plot = makePanel(g);
  lv_obj_set_grid_cell(s_plot, LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_STRETCH, 0, 5);
  lv_obj_set_style_pad_all(s_plot, 8, 0);
  lv_obj_add_event_cb(s_plot, onPlotDraw, LV_EVENT_DRAW_MAIN_END, nullptr);

  s_banner = makePanel(g);
  lv_obj_set_grid_cell(s_banner, LV_GRID_ALIGN_STRETCH, 1, 2, LV_GRID_ALIGN_STRETCH, 0, 1);
  lv_obj_set_style_pad_ver(s_banner, 4, 0);
  s_banner_text = lv_label_create(s_banner);
  lv_obj_add_style(s_banner_text, &st_title, 0);
  lv_obj_set_style_text_font(s_banner_text, &ui_f36, 0);
  lv_obj_center(s_banner_text);
  lv_label_set_text(s_banner_text, "");

  s_dist = makeCard(g, "Distance", "m");
  s_radius = makeCard(g, "Rayon", "m");
  s_max = makeCard(g, "Distance max", "m");
  s_depth = makeCard(g, "Fond", "m");
  ValueCard *cards[] = {&s_dist, &s_radius, &s_max, &s_depth};
  for (int i = 0; i < 4; i++) {
    lv_obj_set_grid_cell(cards[i]->card, LV_GRID_ALIGN_STRETCH, 1 + i % 2, 1, LV_GRID_ALIGN_STRETCH, 1 + i / 2, 1);
  }
  // - / + in the radius card, right of the value.
  lv_obj_t *pm = lv_obj_create(s_radius.card);
  lv_obj_remove_style_all(pm);
  lv_obj_set_ignore_layout(pm, true);
  lv_obj_set_size(pm, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(pm, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(pm, 8, 0);
  lv_obj_align(pm, LV_ALIGN_TOP_RIGHT, 0, -2);
  smallButton(pm, LV_SYMBOL_MINUS, onRadius, (void *)(intptr_t)-1);
  smallButton(pm, LV_SYMBOL_PLUS, onRadius, (void *)(intptr_t)1);

  s_net = lv_label_create(g);
  lv_obj_set_grid_cell(s_net, LV_GRID_ALIGN_STRETCH, 1, 2, LV_GRID_ALIGN_CENTER, 3, 1);
  lv_obj_add_style(s_net, &st_title, 0);
  lv_obj_set_style_text_font(s_net, &ui_f22, 0);
  lv_label_set_long_mode(s_net, LV_LABEL_LONG_MODE_DOTS);
  lv_label_set_text(s_net, "");

  lv_obj_t *btns = lv_obj_create(g);
  lv_obj_remove_style_all(btns);
  lv_obj_set_grid_cell(btns, LV_GRID_ALIGN_STRETCH, 1, 2, LV_GRID_ALIGN_STRETCH, 4, 1);
  lv_obj_set_scrollable(btns, false);
  lv_obj_set_flex_flow(btns, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(btns, 12, 0);
  s_ack_btn = makeButton(btns, "Acquitter", onAck, nullptr);
  lv_obj_add_style(s_ack_btn, &st_btn_port, 0);
  lv_obj_set_size(s_ack_btn, 10, LV_PCT(100));
  lv_obj_set_flex_grow(s_ack_btn, 1);
  s_main_btn = makeButton(btns, "", onMain, nullptr);
  lv_obj_set_size(s_main_btn, 10, LV_PCT(100));
  lv_obj_set_flex_grow(s_main_btn, 1);
}

void anchorRefresh() {
  const AnchorStatus &st = anchorStatus();
  const Data &d = g_data;
  const Palette &pal = palette();
  const uint32_t now = millis();
  const bool armed = st.state != AnchorState::Off;
  const bool alarm = st.state == AnchorState::Alarm;
  char buf[120];

  // Banner
  const char *text;
  uint32_t color = pal.text;
  if (alarm) {
    text = st.gps_lost ? "GPS PERDU" : "D\xC3\x89RAPAGE !";
    color = (now / 500) % 2 ? pal.port : pal.text;
  } else if (st.silenced) {
    text = "Alarme acquitt\xC3\xA9" "e";
    color = pal.twa;
  } else if (armed) {
    text = "Surveillance active";
    color = pal.stbd;
  } else {
    text = "Pas de surveillance";
    color = pal.muted;
  }
  setText(s_banner_text, text);
  lv_obj_set_style_text_color(s_banner_text, lv_color_hex(color), 0);
  lv_obj_set_style_border_color(s_banner, lv_color_hex(alarm ? pal.port : armed ? pal.stbd : pal.border), 0);

  // Cards
  if (armed && st.pos_ok) snprintf(buf, sizeof(buf), "%.0f", st.dist_m);
  else strcpy(buf, "---");
  setText(s_dist.value, buf);
  if (armed && st.pos_ok && st.dist_m > st.radius_m) {
    lv_obj_set_style_text_color(s_dist.value, lv_color_hex(pal.port), 0);
  } else {
    lv_obj_remove_local_style_prop(s_dist.value, LV_STYLE_TEXT_COLOR, 0);
  }
  snprintf(buf, sizeof(buf), "%.0f", st.radius_m);
  setText(s_radius.value, buf);
  if (armed) snprintf(buf, sizeof(buf), "%.0f", st.max_dist_m);
  else strcpy(buf, "---");
  setText(s_max.value, buf);
  if (d.depth_ok) formatDepth(buf, sizeof(buf), d.depth, g_settings.depth);
  else strcpy(buf, "---");
  setText(s_depth.value, buf);
  setText(s_depth.unit, depthUnit(g_settings.depth));

  // Phone link
  NetStatus ns;
  Net_GetStatus(&ns);
  int n;
  bool problem = false;
  switch (ns.state) {
    case kNetOff: n = snprintf(buf, sizeof(buf), "WiFi arr\xC3\xAAt\xC3\xA9"); break;
    case kNetNoConfig: n = snprintf(buf, sizeof(buf), "WiFi non configur\xC3\xA9 (R\xC3\xA9glages)"); problem = true; break;
    case kNetConnecting: n = snprintf(buf, sizeof(buf), "WiFi : connexion \xC3\xA0 %s\xE2\x80\xA6", ns.ssid); break;
    default: n = snprintf(buf, sizeof(buf), "WiFi %s", ns.ip); break;
  }
  if (!ns.pushover_cfg) {
    n += snprintf(buf + n, sizeof(buf) - n, " \xC2\xB7 Pushover \xC3\xA0 configurer");
    problem = true;
  } else {
    n += snprintf(buf + n, sizeof(buf) - n, " \xC2\xB7 Pushover OK");
  }
  if (ns.sentinel_on && ns.sentinel_cfg) {
    if (ns.ping_ms != 0 && ns.sentinel_ok) {
      snprintf(buf + n, sizeof(buf) - n, " \xC2\xB7 Sentinelle %us", (unsigned)((now - ns.ping_ms) / 1000));
    } else {
      snprintf(buf + n, sizeof(buf) - n, " \xC2\xB7 Sentinelle en attente");
    }
  } else if (!ns.sentinel_cfg) {
    snprintf(buf + n, sizeof(buf) - n, " \xC2\xB7 sans sentinelle");
  }
  setText(s_net, buf);
  lv_obj_set_style_text_color(s_net, lv_color_hex(problem ? pal.port : pal.muted), 0);

  // Buttons
  const bool confirm = armed && (int32_t)(now - s_confirm_until) < 0;
  setText(lv_obj_get_child(s_main_btn, 0),
          !armed ? "Mouiller ici" : confirm ? "Confirmer la lev\xC3\xA9" "e" : "Lever l'ancre");
  lv_obj_set_state(s_main_btn, LV_STATE_DISABLED, !armed && !st.pos_ok);
  lv_obj_set_state(s_main_btn, LV_STATE_CHECKED, !armed || confirm);
  lv_obj_set_hidden(s_ack_btn, !alarm);

  // Plan: redrawn twice a second (boat), at once on a new track point.
  if (now - s_plot_ms >= 500 || anchorTrackVersion() != s_track_version) {
    s_plot_ms = now;
    s_track_version = anchorTrackVersion();
    lv_obj_invalidate(s_plot);
  }
}

}  // namespace ui

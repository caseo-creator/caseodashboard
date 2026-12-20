// Widgets shared by the pages: value cards, panels, buttons, side bars, rudder card, dial images, markers.

#include "ui_internal.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace ui {

// ---------------------------------------------------------------------------------------------------------------
// Shared widgets
// ---------------------------------------------------------------------------------------------------------------
void setText(lv_obj_t *label, const char *txt) {
  const char *cur = lv_label_get_text(label);
  if (cur == nullptr || strcmp(cur, txt) != 0) lv_label_set_text(label, txt);
}

lv_obj_t *makePanel(lv_obj_t *parent) {
  lv_obj_t *p = lv_obj_create(parent);
  lv_obj_remove_style_all(p);
  lv_obj_add_style(p, &st_card, 0);
  lv_obj_set_scrollable(p, false);
  return p;
}

ValueCard makeCard(lv_obj_t *parent, const char *title, const char *unit) {
  ValueCard c;
  c.card = makePanel(parent);
  lv_obj_set_flex_flow(c.card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(c.card, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

  lv_obj_t *t = lv_label_create(c.card);
  lv_obj_add_style(t, &st_title, 0);
  lv_label_set_text(t, title);

  lv_obj_t *row = lv_obj_create(c.card);
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_set_style_pad_column(row, 8, 0);

  c.value = lv_label_create(row);
  lv_obj_add_style(c.value, &st_value, 0);
  lv_label_set_text(c.value, "---");

  c.unit = lv_label_create(row);
  lv_obj_add_style(c.unit, &st_unit, 0);
  lv_obj_set_style_pad_bottom(c.unit, 6, 0);
  lv_label_set_text(c.unit, unit);
  return c;
}

lv_obj_t *makeButton(lv_obj_t *parent, const char *text, lv_event_cb_t cb, void *user_data) {
  lv_obj_t *b = lv_button_create(parent);
  lv_obj_remove_style_all(b);
  lv_obj_add_style(b, &st_btn, 0);
  lv_obj_add_style(b, &st_btn_checked, LV_STATE_CHECKED);
  lv_obj_add_style(b, &st_btn_checked, LV_STATE_PRESSED);
  lv_obj_add_style(b, &st_btn_disabled, LV_STATE_DISABLED);
  if (cb != nullptr) lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user_data);
  lv_obj_t *l = lv_label_create(b);
  lv_label_set_text(l, text);
  lv_obj_center(l);
  return b;
}

lv_obj_t *makeSideBar(lv_obj_t *parent, int32_t range) {
  lv_obj_t *bar = lv_bar_create(parent);
  lv_obj_remove_style_all(bar);
  lv_obj_add_style(bar, &st_bar_bg, LV_PART_MAIN);
  lv_obj_add_style(bar, &st_bar_ind_stbd, LV_PART_INDICATOR);
  lv_obj_set_user_data(bar, (void *)(intptr_t)1);  // current side: 1 stbd, -1 port
  lv_bar_set_mode(bar, LV_BAR_MODE_SYMMETRICAL);
  lv_bar_set_range(bar, -range, range);
  lv_bar_set_value(bar, 0, LV_ANIM_OFF);
  return bar;
}

void setSideBar(lv_obj_t *bar, int32_t value) {
  if (lv_bar_get_value(bar) != value) lv_bar_set_value(bar, value, LV_ANIM_OFF);
  const intptr_t side = value < 0 ? -1 : 1;
  if ((intptr_t)lv_obj_get_user_data(bar) != side) {  // swap the indicator colour only when crossing the centre
    lv_obj_remove_style(bar, side < 0 ? &st_bar_ind_stbd : &st_bar_ind_port, LV_PART_INDICATOR);
    lv_obj_add_style(bar, side < 0 ? &st_bar_ind_port : &st_bar_ind_stbd, LV_PART_INDICATOR);
    lv_obj_set_user_data(bar, (void *)side);
  }
}

lv_draw_buf_t *renderDial(lv_obj_t *parent, const DialSpec &s, const Palette &pal) {
  lv_obj_t *scale = lv_scale_create(parent);
  lv_obj_set_size(scale, s.size, s.size);
  lv_obj_set_pos(scale, 0, 0);
  lv_scale_set_mode(scale, LV_SCALE_MODE_ROUND_INNER);
  lv_scale_set_range(scale, s.min, s.max);
  lv_scale_set_angle_range(scale, s.angle_range);
  lv_scale_set_rotation(scale, s.rotation);
  lv_scale_set_total_tick_count(scale, s.ticks);
  lv_scale_set_major_tick_every(scale, s.major_every);
  lv_scale_set_label_show(scale, true);
  lv_scale_set_text_src(scale, s.labels);
  lv_obj_add_style(scale, &st_scale_main, LV_PART_MAIN);
  lv_obj_add_style(scale, &st_scale_ticks, LV_PART_ITEMS);
  lv_obj_add_style(scale, &st_scale_major, LV_PART_INDICATOR);
  lv_obj_set_style_pad_all(scale, 6, LV_PART_MAIN);
  // Opaque background in the screen colour, so the RGB565 snapshot needs no alpha.
  lv_obj_set_style_bg_color(scale, lv_color_hex(pal.bg), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(scale, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(scale, 0, LV_PART_MAIN);

  if (s.stbd_min != s.stbd_max) {
    lv_scale_section_t *sec = lv_scale_add_section(scale);
    lv_scale_set_section_range(scale, sec, s.stbd_min, s.stbd_max);
    lv_scale_set_section_style_main(scale, sec, &st_sec_stbd);
    lv_scale_set_section_style_indicator(scale, sec, &st_sec_stbd);
    lv_scale_set_section_style_items(scale, sec, &st_sec_stbd);
  }
  if (s.port_min != s.port_max) {
    lv_scale_section_t *sec = lv_scale_add_section(scale);
    lv_scale_set_section_range(scale, sec, s.port_min, s.port_max);
    lv_scale_set_section_style_main(scale, sec, &st_sec_port);
    lv_scale_set_section_style_indicator(scale, sec, &st_sec_port);
    lv_scale_set_section_style_items(scale, sec, &st_sec_port);
  }

  lv_obj_update_layout(scale);
  lv_draw_buf_t *square = lv_snapshot_take(scale, LV_COLOR_FORMAT_RGB565);
  lv_obj_delete(scale);
  lv_draw_buf_t *buf = nullptr;
  if (square != nullptr) {
    // Second pass, once: squeeze the square rendering horizontally (linear resampling of each row) so the dial
    // looks round on the panel.
    const int32_t w = aspectW(s.size), h = s.size;
    buf = lv_draw_buf_create(w, h, LV_COLOR_FORMAT_RGB565, LV_STRIDE_AUTO);
    // The snapshot includes the scale's extra draw area around it: start from the scale's own square.
    const int32_t ox = ((int32_t)square->header.w - s.size) / 2, oy = ((int32_t)square->header.h - s.size) / 2;
    if (buf != nullptr && ox >= 0 && oy >= 0) {
      const float step = (float)s.size / (float)w;  // source pixels per destination pixel
      for (int32_t y = 0; y < h; y++) {
        const uint16_t *src = static_cast<const uint16_t *>(lv_draw_buf_goto_xy(square, ox, oy + y));
        uint16_t *dst = static_cast<uint16_t *>(lv_draw_buf_goto_xy(buf, 0, y));
        for (int32_t x = 0; x < w; x++) {
          float sx = (x + 0.5f) * step - 0.5f;
          if (sx < 0) sx = 0;
          int32_t x0 = (int32_t)sx;
          if (x0 > s.size - 2) x0 = s.size - 2;
          const uint32_t f = (uint32_t)((sx - x0) * 256.0f + 0.5f);  // weight of the right pixel, 0..256
          const uint16_t p0 = src[x0], p1 = src[x0 + 1];
          const uint32_t r = (((p0 >> 11) & 0x1F) * (256 - f) + ((p1 >> 11) & 0x1F) * f + 128) >> 8;
          const uint32_t g = (((p0 >> 5) & 0x3F) * (256 - f) + ((p1 >> 5) & 0x3F) * f + 128) >> 8;
          const uint32_t b = ((p0 & 0x1F) * (256 - f) + (p1 & 0x1F) * f + 128) >> 8;
          dst[x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
      }
    }
    lv_draw_buf_destroy(square);
  }
  if (buf == nullptr) printf("[UI] dial snapshot failed for palette %s (out of memory?)\n", pal.name);
  return buf;
}

// ---------------------------------------------------------------------------------------------------------------
// Markers
// ---------------------------------------------------------------------------------------------------------------
namespace {
constexpr int32_t kMarkerBox = 72;
constexpr float kMarkerTip = 30.0f;   // centre -> tip
constexpr float kMarkerBase = 18.0f;  // centre -> base
constexpr float kMarkerHalf = 27.0f;  // half base width

void markerDraw(lv_event_t *e) {
  const Marker *m = static_cast<const Marker *>(lv_event_get_user_data(e));
  if (m->shown == INT32_MIN) return;
  lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_current_target(e));
  lv_area_t a;
  lv_obj_get_coords(obj, &a);
  const float cx = (a.x1 + a.x2) / 2.0f, cy = (a.y1 + a.y2) / 2.0f;
  const float rad = m->shown * (float)M_PI / 180.0f;
  // Unit vectors in round (millimetre) space, x squeezed into pixels at the end.
  const float ux = sinf(rad) * kPixelAspectX, uy = -cosf(rad);  // outwards
  const float vx = cosf(rad) * kPixelAspectX, vy = sinf(rad);   // across

  lv_draw_triangle_dsc_t dsc;
  lv_draw_triangle_dsc_init(&dsc);
  dsc.color = lv_color_hex(m->apparent ? palette().awa : palette().twa);
  dsc.opa = LV_OPA_COVER;
  dsc.p[0].x = cx + ux * kMarkerTip;
  dsc.p[0].y = cy + uy * kMarkerTip;
  dsc.p[1].x = cx - ux * kMarkerBase + vx * kMarkerHalf;
  dsc.p[1].y = cy - uy * kMarkerBase + vy * kMarkerHalf;
  dsc.p[2].x = cx - ux * kMarkerBase - vx * kMarkerHalf;
  dsc.p[2].y = cy - uy * kMarkerBase - vy * kMarkerHalf;
  lv_draw_triangle(lv_event_get_layer(e), &dsc);
}
}  // namespace

namespace {
Marker *g_markers[8];
int g_marker_count = 0;
}  // namespace

// The letters are drawn in the background colour: recolour them after a palette change.
void markersRecolor() {
  for (int i = 0; i < g_marker_count; i++) {
    lv_obj_set_style_text_color(g_markers[i]->label, lv_color_hex(palette().bg), 0);
  }
}

void createMarker(lv_obj_t *dial, Marker &m, const char *letter) {
  if (g_marker_count < (int)(sizeof(g_markers) / sizeof(g_markers[0]))) g_markers[g_marker_count++] = &m;
  m.obj = lv_obj_create(dial);
  lv_obj_remove_style_all(m.obj);
  lv_obj_set_size(m.obj, kMarkerBox, kMarkerBox);
  lv_obj_set_scrollable(m.obj, false);
  lv_obj_set_clickable(m.obj, false);
  lv_obj_set_hidden(m.obj, true);
  lv_obj_add_event_cb(m.obj, markerDraw, LV_EVENT_DRAW_MAIN, &m);

  m.label = lv_label_create(m.obj);
  lv_obj_set_style_text_font(m.label, &ui_f26, 0);
  lv_obj_set_style_text_color(m.label, lv_color_hex(palette().bg), 0);
  lv_label_set_text(m.label, letter);
  lv_obj_center(m.label);
  lv_obj_set_style_transform_pivot_x(m.label, LV_PCT(50), 0);  // the letter turns with the triangle
  lv_obj_set_style_transform_pivot_y(m.label, LV_PCT(50), 0);
}

void setMarker(Marker &m, bool visible, float screen_angle) {
  if (!visible) {
    if (m.shown != INT32_MIN) {
      lv_obj_set_hidden(m.obj, true);
      m.shown = INT32_MIN;
    }
    return;
  }
  int32_t a = (int32_t)lroundf(screen_angle) % 360;
  if (a < 0) a += 360;
  if (a == m.shown) return;
  const float rad = a * (float)M_PI / 180.0f;
  const int32_t x = (int32_t)lroundf(m.cx + m.radius * kPixelAspectX * sinf(rad)) - kMarkerBox / 2;
  const int32_t y = (int32_t)lroundf(m.cy - m.radius * cosf(rad)) - kMarkerBox / 2;
  if (m.shown == INT32_MIN) lv_obj_set_hidden(m.obj, false);
  m.shown = a;
  lv_obj_set_pos(m.obj, x, y);
  lv_obj_set_style_transform_rotation(m.label, a * 10, 0);  // 0.1 deg units, clockwise
  lv_obj_invalidate(m.obj);  // the triangle orientation changes even when the box barely moves
}

}  // namespace ui

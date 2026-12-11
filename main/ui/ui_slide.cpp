// Page slides with frozen images.
//
// Redrawing every widget of two pages at each animation frame is what makes the tile slides slow (1024 x ~550 pixels
// of dials, arcs and text per frame). When a horizontal slide begins, the page on screen is copied from the frame
// buffer (no rendering) and the page coming in is rendered once with lv_snapshot. An opaque overlay holding the two
// images then follows the tileview scroll position: LVGL draws only the top-most object covering an area, so during
// the slide it blits the two images and skips the widgets underneath. At the end of the slide the overlay goes away
// and the real page is drawn once. Values are frozen for the ~300 ms of the slide.
//
// Vertical slides (settings <-> debug pages) keep the normal rendering.

#include "lvgl_port.h"
#include "ui_internal.h"

namespace ui {
namespace {

lv_obj_t *s_tv = nullptr;       // the tileview
lv_obj_t *s_overlay = nullptr;  // opaque cover over the tileview during a slide
lv_obj_t *s_img[2] = {};        // 0: page shown when the slide began, 1: neighbour page coming in
lv_draw_buf_t *s_buf[2] = {};
lv_image_dsc_t s_dsc[2] = {};
int32_t s_w = 0, s_h = 0;
bool s_active = false;
int32_t s_col = 0;        // column of the page shown when the slide began
int32_t s_neighbor = -1;  // column held by s_buf[1], -1: none

lv_obj_t *tileAt(int32_t col) {
  const uint32_t n = lv_obj_get_child_count(s_tv);
  for (uint32_t i = 0; i < n; i++) {
    lv_obj_t *t = lv_obj_get_child(s_tv, i);
    if (lv_obj_get_x(t) == col * s_w && lv_obj_get_y(t) == 0) return t;
  }
  return nullptr;
}

void showImage(int i) {
  lv_draw_buf_to_image(s_buf[i], &s_dsc[i]);
  // Same descriptor, new pixels: an uncompressed RGB565 image is drawn straight from its buffer (no decoded copy),
  // re-setting the source and invalidating is enough.
  lv_image_set_src(s_img[i], nullptr);
  lv_image_set_src(s_img[i], &s_dsc[i]);
  lv_obj_invalidate(s_img[i]);
}

// Renders a page into s_buf[i]. The tiles are transparent: the screen background is set on the tile for the
// snapshot (RGB565 has no alpha), then removed.
bool snapshotTile(lv_obj_t *tile, int i) {
  lv_obj_t *scr = lv_obj_get_screen(s_tv);
  lv_obj_set_style_bg_color(tile, lv_obj_get_style_bg_color(scr, LV_PART_MAIN), 0);
  lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
  const bool ok = lv_snapshot_take_to_draw_buf(tile, LV_COLOR_FORMAT_RGB565, s_buf[i]) == LV_RESULT_OK;
  lv_obj_remove_local_style_prop(tile, LV_STYLE_BG_COLOR, 0);
  lv_obj_remove_local_style_prop(tile, LV_STYLE_BG_OPA, 0);
  if (ok) showImage(i);
  return ok;
}

void stop() {
  if (!s_active) return;
  s_active = false;
  lv_obj_set_hidden(s_overlay, true);
  lv_obj_invalidate(s_tv);
}

// Places the two images at the tileview scroll position; renders the neighbour page the first time it shows.
void place() {
  if (lv_obj_get_scroll_y(s_tv) != 0) {  // vertical slide: normal rendering
    stop();
    return;
  }
  const int32_t sx = lv_obj_get_scroll_x(s_tv);
  // Jump over several pages (alarm, double tap on the title): once the neighbour fully covers the view, it
  // becomes the page "on screen" and the next one is rendered.
  while (s_neighbor >= 0 && (sx - s_neighbor * s_w) * (s_neighbor - s_col) >= 0) {
    lv_draw_buf_t *b = s_buf[0];
    s_buf[0] = s_buf[1];
    s_buf[1] = b;
    showImage(0);
    s_col = s_neighbor;
    s_neighbor = -1;
  }
  const int32_t home = s_col * s_w;
  lv_obj_set_x(s_img[0], home - sx);
  const int32_t side = sx > home ? 1 : sx < home ? -1 : 0;
  const int32_t n = s_col + side;
  if (side != 0 && n != s_neighbor) {
    lv_obj_t *t = tileAt(n);
    s_neighbor = t != nullptr && snapshotTile(t, 1) ? n : -1;
  }
  if (side != 0 && s_neighbor == n) {
    lv_obj_set_hidden(s_img[1], false);
    lv_obj_set_x(s_img[1], n * s_w - sx);
  } else {
    lv_obj_set_hidden(s_img[1], true);
  }
}

void onScrollBegin(lv_event_t *) {
  if (s_active) return;
  // The page on screen comes from the scroll position: for a slide started by code (arrows, alarm), the
  // tileview already reports the destination as the active tile when the scroll begins.
  if (lv_obj_get_scroll_y(s_tv) != 0) return;  // debug pages (second row)
  s_col = (lv_obj_get_scroll_x(s_tv) + s_w / 2) / s_w;
  lv_obj_t *tile = tileAt(s_col);
  if (tile == nullptr) return;
  s_neighbor = -1;
  // The page on screen: copied from the frame buffer when the display port can, rendered otherwise.
  lv_area_t a;
  lv_obj_get_coords(s_tv, &a);
  if (lvgl_port_copy_area(&a, s_buf[0]->data, s_buf[0]->header.stride)) {
    showImage(0);
  } else if (!snapshotTile(tile, 0)) {
    return;
  }
  lv_obj_set_pos(s_overlay, a.x1, a.y1);
  lv_obj_set_hidden(s_overlay, false);
  lv_obj_move_foreground(s_overlay);
  s_active = true;
  place();
}

void onScroll(lv_event_t *) {
  if (s_active) place();
}

void onScrollEnd(lv_event_t *) { stop(); }

}  // namespace

void slideInit(lv_obj_t *tileview) {
  s_tv = tileview;
  lv_obj_update_layout(s_tv);
  s_w = lv_obj_get_width(s_tv);
  s_h = lv_obj_get_height(s_tv);
  for (int i = 0; i < 2; i++) {
    s_buf[i] = lv_draw_buf_create(s_w, s_h, LV_COLOR_FORMAT_RGB565, 0);  // PSRAM (~1.1 MB each)
    if (s_buf[i] == nullptr) return;  // not enough memory: normal slides
  }

  lv_obj_t *scr = lv_obj_get_screen(s_tv);
  s_overlay = lv_obj_create(scr);
  lv_obj_remove_style_all(s_overlay);
  lv_obj_set_floating(s_overlay, true);
  lv_obj_set_ignore_layout(s_overlay, true);
  lv_obj_set_hidden(s_overlay, true);
  lv_obj_set_clickable(s_overlay, false);
  lv_obj_set_scrollable(s_overlay, false);
  lv_obj_set_size(s_overlay, s_w, s_h);
  lv_obj_set_style_bg_color(s_overlay, lv_obj_get_style_bg_color(scr, LV_PART_MAIN), 0);
  lv_obj_set_style_bg_opa(s_overlay, LV_OPA_COVER, 0);
  for (int i = 0; i < 2; i++) {
    s_img[i] = lv_image_create(s_overlay);
    lv_obj_set_clickable(s_img[i], false);
    lv_obj_set_pos(s_img[i], 0, 0);
  }

  lv_obj_add_event_cb(s_tv, onScrollBegin, LV_EVENT_SCROLL_BEGIN, nullptr);
  lv_obj_add_event_cb(s_tv, onScroll, LV_EVENT_SCROLL, nullptr);
  lv_obj_add_event_cb(s_tv, onScrollEnd, LV_EVENT_SCROLL_END, nullptr);
}

}  // namespace ui

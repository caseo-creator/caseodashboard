// Page slides with frozen images, composed by the display port.
//
// Redrawing every widget of two pages at each animation frame is what makes tile slides slow (1024 x ~550 pixels
// of dials, arcs and text per frame), and even blitting two page images through LVGL only gives ~7 frames a second.
// So when a slide begins, the page on screen is copied from the frame buffer and the page coming in is
// rendered once with lv_snapshot; LVGL then stops rendering (invalidation off) and the display port builds each
// panel line of the page area from the two images at the scroll position, as the panel is fed: the slide runs at
// the panel frame rate. At the end LVGL draws the real page into the frame buffer, then the compositor stops.
// Values are frozen for the ~300 ms of the slide.
//
// A finger slide ends in two scrolls: the throw (SCROLL_END) then the snap to the page (a new SCROLL_BEGIN). The
// slide is kept between the two, and ends only once the tileview rests on a page.
//
// The same goes for the vertical slides between the settings and the debug pages (second row).

#include "lvgl_port.h"
#include "src/display/lv_display_private.h"  // inv_p: pending invalid areas
#include "ui_internal.h"

namespace ui {
namespace {

lv_obj_t *s_tv = nullptr;      // the tileview
lv_draw_buf_t *s_buf[2] = {};  // 0: page shown when the slide began, 1: neighbour page coming in
int32_t s_w = 0, s_h = 0;
bool s_active = false;
int32_t s_col = 0, s_row = 0;  // tile shown when the slide began
bool s_has_neighbor = false;   // s_buf[1] holds the tile (s_ncol, s_nrow)
int32_t s_ncol = 0, s_nrow = 0;
lv_timer_t *s_end_timer = nullptr;  // ends the slide once the scrolling has really stopped
// Quick swipe: the finger at the start of the slide. LVGL picks the page from the speed of the last finger
// samples, and a quick swipe gives only two or three of them (the page images are prepared in the first ~100 ms):
// it went back to the page. Such a swipe is sent to the neighbour page here.
constexpr uint32_t kSwipeMaxMs = 500;
constexpr int32_t kSwipeMinPx = 40;
int32_t s_start_col = 0, s_start_row = 0;
lv_point_t s_finger0 = {};
uint32_t s_start_ms = 0;
bool s_swipe_checked = false;

lv_obj_t *tileAt(int32_t col, int32_t row) {
  const uint32_t n = lv_obj_get_child_count(s_tv);
  for (uint32_t i = 0; i < n; i++) {
    lv_obj_t *t = lv_obj_get_child(s_tv, i);
    if (lv_obj_get_x(t) == col * s_w && lv_obj_get_y(t) == row * s_h) return t;
  }
  return nullptr;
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
  return ok;
}

// LVGL draws the page as it now is into the frame buffer, then the panel goes back to the frame buffer.
void stop() {
  if (!s_active) return;
  s_active = false;
  lv_timer_pause(s_end_timer);
  lv_display_t *d = lv_display_get_default();
  lv_display_enable_invalidation(d, true);
  lv_obj_invalidate(lv_obj_get_screen(s_tv));
  lv_refr_now(d);
  lvgl_port_slide_stop();
}

// Gives the compositor the two images at the tileview scroll position; renders the neighbour page the first time
// it shows.
void place() {
  const int32_t sx = lv_obj_get_scroll_x(s_tv), sy = lv_obj_get_scroll_y(s_tv);
  // Jump over several pages (alarm, double tap on the title): once the neighbour fully covers the view, it
  // becomes the page "on screen" and the next one is rendered.
  while (s_has_neighbor && (sx - s_ncol * s_w) * (s_ncol - s_col) >= 0 &&
         (sy - s_nrow * s_h) * (s_nrow - s_row) >= 0) {
    lv_draw_buf_t *b = s_buf[0];
    s_buf[0] = s_buf[1];
    s_buf[1] = b;
    s_col = s_ncol;
    s_row = s_nrow;
    s_has_neighbor = false;
  }
  const int32_t hx = s_col * s_w, hy = s_row * s_h;
  // Neighbour in the direction of the scroll: vertical if the view left its row, horizontal otherwise.
  int32_t ncol = s_col, nrow = s_row;
  if (sy != hy) nrow += sy > hy ? 1 : -1;
  else if (sx != hx) ncol += sx > hx ? 1 : -1;
  const bool moved = ncol != s_col || nrow != s_row;
  if (moved && !(s_has_neighbor && ncol == s_ncol && nrow == s_nrow)) {
    lv_obj_t *t = tileAt(ncol, nrow);
    s_has_neighbor = t != nullptr && snapshotTile(t, 1);
    s_ncol = ncol;
    s_nrow = nrow;
  }
  const bool b_on = moved && s_has_neighbor && ncol == s_ncol && nrow == s_nrow;
  lvgl_port_slide_set(s_buf[0]->data, b_on ? s_buf[1]->data : nullptr, s_buf[0]->header.stride, hx - sx, hy - sy,
                      ncol * s_w - sx, nrow * s_h - sy);
}

bool fingerDown() {
  lv_indev_t *indev = lv_indev_get_next(nullptr);
  return indev != nullptr && lv_indev_get_state(indev) == LV_INDEV_STATE_PRESSED;
}

lv_point_t finger() {
  lv_indev_t *indev = lv_indev_get_next(nullptr);
  lv_point_t p = {};
  if (indev != nullptr) lv_indev_get_point(indev, &p);
  return p;
}

// Tile index packed as col + row * 256.
void goToTile(void *packed) {
  const int32_t v = (int32_t)(intptr_t)packed;
  lv_tileview_set_tile_by_index(s_tv, v % 256, v / 256, LV_ANIM_ON);
}

// Once the finger is up: a quick swipe that LVGL is taking back to the page it started from goes to the
// neighbour page in the direction of the swipe (sideways on the first row, down from the debug pages).
void checkSwipe() {
  if (s_swipe_checked || fingerDown()) return;
  s_swipe_checked = true;
  const lv_point_t f = finger();
  const int32_t dx = f.x - s_finger0.x, dy = f.y - s_finger0.y;
  if (lv_tick_elaps(s_start_ms) > kSwipeMaxMs) return;
  lv_point_t end;
  lv_obj_get_scroll_end(s_tv, &end);
  if ((end.x + s_w / 2) / s_w != s_start_col || (end.y + s_h / 2) / s_h != s_start_row) return;  // LVGL changes page
  int32_t col = s_start_col, row = s_start_row;
  if (row == 0) {
    if (LV_ABS(dx) < kSwipeMinPx) return;
    col += dx < 0 ? 1 : -1;
  } else {
    if (dy < kSwipeMinPx) return;
    row--;
  }
  if (tileAt(col, row) == nullptr) return;
  lv_async_call(goToTile, (void *)(intptr_t)(col + row * 256));  // not from inside LVGL's own scroll handling
}

// A quick swipe down on a debug page can also end before LVGL took it as a drag at all (the finger moved between
// two touch reads, e.g. while a list refresh was drawn): a press then a release, no scroll. Seen here, at the
// input device level, and sent back to the settings. Only when the press started on a plain container without
// handlers (not on a button, a switch or a list that scrolled).
lv_point_t s_press_pt = {};
uint32_t s_press_ms = 0;
bool s_press_plain = false;

void onIndevPressed(lv_event_t *e) {
  lv_obj_t *obj = static_cast<lv_obj_t *>(lv_event_get_param(e));
  s_press_pt = finger();
  s_press_ms = lv_tick_get();
  s_press_plain = obj != nullptr && lv_obj_check_type(obj, &lv_obj_class) && lv_obj_get_event_count(obj) == 0;
}

void onIndevReleased(lv_event_t *) {
  if (!s_press_plain || s_active) return;
  s_press_plain = false;
  lv_indev_t *indev = lv_indev_active();
  if (indev == nullptr || lv_indev_get_scroll_obj(indev) != nullptr) return;  // a scroll ran: handled elsewhere
  const int32_t sx = lv_obj_get_scroll_x(s_tv), sy = lv_obj_get_scroll_y(s_tv);
  if (sy != s_h || sx % s_w != 0 || lv_anim_get(s_tv, nullptr) != nullptr) return;  // not resting on a debug page
  const lv_point_t f = finger();
  const int32_t dx = f.x - s_press_pt.x, dy = f.y - s_press_pt.y;
  if (lv_tick_elaps(s_press_ms) > kSwipeMaxMs || dy < kSwipeMinPx || LV_ABS(dx) > dy) return;
  lv_async_call(goToTile, (void *)(intptr_t)(sx / s_w));  // first row
}

void onScrollBegin(lv_event_t *) {
  if (s_active) {  // snap after a throw, or a new slide right after: same images
    lv_timer_pause(s_end_timer);
    place();
    checkSwipe();
    return;
  }
  // The page on screen comes from the scroll position: for a slide started by code (arrows, alarm), the
  // tileview already reports the destination as the active tile when the scroll begins.
  s_col = (lv_obj_get_scroll_x(s_tv) + s_w / 2) / s_w;
  s_row = (lv_obj_get_scroll_y(s_tv) + s_h / 2) / s_h;
  if (tileAt(s_col, s_row) == nullptr) return;
  s_has_neighbor = false;
  s_start_col = s_col;
  s_start_row = s_row;
  s_start_ms = lv_tick_get();
  s_finger0 = finger();
  s_swipe_checked = !fingerDown();  // a slide started by code (arrows, alarm) is no swipe
  // The page on screen, copied from the frame buffer. No refresh first: it would redraw most of the screen (the
  // drag start invalidates the tileview), 150-250 ms during which the finger is not followed and a quick swipe is
  // over before it moved the page. The frame buffer holds the real page: a slide ends with it redrawn.
  lv_display_t *d = lv_display_get_default();
  lv_area_t a;
  lv_obj_get_coords(s_tv, &a);
  if (!lvgl_port_copy_area(&a, s_buf[0]->data, s_buf[0]->header.stride)) return;
  lv_obj_t *scr = lv_obj_get_screen(s_tv);
  lvgl_port_slide_start(&a, lv_color_to_u16(lv_obj_get_style_bg_color(scr, LV_PART_MAIN)));
  lv_display_enable_invalidation(d, false);  // nothing rendered until the slide ends
  // ... including what the drag start already invalidated (most of the page): rendered at the next refresh, it
  // held the UI ~180 ms, the finger not followed (stop() redraws the whole screen anyway).
  d->inv_p = 0;
  s_active = true;
  place();
}

void onScroll(lv_event_t *) {
  if (s_active) place();
}

void onScrollEnd(lv_event_t *) {
  if (!s_active) return;
  checkSwipe();
  lv_timer_reset(s_end_timer);
  lv_timer_resume(s_end_timer);
}

// The slide is over if no scroll animation runs, no finger holds the tileview and it rests on a page.
void onEndTimer(lv_timer_t *) {
  const bool anim = lv_anim_get(s_tv, nullptr) != nullptr;
  lv_indev_t *indev = lv_indev_get_next(nullptr);
  const bool held = indev != nullptr && lv_indev_get_scroll_obj(indev) == s_tv;
  if (!s_swipe_checked) return;  // the swipe check has not run yet (it may start a scroll)
  if (anim || held || lv_obj_get_scroll_x(s_tv) % s_w != 0 ||
      lv_obj_get_scroll_y(s_tv) % s_h != 0)
    return;  // still moving: look again
  stop();
}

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
  s_end_timer = lv_timer_create(onEndTimer, 30, nullptr);
  lv_timer_pause(s_end_timer);
  lv_obj_add_event_cb(s_tv, onScrollBegin, LV_EVENT_SCROLL_BEGIN, nullptr);
  lv_obj_add_event_cb(s_tv, onScroll, LV_EVENT_SCROLL, nullptr);
  lv_obj_add_event_cb(s_tv, onScrollEnd, LV_EVENT_SCROLL_END, nullptr);
  lv_indev_t *indev = lv_indev_get_next(nullptr);
  if (indev != nullptr) {
    lv_indev_add_event_cb(indev, onIndevPressed, LV_EVENT_PRESSED, nullptr);
    lv_indev_add_event_cb(indev, onIndevReleased, LV_EVENT_RELEASED, nullptr);
  }
}

}  // namespace ui

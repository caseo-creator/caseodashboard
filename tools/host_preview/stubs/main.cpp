// Host harness: runs the widget UI in demo mode and writes one raw RGB565 frame per page.
#include <lvgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui.h"
#include "ui_internal.h"
extern uint32_t g_host_ms;
static uint16_t fb[1024 * 600];
static uint16_t drawbuf[1024 * 600];
static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
  const uint16_t *p = (const uint16_t *)px;
  for (int y = a->y1; y <= a->y2; y++)
    for (int x = a->x1; x <= a->x2; x++) fb[y * 1024 + x] = *p++;
  lv_display_flush_ready(d);
}
static uint32_t tick() { return g_host_ms; }
static void run(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 10) { g_host_ms += 10; lv_timer_handler(); } }
static void save(const char *name) {
  lv_refr_now(NULL);
  FILE *f = fopen(name, "wb"); fwrite(fb, 2, 1024 * 600, f); fclose(f);
}
static lv_obj_t *find_label(lv_obj_t *o, const char *txt) {
  if (lv_obj_check_type(o, &lv_label_class) && strcmp(lv_label_get_text(o), txt) == 0) return o;
  for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
    lv_obj_t *r = find_label(lv_obj_get_child(o, i), txt);
    if (r) return r;
  }
  return NULL;
}

int main() {
  lv_init();
  lv_tick_set_cb(tick);
  lv_display_t *d = lv_display_create(1024, 600);
  lv_display_set_color_format(d, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(d, drawbuf, NULL, sizeof(drawbuf), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, flush);
  Ui_Init();
  run(90000);  // demo boat sails ~280 m: the trip has started
  lv_obj_t *scr = lv_screen_active();
  lv_obj_t *tv = NULL;
  for (uint32_t i = 0; i < lv_obj_get_child_count(scr); i++)
    if (lv_obj_check_type(lv_obj_get_child(scr, i), &lv_tileview_class)) tv = lv_obj_get_child(scr, i);
  char name[32];
  for (int p = 0; p < 8; p++) {  // wind, trend, performance, pilot, anchor, tides, trip, settings
    lv_tileview_set_tile_by_index(tv, p, 0, LV_ANIM_OFF);
    run(1500);
    snprintf(name, sizeof(name), "page%d.raw", p);
    save(name);
  }
  // Mid-slide frame, wind -> pilot (ui_slide.cpp: frozen images of both pages over the tileview).
  lv_tileview_set_tile_by_index(tv, 0, 0, LV_ANIM_OFF);
  run(1500);
  lv_tileview_set_tile_by_index(tv, 1, 0, LV_ANIM_ON);
  run(100);
  {
    lv_obj_t *last = lv_obj_get_child(scr, (int32_t)lv_obj_get_child_count(scr) - 1);
    printf("slide overlay %s, scroll_x=%d\n", lv_obj_has_flag(last, LV_OBJ_FLAG_HIDDEN) ? "hidden" : "shown",
           (int)lv_obj_get_scroll_x(tv));
  }
  save("slide.raw");
  run(1500);
  // Bus debug pages (below the settings).
  ui::showDebugPage(ui::DebugPage::kN2k);
  run(3000);
  save("n2k.raw");
  ui::showDebugPage(ui::DebugPage::kBgNet);
  run(3000);
  save("bgnet.raw");
  ui::showDebugPage(ui::DebugPage::kNet);
  run(1000);
  save("net.raw");
  ui::showDebugPage(ui::DebugPage::kGnss);
  run(3000);
  save("gnss.raw");
  // Anchor page: watch armed at the demo boat position; the boat sails away: alarm after ~15 s (page shown by it).
  lv_tileview_set_tile_by_index(tv, 4, 0, LV_ANIM_OFF);
  run(500);
  {
    lv_obj_t *b = find_label(scr, "Mouiller ici");
    if (b) lv_obj_send_event(lv_obj_get_parent(b), LV_EVENT_CLICKED, NULL);
  }
  run(8000);
  save("anchor_armed.raw");
  run(14000);
  save("anchor_alarm.raw");
  // Tides page after pressing "+6h" twice (checks the time selection).
  lv_tileview_set_tile_by_index(tv, 5, 0, LV_ANIM_OFF);
  for (int k = 0; k < 2; k++) {
    lv_obj_t *b = find_label(scr, "+6h");
    if (b) lv_obj_send_event(lv_obj_get_parent(b), LV_EVENT_CLICKED, NULL);
  }
  run(500);
  save("tides_shift.raw");
  // Theme button (top bar child 6): one capture of the wind page per palette.
  lv_tileview_set_tile_by_index(tv, 0, 0, LV_ANIM_OFF);
  lv_obj_t *bar = lv_obj_get_child(scr, 0);
  lv_obj_t *pal = lv_obj_get_child(bar, 6);
  for (int k = 0; k < 3; k++) {
    snprintf(name, sizeof(name), "theme%d.raw", k);
    run(300);
    save(name);
    lv_obj_send_event(pal, LV_EVENT_CLICKED, NULL);
  }
  return 0;
}

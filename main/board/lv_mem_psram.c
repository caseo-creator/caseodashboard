// LVGL allocator (LV_STDLIB_CUSTOM): objects, styles and strings go to PSRAM.
// With plain malloc every allocation under 4 KB landed in internal RAM, and the
// thousands of small widget allocations left too little for esp_wifi_init.
// Falls back to internal RAM if PSRAM is exhausted.
#include "lvgl.h"
#include "esp_heap_caps.h"

#define LV_CAPS_PSRAM (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define LV_CAPS_ANY   (MALLOC_CAP_8BIT)

void lv_mem_init(void) {}
void lv_mem_deinit(void) {}

lv_mem_pool_t lv_mem_add_pool(void *mem, size_t bytes) {
  LV_UNUSED(mem);
  LV_UNUSED(bytes);
  return NULL;
}

void lv_mem_remove_pool(lv_mem_pool_t pool) { LV_UNUSED(pool); }

void *lv_malloc_core(size_t size) {
  void *p = heap_caps_malloc(size, LV_CAPS_PSRAM);
  return p ? p : heap_caps_malloc(size, LV_CAPS_ANY);
}

void *lv_realloc_core(void *p, size_t new_size) {
  void *q = heap_caps_realloc(p, new_size, LV_CAPS_PSRAM);
  return q ? q : heap_caps_realloc(p, new_size, LV_CAPS_ANY);
}

void lv_free_core(void *p) { heap_caps_free(p); }

void lv_mem_monitor_core(lv_mem_monitor_t *mon_p) {
  multi_heap_info_t i;
  heap_caps_get_info(&i, LV_CAPS_PSRAM);
  mon_p->total_size = i.total_free_bytes + i.total_allocated_bytes;
  mon_p->free_size = i.total_free_bytes;
  mon_p->free_biggest_size = i.largest_free_block;
  mon_p->free_cnt = i.free_blocks;
  mon_p->used_cnt = i.allocated_blocks;
  mon_p->max_used = i.total_allocated_bytes;
  mon_p->used_pct = mon_p->total_size ? (uint8_t)(100 * i.total_allocated_bytes / mon_p->total_size) : 0;
  mon_p->frag_pct = 0;
}

lv_result_t lv_mem_test_core(void) { return LV_RESULT_OK; }

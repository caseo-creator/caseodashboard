#pragma once

#include <stdbool.h>
#include <lvgl.h>

// One LVGL display covering the whole 1024x600 panel.

#ifdef __cplusplus
extern "C" {
#endif

bool lvgl_port_init(void);
bool lvgl_port_lock(int timeout_ms);
bool lvgl_port_unlock(void);

// Resynchronises the RGB panel DMA at the next VSYNC (fixes an image left shifted after a heavy PSRAM burst).
void lvgl_port_panel_restart(void);

// Copies an area (LVGL coordinates) of the latest rendered frame into dst (RGB565, dst_stride bytes per row).
// Call from the LVGL task or with the LVGL lock held. Returns false when not possible (no frame buffer).
bool lvgl_port_copy_area(const lv_area_t *area, void *dst, uint32_t dst_stride);

// Page slide compositor: while on, the area (LVGL coordinates) is sent to the panel from two page images instead
// of the frame buffer, image a with its top-left corner at (xa, ya) and image b (if not null) at (xb, yb), in
// area coordinates, the rest filled with bg.
// The position is taken at the start of each panel frame. Stop only once the frame buffer holds the final page.
// Puts the LVGL task under the task watchdog (call once the UI is built).
void lvgl_port_watch(void);

void lvgl_port_slide_start(const lv_area_t *area, uint16_t bg);
void lvgl_port_slide_set(const void *a, const void *b, uint32_t stride, int32_t xa, int32_t ya, int32_t xb, int32_t yb);
void lvgl_port_slide_stop(void);

#ifdef __cplusplus
}
#endif

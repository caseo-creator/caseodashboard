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

#ifdef __cplusplus
}
#endif

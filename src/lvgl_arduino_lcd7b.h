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

#ifdef __cplusplus
}
#endif

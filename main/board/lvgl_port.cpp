#include "lvgl_port.h"

#include <lvgl.h>
#include <esp_heap_caps.h>
#include "esp_log.h"
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include "esp_rom_sys.h"
#include "esp_task_wdt.h"
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "gt911.h"
#include "lcd7b_board.h"
#include "sys_time.h"

namespace {
const char *const kTag = "display";

// Physical panel of the Waveshare ESP32-S3-Touch-LCD-7B.
constexpr int16_t kPanelWidth = 1024;
constexpr int16_t kPanelHeight = 600;

// A single LVGL display covering the whole panel.
constexpr uint32_t kScreenWidth = kPanelWidth;
constexpr uint32_t kScreenHeight = kPanelHeight;
constexpr int16_t kUiX = 0;
constexpr int16_t kUiY = 0;

// The LVGL task sleeps until its next timer is due (lv_timer_handler's answer), between 1 ms and 20 ms: no more
// waking every 3 ms with the LVGL lock taken while nothing is due. The 20 ms cap bounds the delay for changes made
// from other tasks (under the lock), which do not wake it.
constexpr uint32_t kTaskMaxDelayMs = 20;
constexpr uint32_t kTaskMinDelayMs = 1;
constexpr uint32_t kTaskStackSize = 10 * 1024;
constexpr UBaseType_t kTaskPriority = 10;
constexpr bool kTouchSwapXY = false;
constexpr bool kTouchMirrorX = false;
constexpr bool kTouchMirrorY = false;
constexpr BaseType_t kTaskCore = 0;
// LVGL renders in internal SRAM (partial refresh) and only the changed areas are copied to the PSRAM frame buffer:
// rendering a full 480x480 frame in PSRAM on every change competes with the RGB DMA for PSRAM bandwidth.
// Full-width UI: each flush copies kBufferLines x 1024 pixels into PSRAM in one burst. Short bursts leave the RGB DMA
// (which also reads PSRAM) enough bandwidth; long ones make the image shift / show stray lines during full redraws.
constexpr size_t kBufferLines = 12;  // 2 x 1024 x 12 x 2 bytes = 48 KB of internal RAM (16 lines: WiFi + TLS short)
// LVGL refresh period (ms). Full-screen animations (tile slides, theme change) are capped to this rate, which
// leaves PSRAM time to the RGB DMA between frames. LVGL default here is 15 ms.
constexpr uint32_t kRefreshPeriodMs = 25;
constexpr size_t kBufferPixels = kScreenWidth * kBufferLines;

// Tuneable RGB timing parameters (Waveshare 7B reference values, examples/Arduino/06_LCD/rgb_lcd_port.h).
// These are the values to experiment with when tuning panel stability / artifacts.
// 30 MHz as Waveshare, fed by PSRAM at 120 MHz (sdkconfig.defaults): ~33 panel frames/s. With PSRAM at 80 MHz the
// RGB DMA starves as soon as the UI animates and the image drifts (18 MHz was needed then).
uint32_t g_rgb_pclk_hz = 30'000'000;
// Sync signals idle high (hsync/vsync_idle_low = 0), as in the Waveshare demo.
bool g_rgb_hsync_idle_low = false;
uint16_t g_rgb_hsync_front_porch = 48;
uint16_t g_rgb_hsync_pulse_width = 162;
uint16_t g_rgb_hsync_back_porch = 152;
bool g_rgb_vsync_idle_low = false;
uint16_t g_rgb_vsync_front_porch = 3;
uint16_t g_rgb_vsync_pulse_width = 45;
uint16_t g_rgb_vsync_back_porch = 13;
bool g_rgb_pclk_active_neg = true;
// Bounce buffer in internal RAM: keeps the panel from drifting/flickering while flash is written
// (Preferences, FFat) or PSRAM is busy. 0 disables it.
// Raised from 10 to 20 lines for the full-width UI: it absorbs the PSRAM contention bursts of full redraws; back to
// 15 since slides no longer redraw the screen (ui_slide.cpp), for the internal RAM that WiFi and TLS need.
// Costs 2 x 1024 x 15 x 2 = 60 KB of internal RAM. The panel height (600) must be a multiple of the lines.
size_t g_rgb_bounce_buffer_px = kPanelWidth * 15;
// Two frame buffers: LVGL draws into the hidden one and the panel switches to it at VSYNC, so screen slides
// no longer show half-old / half-new frames (tearing). Set to false to go back to a single frame buffer.
constexpr bool kAvoidTearing = false;  // single frame buffer: half the PSRAM traffic, may tear during slides
// Areas (panel coordinates) redrawn since the last swap; after a swap they are copied into the new back buffer
// so both buffers stay identical. Past this count the whole panel is copied instead.
constexpr size_t kMaxDirtyAreas = 64;

struct DirtyList {
  lv_area_t areas[kMaxDirtyAreas];
  size_t count = 0;
  bool overflow = false;
};

SemaphoreHandle_t g_lvgl_mux = nullptr;
TaskHandle_t g_lvgl_task_handle = nullptr;
GT911Touch g_touch;
lv_display_t *g_disp = nullptr;
lv_indev_t *g_indev = nullptr;
bool g_touch_pressed = false;

// Panel position of each LVGL display, passed through the display's user data.
lv_point_t g_ui_origin = {kUiX, kUiY};

esp_lcd_panel_handle_t g_panel = nullptr;
uint16_t *g_fb[2] = {nullptr, nullptr};
uint8_t g_back_fb = 0;  // index of the buffer LVGL writes to (equals the shown one when kAvoidTearing is false)
SemaphoreHandle_t g_vsync_sem = nullptr;
DirtyList g_dirty;       // drawn into the back buffer since the last swap
DirtyList g_sync;        // drawn before the last swap, still missing from the current back buffer
bool g_swap_pending = false;

volatile uint8_t g_show_req = 0;  // frame buffer to show from the next frame on (written by the LVGL task)
uint8_t g_show_fb = 0;             // frame buffer being sent to the panel (ISR)

// Page slide compositor. While a slide runs, LVGL renders nothing: each line of the slide area is built here from
// the two page images at the scroll position, as the panel is fed (no frame rendered or copied by the CPU).
struct SlideState {
  bool on;
  const uint8_t *a, *b;  // page images (RGB565, `stride` bytes per row, slide area size)
  uint32_t stride;
  int32_t xa, ya, xb, yb;  // top-left corner of each image in the slide area; b drawn only if b_on
  bool b_on;
};
portMUX_TYPE g_slide_mux = portMUX_INITIALIZER_UNLOCKED;
SlideState g_slide_req = {};  // written by the LVGL task
SlideState g_slide = {};      // latched by the ISR at the start of each frame (no tearing inside a frame)
lv_area_t g_slide_area = {};  // panel coordinates
uint16_t g_slide_bg = 0;

// Row `r` of the slide area (w x h, local coordinates): from the images that cover it, background elsewhere
// (elastic pull past the first or last page).
IRAM_ATTR void slideLine(uint16_t *dst, int32_t r, int32_t w, int32_t h) {
  const SlideState &st = g_slide;
  const bool a_on = r >= st.ya && r < st.ya + h;
  const bool b_on = st.b_on && r >= st.yb && r < st.yb + h;
  int32_t x = 0;
  while (x < w) {
    const uint8_t *img = nullptr;
    int32_t left = 0, row = 0, end = w, next = w;
    if (a_on && x >= st.xa && x < st.xa + w) {
      img = st.a;
      left = st.xa;
      row = r - st.ya;
    } else if (b_on && x >= st.xb && x < st.xb + w) {
      img = st.b;
      left = st.xb;
      row = r - st.yb;
    } else {  // uncovered: background up to the next image
      if (a_on && st.xa > x && st.xa < next) next = st.xa;
      if (b_on && st.xb > x && st.xb < next) next = st.xb;
      for (int32_t i = x; i < next; i++) dst[i] = g_slide_bg;
      x = next;
      continue;
    }
    end = left + w;
    if (end > w) end = w;
    memcpy(dst + x, img + static_cast<size_t>(row) * st.stride + static_cast<size_t>(x - left) * 2,
           static_cast<size_t>(end - x) * 2);
    x = end;
  }
}

IRAM_ATTR bool onBounceEmpty(esp_lcd_panel_handle_t, void *bounce_buf, int pos_px, int len_bytes, void *) {
  if (pos_px == 0) {  // a new frame starts
    portENTER_CRITICAL_ISR(&g_slide_mux);
    g_slide = g_slide_req;
    g_show_fb = g_show_req;
    portEXIT_CRITICAL_ISR(&g_slide_mux);
  }
  uint16_t *dst = static_cast<uint16_t *>(bounce_buf);
  const uint16_t *fb = g_fb[g_show_fb];
  if (!g_slide.on) {
    memcpy(dst, fb + pos_px, len_bytes);
    return false;
  }
  const int32_t lines = len_bytes / 2 / kPanelWidth;
  const int32_t y0 = pos_px / kPanelWidth;
  const lv_area_t &a = g_slide_area;
  const int32_t w = a.x2 - a.x1 + 1, h = a.y2 - a.y1 + 1;
  for (int32_t l = 0; l < lines; l++, dst += kPanelWidth) {
    const int32_t y = y0 + l;
    const uint16_t *src = fb + static_cast<size_t>(y) * kPanelWidth;
    if (y < a.y1 || y > a.y2) {
      memcpy(dst, src, kPanelWidth * 2);
      continue;
    }
    if (a.x1 > 0) memcpy(dst, src, a.x1 * 2);
    if (a.x2 < kPanelWidth - 1) memcpy(dst + a.x2 + 1, src + a.x2 + 1, (kPanelWidth - 1 - a.x2) * 2);
    slideLine(dst + a.x1, y - a.y1, w, h);
  }
  return false;
}

bool IRAM_ATTR onVsync(esp_lcd_panel_handle_t panel, const esp_lcd_rgb_panel_event_data_t *edata, void *user_ctx) {
  (void)panel;
  (void)edata;
  (void)user_ctx;
  BaseType_t need_yield = pdFALSE;
  xSemaphoreGiveFromISR(g_vsync_sem, &need_yield);
  return need_yield == pdTRUE;
}

// Copies an area (panel coordinates) between frame buffers.
// PSRAM-to-PSRAM copy: after every kCopyBurstRows full-width rows it pauses briefly so the RGB DMA bounce-buffer
// refill (which also reads PSRAM) is not starved during full-screen copies (tile slides, theme change).
constexpr int32_t kCopyBurstRows = 16;
constexpr uint32_t kCopyPauseUs = 20;

void copyArea(uint16_t *dst, const uint16_t *src, const lv_area_t &a) {
  const size_t w = static_cast<size_t>(a.x2 - a.x1 + 1);
  const bool pace = w > static_cast<size_t>(kPanelWidth / 2);
  int32_t burst = 0;
  for (int32_t row = a.y1; row <= a.y2; ++row) {
    const size_t off = static_cast<size_t>(row) * kPanelWidth + static_cast<size_t>(a.x1);
    memcpy(dst + off, src + off, w * sizeof(uint16_t));
    if (pace && ++burst >= kCopyBurstRows) {
      burst = 0;
      esp_rom_delay_us(kCopyPauseUs);
    }
  }
}

// Shows the back buffer from the next VSYNC on. LVGL keeps running; the wait for that VSYNC is deferred
// to the next flush (finishSwap), which is usually much later, so the LVGL task is rarely blocked.
void requestSwap() {
  xSemaphoreTake(g_vsync_sem, 0);  // drop a stale VSYNC so finishSwap waits for the one after the switch
  g_show_req = g_back_fb;  // shown from the next frame on
  g_sync = g_dirty;
  g_dirty.count = 0;
  g_dirty.overflow = false;
  g_swap_pending = true;
}

// Once the panel shows the new buffer, brings the other one up to date and makes it the back buffer.
void finishSwap() {
  if (!g_swap_pending) return;
  xSemaphoreTake(g_vsync_sem, pdMS_TO_TICKS(100));

  uint16_t *front = g_fb[g_back_fb];
  g_back_fb ^= 1;
  uint16_t *back = g_fb[g_back_fb];
  if (g_sync.overflow) {
    const lv_area_t all = {0, 0, kPanelWidth - 1, kPanelHeight - 1};
    copyArea(back, front, all);
  } else {
    for (size_t i = 0; i < g_sync.count; ++i) {
      copyArea(back, front, g_sync.areas[i]);
    }
  }
  g_swap_pending = false;
}

}  // namespace (temporarily closed for the C API below)

extern "C" void lvgl_port_slide_start(const lv_area_t *area, uint16_t bg) {
  portENTER_CRITICAL(&g_slide_mux);
  g_slide_area = {area->x1 + g_ui_origin.x, area->y1 + g_ui_origin.y, area->x2 + g_ui_origin.x,
                  area->y2 + g_ui_origin.y};
  g_slide_bg = bg;
  portEXIT_CRITICAL(&g_slide_mux);
}

extern "C" void lvgl_port_slide_set(const void *a, const void *b, uint32_t stride, int32_t xa, int32_t ya, int32_t xb,
                                    int32_t yb) {
  portENTER_CRITICAL(&g_slide_mux);
  g_slide_req = {true,   static_cast<const uint8_t *>(a), static_cast<const uint8_t *>(b), stride, xa, ya, xb, yb,
                 b != nullptr};
  portEXIT_CRITICAL(&g_slide_mux);
}

extern "C" void lvgl_port_slide_stop(void) {
  portENTER_CRITICAL(&g_slide_mux);
  g_slide_req.on = false;
  portEXIT_CRITICAL(&g_slide_mux);
}

extern "C" bool lvgl_port_copy_area(const lv_area_t *area, void *dst, uint32_t dst_stride) {
  const uint16_t *fb = g_fb[g_back_fb];  // LVGL always draws into the back buffer: it holds the latest frame
  if (fb == nullptr || area == nullptr || dst == nullptr) return false;
  const int32_t x1 = area->x1 + g_ui_origin.x, y1 = area->y1 + g_ui_origin.y;
  const int32_t x2 = area->x2 + g_ui_origin.x, y2 = area->y2 + g_ui_origin.y;
  if (x1 < 0 || y1 < 0 || x2 >= kPanelWidth || y2 >= kPanelHeight || x2 < x1 || y2 < y1) return false;
  const size_t row_bytes = static_cast<size_t>(x2 - x1 + 1) * sizeof(uint16_t);
  uint8_t *d = static_cast<uint8_t *>(dst);
  for (int32_t row = y1; row <= y2; ++row) {
    memcpy(d, fb + static_cast<size_t>(row) * kPanelWidth + x1, row_bytes);
    d += dst_stride;
  }
  return true;
}

namespace {

uint32_t lvglTick(void) {
  return millis();
}

// LVGL renders RGB565 little-endian, the RGB panel frame buffer format.
void lvglFlush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map) {
  if (kAvoidTearing) {
    finishSwap();
  }

  // Rendering happens in internal RAM; here the area is only copied into the PSRAM frame buffer.
  // With bounce buffers the driver reads the frame buffer through the cache, so no cache write-back is needed.
  const lv_point_t *origin = static_cast<const lv_point_t *>(lv_display_get_user_data(disp));
  const lv_area_t panel_area = {area->x1 + origin->x, area->y1 + origin->y, area->x2 + origin->x, area->y2 + origin->y};
  const size_t w = static_cast<size_t>(panel_area.x2 - panel_area.x1 + 1);
  const uint16_t *src = reinterpret_cast<const uint16_t *>(px_map);
  uint16_t *dst = g_fb[g_back_fb];
  for (int32_t row = panel_area.y1; row <= panel_area.y2; ++row) {
    memcpy(dst + static_cast<size_t>(row) * kPanelWidth + panel_area.x1, src, w * sizeof(uint16_t));
    src += w;
  }

  if (kAvoidTearing) {
    if (g_dirty.count < kMaxDirtyAreas) {
      g_dirty.areas[g_dirty.count++] = panel_area;
    } else {
      g_dirty.overflow = true;
    }
    if (lv_display_flush_is_last(disp)) {
      requestSwap();
    }
  }
  lv_display_flush_ready(disp);
}

void lvglTouchRead(lv_indev_t *indev, lv_indev_data_t *data) {
  (void)indev;
  int16_t x[5] = {0};
  int16_t y[5] = {0};
  const uint8_t touched = g_touch.readPoints(x, y, 5);
  if (touched > 0) {
    int16_t tx = x[0];
    int16_t ty = y[0];

    if (kTouchSwapXY) {
      const int16_t tmp = tx;
      tx = ty;
      ty = tmp;
    }
    if (kTouchMirrorX) {
      tx = static_cast<int16_t>((kPanelWidth - 1) - tx);
    }
    if (kTouchMirrorY) {
      ty = static_cast<int16_t>((kPanelHeight - 1) - ty);
    }

    // Panel coordinates -> UI coordinates.
    tx = static_cast<int16_t>(tx - kUiX);
    ty = static_cast<int16_t>(ty - kUiY);

    const bool inside = (tx >= 0) && (ty >= 0) && (tx < static_cast<int16_t>(kScreenWidth)) && (ty < static_cast<int16_t>(kScreenHeight));
    if (!inside && !g_touch_pressed) {
      // A touch that starts outside the instruments (borders, console) is ignored; one that slides out of the UI is clamped.
      data->state = LV_INDEV_STATE_RELEASED;
      return;
    }

    if (tx < 0) tx = 0;
    if (ty < 0) ty = 0;
    if (tx >= static_cast<int16_t>(kScreenWidth)) tx = kScreenWidth - 1;
    if (ty >= static_cast<int16_t>(kScreenHeight)) ty = kScreenHeight - 1;

    g_touch_pressed = true;
    data->state = LV_INDEV_STATE_PRESSED;
    data->point.x = tx;
    data->point.y = ty;
  } else {
    g_touch_pressed = false;
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

volatile bool g_watch = false;

void lvglTask(void *arg) {
  (void)arg;
  bool watched = false;
  while (true) {
    uint32_t delay_ms = kTaskMaxDelayMs;
    if (lvgl_port_lock(-1)) {
      delay_ms = lv_timer_handler();
      lvgl_port_unlock();
    }
    // Task watchdog once the UI is built (lvgl_port_watch: the start-up holds the lock for seconds).
    if (!watched && g_watch) watched = esp_task_wdt_add(nullptr) == ESP_OK;
    if (watched) esp_task_wdt_reset();
    if (delay_ms > kTaskMaxDelayMs) delay_ms = kTaskMaxDelayMs;
    if (delay_ms < kTaskMinDelayMs) delay_ms = kTaskMinDelayMs;
    vTaskDelay(pdMS_TO_TICKS(delay_ms));
  }
}

// RGB565 draw buffer (lv_color_t is 24-bit in LVGL 9, so sizes are counted in 16-bit pixels).
void *allocDrawBuffer(size_t pixels) {
  return heap_caps_malloc(pixels * sizeof(uint16_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
}

bool initTouchThenDisplay() {
  esp_lcd_rgb_panel_config_t cfg = {};
  cfg.clk_src = LCD_CLK_SRC_DEFAULT;
  cfg.timings.pclk_hz = g_rgb_pclk_hz;
  cfg.timings.h_res = kPanelWidth;
  cfg.timings.v_res = kPanelHeight;
  cfg.timings.hsync_pulse_width = g_rgb_hsync_pulse_width;
  cfg.timings.hsync_back_porch = g_rgb_hsync_back_porch;
  cfg.timings.hsync_front_porch = g_rgb_hsync_front_porch;
  cfg.timings.vsync_pulse_width = g_rgb_vsync_pulse_width;
  cfg.timings.vsync_back_porch = g_rgb_vsync_back_porch;
  cfg.timings.vsync_front_porch = g_rgb_vsync_front_porch;
  cfg.timings.flags.hsync_idle_low = g_rgb_hsync_idle_low;
  cfg.timings.flags.vsync_idle_low = g_rgb_vsync_idle_low;
  cfg.timings.flags.pclk_active_neg = g_rgb_pclk_active_neg;
  cfg.data_width = 16;
  cfg.in_color_format = LCD_COLOR_FMT_RGB565;
  cfg.out_color_format = LCD_COLOR_FMT_RGB565;
  cfg.num_fbs = 0;  // frame buffers are ours: the bounce callback feeds the panel (and composes page slides)
  cfg.bounce_buffer_size_px = g_rgb_bounce_buffer_px;
  cfg.dma_burst_size = 64;  // shares its storage with the deprecated psram_trans_align in ESP-IDF 5.x
  cfg.hsync_gpio_num = GPIO_NUM_46;
  cfg.vsync_gpio_num = GPIO_NUM_3;
  cfg.de_gpio_num = GPIO_NUM_5;
  cfg.pclk_gpio_num = GPIO_NUM_7;
  cfg.disp_gpio_num = GPIO_NUM_NC;
  // DATA0..15 = B3..B7, G2..G7, R3..R7 (Waveshare 7B rgb_lcd_port.h)
  const int data_pins[16] = {14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40};
  for (int i = 0; i < 16; ++i) {
    cfg.data_gpio_nums[i] = static_cast<gpio_num_t>(data_pins[i]);
  }
  cfg.flags.no_fb = 1;

  const size_t fb_bytes = static_cast<size_t>(kPanelWidth) * kPanelHeight * sizeof(uint16_t);
  g_fb[0] = static_cast<uint16_t *>(heap_caps_aligned_calloc(64, 1, fb_bytes, MALLOC_CAP_SPIRAM));
  g_fb[1] = kAvoidTearing ? static_cast<uint16_t *>(heap_caps_aligned_calloc(64, 1, fb_bytes, MALLOC_CAP_SPIRAM))
                          : g_fb[0];
  if (g_fb[0] == nullptr || g_fb[1] == nullptr) return false;

  if (esp_lcd_new_rgb_panel(&cfg, &g_panel) != ESP_OK) return false;

  g_vsync_sem = xSemaphoreCreateBinary();
  if (g_vsync_sem == nullptr) return false;
  esp_lcd_rgb_panel_event_callbacks_t cbs = {};
  cbs.on_vsync = onVsync;
  cbs.on_bounce_empty = onBounceEmpty;
  if (esp_lcd_rgb_panel_register_event_callbacks(g_panel, &cbs, nullptr) != ESP_OK) return false;

  ESP_LOGI(kTag, "RGB pclk %lu Hz, hsync idle_low=%u fp=%u pw=%u bp=%u, vsync idle_low=%u fp=%u pw=%u bp=%u, "
           "pclk_active_neg=%u bounce_px=%u fbs=%u", static_cast<unsigned long>(g_rgb_pclk_hz),
           g_rgb_hsync_idle_low, g_rgb_hsync_front_porch, g_rgb_hsync_pulse_width, g_rgb_hsync_back_porch,
           g_rgb_vsync_idle_low, g_rgb_vsync_front_porch, g_rgb_vsync_pulse_width, g_rgb_vsync_back_porch,
           g_rgb_pclk_active_neg, static_cast<unsigned>(g_rgb_bounce_buffer_px), static_cast<unsigned>(cfg.num_fbs));

  if (!Lcd7bBoard::TouchResetPulse()) {
    ESP_LOGW(kTag, "GT911 reset via IO expander failed");
  }

  uint8_t gt_addr = 0;
  if (!GT911Touch::scanForAddress(gt_addr)) return false;
  if (!g_touch.begin(gt_addr)) return false;

  char product_id[5] = {0};
  uint8_t status = 0;
  if (g_touch.readProductId(product_id)) {
    ESP_LOGI(kTag, "GT911 product %s at 0x%02X", product_id, gt_addr);
  } else {
    ESP_LOGW(kTag, "GT911 product read failed");
  }
  if (g_touch.readStatus(status)) {
    ESP_LOGI(kTag, "GT911 status at init: 0x%02X", status);
  } else {
    ESP_LOGW(kTag, "GT911 status read failed");
  }

  // The ST7262 panel needs no init sequence: plain RGB, reset is done by the IO expander in StartupPrepare().
  if (esp_lcd_panel_reset(g_panel) != ESP_OK) return false;
  if (esp_lcd_panel_init(g_panel) != ESP_OK) return false;


  // fb0 is shown after init; LVGL starts drawing into the hidden one.
  g_back_fb = kAvoidTearing ? 1 : 0;
  return Lcd7bBoard::SetBacklight(true);
}

} // namespace

bool lvgl_port_init(void) {
  if (!initTouchThenDisplay()) {
    return false;
  }

  lv_init();
  lv_tick_set_cb(lvglTick);

  void *buf1 = allocDrawBuffer(kBufferPixels);
  void *buf2 = allocDrawBuffer(kBufferPixels);
  if ((buf1 == nullptr) || (buf2 == nullptr)) {
    ESP_LOGE(kTag, "LVGL draw buffers: internal RAM allocation failed");
    return false;
  }

  // Created first, so it is the default display: ui_init() and lv_screen_active() work on the instruments.
  g_disp = lv_display_create(kScreenWidth, kScreenHeight);
  if (g_disp == nullptr) {
    return false;
  }
  lv_display_set_color_format(g_disp, LV_COLOR_FORMAT_RGB565);
  lv_display_set_flush_cb(g_disp, lvglFlush);
  lv_display_set_buffers(g_disp, buf1, buf2, kBufferPixels * sizeof(uint16_t), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_user_data(g_disp, &g_ui_origin);
  lv_timer_t *refr = lv_display_get_refr_timer(g_disp);
  if (refr != nullptr) {
    lv_timer_set_period(refr, kRefreshPeriodMs);
  }

  lv_display_set_default(g_disp);

  // Keep LVGL unrotated here to avoid the software rotation cost on this application.

  g_indev = lv_indev_create();
  if (g_indev == nullptr) {
    return false;
  }
  lv_indev_set_type(g_indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(g_indev, lvglTouchRead);
  lv_indev_set_display(g_indev, g_disp);

  // gesture detection parameters
  lv_indev_set_gesture_min_velocity(g_indev, 1);
  lv_indev_set_gesture_min_distance(g_indev, 8);

  // Poll the touch driver more often so fast swipes are less likely to be missed
  lv_timer_t *read_timer = lv_indev_get_read_timer(g_indev);
  if (read_timer != nullptr) {
    lv_timer_set_period(read_timer, 10);
  }

  ESP_LOGI(kTag, "internal RAM free after display init: %u bytes (largest block %u)",
                static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));

  g_lvgl_mux = xSemaphoreCreateRecursiveMutex();
  if (g_lvgl_mux == nullptr) {
    return false;
  }

  if (xTaskCreatePinnedToCore(
          lvglTask,
          "lvgl",
          kTaskStackSize,
          nullptr,
          kTaskPriority,
          &g_lvgl_task_handle,
          kTaskCore) != pdPASS) {
    return false;
  }

  return true;
}


void lvgl_port_panel_restart(void) {
  if (g_panel != nullptr) {
    esp_lcd_rgb_panel_restart(g_panel);
  }
}

void lvgl_port_watch(void) { g_watch = true; }

// After a flash write (NvsStore, from any task): the write stalls PSRAM access and can leave the RGB panel shifted.
extern "C" void nvs_store_after_write(void) { lvgl_port_panel_restart(); }

bool lvgl_port_lock(int timeout_ms) {
  if (g_lvgl_mux == nullptr) return false;
  const TickType_t ticks = (timeout_ms < 0) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
  return xSemaphoreTakeRecursive(g_lvgl_mux, ticks) == pdTRUE;
}

bool lvgl_port_unlock(void) {
  if (g_lvgl_mux == nullptr) return false;
  xSemaphoreGiveRecursive(g_lvgl_mux);
  return true;
}

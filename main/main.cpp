// ====================================================================================================================
// CaseoDashboard - sailing dashboard for the boat Caséo
//
// Waveshare ESP32-S3-Touch-LCD-7B (1024 x 600), NMEA2000 node, B&G Network on the RS485 port.
// UI built from native LVGL 9 widgets (ui/ui_core.cpp, ui/ui_page_*.cpp): wind dial, autopilot, tides, trip
// statistics, settings; three themes (dark, sun, red night).
// Console on the UART USB-C port (115200 baud): the native USB pins are used by the CAN bus.
// Settings are kept in the "Units_Space" NVS namespace, the last trip in "Trip", the B&G line settings in "BgNet",
// the anchor watch in "Anchor", the WiFi and alert keys in "Net".
// ====================================================================================================================

#include <stdio.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_task_wdt.h"
#include "nvs_flash.h"

#include <lvgl.h>
#include "lcd7b_board.h"
#include "lvgl_port.h"
#include "sys_time.h"
#include "ui.h"

// Waveshare ESP32-S3-Touch-LCD-7B: CAN transceiver on GPIO19 (RX) / GPIO20 (TX), shared with the native USB port.
#define ESP32_CAN_RX_PIN GPIO_NUM_19  // keep in sync with Lcd7bBoard::kCanRx/kCanTx
#define ESP32_CAN_TX_PIN GPIO_NUM_20
#include <NMEA2000_esp32_twai.h>
#include <NMEA2000.h>
#include "n2k_data.h"
#include "n2k_time.h"

// Console debug traces for the CAN bus: 1 = on, 0 = off.
#define N2K_DEBUG_TRACES 0
#include "n2k_debug.h"

// B&G Network on the RS485 port: always listened to (top-bar LED); frames printed on the console with ms timestamps
// when BGNET_DEBUG_TRACES is 1.
// On until the bus is validated aboard; the traces go through a ring buffer (sys/trace_log), never blocking the bus
// task.
#define BGNET_DEBUG_TRACES 1
#include "bgnet.h"
#include "n2k_extra.h"
#include "n2k_stats.h"
#include "bus_bridge.h"
#include "trace_log.h"
#include "net_link.h"
#include "gnss.h"

namespace {

const char *const kTag = "main";

NMEA2000_esp32_twai &g_n2k_twai = *(new NMEA2000_esp32_twai());
tNMEA2000 &g_n2k = g_n2k_twai;

void initNvs() {
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    nvs_flash_init();
  }
}

void start() {
  BgNet_KeepTransceiverReceiving();  // first: GPIO16 high, the RS485 transceiver must never drive the bus
  const bool board_prepared = Lcd7bBoard::StartupPrepare();  // I2C, IO expander, LCD reset, EXIO5 -> CAN
  initNvs();
  if (!board_prepared) ESP_LOGE(kTag, "IO expander init failed");
  if (!Lcd7bBoard::Begin()) ESP_LOGE(kTag, "LCD-7B board init failed");
  if (!lvgl_port_init()) {
    ESP_LOGE(kTag, "LVGL / display / touch init failed");
    for (;;) delayMs(1000);
  }

  // malloc() under 4 KB goes to internal RAM (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL), and LVGL allocates all its
  // objects, styles and label texts with malloc(): the UI pages would fill the internal RAM. From here on, plain
  // malloc() goes to PSRAM first. Unaffected: task stacks, FreeRTOS objects, DMA / driver buffers (explicit
  // internal capabilities).
  heap_caps_malloc_extmem_enable(32);

  if (!Lcd7bBoard::StartBeeperTask(1, 2, 2048)) {  // alarm beeps (needs LCD7B_BUZZER_GPIO, see lcd7b_board.h)
    ESP_LOGE(kTag, "beeper task creation failed");
  }

  Net_Init();  // WiFi off until the anchor watch needs it (before Ui_Init: the watch may be restored armed)

  lvgl_port_lock(-1);
  Ui_Init();
  lvgl_port_unlock();
  lvgl_port_watch();

  // NMEA2000 node (talker + listener).
  g_n2k.SetN2kCANReceiveFrameBufSize(200);
  g_n2k.SetN2kCANMsgBufSize(32);
  g_n2k.SetProductInformation("00000001", 100, "CaseoDashboard", "0.4.0", "0.4.0");
  g_n2k.SetDeviceInformation(1, 130, 120, 2046);
  g_n2k.SetMode(tNMEA2000::N2km_ListenAndNode, 51);
  N2K::attach(g_n2k);
  N2K::setTimeoutMs(2000);
  N2K::setUseCalculatedTrueWind(true);
  N2kTime_Attach(g_n2k);
  N2kExtra_Attach(g_n2k);       // bus LED, sea temperature
  N2kStats_Attach(g_n2k_twai);  // debug page: controller state, devices, PGN counters
  Bridge_Attach(g_n2k);         // B&G Network <-> NMEA2000 bridge (both directions off until enabled on the debug pages)

  Lcd7bBoard::ReleaseUsbPadsForCan();  // GPIO19/20 default to the internal USB PHY
  if (Lcd7bBoard::EnsureCanRouting() < 0) {
    ESP_LOGE(kTag, "CAN routing failed: USB/CAN switch (EXIO5) not on CAN");
  }
  traceStart();  // bus traces: written to the console by a low-priority task
#if N2K_DEBUG_TRACES
  N2kDebug_Attach(g_n2k_twai);
#endif
  g_n2k.Open();
#if N2K_DEBUG_TRACES
  N2kDebug_AfterOpen();
#endif

  BgNet_Begin(BGNET_DEBUG_TRACES);
  Gnss_Begin();  // LC76G on the I2C bus, if connected (after N2kTime_Attach: it sets the clock too)
  ESP_LOGI(kTag, "ready (internal RAM free %u, largest block %u; PSRAM free %u)",
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

// Bus task, core 1 (LVGL runs on core 0): start-up, then NMEA2000 decoding and B&G Network reception every ms.
void busTask(void *) {
  start();
  esp_task_wdt_add(nullptr);  // stuck for 10 s: restart (sdkconfig.defaults)
  for (;;) {
    esp_task_wdt_reset();
    N2K::process(g_n2k);
    N2kStats_Loop();
    Bridge_Loop();
    BgNet_Loop();
#if N2K_DEBUG_TRACES
    N2kDebug_Loop(g_n2k);
#endif
    delayMs(1);
  }
}

}  // namespace

extern "C" void app_main(void) {
  // Task priorities, core 1: nav 6 > bus 5 > LVGL render threads 3 (either core) > GNSS 2, beeper 2 > net 1.
  // Core 0: LVGL 10. The bus task polls every ms and must not wait for a screen redraw.
  xTaskCreatePinnedToCore(busTask, "bus", 8192, nullptr, 5, nullptr, 1);
}

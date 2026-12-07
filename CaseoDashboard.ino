// ====================================================================================================================
// CaseoDashboard - sailing dashboard for the boat Caséo
//
// Waveshare ESP32-S3-Touch-LCD-7B (1024 x 600), NMEA2000 node, B&G Network on the RS485 port.
// UI built from native LVGL 9 widgets (src/ui_widgets.cpp, src/ui_page_*.cpp): wind dial, tides, trip statistics, settings; three themes (dark, sun, red night). Nothing to upload to FFat.
//
// Arduino IDE: board "ESP32S3 Dev Module", PSRAM "OPI PSRAM", Flash 16MB, USB CDC On Boot "Disabled"
// (Serial goes out on the UART USB-C port, the native USB pins are used by the CAN bus).
// Settings are kept in the "Units_Space" flash namespace, the last trip in "Trip".
// ====================================================================================================================

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <lvgl.h>
#include "src/lvgl_arduino_lcd7b.h"
#include "src/lcd7b_board.h"
#include "src/ui_widgets.h"

// Waveshare ESP32-S3-Touch-LCD-7B: CAN transceiver on GPIO19 (RX) / GPIO20 (TX), shared with the native USB port.
#define ESP32_CAN_RX_PIN GPIO_NUM_19  // keep in sync with Lcd7bBoard::kCanRx/kCanTx
#define ESP32_CAN_TX_PIN GPIO_NUM_20
#include <NMEA2000_esp32_twai.h>
#include <NMEA2000.h>
NMEA2000_esp32_twai &NMEA2000Twai = *(new NMEA2000_esp32_twai());
tNMEA2000 &NMEA2000 = NMEA2000Twai;
#include "src/n2k_data.h"
#include "src/n2k_time.h"

// Serial debug traces for the CAN bus: 1 = on, 0 = off.
#define N2K_DEBUG_TRACES 0
#include "src/n2k_debug.h"

// B&G Network on the RS485 port: always listened to (top-bar LED); frames printed on Serial with ms timestamps when
// BGNET_DEBUG_TRACES is 1.
#define BGNET_DEBUG_TRACES 1
#include "src/bgnet.h"
#include "src/n2k_extra.h"
#include "src/n2k_stats.h"

void setup() {
  BgNet_KeepTransceiverReceiving();  // first: GPIO16 high, the RS485 transceiver must never drive the bus
  const bool board_prepared = Lcd7bBoard::StartupPrepare();  // IO expander, LCD reset, EXIO5 -> CAN
  Serial.begin(115200);
  vTaskDelay(pdMS_TO_TICKS(100));
  if (!board_prepared) {
    Serial.println("[BOOT] IO expander init FAILED");
  }
  if (!Lcd7bBoard::Begin()) {
    Serial.println("[BOOT] LCD-7B board init failed");
  }
  if (!lvgl_port_init()) {
    Serial.println("[BOOT] LVGL/display/touch init failed");
    while (true) delay(1000);
  }

  // The core sends every malloc() under 4 KB (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL) to internal RAM, and LVGL
  // allocates all its objects, styles and label texts with malloc(): the UI pages filled the internal RAM, and the
  // first gettimeofday() then aborted (no RAM left for its lock). From here on, plain malloc() goes to PSRAM first.
  // Unaffected: task stacks, FreeRTOS objects, DMA / driver buffers (explicit internal capabilities).
  heap_caps_malloc_extmem_enable(32);

  if (!Lcd7bBoard::StartBeeperTask(1, 1, 2048)) {  // alarm beeps (needs LCD7B_BUZZER_GPIO, see lcd7b_board.h)
    Serial.println("[BOOT] beeper task creation failed");
  }

  lvgl_port_lock(-1);
  UiWidgets_Init();
  lvgl_port_unlock();

  // NMEA2000 node (talker + listener).
  NMEA2000.SetN2kCANReceiveFrameBufSize(200);
  NMEA2000.SetN2kCANMsgBufSize(32);
  NMEA2000.SetProductInformation("00000001", 100, "CaseoDashboard", "0.4.0", "0.4.0");
  NMEA2000.SetDeviceInformation(1, 130, 120, 2046);
  NMEA2000.SetMode(tNMEA2000::N2km_ListenAndNode, 51);
  N2K::attach(NMEA2000);
  N2K::setTimeoutMs(2000);
  N2K::setUseCalculatedTrueWind(true);
  N2kTime_Attach(NMEA2000);
  N2kExtra_Attach(NMEA2000);  // bus LED, sea temperature
  N2kStats_Attach(NMEA2000Twai);  // debug page: controller state, devices, PGN counters

  Lcd7bBoard::ReleaseUsbPadsForCan();  // GPIO19/20 default to the internal USB PHY
  if (Lcd7bBoard::EnsureCanRouting() < 0) {
    Serial.println("[BOOT] CAN routing FAILED: USB/CAN switch (EXIO5) not on CAN");
  }
#if N2K_DEBUG_TRACES
  N2kDebug_Attach(NMEA2000Twai);
#endif
  NMEA2000.Open();
#if N2K_DEBUG_TRACES
  N2kDebug_AfterOpen();
#endif

  BgNet_Begin(BGNET_DEBUG_TRACES);
  Serial.printf("CaseoDashboard ready (internal RAM free %u, largest block %u; PSRAM free %u)\n",
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
                (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

void loop() {
  N2K::process(NMEA2000);  // NMEA2000 decoding, on core 1 (LVGL runs on core 0)
  N2kStats_Loop();
  BgNet_Loop();
#if N2K_DEBUG_TRACES
  N2kDebug_Loop(NMEA2000);
#endif
  delay(1);
}

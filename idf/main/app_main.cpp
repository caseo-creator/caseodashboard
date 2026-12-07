// ESP-IDF entry point: same start-up as the Arduino core (NVS ready, then setup() and loop() in "loopTask",
// 8 KB stack, priority 1, core 1), so the sketch behaves the same in both builds.

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

void setup();
void loop();

namespace {

void loopTask(void *) {
  setup();
  for (;;) {
    loop();
  }
}

}  // namespace

extern "C" void app_main(void) {
  esp_err_t err = nvs_flash_init();  // Preferences
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    nvs_flash_erase();
    nvs_flash_init();
  }
  xTaskCreatePinnedToCore(loopTask, "loopTask", 8192, nullptr, 1, nullptr, 1);
}

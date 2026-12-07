# Minimal Arduino API over the ESP-IDF drivers: only what CaseoDashboard uses. To be shrunk step by step as the
# sources move to the native APIs.
idf_component_register(SRCS "src/arduino_compat.cpp" "src/HardwareSerial.cpp" "src/Wire.cpp" "src/Preferences.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES esp_timer esp_driver_gpio esp_driver_uart esp_driver_i2c nvs_flash freertos esp_rom)

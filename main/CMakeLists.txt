# Application. Sources grouped by area (sys/: time and flash storage helpers); headers are included by file name.
set(dirs "." "board" "bus" "nav" "sys" "ui")
idf_component_register(SRC_DIRS ${dirs}
                       INCLUDE_DIRS ${dirs}
                       REQUIRES lvgl nmea2000 nmea2000_twai
                                esp_lcd esp_driver_gpio esp_driver_uart esp_driver_i2c esp_timer nvs_flash)

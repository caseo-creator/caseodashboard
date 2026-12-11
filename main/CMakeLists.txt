# Application. Sources grouped by area (sys/: time and flash storage helpers, net/: WiFi and phone alerts); headers are included by file name.
set(dirs "." "board" "bus" "nav" "net" "sys" "ui")
idf_component_register(SRC_DIRS ${dirs}
                       INCLUDE_DIRS ${dirs}
                       REQUIRES lvgl nmea2000 nmea2000_twai
                                esp_lcd esp_driver_gpio esp_driver_uart esp_driver_i2c esp_timer nvs_flash
                                esp_wifi esp_netif esp_event esp_http_client esp_http_server mbedtls)

# LVGL calls the custom allocator in board/lv_mem_psram.c (LV_STDLIB_CUSTOM): force
# its object into the link, since liblvgl is scanned before libmain.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-u lv_mem_init")

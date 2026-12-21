# NMEA2000 CAN driver on the ESP32 TWAI controller (Sergei Podshivalov, MIT), github.com/sergei/NMEA2000_esp32_twai.
idf_component_register(SRCS "NMEA2000_esp32_twai.cpp"
                       INCLUDE_DIRS "."
                       REQUIRES nmea2000 driver esp_driver_gpio esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)

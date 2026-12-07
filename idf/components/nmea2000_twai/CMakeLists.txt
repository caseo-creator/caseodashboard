# NMEA2000 CAN driver on the ESP32 TWAI controller, from the Arduino libraries folder (see ../../CMakeLists.txt).
set(lib "$ENV{ARDUINO_LIBS_DIR}/NMEA2000_esp32_twai-master")
idf_component_register(SRCS "${lib}/NMEA2000_esp32_twai.cpp"
                       INCLUDE_DIRS "${lib}"
                       REQUIRES nmea2000 driver esp_driver_gpio)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)

# CaseoDashboard - ESP-IDF build (experimental port of the Arduino sketch)
#
# Same sources as the Arduino IDE build (../CaseoDashboard.ino, ../src): nothing is copied. The few Arduino APIs they
# use (Serial, Serial1, Wire, Preferences, millis, pinMode...) come from components/arduino_compat, a thin layer over
# the ESP-IDF drivers (uart, i2c_master, nvs, gpio, esp_timer).
#
# LVGL, NMEA2000 and NMEA2000_esp32_twai are taken from the Arduino libraries folder, so both builds use the same
# versions. Default: ~/Arduino/libraries; override with the ARDUINO_LIBS_DIR environment variable.
cmake_minimum_required(VERSION 3.16)

if(DEFINED ENV{ARDUINO_LIBS_DIR})
  set(ARDUINO_LIBS_DIR "$ENV{ARDUINO_LIBS_DIR}")
else()
  set(ARDUINO_LIBS_DIR "$ENV{HOME}/Arduino/libraries")
endif()
foreach(lib lvgl NMEA2000 NMEA2000_esp32_twai-master)
  if(NOT EXISTS "${ARDUINO_LIBS_DIR}/${lib}")
    message(FATAL_ERROR "Arduino library '${lib}' not found in ${ARDUINO_LIBS_DIR} (set ARDUINO_LIBS_DIR)")
  endif()
endforeach()
# Read by the wrapper components (their CMakeLists also run in a separate CMake process: environment, not variable).
set(ENV{ARDUINO_LIBS_DIR} "${ARDUINO_LIBS_DIR}")

set(EXTRA_COMPONENT_DIRS "${ARDUINO_LIBS_DIR}/lvgl")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# LVGL configuration: the repository's extras/lv_conf.h (CONFIG_LV_CONF_SKIP=n in sdkconfig.defaults).
idf_build_set_property(COMPILE_DEFINITIONS "LV_CONF_PATH=\"${CMAKE_CURRENT_LIST_DIR}/../extras/lv_conf.h\"" APPEND)

# #warning lines (deprecated options in lv_conf.h, legacy TWAI driver used by NMEA2000_esp32_twai) stay warnings.
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=cpp" APPEND)

project(CaseoDashboard)

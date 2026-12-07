# CaseoDashboard - ESP-IDF project (Waveshare ESP32-S3-Touch-LCD-7B)
#
#   main/        application: board/ (drivers), bus/ (NMEA2000, B&G Network), nav/ (tides, trip), ui/ (LVGL pages)
#   components/  NMEA2000 library (git submodule) and its ESP32 TWAI driver
#   LVGL comes from the ESP component registry (main/idf_component.yml), configured by main/lv_conf.h.
cmake_minimum_required(VERSION 3.16)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# LVGL configuration file (CONFIG_LV_CONF_SKIP=n in sdkconfig.defaults).
idf_build_set_property(COMPILE_DEFINITIONS "LV_CONF_PATH=\"${CMAKE_CURRENT_LIST_DIR}/main/lv_conf.h\"" APPEND)

# #warning lines (legacy TWAI driver used by NMEA2000_esp32_twai) stay warnings.
idf_build_set_property(COMPILE_OPTIONS "-Wno-error=cpp" APPEND)

project(CaseoDashboard)

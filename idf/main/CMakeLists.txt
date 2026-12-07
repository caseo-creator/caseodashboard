# Application: the Arduino sketch and its src/ folder, compiled as they are (sketch.cpp includes the .ino).
set(root "${CMAKE_CURRENT_LIST_DIR}/../..")
# CONFIGURE_DEPENDS: a new file in src/ is picked up without "idf.py reconfigure" (not allowed in the requirements
# pass, which runs in CMake script mode).
if(CMAKE_SCRIPT_MODE_FILE)
  file(GLOB app_srcs "${root}/src/*.cpp" "${root}/src/*.c")
else()
  file(GLOB app_srcs CONFIGURE_DEPENDS "${root}/src/*.cpp" "${root}/src/*.c")
endif()
idf_component_register(SRCS "app_main.cpp" "sketch.cpp" ${app_srcs}
                       INCLUDE_DIRS "${root}/src"
                       REQUIRES arduino_compat lvgl nmea2000 nmea2000_twai
                                esp_lcd esp_driver_gpio esp_driver_uart driver hal soc esp_timer nvs_flash)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)

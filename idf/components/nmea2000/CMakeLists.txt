# NMEA2000 library (Timo Lappalainen), sources from the Arduino libraries folder (see ../../CMakeLists.txt).
set(lib "$ENV{ARDUINO_LIBS_DIR}/NMEA2000/src")
file(GLOB srcs "${lib}/*.cpp")
idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "${lib}"
                       REQUIRES esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)

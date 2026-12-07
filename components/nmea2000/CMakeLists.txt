# NMEA2000 library (Timo Lappalainen, MIT): git submodule NMEA2000/, pinned to version 4.24.1.
file(GLOB srcs "${CMAKE_CURRENT_LIST_DIR}/NMEA2000/src/*.cpp")
idf_component_register(SRCS ${srcs}
                       INCLUDE_DIRS "NMEA2000/src"
                       REQUIRES esp_timer)
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-error)

# CaseoDashboard - ESP-IDF build (experimental)

ESP-IDF port of the Arduino sketch, built from the **same sources**: `main/sketch.cpp` includes
`../CaseoDashboard.ino`, `main/CMakeLists.txt` compiles `../src`. Nothing is copied, both builds stay in step.

Tested with **ESP-IDF v6.1.1** (installed with the ESP-IDF Installation Manager, EIM).

## Build and flash

```bash
source ~/.espressif/tools/activate_idf_v6.1.1.sh
cd idf
idf.py set-target esp32s3   # first time only
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

The Arduino IDE serial monitor must be closed while flashing.

## How it is put together

- `components/arduino_compat`: the few Arduino APIs the sources use, written over the ESP-IDF drivers:
  `Serial` (console, stdout), `Serial1` (UART driver, `onReceiveError()` from a UART event task), `Wire`
  (`i2c_master`, `endTransmission(false)` + `requestFrom()` = one write-read transaction), `Preferences` (NVS, same
  value types as the Arduino core, so settings written by one build are read by the other), `millis()`,
  `pinMode()` / `digitalWrite()`. `ARDUINO` is not defined: the NMEA2000 library uses its ESP-IDF code paths.
- `components/nmea2000`, `components/nmea2000_twai`: wrappers around the libraries of the Arduino libraries folder
  (default `~/Arduino/libraries`, or the `ARDUINO_LIBS_DIR` environment variable). LVGL comes from the same folder,
  configured by `../extras/lv_conf.h`.
- `main/app_main.cpp`: starts like the Arduino core (NVS, then `setup()` and `loop()` in `loopTask`, core 1).
- `sdkconfig.defaults`: modelled on the Arduino core 3.3 build (octal PSRAM, 16 MB QIO flash, 1000 Hz tick, console
  on UART0, no USB-Serial-JTAG console since GPIO19/20 carry the CAN bus), compiled for speed (`-O2`).
- `partitions.csv`: the Arduino `app3M_fat9M_16MB` layout, so the NVS data survives switching builds.

## Next steps (native port)

1. Replace `Serial.print*` with `printf` / `ESP_LOGx`, then drop `Serial` from `arduino_compat`.
2. Move `bgnet.cpp` to the UART driver directly (it already programs the UART with `uart_set_*`).
3. Move the IO expander and GT911 drivers to `i2c_master` (and later the `esp_lcd_touch_gt911` component).
4. `Preferences` → NVS calls in `ui_widgets.cpp`, `trip.cpp`, `bgnet.cpp`.
5. NMEA2000: the legacy TWAI driver still exists in ESP-IDF 6.1 (deprecated); a driver on the new `esp_twai` API
   will be needed later.

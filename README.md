# CaseoDashboard

Sailing dashboard for a 7" ESP32-S3 touch screen, connected to the boat's **NMEA2000** network (instruments,
GNSS) and listening to a **B&G Network** bus. Built for the sailing boat *Caséo*,
sailing between the Cotentin and the Channel Islands. The interface is in French.

> 🇫🇷 Tableau de bord de voilier sur écran tactile 7" ESP32-S3 : cadran de vent,
> marées (Carteret, St Peter Port, St Helier, Aurigny) calculées hors ligne, statistiques de sortie automatiques,
> thèmes jour / sombre / nuit. Interface en français.

![Wind page](docs/screenshots/wind.png)

## Features

- **Wind page**: 360° apparent wind dial with the apparent (A) and true (T) wind angle markers, apparent wind speed,
  TWS, sea temperature, STW, SOG, depth, GNSS position, rudder angle (from the pilot's rudder sensor on the B&G
  Network, NMEA2000 PGN 127245 otherwise).
- **Autopilot page**: mode of the B&G pilot computer (standby / auto, compass / vane / nav, engaging, course change),
  alarm, heading, locked heading and off-course, BTW / XTE / DTW of the active route, rudder angle. The controls
  (standby, auto, -10 -1 +1 +10, steering mode) are shown but disabled: the command frames are not decoded yet
  (the `[BG CMD]` serial traces show the raw bytes received before each acknowledgement of the pilot). The decoded
  B&G Network channels are listed in `src/bgnet.h`.
- **Tides**: next high and low waters and current height for Carteret, St Peter Port, St Helier and Alderney (Braye),
  computed on the ESP32 by harmonic synthesis (no network needed), with a time shift common to all the ports.
- **Trip statistics**: a trip starts automatically when the boat moves 100 m away and ends after 5 minutes within a
  30 m circle; departure, duration, distance, average / max SOG and STW, average / max TWS. The last trip is kept in
  flash.
- **Top bar**: page arrows, local time (France, CET / CEST) set from the bus (PGN 126992, 129029, 129033, or as a last resort
  129793 from the AIS base stations; the source is shown on the NMEA2000 debug page), NMEA2000 (N2) and
  B&G Network (BG) link badges (green: receiving, grey: no traffic, blinking red: error), theme button.
- **Themes**: dark, sun (light) and red night mode; backlight setting.
- **Demo mode** (Settings, off at start-up): simulated data, to try the interface without a boat.
- **Bus debug pages** (Settings → Diagnostic des bus):
  - **NMEA2000**: CAN controller state, this node's address, TEC / REC, frame, message, bus error and lost frame
    counters, the devices on the bus (address, model from the product information) and the PGNs received, with
    their counters;
  - **B&G Network**: baud rate, parity, stop bits and RX / TX polarity changed live (saved in flash), frame, byte
    and error counters, the decoded pilot state, and the lists of the source addresses, message types and data
    channels seen on the bus with their counters and last values.
- B&G Network frames can be printed on the serial console with millisecond timestamps (`BGNET_DEBUG_TRACES`).

| Autopilot | Tides | Trip |
|---|---|---|
| ![](docs/screenshots/pilot.png) | ![](docs/screenshots/tides.png) | ![](docs/screenshots/trip.png) |

| Settings | NMEA2000 debug | B&G Network debug |
|---|---|---|
| ![](docs/screenshots/settings.png) | ![](docs/screenshots/n2k.png) | ![](docs/screenshots/bgnet.png) |


The screenshots are rendered on a PC by `tools/host_preview` (same LVGL code, demo mode).

## Hardware

- **Waveshare ESP32-S3-Touch-LCD-7B** (1024 × 600 RGB panel, GT911 touch, CH32V003 IO expander, CAN transceiver,
  RS485 transceiver).
- **NMEA2000**: board CAN H / L to the backbone (M12 A-coded connector: pin 2 NET-S +12 V, pin 3 NET-C 0 V,
  pin 4 NET-H, pin 5 NET-L, pin 1 shield). The CAN lines share GPIO19/20 with the native USB port: the firmware routes
  them to CAN with the USB/CAN switch (IO expander EXIO5).
- **B&G Network** (optional, listen only): RS485 A1 / B1 terminals, 11000 baud 8O2 by default (Network Quad / Wind;
  28800 for H2000 / H3000: set it on the debug page, or change `BGNET_BAUD` in `src/bgnet.h`).
  Transmit stage (not used yet) on GPIO6: non-inverting LM393 open-collector comparator, so TX polarity "Normale"
  by default; set `BGNET_TX_INVERTED` to 1 in `src/bgnet.h` for a transistor stage driven directly by GPIO6.
- Optional buzzer for the alarms: set `LCD7B_BUZZER_GPIO` in `src/lcd7b_board.h`.

## ESP-IDF build (experimental)

`idf/` builds the same sources with ESP-IDF v6.1 (thin Arduino compatibility layer over the ESP-IDF drivers), see
[`idf/README.md`](idf/README.md).

## Building

1. **Arduino IDE 2** (or arduino-cli) with the **esp32 by Espressif** board package, version 3.3.x.
2. Libraries (Library Manager or GitHub):
   - [lvgl](https://lvgl.io) 9.6.0;
   - [NMEA2000](https://github.com/ttlappalainen/NMEA2000) 4.24.1 (Timo Lappalainen);
   - [NMEA2000_esp32_twai](https://github.com/sergei/NMEA2000_esp32_twai) (Sergei Podshivalov).
3. Copy [`extras/lv_conf.h`](extras/lv_conf.h) to your Arduino `libraries` folder (next to the `lvgl` folder): it
   enables the Montserrat 26 / 36 / 48 fonts and `LV_USE_SNAPSHOT` needed by the dashboard.
4. Open `CaseoDashboard.ino`, board **ESP32S3 Dev Module**, PSRAM **OPI PSRAM**, Flash Size **16MB**,
   Partition Scheme **16M Flash (3MB APP/9.9MB FATFS)**, USB CDC On Boot **Disabled** (the console goes out on the
   UART USB-C port; the native USB pins are used by the CAN bus).

### Layout

- `CaseoDashboard.ino`: setup and main loop (the Arduino IDE needs the sketch at the top level).
- `src/`: all the sources, compiled by the Arduino IDE with the sketch.
  - `ui_widgets.cpp`, `ui_page_*.cpp`: LVGL interface (top bar, pages, themes, demo data);
  - `n2k_stats.*`, `n2k_pgn_names.cpp`, `ui_page_n2k.cpp`: NMEA2000 debug page; `ui_debug_widgets.cpp`: shared parts
    of the debug pages;
  - `n2k_data.*`: standard NMEA2000 PGNs decoded into smoothed values with timeouts, true wind computed from the
    apparent wind and the boat speed; `n2k_extra.*`, `n2k_time.*`: link state, sea temperature, clock;
  - `bgnet*`: B&G Network listener, line settings and statistics (`ui_page_bgnet.cpp`: debug page); `tides*`: tide predictions; `trip.*`: trip statistics;
  - `lcd7b_board.*`, `lvgl_arduino_lcd7b.*`, `gt911_touch.*`: board, display and touch drivers.
- `tools/`: font and tide data generators, PC preview; `extras/lv_conf.h`; `docs/screenshots/`.

### PC preview

```bash
tools/host_preview/build.sh
```

Builds the interface with LVGL on Linux (gcc, g++, python3-pil) and writes one PNG per page to
`tools/host_preview/out/`.

## Tide predictions

- St Helier and Saint-Malo: harmonic constants from **TICON-3** (see below), 33 constituents, nodal corrections.
- Carteret, St Peter Port and Alderney: secondary-port time and height differences on Saint-Malo, as published in
  the SHOM tide tables.
- Heights above chart datum, times in French local time (one hour ahead of the islands' local time).
- `tools/gen_c.py` regenerates `src/tides_data.h` from `TICON_3.txt`; `tools/tide.py` is the Python reference used to
  check the firmware predictions.

**These predictions are indicative and do not replace the official tide tables.**

## Fonts

- Montserrat (built into LVGL), completed with the French accented characters generated by `tools/gen_fonts.py`.
- Big values: Montserrat ExtraBold 90 px generated by `tools/gen_big_font.py`.

## Licence

The CaseoDashboard code is released under the [MIT licence](LICENSE). Third-party code, data and fonts keep their
own licences, listed in [NOTICE.md](NOTICE.md).

**Not for navigation**: this is a hobby project, use it at your own risk and always keep the boat's approved
instruments and official publications.

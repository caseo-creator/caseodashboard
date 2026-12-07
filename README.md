# CaseoDashboard

Sailing dashboard for a 7" ESP32-S3 touch screen, connected to the boat's **NMEA2000** network (instruments,
GNSS) and to a **B&G Network** bus (pilot computer) through a small interface board. Built for the sailing boat *Caséo*,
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
  (the `[BG CMD]` console traces show the raw bytes received before each acknowledgement of the pilot). The decoded
  B&G Network channels are listed in `main/bus/bgnet.h`.
- **Tides**: next high and low waters and current height for Carteret, St Peter Port, St Helier and Alderney (Braye),
  computed on the ESP32 by harmonic synthesis (no network needed), with a time shift common to all the ports.
- **Trip statistics**: a trip starts automatically when the boat moves 100 m away and ends after 5 minutes within a
  30 m circle; departure, duration, distance, average / max SOG and STW, average / max TWS. The last trip is kept in
  flash.
- **Top bar**: page arrows, title (tap: wind page, double tap: settings), local time (France, CET / CEST) set from the bus (PGN 126992, 129029, 129033, or as a last resort
  129793 from the AIS base stations; the source is shown on the NMEA2000 debug page), NMEA2000 (N2) and
  B&G Network (BG) link badges (green: receiving, grey: no traffic, blinking red: error), theme button.
- **Themes**: dark, sun (light) and red night mode; backlight setting.
- **Demo mode** (Settings, kept in flash): simulated data, to try the interface without a boat.
- **Bus debug pages** (Settings → Diagnostic des bus):
  - **NMEA2000**: CAN controller state, this node's address, TEC / REC, frame, message, bus error and lost frame
    counters, the devices on the bus (address, model from the product information) and the PGNs received, with
    their counters; switch of the B&G Network → NMEA2000 transmission, with the state of each PGN sent;
  - **B&G Network**: baud rate, parity, stop bits and RX / TX polarity changed live (saved in flash), frame, byte
    and error counters, the decoded pilot state, and the lists of the source addresses, message types and data
    channels seen on the bus with their counters and last values; switch of the wind transmission, with the frames
    sent and the collisions.
- **Bus bridge (experimental, off at every start-up)**:
  - B&G Network → NMEA2000: rudder angle (PGN 127245), pilot mode and locked heading (127237), pilot compass heading
    (127250), data the ACP2 does not give on its NMEA0183 output. A PGN already sent by another device is not sent.
  - NMEA2000 → B&G Network: AWA, AWS, TWA, TWS and TWD (magnetic) sent as the wind processor (address 0x05) every
    500 ms, when the bus is idle; every frame is read back to detect collisions, and the transmission stops if
    another wind processor is heard. Encoding from the captured frames of
    [pyfastnet](https://github.com/ghotihook/pyfastnet).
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
- **B&G Network** (optional): through the interface board below, on the RS485 A1 / B1 terminals of the display
  board. 11000 baud 8O2 by default (Network Quad / Wind; 28800 for H2000 / H3000: set it on the debug page, or
  change `BGNET_BAUD` in `main/bus/bgnet.h`). Transmission (wind only, see the bus bridge) on GPIO6, through the
  non-inverting stage of the interface board: TX polarity "Normale" by default; set `BGNET_TX_INVERTED` to 1 in
  `main/bus/bgnet.h` for a transistor stage driven directly by GPIO6.

### Interface board (CaseoDashExtension)

![Interface board](hardware/Carte%20interfaces%20bg%20Nmea%20Can%20RS485.png)

A small board between the boat's two networks and the display board, so that the display only sees signals it
understands (CAN, RS485, 3.3 V GPIO) and is powered from the boat's 12 V. EasyEDA Pro project:
`hardware/ProPrj_CaseoDashExtension_2026-12-07.epro`.

```
  boat side                         interface board                          display board (7B)

  NMEA2000 ── M12 ── NET-H / NET-L ─────────────────────────────────────────► CAN H / CAN L
                     NET-S / NET-C ──┐
                                     ├─ diodes ─ jumpers ─ fuse ─ 7805 ──────► +5 V / GND
  B&G Network ────── +12 V / GND ────┘
     3-way           NET ◄─────────► LM393  comparator 1 (reception) ───────► RS485 A1 / B1
     terminal                               comparator 2 (transmission) ◄─── GPIO6
                                            references ◄─────────────────── +3V3
```

- **NMEA2000**: M12 A-coded panel connector (pin 1 shield, 2 NET-S +12 V, 3 NET-C 0 V, 4 NET-H, 5 NET-L). CAN H and
  CAN L go straight to the terminal block and to the CAN terminals of the display board (its transceiver does the
  rest).
- **B&G Network**: single-wire open-collector bus (the NET line is pulled up by the network, devices pull it low), 3-way terminal
  NET / +12 V / GND. The two comparators of an LM393 (U1, powered from 5 V) adapt it:
  - **reception**: comparator 1 compares the NET line (R7 22 kΩ input, C2 100 pF filter) with a fixed threshold of
    about 2.6 V taken from the network's own 12 V (R1 4.7 kΩ / R3 1.3 kΩ), with hysteresis (R8 220 kΩ). Its
    open-collector output drives the RS485 A input of the display board, B being held at 3.3 V (R5 10 kΩ): the
    on-board SP3485 then reads the B&G Network like an RS485 line, and is kept receive-only by the firmware (GPIO16
    high), so it never drives anything;
  - **transmission**: comparator 2 compares GPIO6 (pull-up R6 4.7 kΩ to 3.3 V) with a 1.65 V reference
    (R2 / R4 4.7 kΩ): GPIO6 low pulls the NET line low through the open-collector output, GPIO6 high (idle UART)
    releases it. Non-inverting, so the UART is not inverted.
- **Power**: 12 V from the NMEA2000 backbone and / or from the B&G Network, each through a Schottky diode (D2, D3,
  SS34), then a 500 mA resettable fuse (F1), an 18 V TVS diode (D1, SMBJ18A) and a K7805-1000R3 switching regulator
  (U2, 12 V → 5 V, 1 A) that powers the display board through the +5 V / GND terminals. 3.3 V comes back from the
  display board for the GPIO pull-up and the transmission reference.
- **Jumpers** (U5, 2 × 5 pins, silkscreen next to it), one per pair, to choose for each installation:

  | Jumper | Connects |
  |---|---|
  | 12V N2K | NMEA2000 12 V (NET-S, after D2) to the board supply |
  | 12V BG | B&G Network 12 V (after D3) to the board supply |
  | Shielding | M12 shield to the NMEA2000 0 V |
  | GND N2K | NMEA2000 0 V (NET-C) to the board ground |
  | GND BG | B&G Network ground to the board ground (needed for the reception threshold and the transmission) |

- **Terminal block** to the display board: +5 V, GND, A, B, +3V3, GPIO, CAN H, CAN L.

## First tests

First validation on board (December 2026), with the B&G ACP2 pilot computer and the NMEA2000 backbone:

| Test | Result |
|---|---|
| NMEA2000 reception: devices and PGNs listed on the debug page, values on the pages | ✅ works |
| B&G Network reception from the ACP2 pilot computer (address 0x12): heading, locked heading, status / steering mode, rudder angle, alarms | ✅ works (11000 baud 8O2) |
| B&G Network reception of the Network PILOT controller (address 0x51) | ❌ not decoded: its frames arrive with parity errors; only the pilot's acknowledgements (command 0xFD) are seen, so the pilot commands stay disabled |
| NMEA2000 transmission (bridge: rudder, pilot, heading) | not tested yet |
| B&G Network transmission (wind) | not tested yet |

The transmissions are off at every start-up and are switched on from the debug pages: the NMEA2000 page shows the
state of each PGN sent and the transmission errors, the B&G Network page the frames sent and the collisions
(frames not read back intact).

## Building

ESP-IDF **v6.1** (installed with the EIM installer, or by hand), target ESP32-S3.

```bash
git clone --recurse-submodules git@github.com:caseo-creator/caseodashboard.git
cd caseodashboard
idf.py set-target esp32s3
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

- `git submodule update --init` fetches the NMEA2000 library in a clone made without `--recurse-submodules`.
- LVGL 9.6 is fetched from the ESP component registry by the first build (`managed_components/`, pinned by
  `dependencies.lock`); its configuration is `main/lv_conf.h`.
- The console (logs, bus traces) is on the **UART** USB-C port at 115200 baud: the native USB pins carry the CAN bus,
  so there is no USB-Serial-JTAG console and no JTAG debugging.
- `sdkconfig.defaults`: PSRAM and flash at 120 MHz (needed by the 30 MHz RGB pixel clock), partition table in
  `partitions.csv` (NVS, two 3 MB app slots, FAT data, core dump).

### Layout

- `main/`: the application.
  - `main.cpp`: start-up and bus task (NMEA2000 decoding and B&G Network reception, core 1; LVGL runs on core 0);
  - `board/`: board support: IO expander, I2C, backlight, CAN routing (`lcd7b_board.*`), RGB display and LVGL port
    (`lvgl_port.*`), GT911 touch (`gt911.*`);
  - `bus/`: `n2k_data.*` standard NMEA2000 PGNs decoded into smoothed values with timeouts, true wind computed from
    the apparent wind and the boat speed; `n2k_extra.*`, `n2k_time.*`: link state, sea temperature, clock;
    `n2k_stats.*`, `n2k_pgn_names.cpp`, `n2k_debug.*`: NMEA2000 diagnostics; `bgnet*`: B&G Network listener, line
    settings, statistics and wind transmission; `bus_bridge.*`: B&G Network ↔ NMEA2000 bridge;
  - `nav/`: tide predictions (`tides*`), trip statistics (`trip.*`);
  - `sys/`: time base (`sys_time.*`) and NVS storage (`nvs_store.*`);
  - `ui/`: LVGL interface: `ui_core.cpp` (styles, themes, top bar, pages, demo data), `ui_page_*.cpp` (one file per
    page), `ui_slide.cpp` (page slides), `ui_debug_widgets.cpp` (shared parts of the debug pages), fonts;
  - `lv_conf.h`: LVGL configuration.
- `components/`: `nmea2000` (NMEA2000 library, git submodule) and `nmea2000_twai` (its ESP32 TWAI CAN driver).
- `tools/`: font and tide data generators, PC preview; `docs/screenshots/`.

### PC preview

```bash
tools/host_preview/build.sh
```

Builds the interface on Linux (gcc, g++, python3-pil) with the firmware's LVGL (`managed_components/`, so run
`idf.py build` or `idf.py reconfigure` once first) and writes one PNG per page to `tools/host_preview/out/`.

## Tide predictions

- St Helier and Saint-Malo: harmonic constants from **TICON-3** (see below), 33 constituents, nodal corrections.
- Carteret, St Peter Port and Alderney: secondary-port time and height differences on Saint-Malo, as published in
  the SHOM tide tables.
- Heights above chart datum, times in French local time (one hour ahead of the islands' local time).
- `tools/gen_c.py` regenerates `main/nav/tides_data.h` from `TICON_3.txt`; `tools/tide.py` is the Python reference used to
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

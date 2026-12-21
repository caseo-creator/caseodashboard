# CaseoDashboard

🇬🇧 English | 🇫🇷 [Français](README.fr.md)

Sailing dashboard for a 7" ESP32-S3 touch screen, connected to the boat's **NMEA2000** network (instruments,
GNSS) and to a **B&G Network** bus (pilot computer) through a small interface board. Built for the sailing boat *Caséo*,
sailing between the Cotentin and the Channel Islands. The interface is in French.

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
- **Wind trend page**: true wind speed (mean and gusts) and true wind direction over the last 10 min to 2 h, from a
  5 s wind history; direction trend (veering / backing, "adonne" / "refuse" for the current tack).
- **Performance page**: VMG and the polar the boat actually sails, learned from the last 30 minutes (no polar file):
  current VMG, efficiency against the best VMG, VMC to the active waypoint, target TWA and STW.
- **Anchor watch page**: swing circle, track of the last 4 hours, distance, alarm on the screen and on the phone; see
  [Anchor watch and phone alerts](#anchor-watch-and-phone-alerts).
- **Trip statistics**: a trip starts automatically when the boat moves 100 m away and ends after 5 minutes within a
  30 m circle; departure, duration, distance, average / max SOG and STW, average / max TWS. The last trip is kept in
  flash.
- **Top bar**: page arrows, title (tap: wind page, double tap: settings), local time (France, CET / CEST) set from the bus (PGN 126992, 129029, 129033, then the board GNSS receiver if
  fitted, or as a last resort 129793 from the AIS base stations; the source is shown on the NMEA2000 and GNSS debug
  pages), NMEA2000 (N2) and
  B&G Network (BG) link badges (green: receiving, grey: no traffic, blinking red: error), theme button.
- **Themes**: dark, sun (light) and red night mode; backlight setting.
- **Demo mode** (Settings, kept in flash): simulated data, to try the interface without a boat.
- **Bus debug pages** (Settings → Diagnostic des bus; back to the settings with the ◀ Réglages button or by sliding down):
  - **NMEA2000**: CAN controller state, this node's address, TEC / REC, frame, message, bus error and lost frame
    counters, the devices on the bus (address, model from the product information) and the PGNs received, with
    their counters; switch of the B&G Network → NMEA2000 transmission, with the state of each PGN sent;
  - **B&G Network**: baud rate, parity, stop bits and RX / TX polarity changed live (saved in flash), frame, byte
    and error counters, the decoded pilot state, and the lists of the source addresses, message types and data
    channels seen on the bus with their counters and last values; switch of the wind transmission, with the frames
    sent and the transmission errors;
  - **GNSS** (LC76G receiver on the I2C bus, optional): module state, fix (2D / 3D / DGPS), position, altitude,
    SOG / COG, UTC, the sources used for the position and the clock, satellites used / in view per constellation,
    HDOP / PDOP / VDOP, estimated error (GST), sentence and error counters, a sky view of the satellites (colour per
    constellation, filled when used in the fix; a tap switches to the list of the satellites and signals — L1 / L5,
    E1 / E5a, B1I / B2a... — in the same colours, with elevation, azimuth, SNR and use in the fix), and the NMEA sentences received.
- **Board GNSS receiver (optional)**: position, SOG and COG are taken from it when the NMEA2000 bus gives none, and
  the clock when no better bus source is heard.
- **Bus bridge (experimental, off at every start-up)**:
  - B&G Network → NMEA2000: rudder angle (PGN 127245), pilot mode and locked heading (127237), pilot compass heading
    (127250), data the ACP2 does not give on its NMEA0183 output. A PGN already sent by another device is not sent.
  - NMEA2000 → B&G Network: AWA, AWS, TWA, TWS and TWD (magnetic) sent as the wind processor (address 0x05) every
    500 ms, when the bus is idle; every frame is read back: a missing or corrupted read-back counts as a transmission error and turns the header
    B&G indicator to error for 5 s (demo mode included, which sends the simulated wind), and the transmission stops if
    another wind processor is heard. Encoding from the captured frames of
    [pyfastnet](https://github.com/ghotihook/pyfastnet).
- B&G Network frames can be printed on the serial console with millisecond timestamps (`BGNET_DEBUG_TRACES`).

| Autopilot | Tides | Trip |
|---|---|---|
| ![](docs/screenshots/pilot.png) | ![](docs/screenshots/tides.png) | ![](docs/screenshots/trip.png) |

| Wind trend | Performance | Anchor watch |
|---|---|---|
| ![](docs/screenshots/trend.png) | ![](docs/screenshots/perf.png) | ![](docs/screenshots/anchor.png) |

| Settings | NMEA2000 debug | B&G Network debug |
|---|---|---|
| ![](docs/screenshots/settings.png) | ![](docs/screenshots/n2k.png) | ![](docs/screenshots/bgnet.png) |

| GNSS debug |
|---|
| ![](docs/screenshots/gnss.png) |


The screenshots are rendered on a PC by `tools/host_preview` (same LVGL code, demo mode).

## Anchor watch and phone alerts

### On the screen

- **Mouiller ici** arms the watch at the boat position (the anchor position); the swing radius is set with − / +
  (10 to 300 m, 40 m by default).
- The page shows a north-up plan around the anchor: swing circle, track of the last 4 hours (one point every 10 s),
  the boat with its heading, distance and maximum distance to the anchor, depth, and the state of the WiFi link and of
  the phone alerts.
- **Alarm**: the boat stays outside the circle for 10 s (single GPS jumps are ignored), or the position is lost for
  60 s. The anchor page comes up by itself.
- While the watch is armed, an anchor badge shows in the top bar on every page: green, blinking red on alarm. A tap
  opens the anchor page.
- **Acquitter** stops the alarm; it comes back if the boat is still outside 10 minutes later, or leaves the circle
  again after coming back inside.
- **Lever l'ancre** (two taps) disarms the watch.
- The armed state, the anchor position and the radius are kept in flash: the watch survives a restart.

### WiFi

- The board connects as a WiFi station to the boat hotspot (4G router, phone sharing...). Network name and password
  are entered on the screen (Settings → Réseau et alertes, with a scan of the networks around).
- The radio only runs when needed: anchor page or network page shown, or watch armed (on every page, so that an alarm
  can always reach the phone). It is switched off 10 s after leaving these pages, or once the last messages are sent
  (2 min at most).

### Pushover (alarm on the phone)

The alarm is sent through [Pushover](https://pushover.net) (paid app, one-time purchase per platform, 30-day trial).

1. Install the Pushover app on the phone and create an account: the **User key** is shown on pushover.net.
2. On pushover.net, create an application (*Create an Application/API Token*): this gives the **API token**.
3. On the phone, connected to the same network as the board, open `http://<board IP>/` (the address is shown on the
   network page) and paste both keys, then **Envoyer une alerte test**. The board first asks on its screen whether
   to allow this address (see below).

Messages sent:

- **Dragging / GPS lost**: emergency priority, repeated every minute for up to 3 hours until acknowledged in the app
  or on the screen, sound "siren"; distance, radius, TWS, depth, and a map link to the boat position.
- **Watch armed**: low priority, no sound; radius, anchor position and a map link.
- Acknowledging or raising the anchor on the screen cancels the repetitions on the phone.

On an iPhone, allow **Critical Alerts** for Pushover (iOS Settings → Notifications → Pushover, and in the Pushover
app) so that the alarm rings even in silent mode or Do Not Disturb; the critical alert volume is set in the Pushover
app.

### Remote tracking web page

The board serves `http://<board IP>/mouillage`: state of the watch, swing circle and track, distance, maximum
distance, bearing from the anchor, time since armed, depth, TWS / TWD, AWS, SOG, HDG, boat and anchor positions,
each with a map link. It refreshes every 5 s and turns red when the board stops answering.

Every Pushover message ends with two links to this page:

- **réseau local**: `http://<board IP>/mouillage`, for a phone on the boat network;
- **internet**: the public address of the boat's internet link, found before each message with
  [api.ipify.org](https://www.ipify.org) (kept 10 min). The **Adresse publique** field of the settings web page
  replaces it: empty for `http://<public IP>`, `{ip}` is replaced by the public IP (e.g. `http://{ip}:8080`), or a
  fixed address (dynamic DNS name...).

The internet link only works if the boat router forwards that port to the board; it does not work behind a 4G
carrier NAT (the public IP shown by ipify is then not the router's own WAN address). The tracking page has **no
password**: whoever knows the public address can see the boat position.

The alert settings page (`http://<board IP>/`) has no password either, but it only opens to approved addresses: a
request from an unknown address brings up a question on the board screen, over any page, with the address and
whether it comes from the boat network or the internet. **Autoriser** opens the page to that address for 10 minutes
after its last request; **Refuser** blocks it for 2 minutes. The phone page waits and opens by itself once allowed.

<img src="docs/screenshots/anchor_web.png" width="320" alt="Anchor web page">

### healthchecks.io sentinel

A board that loses power or crashes cannot send its own alarm. The optional [healthchecks.io](https://healthchecks.io)
sentinel (free plan) covers this: the board pings a check every minute, and healthchecks.io alerts the phone (e-mail,
Pushover integration...) when the pings stop (power lost, crash, no internet).

1. Create a check: **period 1 minute**, **grace time** 2 to 5 minutes (time before the alert, so that a short WiFi
   drop does not raise it).
2. Copy the **ping URL** (or the check UUID) and a **read-write API key** of the project (*Settings → API Access*,
   32 characters; not the ping key) into the settings web page. Wrong values are refused.

The check is resumed and pinged while the watch is armed, whatever the page shown; it is paused when the anchor is
raised, so the board can then be switched off without a false alert (raise the anchor before switching it off). The
pings also stop when the anchor watch task or the display is stuck
(no progress for 10 s), so a frozen board is reported too.

### Demo mode

In demo mode the watch works on the simulated position; the Pushover messages are sent too, with the title marked
**[DÉMO]**, and the sentinel runs, to try the whole chain. A sentinel alert sent by healthchecks.io is not marked.

### Secrets

The WiFi password and the Pushover and healthchecks.io keys are entered at run time and stored in the board's flash
(NVS) only; the web page never shows them back in full. Nothing is stored in this repository.

## Hardware

- **Waveshare ESP32-S3-Touch-LCD-7B** (1024 × 600 RGB panel, GT911 touch, CH32V003 IO expander, CAN transceiver,
  RS485 transceiver, WiFi for the phone alerts).
- **NMEA2000**: board CAN H / L to the backbone (M12 A-coded connector: pin 2 NET-S +12 V, pin 3 NET-C 0 V,
  pin 4 NET-H, pin 5 NET-L, pin 1 shield). The CAN lines share GPIO19/20 with the native USB port: the firmware routes
  them to CAN with the USB/CAN switch (IO expander EXIO5).
- **B&G Network** (optional): through the interface board below, on the RS485 A1 / B1 terminals of the display
  board. 11000 baud 8O2 by default (Network Quad / Wind; 28800 for H2000 / H3000: set it on the debug page, or
  change `BGNET_BAUD` in `main/bus/bgnet.h`). Transmission (wind only, see the bus bridge) on GPIO6, through the
  non-inverting stage of the interface board: TX polarity "Normale" by default; set `BGNET_TX_INVERTED` to 1 in
  `main/bus/bgnet.h` for a transistor stage driven directly by GPIO6.
- **GNSS** (optional): Quectel LC76G module (Waveshare LC76G GNSS Module) on the board I2C connector (SDA GPIO8,
  SCL GPIO9, shared with the touch panel and the IO expander; 3.3 V). Read at 100 kHz with the Quectel I2C protocol
  (addresses 0x50 / 0x54 / 0x58); detected at start-up and looked for again every 5 s. Each poll (every 200 ms,
  about 25 ms) holds the bus: a touch panel transfer between two steps makes the module drop the request and stop
  filling its output buffer. A failed poll is followed by a one-byte write to 0x50, 0x54 or 0x58 to clear a
  half-done request. The module does not answer at 400 kHz.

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
state of each PGN sent and the transmission errors, the B&G Network page the frames sent and the transmission errors
(frames not read back intact), also shown by the header B&G indicator.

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
- `sdkconfig.defaults`: PSRAM and flash at 120 MHz (needed by the 30 MHz RGB pixel clock), WiFi and lwIP tasks on
  core 1 (LVGL and the display interrupt stay on core 0), partition table in `partitions.csv` (NVS, two 3 MB app
  slots, FAT data, core dump).

### Layout

- `main/`: the application.
  - `main.cpp`: start-up and bus task (NMEA2000 decoding and B&G Network reception);
  - `board/`: board support: IO expander, I2C, backlight, CAN routing (`lcd7b_board.*`), RGB display and LVGL port
    (`lvgl_port.*`), GT911 touch (`gt911.*`), LVGL allocator in PSRAM (`lv_mem_psram.c`);
  - `bus/`: `n2k_data.*` standard NMEA2000 PGNs decoded into smoothed values with timeouts, true wind computed from
    the apparent wind and the boat speed; `n2k_extra.*`, `n2k_time.*`: link state, sea temperature, clock;
    `n2k_stats.*`, `n2k_pgn_names.cpp`, `n2k_debug.*`: NMEA2000 diagnostics; `bgnet*`: B&G Network listener, line
    settings, statistics and wind transmission; `bus_bridge.*`: B&G Network ↔ NMEA2000 bridge; `gnss.*`: LC76G
    receiver on the I2C bus (Quectel I2C protocol, NMEA decoding);
  - `nav/`: instrument data and background watch task (`nav_data.*`: NMEA2000, board GNSS or demo data fused at
    10 Hz), tide predictions (`tides*`), trip statistics (`trip.*`), wind history for the trend and performance
    pages (`wind_history.*`), anchor watch (`anchor.*`);
  - `net/`: WiFi link, Pushover messages, healthchecks.io sentinel and settings web page (`net_link.*`), anchor
    tracking web page (`anchor_web.*`);
  - `sys/`: time base (`sys_time.*`) and NVS storage (`nvs_store.*`);
  - `ui/`: LVGL interface: `ui_core.cpp` (top bar, page navigation, theme switching, refresh), `ui_theme.cpp`
    (palettes, fonts, styles), `ui_settings.cpp` (settings, units), `ui_widgets.cpp` (shared widgets),
    `ui_page_*.cpp` (one file per page), `ui_slide.cpp` (page slides, horizontal and to the debug pages: two frozen page images composed line by line by the display port as the panel is fed, at the panel frame rate), `ui_debug_widgets.cpp` (shared parts of the debug pages), fonts;
  - `lv_conf.h`: LVGL configuration.
- `components/`: `nmea2000` (NMEA2000 library, git submodule) and `nmea2000_twai` (its ESP32 TWAI CAN driver).
- `tools/`: font and tide data generators, PC preview; `docs/screenshots/`.

### Tasks

| Task | Core | Priority | Role |
|---|---|---|---|
| `lvgl` | 0 | 10 | Display: LVGL timers and rendering (plus two LVGL render threads, priority 3, either core) |
| `nav` | 1 | 6 | Every 100 ms: instrument data, anchor watch, trip, wind history, anchor web page |
| `bus` | 1 | 5 | Every ms: NMEA2000 decoding, B&G Network reception, bridge |
| `gnss` | 1 | 2 | LC76G polling on the I2C bus |
| `net` | 1 | 1 | WiFi, Pushover, healthchecks.io, web pages |

- The anchor watch runs in the `nav` task, not in the display task: a busy or stuck display does not stop it.
  The data shared with the display is guarded by one lock (`NavLock`), and the NMEA2000 values by another
  (`N2K::Lock`).
- The `bus`, `nav` and `lvgl` tasks are watched by the task watchdog: stuck for 10 s, the board restarts (the
  anchor watch is restored armed from flash). The healthchecks.io pings need recent signs of life from `nav` and
  from the display.
- One I2C bus is shared by the GT911 touch panel (display task), the LC76G receiver (`gnss` task) and the IO
  expander (backlight, buzzer, CAN routing) behind one lock. The receiver drops a request when other traffic
  comes between its steps, so a GNSS poll holds the bus for its whole length (usually a few tens of ms, more with a backlog); the touch
  panel does not wait for it and keeps its last state meanwhile.
- Internal RAM is short: the draw buffers (48 KB) and the panel bounce buffers (60 KB) share it with WiFi and TLS
  (about 40 KB while a request runs). The network debug page shows the free internal RAM and its lowest value.

### PC preview

```bash
tools/host_preview/build.sh
```

Builds the interface on Linux (gcc, g++, python3-pil) with the firmware's LVGL (`managed_components/`, so run
`idf.py build` or `idf.py reconfigure` once first) and writes one PNG per page to `tools/host_preview/out/`.

## Tide predictions

- St Helier and Saint-Malo: harmonic constants from **TICON-3** (see [NOTICE.md](NOTICE.md)), 33 constituents, nodal corrections.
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

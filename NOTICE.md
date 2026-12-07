# Third-party notices

## Data

- **TICON-3** tidal constants (St Helier and Saint-Malo tide gauges, in `main/nav/tides_data.h`):
  Hart-Davis, M. G., Dettmering, D., Seitz, F. (2022): *TICON-3: Tidal Constants based on GESLA-3 sea-level records
  from globally distributed tide gauges including gauge type information (data)*. PANGAEA,
  https://doi.org/10.1594/PANGAEA.951610. Licence: CC BY 4.0. Derived from the GESLA-3 database
  (Haigh et al. 2022, https://www.gesla.org).
- **Secondary-port differences** for Carteret, St Peter Port and Alderney (in `main/nav/tides.cpp`): from the SHOM tide tables
  (Service hydrographique et océanographique de la Marine), Saint-Malo standard port.

## Fonts

- **Montserrat** (Julieta Ulanovsky and the Montserrat project authors), SIL Open Font License 1.1: glyphs in
  `main/ui/ui_font_fr.c` (Medium, accented characters) and `main/ui/ui_font_big90.c` (ExtraBold 90 px), generated from the font files
  distributed with LVGL.

## Code

- **Board support** (`main/board/`: `lcd7b_board.*`, `gt911.*`, `lvgl_port.*`): written from the Waveshare
  ESP32-S3-Touch-LCD-7B examples, Apache License 2.0, Copyright Waveshare,
  https://github.com/waveshareteam/ESP32-S3-Touch-LCD-7B.
- **NMEA2000_esp32_twai** (`components/nmea2000_twai/`, included unchanged): Sergei Podshivalov, MIT licence (in the
  source header), https://github.com/sergei/NMEA2000_esp32_twai.
- **NMEA2000** (`components/nmea2000/NMEA2000/`, git submodule): Timo Lappalainen, MIT licence,
  https://github.com/ttlappalainen/NMEA2000.
- **LVGL** (fetched from the ESP component registry at build time): MIT licence, https://lvgl.io.

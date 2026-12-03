#!/bin/bash
# Renders the widget UI on the PC (demo mode) and writes page0..5.png: ./build.sh
# Needs gcc, g++ and python3-pil; LVGL and lv_conf.h from ~/Arduino/libraries. Work files go to ./out.
set -e
cd "$(dirname "$0")"
SK=$(cd ../.. && pwd)
L=$HOME/Arduino/libraries/lvgl
mkdir -p out && cd out
FL="-O1 -g -w -DLV_CONF_INCLUDE_SIMPLE -DUI_DEMO_DEFAULT=1 -I$HOME/Arduino/libraries -I$L -I$L/src -Iapp -I../stubs"
if [ ! -f liblvgl.a ]; then
  mkdir -p lvobj
  find -L $L/src -name '*.c' -not -path '*/demos/*' | xargs -P"$(nproc)" -I{} sh -c 'o=lvobj/$(echo {} | md5sum | cut -c1-12).o; gcc '"$FL"' -c {} -o $o'
  ar rcs liblvgl.a lvobj/*.o
fi
rm -rf app && mkdir app
cp $SK/src/ui_*.cpp $SK/src/ui_*.h $SK/src/ui_*.c $SK/src/tides* $SK/src/n2k_time.h $SK/src/n2k_extra.h $SK/src/n2k_data.h $SK/src/bgnet.h $SK/src/bgnet_names.cpp $SK/src/n2k_stats.h $SK/src/n2k_pgn_names.cpp $SK/src/trip.* $SK/src/lvgl_arduino_lcd7b.h app/
cp ../stubs/lcd7b_board.h app/
for f in app/*.c; do gcc $FL -c $f -o ${f%.c}.o; done
g++ -std=gnu++17 $FL app/*.cpp ../stubs/host_stubs.cpp ../stubs/main.cpp app/*.o liblvgl.a -lm -o ui_host
./ui_host
python3 -I ../topng.py *.raw
ls -1 *.png

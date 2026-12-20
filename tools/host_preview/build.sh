#!/bin/bash
# Renders the widget UI on the PC (demo mode) and writes one PNG per page: ./build.sh
# Needs gcc, g++ and python3-pil. Uses the firmware's LVGL (managed_components/lvgl__lvgl, fetched by the first
# "idf.py build" or "idf.py reconfigure") and main/lv_conf.h. Work files go to ./out.
set -e
cd "$(dirname "$0")"
SK=$(cd ../.. && pwd)
L=${LVGL_DIR:-$SK/managed_components/lvgl__lvgl}
if [ ! -f "$L/lvgl.h" ]; then
  echo "LVGL not found in $L: run 'idf.py reconfigure' at the project root first (or set LVGL_DIR)" >&2
  exit 1
fi
mkdir -p out && cd out
FL="-O1 -g -w -DLV_CONF_INCLUDE_SIMPLE -DUI_DEMO_DEFAULT=1 -I$SK/main -I$L -Iapp -I../stubs"  # lv_conf.h from main/
# LVGL library, rebuilt when lv_conf.h or the LVGL version changes.
STAMP="$(md5sum "$SK/main/lv_conf.h" "$L/lv_version.h" | md5sum | cut -c1-12)"
if [ ! -f liblvgl.a ] || [ "$(cat liblvgl.stamp 2>/dev/null)" != "$STAMP" ]; then
  rm -rf lvobj liblvgl.a && mkdir -p lvobj
  find -L "$L/src" -name '*.c' | xargs -P"$(nproc)" -I{} sh -c 'o=lvobj/$(echo {} | md5sum | cut -c1-12).o; gcc '"$FL"' -c {} -o $o'
  ar rcs liblvgl.a lvobj/*.o
  echo "$STAMP" > liblvgl.stamp
fi
M=$SK/main
rm -rf app && mkdir app
cp $M/ui/* $M/nav/tides* $M/nav/trip.* $M/nav/wind_history.* $M/nav/anchor.* $M/nav/nav_data.* $M/net/net_link.h $M/net/anchor_web.h app/
cp $M/bus/n2k_time.h $M/bus/n2k_extra.h $M/bus/n2k_data.h $M/bus/n2k_stats.h $M/bus/bgnet.h $M/bus/bus_bridge.h $M/bus/gnss.h app/
cp $M/bus/bgnet_names.cpp $M/bus/n2k_pgn_names.cpp $M/board/lvgl_port.h app/
cp ../stubs/lcd7b_board.h app/
for f in app/*.c; do gcc $FL -c $f -o ${f%.c}.o; done
g++ -std=gnu++17 $FL app/*.cpp ../stubs/host_stubs.cpp ../stubs/main.cpp app/*.o liblvgl.a -lm -o ui_host
./ui_host
python3 -I ../topng.py *.raw
ls -1 *.png

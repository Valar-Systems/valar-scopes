#!/usr/bin/env bash
# Host render: the radar's own translation units built natively against the REAL LovyanGFX rasteriser, for pictures
# of the radar at any panel size from a fixed scene on a virtual clock. See README.md.
#
#   tools/host-render/build.sh <size> <out-dir>      size: 240 (the 1.28's variant), 480 (the 2.1's), 480-28, 720
#
#   480-28 and 720 are host-only stand-ins made from the 2.1's variant in the STAGED copy: 480-28 is the 2.8 (PANEL_MM
#   70.64, SCREEN_SIZE still 480), 720 is the 4-inch (SCREEN_SIZE 720, PANEL_MM 102.12). The panel's mm sets the
#   sharp layer's text cap (include/UiScale.h), so a stand-in carries its panel's mm, not the 2.1's.
#
#   SRC_ROOT=<a checkout>   renders another tree (default: this one). The tree is COPIED to <out-dir>/stage and
#                           include/LGFX.h is replaced there by host/LGFX.h; the tree itself is never written.
#   LIBDEPS=<dir>           LovyanGFX, ArduinoJson and QRCode at platformio.ini's pins (default: .pio/libdeps/
#                           blipscope-s3-128 in this checkout).
#   CAP_PX=<n>              not at 240: the smooth font's cap height in px, overriding the text-size step's
#                           (-DSHARP_CAP_PX, a host-render-only override; include/UiScale.h lists the caps that have
#                           a font). Unset: the layer's own cap for the panel.
#
# Built and run on Linux (WSL Ubuntu-24.04, g++ 13.3, is where it was written). Nothing here is on any PlatformIO
# env's path, so a device image is the same with or without this directory.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../.." && pwd)
SRC_ROOT=$(cd "${SRC_ROOT:-$ROOT}" && pwd)
SIZE=${1:?size: 240, 480, 480-28 or 720}
OUT=${2:?out-dir}
LIBDEPS=${LIBDEPS:-$ROOT/.pio/libdeps/blipscope-s3-128}
WEB=$HERE/../web-renderer
case "$SIZE" in
  240) VARIANT=BLIPSCOPE_VARIANT_S3_128; PX=240 ;;
  480|480-28) VARIANT=BLIPSCOPE_VARIANT_S3_21; PX=480 ;;
  720) VARIANT=BLIPSCOPE_VARIANT_S3_21; PX=720 ;;
  *) echo "size must be 240, 480, 480-28 or 720"; exit 2 ;;
esac
CAP_DEF=()
if [ -n "${CAP_PX:-}" ]; then
  [ "$PX" != 240 ] || { echo "CAP_PX is not for 240: the 1.28 has no smooth font"; exit 2; }
  case "$CAP_PX" in ''|*[!0-9]*) echo "CAP_PX must be a whole number of px"; exit 2 ;; esac
  CAP_DEF=(-DSHARP_CAP_PX="$CAP_PX")
fi
for lib in LovyanGFX/src ArduinoJson/src QRCode/src; do
  [ -d "$LIBDEPS/$lib" ] || { echo "missing $LIBDEPS/$lib (set LIBDEPS)"; exit 3; }
done

# ---- LovyanGFX for the host: its Linux platform, sprites only (built once per out-dir parent) ----
# A COPY of the library's src with one patch: the Arduino-String overloads in LGFXBase.hpp also compile under
# LGFX_HOST_STRING (host/LovyanGFX.hpp explains why). Asserted to apply exactly twice, or the build stops.
LGFX_OBJ=$(dirname "$OUT")/lgfx-host-1.2.21-p2
LGFX_SRC=$LGFX_OBJ/src
if [ -d "$LGFX_OBJ" ] && { [ ! -f "$LGFX_OBJ/liblgfx.a" ] || [ ! -d "$LGFX_SRC" ]; }; then
  echo "$LGFX_OBJ is incomplete; nothing is deleted here -- move it aside by hand"; exit 3
fi
if [ ! -f "$LGFX_OBJ/liblgfx.a" ]; then
  mkdir -p "$LGFX_OBJ"
  cp -r "$LIBDEPS/LovyanGFX/src" "$LGFX_SRC"
  python3 - "$LGFX_SRC/lgfx/v1/LGFXBase.hpp" <<'PY'
import sys
NL = chr(10)
p = sys.argv[1]; s = open(p, encoding="utf-8").read()
a = "  #if defined (ARDUINO)" + NL + "    inline int32_t textLength(const String& string"
b = "#ifdef ARDUINO" + NL + "    void qrcode(const String &string"
assert s.count(a) == 1 and s.count(b) == 1, "LGFXBase.hpp patch anchors not found exactly once"
before = s
s = s.replace(a, a.replace("#if defined (ARDUINO)", "#if defined (ARDUINO) || defined (LGFX_HOST_STRING)"))
s = s.replace(b, b.replace("#ifdef ARDUINO", "#if defined (ARDUINO) || defined (LGFX_HOST_STRING)"))
assert s != before and s.count("defined (LGFX_HOST_STRING)") == 2, "the patch did not apply"
open(p, "w", encoding="utf-8", newline=NL).write(s)
print("LGFXBase.hpp patched (2 sites)")
PY
  ( cd "$LGFX_SRC" &&
    { find lgfx -name '*.c' -o -name '*.cpp' | grep -v '/platforms/'; ls lgfx/v1/platforms/framebuffer/*.cpp; } ) |
  while read -r f; do
    o="$LGFX_OBJ/$(echo "$f" | tr '/' '_').o"
    case "$f" in
      *.c)   gcc -O2 -DLGFX_LINUX_FB -I"$LGFX_SRC" -c "$LGFX_SRC/$f" -o "$o" ;;
      *.cpp) g++ -std=gnu++17 -O2 -DLGFX_LINUX_FB -I"$LGFX_SRC" -c "$LGFX_SRC/$f" -o "$o" ;;
    esac
  done
  ar rcs "$LGFX_OBJ/liblgfx.a" "$LGFX_OBJ"/*.o
fi

# ---- the staged tree ----
STAGE=$OUT/stage
# Never reused and never cleaned: a build writes a NEW out-dir (nothing on this drive is deleted by a build).
[ ! -e "$OUT" ] || { echo "$OUT exists: give a new out-dir"; exit 2; }
mkdir -p "$STAGE" "$OUT/obj"
cp -r "$SRC_ROOT/include" "$SRC_ROOT/src" "$STAGE/"
cp "$HERE/host/LGFX.host.h" "$STAGE/include/LGFX.h"
stage_edit() {   # <from> <to>: one whole line of the STAGED 2.1 header, found exactly once, replaced, and checked
  local V=$STAGE/include/variants/s3_21.h before
  [ "$(grep -cxF -- "$1" "$V")" = 1 ] || { echo "the $SIZE edit's line is not in $V exactly once: $1"; exit 3; }
  before=$(sha256sum "$V")
  FROM=$1 TO=$2 python3 - "$V" <<'PY'
import os, sys
NL = chr(10)
p = sys.argv[1]; s = open(p, encoding="utf-8").read()
a, b = os.environ["FROM"], os.environ["TO"]
lines = s.split(NL)
assert lines.count(a) == 1, "anchor not found exactly once"
lines[lines.index(a)] = b
open(p, "w", encoding="utf-8", newline="").write(NL.join(lines))
PY
  [ "$(sha256sum "$V")" != "$before" ] && [ "$(grep -cxF -- "$2" "$V")" = 1 ] && [ "$(grep -cxF -- "$1" "$V")" = 0 ] ||
    { echo "the $SIZE edit did not apply: $2"; exit 3; }
}
# The stand-ins: the 2.1's header changed in the STAGED copy only. Main has no 720 or 2.8 variant on this branch.
case "$SIZE" in
  480-28)
    stage_edit '    constexpr double PANEL_MM = 54.08;' '    constexpr double PANEL_MM = 70.64;' ;;
  720)
    stage_edit '    constexpr int SCREEN_SIZE = 480;' '    constexpr int SCREEN_SIZE = 720;'
    stage_edit '    constexpr double PANEL_MM = 54.08;' '    constexpr double PANEL_MM = 102.12;' ;;
esac

DEFS=(-D"$VARIANT" -DSHARP_SCALE=$((PX / 240)) -DBOARD_HAS_PSRAM -DFEATURE_CLOUD_FEED -DWX_LAYER_SHIPS '-DCLOUD_FEED_BASE="https://host.invalid"'
      -DBLIPSCOPE_TLS_PSRAM -DBLIPSCOPE_EXPECT_BIG_NVS '-DBUILD_ENV="host-render"' -DBLIPSCOPE_WEB_RENDERER
      -DBLIPSCOPE_HOST_RENDER -DLGFX_LINUX_FB -DLGFX_HOST_STRING
      -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -DARDUINOJSON_ENABLE_ARDUINO_STREAM=0
      -DARDUINOJSON_ENABLE_ARDUINO_PRINT=0 -DARDUINOJSON_ENABLE_PROGMEM=1 ${CAP_DEF[@]+"${CAP_DEF[@]}"})
# The real LovyanGFX comes BEFORE the web renderer's shims, so <LovyanGFX.hpp> is the library, not the recorder.
INCS=(-I"$HERE/host" -I"$LGFX_SRC" -I"$WEB/shim" -I"$WEB/web" -I"$STAGE/include" -I"$STAGE/src"
      -I"$LIBDEPS/ArduinoJson/src" -I"$LIBDEPS/QRCode/src")
CXXFLAGS=(-std=gnu++17 -O1 -fno-exceptions -Wno-unused-function -Wno-unused-variable)
FIRMWARE=(AircraftManager CloudFeed AircraftInfoFields SpecialAircraft IcaoCountry Logbook SevenSegment
          ConfigMigration HeapHealth MqttPublisher OpenSkyAuthTokenHandler TouchWatchdog TlsAllocator
          models/Aircraft anim/Coastlines anim/StateBorders)
HOST=(host_platform host_rtos host_http host_config host_scene host_main)

compile() {   # src obj
  g++ "${CXXFLAGS[@]}" "${DEFS[@]}" "${INCS[@]}" -c "$1" -o "$2" 2>"$2.err" || { echo "FAIL $1"; head -20 "$2.err"; return 1; }
}
pids=()
for f in "${FIRMWARE[@]}"; do compile "$STAGE/src/$f.cpp" "$OUT/obj/${f//\//_}.o" & pids+=($!); done
for f in "${HOST[@]}"; do compile "$HERE/host/$f.cpp" "$OUT/obj/$f.o" & pids+=($!); done
for f in web_board web_ota; do compile "$WEB/web/$f.cpp" "$OUT/obj/$f.o" & pids+=($!); done
gcc -O1 -c "$LIBDEPS/QRCode/src/qrcode.c" -I"$LIBDEPS/QRCode/src" -o "$OUT/obj/qrcode.o" & pids+=($!)
fail=0
for p in "${pids[@]}"; do wait "$p" || fail=$((fail + 1)); done
[ "$fail" -eq 0 ] || { echo "$fail compile step(s) failed"; exit 1; }
g++ "$OUT"/obj/*.o "$LGFX_OBJ/liblgfx.a" -lpthread -o "$OUT/host-render"
echo "built $OUT/host-render (size $SIZE, tree $(git -C "$SRC_ROOT" rev-parse --short=12 HEAD 2>/dev/null || echo '?'))"

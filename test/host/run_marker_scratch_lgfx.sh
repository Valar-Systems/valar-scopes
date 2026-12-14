#!/usr/bin/env bash
# The kept marker scratch through the REAL LovyanGFX: include/MarkerShape.h's AttachScratch (REG_REAL_LGFX.txt, the K stop
# of 2026-12-13). run.sh calls this; a rehearsal calls it the same way, so both go through one path.
#
#   bash test/host/run_marker_scratch_lgfx.sh <CXX> <PY> <OUT> [<LIBROOT>]     exit 0 ok, 1 red, 2 the rig (blind)
#
# LIBROOT is the tree whose .pio/libdeps holds the library; it defaults to this tree. sabotage_marker_scratch_lgfx.py runs
# this script from a planted copy of the tree, which has no .pio, and names the real tree there.
#
# W   check_setbuffer_depth.py: every setBuffer below 16 bits goes through AttachScratch, whose body keeps its order.
# T   test_marker_scratch_lgfx.cpp against the real library: guard bytes, the layout, the K-CHECK row.
# The library is the copy PlatformIO installed under .pio/libdeps. Its version must equal platformio.ini's pin; empty or
# different is BLIND (exit 2), never a skip. It is built AS IT IS, once per version and compiler, into <OUT>/lgfx, with its
# own Linux-framebuffer platform layer. On MinGW that takes -D__linux__ (the library tests it only to pick that layer) and
# test/host/lgfx_host on the include path, for the <linux/fb.h> the layer includes and does not use.
set -o pipefail
CXX="$1"; PY="$2"; OUT="$3"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
LIBROOT="${4:-$ROOT}"
if [ -z "$CXX" ] || [ -z "$PY" ] || [ -z "$OUT" ]; then echo "usage: run_marker_scratch_lgfx.sh <CXX> <PY> <OUT> [<LIBROOT>]"; exit 2; fi
LOBJ="$OUT/lgfx"
mkdir -p "$LOBJ/inc"
fail=0

"$PY" -I -B "$ROOT/test/host/check_setbuffer_depth.py" "$ROOT"
rc=$?
[ "$rc" -ge 2 ] && { echo "FAIL: the setBuffer depth check is blind (exit $rc). This is the RIG, not the code."; exit 2; }
[ "$rc" -ne 0 ] && fail=1

"$PY" -I -B "$ROOT/test/host/cut_marker.py" "$ROOT" "$LOBJ/inc/today_marker.inc" >/dev/null
rc=$?
[ "$rc" -ge 2 ] && { echo "FAIL: the marker could not be cut from the source (exit $rc). This is the RIG, not the code."; exit 2; }
[ "$rc" -ne 0 ] && { echo "FAIL: cut_marker.py's wiring check (W1) is red; the Marker shapes block says why."; fail=1; }

LGFX_SRC="$(ls -d "$LIBROOT"/.pio/libdeps/*/LovyanGFX/src 2>/dev/null | head -1)"
if [ -z "$LGFX_SRC" ]; then
  echo "FAIL: BLIND -- no LovyanGFX under .pio/libdeps (build any env once). This is the RIG, not the code."
  exit 2
fi
PIN="$(sed -n 's|.*lovyan03/LovyanGFX @ \([0-9.]*\).*|\1|p' "$ROOT/platformio.ini" | head -1)"
VER="$(sed -n 's|.*"version": *"\([0-9.]*\)".*|\1|p' "$LGFX_SRC/../library.json" | head -1)"
if [ -z "$PIN" ] || [ "$PIN" != "$VER" ]; then
  echo "FAIL: BLIND -- the LovyanGFX under .pio/libdeps is '$VER' and platformio.ini pins '$PIN'. This is the RIG, not the code."
  exit 2
fi
MACH="$("$CXX" -dumpmachine)"
case "$MACH" in
  *mingw*) PLAT="-D__linux__ -DLGFX_LINUX_FB"; SHIM="-I$ROOT/test/host/lgfx_host"; LIBS="" ;;
  *)       PLAT="-DLGFX_LINUX_FB";             SHIM="";                            LIBS="-lpthread" ;;
esac
echo "library: LovyanGFX $VER (platformio.ini pins $PIN); compiler target $MACH"

SRCS_CPP="lgfx/v1/LGFXBase.cpp lgfx/v1/LGFX_Sprite.cpp lgfx/v1/lgfx_fonts.cpp lgfx/v1/misc/pixelcopy.cpp lgfx/v1/misc/common_function.cpp lgfx/v1/misc/SpriteBuffer.cpp lgfx/v1/misc/DividedFrameBuffer.cpp lgfx/v1/platforms/framebuffer/common.cpp lgfx/v1/panel/Panel_Device.cpp"
SRCS_C="lgfx/utility/lgfx_miniz.c lgfx/utility/lgfx_pngle.c lgfx/utility/lgfx_qoi.c lgfx/utility/lgfx_qrcode.c lgfx/utility/lgfx_tjpgd.c lgfx/Fonts/efont/lgfx_efont_cn.c lgfx/Fonts/efont/lgfx_efont_ja.c lgfx/Fonts/efont/lgfx_efont_kr.c lgfx/Fonts/efont/lgfx_efont_tw.c lgfx/Fonts/IPA/lgfx_font_japan.c"
STAMP="LovyanGFX $VER | $MACH | $("$CXX" -dumpversion) | $LGFX_SRC"
if [ "$(cat "$LOBJ/stamp" 2>/dev/null)" != "$STAMP" ]; then
  rm -f "$LOBJ"/*.o "$LOBJ/stamp" "$LOBJ/build.log"
  for s in $SRCS_CPP; do
    if ! "$CXX" -std=gnu++14 -O2 -w $PLAT $SHIM -I"$LGFX_SRC" -c "$LGFX_SRC/$s" -o "$LOBJ/$(echo "$s" | tr '/' '_').o" 2>>"$LOBJ/build.log"; then
      echo "FAIL: LovyanGFX's $s did not compile (see $LOBJ/build.log). This is the RIG, not the code."
      exit 2
    fi
  done
  for s in $SRCS_C; do
    if ! "$CXX" -x c -O2 -w $PLAT -I"$LGFX_SRC" -c "$LGFX_SRC/$s" -o "$LOBJ/$(echo "$s" | tr '/' '_').o" 2>>"$LOBJ/build.log"; then
      echo "FAIL: LovyanGFX's $s did not compile (see $LOBJ/build.log). This is the RIG, not the code."
      exit 2
    fi
  done
  printf '%s\n' "$STAMP" > "$LOBJ/stamp"
  echo "library built: $(ls "$LOBJ"/*.o | wc -l) objects"
fi

T="$OUT/test_marker_scratch_lgfx"
if ! "$CXX" -std=gnu++14 -Wall -Wextra -Werror -O1 $PLAT -isystem "$LGFX_SRC" -I"$ROOT/include" -I"$LOBJ/inc" \
      -c "$ROOT/test/host/test_marker_scratch_lgfx.cpp" -o "$T.o" 2>"$T.build.log"; then
  echo "FAIL: the real-library marker scratch test did not compile"
  cat "$T.build.log"
  exit 2
fi
if ! "$CXX" -o "$T.exe" "$T.o" "$LOBJ"/*.o -static-libgcc -static-libstdc++ $LIBS 2>>"$T.build.log"; then
  echo "FAIL: the real-library marker scratch test did not link"
  cat "$T.build.log"
  exit 2
fi
"$T.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the real-library marker scratch test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
exit "$fail"

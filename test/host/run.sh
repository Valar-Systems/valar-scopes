#!/usr/bin/env bash
#
# Host tests for the pure game translation units.
#
# =============================================================================
# WHY THIS IS A SHELL SCRIPT AND NOT A PlatformIO ENV
#
# `[env:native]` would put the host build under the same tool that manages the
# firmware build, and that is exactly the coupling this is meant to avoid: the
# point of a pure TU is that it needs none of that. A compiler, two files, no
# framework. If this script ever needs a library, something has gone wrong with
# the thing it is testing rather than with the script.
#
# The compiler is PlatformIO's own MinGW package, so nothing is installed
# system-wide and removing ~/.platformio/packages/toolchain-gccmingw32 undoes
# it. It is found rather than assumed, and this script says so out loud when it
# is missing instead of failing with a confusing "g++: not found".
# =============================================================================
#
# Usage:  bash test/host/run.sh
# Exit:   0 all good · 1 a test failed · 2 the rig itself is broken

set -o pipefail

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/.pio/hosttest"
mkdir -p "$OUT"

# --- find a host compiler ----------------------------------------------------
CXX="${CXX:-}"
if [ -z "$CXX" ]; then
  for cand in \
    "$HOME/.platformio/packages/toolchain-gccmingw32/bin/g++.exe" \
    "$(command -v g++ 2>/dev/null)" \
    "$(command -v clang++ 2>/dev/null)"; do
    if [ -n "$cand" ] && [ -x "$cand" ]; then CXX="$cand"; break; fi
  done
fi
if [ -z "$CXX" ]; then
  echo "FAIL: no host C++ compiler."
  echo "      Install PlatformIO's self-contained one:  pio pkg install -g -p windows_x86"
  echo "      or set CXX to a g++/clang++ on PATH."
  exit 2
fi
echo "compiler: $CXX"
"$CXX" --version | head -1

# The include path is the gate. `src/game` and nothing else: no Arduino core, no
# ESP-IDF, no LovyanGFX. Adding a -I here is how the guarantee would be lost, so
# any addition needs a reason written next to it.
INCLUDES="-I$ROOT/src/game"
# ONLY for the GameFormat test binary, and deliberately NOT in $INCLUDES: the
# generated fixture is the SERVER's output, and src/game must not be able to
# reach it. A firmware TU that could include it would have the expected answers
# available to the code being graded, which is the end of the test.
FIXTURE_INCLUDES="-I$ROOT/test/fixtures"
# ONLY for the GameConfig test binary, and deliberately NOT in $INCLUDES:
# ArduinoJson, taken from .pio/libdeps -- the copy PlatformIO installed from
# platformio.ini's pin -- so ParseGameConfig is graded against the library the
# firmware links, never a vendored copy that could drift. It exists once any env
# has been built (CI's host-tests job builds blipscope-s3-128 first). Empty means
# that block is BLIND and exits 2, never a skip; and the test itself refuses
# (exit 2) an ArduinoJson whose version differs from the pin, so parity is a
# check rather than a comment (docs/game-config-parse-test.md).
AJSON_SRC="$(ls -d "$ROOT"/.pio/libdeps/*/ArduinoJson/src 2>/dev/null | head -1)"
JSON_INCLUDES="${AJSON_SRC:+-I$AJSON_SRC}"
AJSON_PIN="$(sed -n 's|.*bblanchon/ArduinoJson @ \([0-9.]*\).*|\1|p' "$ROOT/platformio.ini" | head -1)"
# -static-*: the MinGW build otherwise needs libstdc++-6.dll and
# libgcc_s_dw2-1.dll from the toolchain's bin/ on PATH, and without them the
# test binary exits 127 -- "error while loading shared libraries" -- which is a
# non-zero exit that reads exactly like a failing test. A self-contained binary
# removes the ambiguity rather than papering over it with a PATH export.
FLAGS="-std=c++11 -Wall -Wextra -Werror -O1 -static-libgcc -static-libstdc++"

fail=0
# A12.77 item (3): one failed block cannot leave the rest unrun. Each block below runs in its own subshell; its own
# `exit 2` (the rig, a compile failure included) ends that block only, and note_block records it. The summary lists
# every failed block and exits 2 if any failed as the rig, else 1 if any failed, else 0. A variable the setup sets
# for later blocks is set OUTSIDE the subshells (PY, SHIM_INCLUDES), so every block still sees it.
FAILED_BLOCKS=""
RIG_BLOCKS=""
note_block() {   # $1 the block's exit, $2 its header
  case "$1" in
    0) ;;
    1) FAILED_BLOCKS="$FAILED_BLOCKS|$2"; fail=1 ;;
    *) RIG_BLOCKS="$RIG_BLOCKS|$2 (exit $1)"; fail=1 ;;
  esac
}

# --- 1. the tests ------------------------------------------------------------
echo
echo "== DrillMachine =="
(
  fail=0
if ! "$CXX" $FLAGS $INCLUDES \
      "$ROOT/src/game/DrillMachine.cpp" \
      "$ROOT/test/host/test_drill_machine.cpp" \
      -o "$OUT/test_drill_machine.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the drill tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# `set +e` and NOT a matching `set -e` afterwards: this script never had
# errexit, and turning it on here silently killed the run at the first `grep`
# that found nothing -- which is the NORMAL case for the forbidden-symbol scan.
# The script then exited 1 having printed no reason, i.e. it read as "a test
# failed", which is precisely the confusion this block was added to remove.
set +e
"$OUT/test_drill_machine.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  # A BINARY THAT WILL NOT LAUNCH IS NOT A FAILING TEST, and reporting it as
  # one sends the reader to the wrong place. 127 is the missing-DLL case; a
  # crash is anything above the suite own codes (1 = assertions failed,
  # 2 = the suite did not run).
  echo "FAIL: the test binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi

echo
  exit "$fail"
)
note_block $? "DrillMachine"
echo
echo "== ConfigMigration =="
(
  fail=0
# Pure half only: Apply() touches NVS and cannot run here. The RULE is what
# matters and the rule is a constexpr predicate, so it is graded off-device --
# same split as GameFormat.
if ! "$CXX" $FLAGS $INCLUDES \
      "$ROOT/test/host/test_config_migration.cpp" \
      -o "$OUT/test_config_migration.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the config-migration test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_config_migration.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "ConfigMigration"

echo
echo "== the auto card (#427): which contact, when it opens, when it closes (AutoCard.h) =="
(
  fail=0
if ! "$CXX" $FLAGS $INCLUDES \
      "$ROOT/test/host/test_autocard.cpp" \
      -o "$OUT/test_autocard.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the auto card tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_autocard.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "the auto card (#427): AutoCard.h"

echo
echo "== the auto card's switch: on for existing owners, no migration (#427) =="
(
  fail=0
# The fixture is the v20 page's checkbox vocabulary, generated from the v20 TAG (gen_v20_form_checkboxes.py; its
# --check runs below, where python is found). Exit 2 from the binary means it could not read the fixture: the rig.
if ! "$CXX" $FLAGS $INCLUDES \
      "$ROOT/test/host/test_autocard_settings.cpp" \
      -o "$OUT/test_autocard_settings.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the auto card switch tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_autocard_settings.exe" "$ROOT/test/host/fixtures/v20_form_checkboxes.txt"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the binary did not run, or could not read its fixture (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "the auto card's switch (#427): ResolveToggle + the v20 vocabulary"

echo
echo "== FollowState + FollowGeometry =="
(
  fail=0
# Follow's state machine, its copy, and the local face's ring ladder.
#
# NO NEW -I. The test reaches the headers by relative path, exactly as
# ConfigMigration does, so this binary is built with `-I src/game` and nothing
# else on the path -- which means the purity claim in FollowState.h is enforced
# by the same gate as everything else here rather than asserted in a comment. If
# somebody puts `#include <Arduino.h>` back into either header, this stops
# compiling.
#
# The state machine is the part of Follow that cannot be graded on the bench: its
# interesting cases each need a real aeroplane to vanish in a particular way, and
# that produces one observation with no control beside it. See the file header.
if ! "$CXX" $FLAGS $INCLUDES \
      "$ROOT/test/host/test_follow_state.cpp" \
      -o "$OUT/test_follow_state.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the follow tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_follow_state.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi

# --- 1c-bis. the routing decisions, extracted 2026-08-30 ---------------------
#
# Which face, and whether a swipe can produce one. Both were inline in a 9,000-
# line Arduino TU where the only check available was flashing a board -- which is
# how the routing rule spent a fortnight keyed on the wrong input.
echo
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_follow_routing.cpp"       -o "$OUT/test_follow_routing.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the follow routing test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# --- the setup-portal timeout ladder, added 2026-09-14 ----------------------
#
# A board carried to a DIFFERENT house could not be re-provisioned: the setup
# hotspot vanished every ~5 min as it rebooted to retry a network that was no
# longer in range. The timeout cannot simply be removed -- it is what makes a
# power cut survivable -- so it escalates. Both directions are one edit apart,
# and the test names the consequence of each rather than the number.
echo
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_portal_timeout_policy.cpp"       -o "$OUT/test_portal_timeout_policy.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the portal timeout policy test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# --- the 4-inch keeps its Wi-Fi across a restart (REG-WIFI-HOST, 2026-12-04) ---
#
# On a P4 the radio is a C6 that forgets its network at every boot (RAM-only
# storage + a slave reset at every host boot). The P4 keeps its own copy and
# seeds it back. P1 proves the model reproduces the failure; P6 proves the
# portal /erase must go through factoryreset::Perform.
echo
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_host_wifi_copy.cpp"       -o "$OUT/test_host_wifi_copy.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the host Wi-Fi copy test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# --- the reachability ladder on a documentation base (REG-P4-NETWD X2) -----------
#
# The 4-inch bench envs build CLOUD_FEED_BASE = TEST-NET-1, so the ladder would
# escalate against an outage nobody can fix, and on a P4 its radio-reset wipes the
# C6's config. netwatch holds the ladder when IsDocumentationBase(CLOUD_FEED_BASE)
# is true at compile time. The FALSE cases matter most: a wrong TRUE on a real base
# would switch the ladder off for the fleet.
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_doc_base.cpp"             -o "$OUT/test_doc_base.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the documentation-base test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# --- why a join failed, said on the glass (2026-09-14) ----------------------
#
# A customer typed the wrong Wi-Fi password; the device diagnosed it correctly
# within seconds and printed it only to serial, then showed the same generic
# "No Wi-Fi / Retrying..." it shows for every other cause. Two days of hardware
# investigation followed. The mapping's two error directions cost very
# differently, so the test asserts causes, not strings.
echo
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_join_failure.cpp"       -o "$OUT/test_join_failure.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the join failure test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# --- the tail-number predicate (2026-09-16) --------------------------------
#
# Ships BEFORE the feature that needs it, to measure whether that feature is
# worth building: enrichNonIcaoTail counts non-ICAO contacts whose callsign is a
# tail, and the ratio against enrichNonIcao decides it. The predicate and the
# feature share this function so the number and the behaviour cannot disagree
# about what counts as a tail.
# --- the radar label's line cap and order (2026-09-17) ----------------------
#
# Fifteen fields can be ticked and three fit on a 240 px disc. The cap and the
# ranking live in one pure function because TWO callers walk the field table --
# the draw loop and the collision box -- and a cap applied to one leaves the
# other reserving height for lines nobody draws.
# --- the detail card's absence copy (2026-09-17) ---------------------------
#
# The digit rule is asserted, not commented: the one screen whose job is to
# explain an absence is the worst place to invent a number. Paired with a
# control that it still says something, because 'contains no digit' is
# trivially satisfied by an empty string.
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_card_copy.cpp"       -o "$OUT/test_card_copy.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the card copy test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_label_lines.cpp"       -o "$OUT/test_label_lines.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the label lines test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_registration.cpp"       -o "$OUT/test_registration.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the registration predicate test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# --- the Stats face's vertical budget (2026-09-15) --------------------------
#
# Rows were guarded; the inter-block gaps were not. A block whose heading did
# not fit still spent its 6 px, so whitespace was charged for content never
# drawn and y could pass the ceiling on gaps alone. Three different rows have
# been silently deleted by this budget over the face's life.
echo
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_stats_row_budget.cpp"       -o "$OUT/test_stats_row_budget.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the stats row budget test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_stats_row_budget.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

"$OUT/test_join_failure.exe" "$ROOT"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

"$OUT/test_card_copy.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

"$OUT/test_label_lines.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "FollowState + FollowGeometry"

# --- the detail card's no-photo layout (#670, 2026-11-12) -------------------
#
# With no decoded photo and the Follow control offered, a 240 px card's slot
# layout started its rows at y 162 against a floor of 166, so every row dropped
# and the card showed only its callsign (v9 through v19). CL1 is that case;
# CL2 (480 px) and CL3 (no Follow) are its controls (docs/card-nophoto-fix.md).
# Its own block, OUTSIDE the FollowState subshell above: inside it, a red CL1
# was reported as "FollowState + FollowGeometry" (read in WSL, 2026-11-12).
# The subshell's exit is the binary's: 1 is a failure, anything but 0 or 1
# (127: it did not run; 2: it did not compile) is the rig.
echo
echo "== card layout: the no-photo card's rows (#670) =="
(
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_card_layout.cpp"       -o "$OUT/test_card_layout.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the card layout test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_card_layout.exe"
)
note_block $? "card layout: the no-photo card's rows (#670)"

# --- what actually collides on the radar (2026-09-17) ----------------------
#
# The first version of this counter measured label boxes only. A frame saved
# off /diag/fb was then read, and the heaviest collisions in it were the gold
# NEW flags and a NEAR tag lying across a neighbour callsign -- so the
# instrument was firing correctly and measuring the smaller half of the
# problem. Badges are in the same count now, and the fixture pins the actual
# draw-site arithmetic rather than asserting that "some overlap was found".
echo
echo "== overlap count (labels AND badges) =="
(
  fail=0
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_overlap_count.cpp" \
      -o "$OUT/test_overlap_count.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the overlap count test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_overlap_count.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "overlap count (labels AND badges)"

# --- the coordinate boxes a customer actually types into (2026-09-17) -------
#
# Found by the fresh-boot acceptance stalling at step 2 on an iPhone: the lat/lon
# boxes carried inputmode="decimal", whose keypad has no minus key -- and the
# hint beneath them said "No minus key? Write 121.31 W", on a keypad with no W
# either. The advice was unreachable on the one device it addressed.
#
# ONE EXTRA -I, AND IT IS NOT ON $INCLUDES. include/CoordParse.h is the single
# parser the device and a curl POST both go through, and it traffics in Arduino
# String. Rather than transcribe its logic into a pure header -- creating a
# second implementation of the thing whose whole value is being the only one --
# this binary alone gets a minimal String. No other host test can reach it, so
# nothing else quietly acquires an Arduino surface.
echo
echo "== coordinate parsing (the iOS minus) =="
SHIM_INCLUDES="-I$ROOT/test/host/arduino_shim"
(
  fail=0
if ! "$CXX" $FLAGS $INCLUDES $SHIM_INCLUDES "$ROOT/test/host/test_coord_parse.cpp" \
      -o "$OUT/test_coord_parse.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the coordinate test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_coord_parse.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "coordinate parsing (the iOS minus)"

echo
echo "== touch-wedge reboot cap: constants, chain, resets, rung order (TouchWedgePolicy.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_touch_wedge.cpp" -o "$OUT/test_touch_wedge.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the touch-wedge test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_touch_wedge.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "touch-wedge reboot cap: constants, chain, resets, rung order (TouchWedgePolicy.h)"

# The cap's DRIVER, shared by the radar and Weatherscope (docs/weatherscope-stage3.md A12.119-A12.121): the chain
# across boots, the idle rule, the save/flash hold, the resets, the strip and Weatherscope's ink, the save gate and its
# refusal. Its plants: python -I test/host/sabotage_touch_wedge_cap.py
echo
echo "== touch-wedge cap driver: chain, idle, hold, resets, strip (TouchWedgeCap.h) =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_touch_wedge_cap.cpp" -o "$OUT/test_touch_wedge_cap.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the touch-wedge cap driver test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_touch_wedge_cap.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "touch-wedge cap driver: chain, idle, hold, resets, strip (TouchWedgeCap.h)"

echo
echo "== radar swipe-to-zoom: the ladder, one step, the idle test (RadarZoom.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_radar_zoom.cpp" -o "$OUT/test_radar_zoom.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the radar-zoom test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_radar_zoom.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "radar swipe-to-zoom: the ladder, one step, the idle test (RadarZoom.h)"

echo
echo "== radar badges inside the round edge: every position on the disc, every badge group (BadgePlace.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_badge_edge.cpp" -o "$OUT/test_badge_edge.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the badge-edge test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_badge_edge.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "radar badges inside the round edge: every position on the disc, every badge group (BadgePlace.h)"

echo
echo "== long press to toggle zoom: ring start, threshold, rejoin, consumed release (LongPressPolicy.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_long_press.cpp" -o "$OUT/test_long_press.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the long-press test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_long_press.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "long press to toggle zoom: ring start, threshold, rejoin, consumed release (LongPressPolicy.h)"

echo
echo "== seven-segment shapes: no seam before the far cap (SevenSegmentShapes.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_sevenseg_shapes.cpp" -o "$OUT/test_sevenseg_shapes.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the seven-segment shapes test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_sevenseg_shapes.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "seven-segment shapes: no seam before the far cap (SevenSegmentShapes.h)"

echo
echo "== seven-segment 1 vs the letter I: the 1's flag (SevenSegmentShapes.h + glcdfont.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_sevenseg_one.cpp" -o "$OUT/test_sevenseg_one.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the seven-segment 1 test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# The label font's own I and 1 come from LovyanGFX's glcdfont.h, not a transcription.
# It exists once any env has been built; if not, the test says BLIND (exit 2).
GLCD="$(ls "$ROOT"/.pio/libdeps/*/LovyanGFX/src/lgfx/Fonts/glcdfont.h 2>/dev/null | head -1)"
"$OUT/test_sevenseg_one.exe" "${GLCD:-<no LovyanGFX under .pio/libdeps: run pio run once>}"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "seven-segment 1 vs the letter I: the 1's flag (SevenSegmentShapes.h + glcdfont.h)"

echo "== quiet-hour reboot vs the reboot cap: scheduled held to 20 h, not 24 h (RebootCap.h, #377) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_quiet_cap.cpp" -o "$OUT/test_quiet_cap.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the quiet-cap test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_quiet_cap.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "quiet-hour reboot vs the reboot cap: scheduled held to 20 h, not 24 h (RebootCap.h, #377)"

echo
echo "== precise on device, coarse on the wire (WireLocation.h) =="
(
  fail=0
if ! "$CXX" $FLAGS $SHIM_INCLUDES "$ROOT/test/host/test_wire_location.cpp"       -o "$OUT/test_wire_location.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the wire-location test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wire_location.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "precise on device, coarse on the wire (WireLocation.h)"

echo
echo "== \"Use my location\": the helper's format, parsed by the firmware =="
(
  fail=0
# The INPUT comes from the other side: test/fixtures/locate-format.txt is written by
# proxy/scripts/locate-fixture.mjs from the helper's own formatCoord, and workers.yml
# fails if it is stale. Every line must parse in CoordParse and land within 0.00005.
if ! "$CXX" $FLAGS $SHIM_INCLUDES "$ROOT/test/host/test_locate_format.cpp" \
      -o "$OUT/test_locate_format.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the locate-format test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_locate_format.exe" "$ROOT/test/fixtures/locate-format.txt"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -eq 2 ]; then
  echo "FAIL: the locate-format test could not read its fixture (BLIND)"
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "\\\"Use my location\\\": the helper's format, parsed by the firmware"

echo
echo "== USB open-on-computer planner (what the keyboard may type) =="
(
  fail=0
if ! "$CXX" $FLAGS $SHIM_INCLUDES "$ROOT/test/host/test_usb_open.cpp"       -o "$OUT/test_usb_open.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the USB open test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_usb_open.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

"$OUT/test_registration.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

"$OUT/test_portal_timeout_policy.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

"$OUT/test_host_wifi_copy.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

"$OUT/test_doc_base.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

"$OUT/test_follow_routing.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi

# --- 1d. the globe projection, extracted from src/anim (spec 7.2) ------------
#
# Pinned against values PRINTED BY THE PRE-EXTRACTION CODE, so "behaviour
# preserving" is asserted rather than claimed. Coastlines.cpp is compiled in
# because the data moved with the maths; it needs no Arduino either.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_globe_proj.cpp"       "$ROOT/src/anim/Coastlines.cpp"       -o "$OUT/test_globe_proj.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the globe projection test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_globe_proj.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "USB open-on-computer planner (what the keyboard may type)"

# --- 1e. the generated borders, and the chunked cull that draws them ---------
#
# The four features graded here were NAMED BEFORE the test was written, because
# the representation they replaced could not express any of them and a map with
# some lines on it looks like a map. See the file header.
#
# StateBorders.cpp is compiled in for the same reason Coastlines.cpp is above:
# the data is the thing under test, and it needs no Arduino either.
echo
echo "== state / province / international borders =="
(
  fail=0
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_state_borders.cpp"       "$ROOT/src/anim/StateBorders.cpp"       -o "$OUT/test_state_borders.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the border test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_state_borders.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi

echo
echo
if ! "$CXX" $FLAGS $INCLUDES "$ROOT/test/host/test_config_vocab.cpp" -o "$OUT/test_config_vocab.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the config vocabulary test did not compile"; cat "$OUT/build.log"; exit 2
fi
"$OUT/test_config_vocab.exe" || fail=1
  exit "$fail"
)
note_block $? "state / province / international borders"

echo "== StarvationPolicy =="
(
  fail=0
# Pure predicate, graded against values captured off two real boards during the
# 2026-08-24 A/B soak. It is host-tested rather than bench-tested on purpose: the
# only live reproduction of the bug is COM119 in its current fragmented state,
# and flashing it to try the fix would reboot it and destroy the fixture.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_starvation_policy.cpp"       -o "$OUT/test_starvation_policy.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the starvation-policy test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_starvation_policy.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "StarvationPolicy"

echo
echo "== NetWatchPolicy =="
(
  fail=0
# The reachability ladder. Host-tested because the DECISIONS are a pure function
# of two counters and a clock, and the case counts here (both trigger conditions
# independently, every recovery point, a refused reboot, a 20-minute backoff, and
# the WL_CONNECTED control) are not reachable in an afternoon on a bench. The
# ACTIONS are proved on hardware instead -- see the rehearsal in
# docs/ota-control-plan.md.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_net_watch_policy.cpp"       -o "$OUT/test_net_watch_policy.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the net-watch-policy test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_net_watch_policy.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "NetWatchPolicy"

echo
echo "== QuietHourPolicy =="
(
  fail=0
# The daily reboot schedule. Host-tested because its two hazards -- an hour that
# happens twice and an hour that never happens -- reach this device via a CONFIG
# EDIT (there are no DST rules; see the header), which would take six months to
# observe twice on a bench. And because the offset arithmetic is where a
# truncating division silently lands a day out for the whole western hemisphere.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_quiet_hour_policy.cpp"       -o "$OUT/test_quiet_hour_policy.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the quiet-hour-policy test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_quiet_hour_policy.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "QuietHourPolicy"

echo
echo "== QuietHourPolicy (bench override) =="
(
  fail=0
# The SAME header, built a second time with the flag set. A compile-time
# constant can only be tested by building twice, and the value is deliberately
# compile-time: a shipping build must contain no path that can move the reboot
# to 20:00, however well guarded.
if ! "$CXX" $FLAGS $INCLUDES -DBLIPSCOPE_QUIET_HOUR=20       "$ROOT/test/host/test_quiet_hour_override.cpp"       -o "$OUT/test_quiet_hour_override.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the quiet-hour-override test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_quiet_hour_override.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "QuietHourPolicy (bench override)"

echo
echo "== BootReportPolicy =="
(
  fail=0
# One boot, one report, DELIVERED not merely sent. Host-tested because the case
# that matters -- first check-in fails, second succeeds -- needs a network
# failure at an exact moment, and because the retry's own hazard (two rows for
# one boot) is invisible on a bench that only ever sees the happy path.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_boot_report_policy.cpp"       -o "$OUT/test_boot_report_policy.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the boot-report-policy test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_boot_report_policy.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "BootReportPolicy"

echo
echo "== LocalOffset =="
(
  fail=0
# ONE derivation of local time, because there were two and the second dropped
# the longitude fallback -- scheduling every unset board's 03:00 reboot at 03:00
# UTC. The first case in the file is that branch.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_local_offset.cpp"       -o "$OUT/test_local_offset.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the local-offset test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_local_offset.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "LocalOffset"

echo "== GameFormat (device/server agreement) =="
(
  fail=0
#
# The fixture is generated by the OTHER side of the contract -- valar-eam-feed's
# scripts/emit-device-fixture.ts, which fetches the deployed /config and calls
# the server's own formatter for every row. This suite never touches the
# network: the live half is a separate scheduled alarm, because a network call
# inside a unit suite becomes a retry, then a skip, then nothing.
if [ ! -f "$ROOT/test/fixtures/game_config_fixture.h" ]; then
  # NOT skipped. A missing fixture means the agreement claim cannot be made at
  # all, and a suite that quietly drops its only cross-repo check while printing
  # a pass is the failure this project keeps writing down.
  echo "FAIL: test/fixtures/game_config_fixture.h is missing, so the agreement"
  echo "      claim cannot be made. Regenerate it from the server repo --"
  echo "      see test/fixtures/README.md for the command."
  exit 2
fi
if ! "$CXX" $FLAGS $INCLUDES $FIXTURE_INCLUDES \
      "$ROOT/src/game/GameFormat.cpp" \
      "$ROOT/test/host/test_game_format.cpp" \
      -o "$OUT/test_game_format.exe" 2>"$OUT/build_fmt.log"; then
  echo "FAIL: the format tests did not compile"
  cat "$OUT/build_fmt.log"
  exit 2
fi
"$OUT/test_game_format.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the format test binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi

echo
  exit "$fail"
)
note_block $? "GameFormat (device/server agreement)"
echo
echo "== DrillPolicy + KeyTurn (the decisions around the drill) =="
(
  fail=0
# Whether a message is offered, the clock gate, T on the monotonic clock, the
# touch targets, and the key-turn recogniser -- pulled OUT of EamManager (an
# Arduino TU that cannot run here) so they can be graded. Same narrow -I.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/src/game/KeyTurn.cpp"       "$ROOT/test/host/test_drill_policy.cpp"       -o "$OUT/test_drill_policy.exe" 2>"$OUT/build_policy.log"; then
  echo "FAIL: the drill policy tests did not compile"
  cat "$OUT/build_policy.log"
  exit 2
fi
"$OUT/test_drill_policy.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the drill policy test binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "DrillPolicy + KeyTurn (the decisions around the drill)"

echo "== GameProtocol + TouchCadence (the game client's pure half) =="
(
  fail=0
# The request bodies and reply decisions the game client makes against
# valar-eam-feed src/routes/game.ts, and the key-window sample cadence. The
# Arduino half (src/game/GameClient.cpp) only does HTTP and JSON. Same narrow -I.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/src/game/GameProtocol.cpp" "$ROOT/src/game/Derive.cpp"       "$ROOT/test/host/test_game_protocol.cpp"       -o "$OUT/test_game_protocol.exe" 2>"$OUT/build_protocol.log"; then
  echo "FAIL: the game protocol tests did not compile"
  cat "$OUT/build_protocol.log"
  exit 2
fi
"$OUT/test_game_protocol.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the game protocol test binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "GameProtocol + TouchCadence (the game client's pure half)"

echo "== Derive (device/server agreement on class and T) =="
(
  fail=0
#
# Same shape as GameFormat, for the derivation. The fixture is emitted by
# valar-eam-feed's scripts/emit-derivation-fixture.ts from the server's own
# derive.ts -- the function POST /votes re-derives with and refuses a mismatch
# against. So a failure here is a device that cannot commit a vote.
if [ ! -f "$ROOT/test/fixtures/derivation_fixture.h" ]; then
  echo "FAIL: test/fixtures/derivation_fixture.h is missing, so the derivation"
  echo "      agreement claim cannot be made. Regenerate it from the server repo --"
  echo "      see test/fixtures/README.md for the command."
  exit 2
fi
if ! "$CXX" $FLAGS $INCLUDES $FIXTURE_INCLUDES       "$ROOT/src/game/Derive.cpp"       "$ROOT/test/host/test_derive.cpp"       -o "$OUT/test_derive.exe" 2>"$OUT/build_derive.log"; then
  echo "FAIL: the derivation tests did not compile"
  cat "$OUT/build_derive.log"
  exit 2
fi
"$OUT/test_derive.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the derivation test binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "Derive (device/server agreement on class and T)"

# --- 1b. THE SAME TU, COMPILED FOR THE BOARD ---------------------------------
#
# RULED after <stddef.h>. The host suite proves the LOGIC; it does not prove the
# TU compiles for the device, and for one commit the header claimed it did.
# MinGW pulls size_t in through <stdint.h> transitively and the xtensa toolchain
# does not -- so the host rig was green, the header said the TU was portable,
# and the device build failed.
#
# That is a different failure from every other entry in the ledger: the check
# was working and passing for exactly what it covers, while its own description
# claimed more. A correct instrument with an inflated scope.
#
# THE FIX IS THAT THE TWO CLAIMS ARE MADE TOGETHER. Compiled here, in the same
# gate, on the same command: they cannot drift. Compiled separately -- host in
# one place, device in CI -- the host number eventually gets reported as the
# whole answer, which is precisely what happened.
#
# Compile-only (-c). Linking would need the ESP-IDF sysroot and a startup file,
# which is the coupling this rig exists to avoid; what is being asserted is that
# the source is valid for the target's toolchain and headers, and -c asserts
# exactly that and nothing it cannot back up.
echo
echo "== the same TU, for the board =="
(
  fail=0
# .exe on Windows, no suffix on Linux (CI): both spellings, so CI runs this half too.
XCXX="$(ls "$HOME"/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp32s3-elf-g++.exe \
           "$HOME"/.platformio/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp32s3-elf-g++ 2>/dev/null | head -1)"
if [ -z "$XCXX" ] || [ ! -x "$XCXX" ]; then
  # NOT SKIPPED SILENTLY. A missing cross-compiler means this run proves the
  # host half only -- which is the exact claim that was overstated -- so it is
  # reported as the rig being incomplete rather than passed over.
  echo "FAIL: no xtensa toolchain found. This run can only prove the HOST half,"
  echo "      and reporting it as a pass is the mistake this section exists for."
  echo "      Get it with:  pio run -e blipscope-s3-128"
  fail=1
else
  echo "cross:    $XCXX"
  for tu in DrillMachine GameFormat Derive KeyTurn GameProtocol; do
    if "$XCXX" $FLAGS $INCLUDES -c "$ROOT/src/game/$tu.cpp" \
         -o "$OUT/$tu.target.o" 2>"$OUT/target.log"; then
      echo "ok   $tu.cpp compiles for the ESP32-S3 with the same narrow includes"
    else
      echo "FAIL: $tu.cpp does NOT compile for the board:"
      cat "$OUT/target.log"
      fail=1
    fi
  done
fi

# --- 1c. the usage counters (README "Telemetry") ------------------------------
#
# The load-bearing assertion is that the payload CANNOT carry an identity: its
# builder takes integers, and the test asserts the rendered value is digits and
# commas with a control that it is not merely empty. Pure, so it grades here
# rather than needing a board.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_usage_report.cpp"       -o "$OUT/test_usage_report.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the usage counter tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# SC4 reads the Worker's accepted arities; SC5 reads the two published disclosures.
"$OUT/test_usage_report.exe" "$ROOT/proxy/src/metrics.ts" "$ROOT/README.md" "$ROOT/proxy/pages/support.html"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -eq 2 ]; then
  echo "FAIL: the usage test could not read metrics.ts, README.md or support.html (BLIND)"
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "the same TU, for the board"

# ---------------------------------------------------------------------------
# The Missileer clock's ON WATCH count: last value on a failed fetch, "--" only
# before the first answer, and the server's number shown as given (it already
# counts this device -- a local +1 would double it). Pure header, no -I needed.
echo
echo "== ON WATCH count (Missileer clock) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_on_watch.cpp" -o "$OUT/test_on_watch.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the on-watch tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_on_watch.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi

# ---------------------------------------------------------------------------
# The Follow label sanitiser. Exists because a charset filter allowing only
# A-Z0-9 reached a bench board and mangled every hyphenated registration:
# G-ABCD -> GABCD. The output still LOOKS like an identifier, which is what
# makes that class of bug worth a permanent test rather than a fix.
if ! "$CXX" $FLAGS $INCLUDES       "$ROOT/test/host/test_follow_label.cpp"       -o "$OUT/test_follow_label.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the follow label tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_follow_label.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  fail=1
fi
  exit "$fail"
)
note_block $? "ON WATCH count (Missileer clock)"

# --- 2. the purity gate, and the control that proves it can fire -------------
#
# Compiling no_arduino.cpp MUST fail. If it succeeds, the drill TU is no longer
# isolated and the guarantee this whole rig exists for is gone -- so a SUCCESS
# here is the failure. Stderr goes to its own file rather than /dev/null: when
# this does fire, the reason is the thing worth reading (ledger 15's rule).
# --- 1c. the follow-target privacy guard (spec 17) ---------------------------
#
# Its own selftest runs FIRST and its failure is a RIG failure, not a test
# failure: a guard that cannot fail is indistinguishable from a codebase that is
# clean, and this one has now been wrong three times -- brace-depth attribution,
# a regex with a literal backspace in it, and a per-line check that passed
# against the actual multi-line bug it was written for.
echo
echo "== follow privacy (spec 17) =="
# FOUND IS NOT THE SAME AS WORKING. On Windows, `command -v python3` resolves to
# the Microsoft Store App Execution Alias, which exists on PATH, is executable,
# and does nothing but print an advertisement and exit non-zero. Taking it and
# running the guard reported "the privacy guard's own selftest did not pass",
# i.e. the rig blaming the guard for the shell picking a stub. So each candidate
# is asked to prove it can run something before it is believed.
PY=""
for cand in python3 python py; do
  c="$(command -v "$cand" 2>/dev/null)" || continue
  [ -n "$c" ] || continue
  if "$c" -c "pass" >/dev/null 2>&1; then PY="$c"; break; fi
done
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the follow privacy guard cannot run."
  echo "      Reporting this as the rig being incomplete rather than as a pass."
  fail=1
else
  "$PY" "$ROOT/scripts/check_follow_privacy.py" --selftest
  rc=$?
  if [ "$rc" -ne 0 ]; then
    echo "FAIL: the privacy guard's own selftest did not pass. This is the RIG."
    exit 2
  fi
  "$PY" "$ROOT/scripts/check_follow_privacy.py"
  rc=$?
  if [ "$rc" -ne 0 ]; then fail=1; fi
fi
  exit "$fail"
)
note_block $? "follow privacy (spec 17)"

# No badge over another aircraft's badges, or under the screen's fixed boxes (BadgePlace.h's neighbour step, ChromeBox.h;
# registration REG_BADGES). The full sweep, then that DrawRadar really goes through it: the wiring check on the tree, and
# its five plants on copies. The sweep is the longest single test here, so its time is printed. Its sabotages (a sparse
# sweep per plant): python -I test/host/sabotage_badge_neighbour.py
echo
echo "== radar badges clear of each other and of the clock, dots and banners (BadgePlace.h, ChromeBox.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_badge_neighbour.cpp" -o "$OUT/test_badge_neighbour.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the badge-neighbour test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
t0=$(date +%s)
"$OUT/test_badge_neighbour.exe"
rc=$?
echo "  (the sweep took $(($(date +%s) - t0)) s)"
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the badge-neighbour wiring check cannot run."
  fail=1
else
  rm -rf "$OUT/badge-wired-plants"   # this block's own copies, from the last run
  "$PY" "$ROOT/scripts/check_badge_neighbour_wired.py" --root "$ROOT" --plants "$OUT/badge-wired-plants"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the badge-neighbour wiring check could not read the tree (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "radar badges clear of each other and of the clock, dots and banners (BadgePlace.h, ChromeBox.h)"

echo
echo "== touch reads: every edition through ReadTouch; the Reset row at x1/x2/x3 (REG-P4-TOUCHSCALE) =="
# The radar read the touch driver directly while every other edition went through ReadTouch (include/TouchPoll.h),
# the one place that converts the panel's pixels to the UI's. On the 4-inch (x3) its Reset row then ignored a tap on
# the row and answered one far above it (Sitting 1, 2026-12-07). The scan fails on any direct read outside its
# printed allowlist; the test grades the conversion and the Reset row's box together, red first on the old path.
# The scan is called with no root: it finds the repo from its own path (Windows Python cannot resolve an MSYS one).
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the touch-read scan cannot run."
  fail=1
else
  "$PY" "$ROOT/scripts/check_touch_reads.py" --selftest
  rc=$?
  if [ "$rc" -ne 0 ]; then
    echo "FAIL: the touch-read scan's own selftest did not pass. This is the RIG."
    exit 2
  fi
  "$PY" "$ROOT/scripts/check_touch_reads.py"
  rc=$?
  if [ "$rc" -ne 0 ]; then fail=1; fi
fi
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_touch_scale.cpp" -o "$OUT/test_touch_scale.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the touch-scale test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_touch_scale.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "touch reads + touch scale (REG-P4-TOUCHSCALE)"

echo
echo "== Missileer E-4B table (docs/missileer-e4b-table.md) =="
(
  fail=0
# The four cited E-4B addresses, and none of the four C-2A Greyhounds the table once held. The selftest includes
# the ruled sabotage -- one C-2A address put back into the REAL file's text, in memory -- and must see it fail.
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the E-4B table check cannot run."
  fail=1
else
  "$PY" "$ROOT/scripts/check_e4b_table.py" --selftest
  rc=$?
  if [ "$rc" -ne 0 ]; then
    echo "FAIL: the E-4B table check's own selftest did not pass (or the real table is wrong)."
    fail=1
  fi
  "$PY" "$ROOT/scripts/check_e4b_table.py"
  rc=$?
  if [ "$rc" -ne 0 ]; then fail=1; fi
fi
  exit "$fail"
)
note_block $? "Missileer E-4B table (docs/missileer-e4b-table.md)"

echo
echo "== purity gate =="
(
  fail=0
if "$CXX" $FLAGS $INCLUDES \
      "$ROOT/test/host/no_arduino.cpp" \
      -o "$OUT/no_arduino.exe" 2>"$OUT/no_arduino.log"; then
  echo "FAIL: test/host/no_arduino.cpp COMPILED."
  echo "      An Arduino header is reachable from the pure build, so the drill TU"
  echo "      is no longer isolated. That is D1's whole guarantee."
  fail=1
else
  # AND CONFIRM IT FAILED FOR THE RIGHT REASON -- which took two attempts, and
  # the first one is worth writing down because it is this project's signature
  # mistake sitting inside the gate that exists to prevent it.
  #
  # The first version grepped the log for "Arduino.h". Running the control for
  # this control -- widening INCLUDES to reach the real Arduino core -- the
  # build still failed, but on `freertos/FreeRTOS.h` two levels deeper, and the
  # log's first line reads "In file included from .../Arduino.h:33". The grep
  # matched. The gate printed "ok". Arduino.h was fully reachable.
  #
  # A refusal for the wrong reason is indistinguishable from success (ledger
  # 29), and here the wrong reason was the header being FOUND. So the check is
  # now for the specific not-found diagnostic, and it is anchored to the header
  # name so a deeper failure cannot satisfy it.
  if grep -qE "(fatal error|error):[[:space:]]*Arduino\.h:[[:space:]]*No such file" \
       "$OUT/no_arduino.log"; then
    echo "ok   the gate fires: Arduino.h is NOT FOUND from the pure build"
  else
    echo "FAIL: the compile refused, but not because Arduino.h was unreachable."
    echo "      A deeper failure means the header WAS found and the TU is not isolated."
    cat "$OUT/no_arduino.log"
    fail=1
  fi
fi
  exit "$fail"
)
note_block $? "purity gate"

# --- 3. no forbidden symbols crept in via some other route -------------------
#
# The include path stops a HEADER. It does not stop somebody declaring
# `extern "C" unsigned long millis();` by hand, which would compile cleanly and
# link against the core on-device. Cheap to check, and it is the obvious way
# around the gate above.
echo
echo "== forbidden symbols =="
(
  fail=0
# COMMENTS ARE STRIPPED FIRST, and the patterns require a CALL or a member
# access rather than a bare word. The first version matched the word "millis"
# inside its own explanatory comment and "micros" inside "microseconds", and
# reported the pure TU as impure -- a check that cannot pass is as useless as
# one that cannot fail, and this one failed on a file that was correct.
strip_comments() {
  sed -e 's://.*::' -e 's:^[[:space:]]*\*.*::' "$1"
}
: > "$OUT/symbols.log"
for f in "$ROOT/src/game/DrillMachine.cpp" "$ROOT/src/game/DrillMachine.h" \
         "$ROOT/src/game/GameFormat.cpp" "$ROOT/src/game/GameFormat.h"          "$ROOT/src/game/Derive.cpp" "$ROOT/src/game/Derive.h"          "$ROOT/src/game/KeyTurn.cpp" "$ROOT/src/game/KeyTurn.h"          "$ROOT/src/game/DrillPolicy.h" \
         "$ROOT/src/game/GameProtocol.cpp" "$ROOT/src/game/GameProtocol.h" \
         "$ROOT/src/game/TouchCadence.h"; do
  strip_comments "$f" \
    | grep -nE '\b(millis|micros|delay|delayMicroseconds|analogRead|digitalWrite)[[:space:]]*\(|\bSerial\.|\bESP\.|\bString[[:space:]]+[a-zA-Z_]' \
    | sed "s|^|$(basename "$f"):|" >> "$OUT/symbols.log"
done
if [ -s "$OUT/symbols.log" ]; then
  echo "FAIL: Arduino-core symbols appear in the pure TU:"
  cat "$OUT/symbols.log"
  fail=1
else
  echo "ok   no Arduino-core symbols in the pure TU"
fi
  exit "$fail"
)
note_block $? "forbidden symbols"

echo
echo "== phone alerts: a cleared ntfy address sends nothing, and serial names no aircraft (v21) =="
(
  fail=0
# The REAL senders, cut out of AircraftManager.cpp by extract_ntfy_alert.py and run against a recording network and a
# recording serial port. A piece it can't find exactly once is BLIND, never a pass.
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the phone-alert code cannot be cut out."
  exit 2
fi
"$PY" -I -B "$ROOT/test/host/extract_ntfy_alert.py" "$ROOT" "$OUT/ntfy_alert_real.inc"
rc=$?
if [ "$rc" -gt 1 ]; then
  echo "FAIL: the phone-alert test could not see what it checks (exit $rc)"
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if ! "$CXX" $FLAGS -I"$ROOT/test/host/arduino_shim" -I"$ROOT/include" -I"$OUT" "$ROOT/test/host/test_ntfy_alert.cpp" \
      -o "$OUT/test_ntfy_alert.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the phone-alert test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_ntfy_alert.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 1 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
exit "$fail"
)
note_block $? "phone alerts: a cleared ntfy address"

echo
echo "== usage report: the Follow flag (v15 item 2) =="
(
  fail=0
# Shim includes (UsageStore.h needs Arduino String + Preferences); the binary is
# handed AircraftManager.cpp so it can assert the setter is actually CALLED.
if ! "$CXX" $FLAGS -I"$ROOT/test/host/arduino_shim" "$ROOT/test/host/test_follow_flag.cpp" \
      -o "$OUT/test_follow_flag.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the follow-flag test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_follow_flag.exe" "$ROOT/src/AircraftManager.cpp"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -eq 2 ]; then
  echo "FAIL: the follow-flag test could not see what it checks (BLIND)"
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

# --- the setup screen's Wi-Fi QR (v15 item 6, 2026-09-25) --------------------
#
# The payload and the name's size on a ROUND disc, swept over every edition's
# name (parsed from DeviceIdentity.h) and every panel (parsed from the variant
# headers). A name that shrinks to nothing is invisible on the glass by
# construction, so this is a population check the bench cannot make. Its own
# include path: include/SetupQr.h + DiscGeometry.h, no hardware.
echo
if ! "$CXX" $FLAGS "$ROOT/test/host/test_wifi_qr.cpp" \
      -o "$OUT/test_wifi_qr.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Wi-Fi QR test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# The name is set in LovyanGFX's FreeSans fonts, so the test reads THEIR glyph
# tables rather than a transcription. They exist once any env has been built; if
# not, the test says BLIND (exit 2) -- never a silent skip.
GFXFF="$(ls -d "$ROOT"/.pio/libdeps/*/LovyanGFX/src/lgfx/Fonts/GFXFF 2>/dev/null | head -1)"
"$OUT/test_wifi_qr.exe" "$ROOT" "${GFXFF:-<no LovyanGFX under .pio/libdeps: run pio run once>}"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -eq 2 ]; then
  echo "FAIL: the Wi-Fi QR test could not see what it sweeps (BLIND)"
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1

# --- when the setup screen may name a failed join (JoinFailure.h SaveAttempt, v21) ---
#
# The rows are test_join_failure's F rows, run far above; their plants are here because they need Python, found below them.
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the setup screen's verdict sabotages cannot run."
  fail=1
else
  "$PY" -I "$ROOT/test/host/sabotage_join_verdict.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi

# --- an alert is never consumed unseen (AlertEdge.h, 2026-09-26) ------------
#
# Emergency and military flashes share one rule for WHEN their one-shot edge is
# spent: only once the contact is visible. The CONTROL runs the old emergency
# rule and requires it to show nothing for a contact that starts off-screen.
echo
if ! "$CXX" $FLAGS "$ROOT/test/host/test_alert_edge.cpp" -o "$OUT/test_alert_edge.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the alert-edge test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_alert_edge.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "usage report: the Follow flag (v15 item 2)"

# include/DayNight.h, Auto's day/night decision, and the first test of include/SolarDim.h's SunElevationDeg
# (docs/weatherscope-stage3.md A11.4, A12.43, A12.45): 28 checks against NOAA's algorithm (tools/weatherscope/
# daynight_ref.py's fixture) and USNO's transcribed times, then SY (no product symbol in the header) and the
# reference's --check. Its sabotages: python -I test/host/sabotage_daynight.py
echo
echo "== DayNight =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_daynight.cpp" -o "$OUT/test_daynight.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the DayNight test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_daynight.exe" "$ROOT/test/fixtures/daynight"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the DayNight test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "DayNight"
echo "== DayNight SY: no product symbol in include/DayNight.h =="
(
  fail=0
bash "$ROOT/test/host/scan_daynight_symbols.sh" "$ROOT/include/DayNight.h"
rc=$?
if [ "$rc" -ge 2 ]; then
  echo "FAIL: the SY scan did not run (exit $rc). This is the RIG, not the code."
  exit 2
elif [ "$rc" -ne 0 ]; then
  echo "  FAIL SY a product symbol in include/DayNight.h"
  fail=1
else
  echo "  ok   SY 0 hits (wx, Weather, wxpalette; case-sensitive, comments included)"
fi
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; DN-E's reference (daynight_ref.py --check) cannot be checked."
  fail=1
else
  "$PY" "$ROOT/tools/weatherscope/daynight_ref.py" --check
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "DayNight SY: no product symbol in include/DayNight.h"

# What old data looks like (include/StaleLook.h; registration REG_STALEGLOW): while the sweep is hidden the contacts
# hold one steady brightness instead of pulsing to an unseen beam and hold their place (the hold, H rows), and the stale
# banner is painted last on its own box, clear of the touch strip. The rules (G, H rows) and their wiring (W rows).
# Its plants: python -I test/host/sabotage_stale_look.py
echo
echo "== what old data looks like: steady brightness, the banner's box (StaleLook.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_stale_look.cpp" -o "$OUT/test_stale_look.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the stale-look test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_stale_look.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the stale-look wiring check cannot run."
  fail=1
else
  "$PY" -I "$ROOT/test/host/check_stale_look_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the stale-look wiring check could not read the tree (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "what old data looks like: steady brightness, the banner's box (StaleLook.h)"

# The WXC1 weather-crop decoder (include/WxCrop.h), shared by Weatherscope and the Blipscope weather
# layer, against crops the weather spike's OWN encoder wrote (test/fixtures/wx/, two references in
# MANIFEST.json). Its two sabotages run from test/host/sabotage_wx_crop.py.
echo
echo "== WxCrop =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_crop.cpp" -o "$OUT/test_wx_crop.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the WXC1 decoder test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_crop.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the WXC1 test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxCrop"

# Weatherscope Stage 1's renderer (src/weatherscope/WxRender.h) against render_ref.py's screen, byte for byte.
echo
echo "== WxRender =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_render.cpp" -o "$OUT/test_wx_render.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope renderer test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_render.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the renderer test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxRender"

# Weatherscope's palette (src/weatherscope/WxPalette.h) against the pinned MetPy table and the ruled properties
# (docs/weatherscope-stage2.md, addenda 2, 4, 5 and 8: C3 a-j; code 1 teal and C3 k-l by docs/weatherscope-stage3.md
# A10.16). Its sabotages: python -I test/host/sabotage_wx_palette.py
echo
echo "== WxPalette =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_palette.cpp" -o "$OUT/test_wx_palette.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope palette test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_palette.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the palette test did not run or could not read the pinned table (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxPalette"

# Weatherscope's theme table (src/weatherscope/WxTheme.h; docs/weatherscope-stage3.md A12.43, A12.44, A12.46): the
# light palette held to C4 (CIEDE2000 behind Sharma's 34 pairs, WCAG behind its published grey, text in RGB888 and in
# RGB565 as the panel draws it), the hold ring, and the setting's Select, parse and dim: 72 checks. C3 stays above.
# Its sabotages: python -I test/host/sabotage_wx_theme.py
echo
echo "== WxTheme =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_theme.cpp" -o "$OUT/test_wx_theme.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope theme test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_theme.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the theme test did not run or could not read its fixture (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxTheme"

# NL (docs/weatherscope-stage3.md A11.5, A12.47): no colour literal in the Weatherscope's drawing code -- every colour
# is a role in WxTheme.h. The scope is src/weatherscope/ minus WxTheme.h, WxPalette.h and bench/; the allowlist is empty.
# Its control: pointed at WxTheme.h, it must find that file's literals. Its plant: python -I test/host/sabotage_wx_themed_draw.py
echo
echo "== WxTheme NL: no colour literal in drawing code =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; NL's scan cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/scan_wx_colour_literals.py"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: NL's scan did not run (exit $rc). This is the RIG, not the code."
    exit 2
  elif [ "$rc" -ne 0 ]; then
    echo "  FAIL NL colour literals in drawing code"
    fail=1
  else
    echo "  ok   NL 0 colour literals"
  fi
  "$PY" "$ROOT/test/host/scan_wx_colour_literals.py" "$ROOT/src/weatherscope/WxTheme.h" > "$OUT/nl_control.log" 2>&1
  rc=$?
  if [ "$rc" -eq 1 ]; then
    echo "  ok   NL-control the scan finds WxTheme.h's literals: $(tail -1 "$OUT/nl_control.log")"
  else
    echo "  FAIL NL-control pointed at WxTheme.h, the scan found nothing (exit $rc): it cannot see a literal"
    fail=1
  fi
fi
  exit "$fail"
)
note_block $? "WxTheme NL: no colour literal in drawing code"

# Q51 (docs/weatherscope-stage3.md A12.49, A12.50): every sabotage driver's anchors present exactly once in the current
# tree. No plant runs and nothing compiles, so a refactor that strands a plant fails HERE, in the PR that strands it --
# sabotage_wx_layout.py's were stranded from #501 to 3.5t's t3 because nothing ran the drivers. A driver is recognised by
# its --anchors dispatch (sc.wants_anchors()); one without it is refused WITHOUT being run. sabotage_common.py (the shared
# module) and sabotage_anchors_control.py (this pass's control: a mangled anchor must turn it red) are not drivers.
echo
echo "== sabotage anchors: every test/host/sabotage_*.py --anchors =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the sabotage anchors cannot be checked."
  fail=1
else
  nd=0
  for d in "$ROOT"/test/host/sabotage_*.py; do
    b=$(basename "$d")
    case "$b" in sabotage_common.py|sabotage_anchors_control.py|sabotage_controls_control.py|sabotage_rig_control.py) continue ;; esac
    nd=$((nd + 1))
    if ! grep -q "sc.wants_anchors()" "$d"; then
      echo "  FAIL $b has no --anchors mode (refused without running it)"
      fail=1
      continue
    fi
    "$PY" "$d" --anchors > "$OUT/anchors.log" 2>&1
    rc=$?
    line=$(grep "^ANCHORS " "$OUT/anchors.log" | tail -1)
    if [ "$rc" -eq 0 ] && [ -n "$line" ]; then
      echo "  ok   $line"
    else
      echo "  FAIL $b --anchors (exit $rc):"
      cat "$OUT/anchors.log"
      fail=1
    fi
  done
  echo "  $nd driver(s) checked"
  # 3.5t t5 (A12.66 section 5): a board sabotage's plant too. It builds a scratch image, so nothing else ever runs it
  # off the bench; here a moved anchor fails the PR that moves it.
  "$PY" "$ROOT/tools/weatherscope/board/plant_s_swb.py" --anchors > "$OUT/anchors.log" 2>&1
  rc=$?
  line=$(grep "^ANCHORS " "$OUT/anchors.log" | tail -1)
  if [ "$rc" -eq 0 ] && [ -n "$line" ]; then
    echo "  ok   $line (a board plant)"
  else
    echo "  FAIL plant_s_swb.py --anchors (exit $rc):"
    cat "$OUT/anchors.log"
    fail=1
  fi
  # A12.84/A12.87: S-TW's plant, the touch supervisor's board control (its OnPoll call removed), the same way.
  "$PY" "$ROOT/tools/weatherscope/board/plant_s_tw.py" --anchors > "$OUT/anchors.log" 2>&1
  rc=$?
  line=$(grep "^ANCHORS " "$OUT/anchors.log" | tail -1)
  if [ "$rc" -eq 0 ] && [ -n "$line" ]; then
    echo "  ok   $line (a board plant)"
  else
    echo "  FAIL plant_s_tw.py --anchors (exit $rc):"
    cat "$OUT/anchors.log"
    fail=1
  fi
  "$PY" "$ROOT/test/host/sabotage_anchors_control.py"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "sabotage anchors: every test/host/sabotage_*.py --anchors"

# Q57 (docs/weatherscope-stage3.md A12.61): every sabotage driver's --control -- its unplanted run alone, building its
# suites and checking each one's count against the driver's own table, nothing planted -- so a driver that cannot run
# fails the PR that breaks it, as --anchors does for anchors (sabotage_wx_themed_draw.py read the RIG from #507 to the
# harness PR because nothing ran it). Exit 3 is SKIPPED, printed with its reason and counted apart, never passed.
# sabotage_controls_control.py is this block's own control: a copy with a stale count must turn it red.
echo
echo "== sabotage controls: every test/host/sabotage_*.py --control =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the sabotage controls cannot run."
  fail=1
else
  nd=0
  ns=0
  for d in "$ROOT"/test/host/sabotage_*.py; do
    b=$(basename "$d")
    case "$b" in sabotage_common.py|sabotage_anchors_control.py|sabotage_controls_control.py|sabotage_rig_control.py) continue ;; esac
    nd=$((nd + 1))
    if ! grep -q "sc.wants_control()" "$d"; then
      echo "  FAIL $b has no --control mode (refused without running it)"
      fail=1
      continue
    fi
    CXX="$CXX" "$PY" "$d" --control > "$OUT/control.log" 2>&1
    rc=$?
    line=$(grep "^CONTROL " "$OUT/control.log" | tail -1)
    if [ "$rc" -eq 0 ] && [ -n "$line" ]; then
      echo "  ok   $line"
    elif [ "$rc" -eq 3 ] && [ -n "$line" ]; then
      echo "  SKIP $line"
      ns=$((ns + 1))
    else
      echo "  FAIL $b --control (exit $rc):"
      cat "$OUT/control.log"
      fail=1
    fi
  done
  echo "  $nd driver(s): $((nd - ns)) run, $ns skipped"
  CXX="$CXX" "$PY" "$ROOT/test/host/sabotage_controls_control.py"
  [ "$?" -ne 0 ] && fail=1
  # A12.70: one count, one place. A driver whose CONTROL_TABLE or run path regrows a count literal fails here. The
  # lint's own control runs first (a clean driver and five mangled copies, each flagged exactly as frozen), and its
  # failure is the RIG: a lint that cannot flag is indistinguishable from drivers that are clean.
  "$PY" -I -B "$ROOT/test/host/lint_driver_counts.py" --control
  rc=$?
  if [ "$rc" -ne 0 ]; then
    echo "FAIL: the driver-count lint's own control did not pass. This is the RIG."
    exit 2
  fi
  "$PY" -I -B "$ROOT/test/host/lint_driver_counts.py"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "sabotage controls: every test/host/sabotage_*.py --control"

# A12.73: every sabotage driver IN FULL -- each plant applied, built with this run's compiler and graded against its
# frozen set -- so a driver whose plants drift fails the PR that drifts them, not the next person to run it by hand
# (themed_draw's RIG from #507; S-A2 and S-L under g++ 13.3). Any nonzero exit is a failure. sabotage_wx_towns.py needs
# the Census archives: it runs when WX_TOWNS_GAZ and WX_TOWNS_SUBEST name two files, and is SKIPPED with its reason,
# counted apart, when they don't (CI holds no archive). --control (above) stays: it names the suite and the count when a
# table drifts, which a full run's RIG line does not always do.
echo
echo "== sabotage drivers, in full: every test/host/sabotage_*.py =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the sabotage drivers cannot run."
  fail=1
else
  nd=0
  ns=0
  for d in "$ROOT"/test/host/sabotage_*.py; do
    b=$(basename "$d")
    case "$b" in sabotage_common.py|sabotage_anchors_control.py|sabotage_controls_control.py|sabotage_rig_control.py) continue ;; esac
    nd=$((nd + 1))
    if [ "$b" = sabotage_wx_towns.py ]; then
      if [ -f "${WX_TOWNS_GAZ:-}" ] && [ -f "${WX_TOWNS_SUBEST:-}" ]; then
        CXX="$CXX" "$PY" "$d" "$WX_TOWNS_GAZ" "$WX_TOWNS_SUBEST" > "$OUT/full.log" 2>&1
      else
        echo "  SKIP $b: needs the Census archives (set WX_TOWNS_GAZ and WX_TOWNS_SUBEST)"
        ns=$((ns + 1))
        continue
      fi
    else
      CXX="$CXX" "$PY" "$d" > "$OUT/full.log" 2>&1
    fi
    rc=$?
    if [ "$rc" -eq 0 ]; then
      echo "  ok   $b: $(grep -c 'AS PREDICTED' "$OUT/full.log") AS PREDICTED line(s)"
    else
      echo "  FAIL $b (exit $rc):"
      cat "$OUT/full.log"
      fail=1
    fi
  done
  echo "  $nd driver(s): $((nd - ns)) run, $ns skipped"
  # Q70 (b) (A12.88): this block's own control -- a driver keeps going past a plant it cannot grade. The
  # real sabotage_wx_logic.py, forced by SABOTAGE_FORCE_RIG at its first plant and its last, must exit 2 naming
  # that plant alone, with every other plant's line as the clean run prints it.
  CXX="$CXX" "$PY" "$ROOT/test/host/sabotage_rig_control.py"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "sabotage drivers, in full: every test/host/sabotage_*.py"

# The device's WXC1 decoder against crops the SERVER PATH made (proxy/src/wx/handler.ts over a synthetic
# WXG1; docs/wx-server.md WS7). proxy/scripts/wx-fixtures.ts writes them and workers.yml fails if they are
# stale. Its sabotage: python -I test/host/sabotage_wx_server_crops.py
echo
echo "== WX server crops =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_server_crops.cpp" -o "$OUT/test_wx_server_crops.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the WX server crop test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_server_crops.exe" "$ROOT/test/fixtures/wx/server"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the WX server crop test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WX server crops"

# K12 (docs/wx-opuk.md): the same decoder against the opuk crops -- eight UK airports over a REAL frame, served by
# /wx/cref's dispatch (test/fixtures/wx/opuk/, written by the same generator; workers.yml fails if stale).
# Its sabotage: python -I test/host/sabotage_wx_server_crops.py opuk man-161km.wxc
echo
echo "== WX opuk crops (K12) =="
(
  fail=0
"$OUT/test_wx_server_crops.exe" "$ROOT/test/fixtures/wx/opuk"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the WX opuk crop test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WX opuk crops (K12)"

# The radar's projection, extracted once (include/RadarProjection.h; docs/wx-device.md WD1), held
# bit-identical to ProjectAt's body at 788ad44 (test/host/ref_project_at.h, cut verbatim).
echo
echo "== RadarProjection =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/test/host" "$ROOT/test/host/test_radar_projection.cpp" -o "$OUT/test_radar_projection.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the radar projection test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_radar_projection.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "RadarProjection"

# The weather layer (include/WxLayer.h; WD2) against an independent inverse and the planes' projection,
# over the server-made crops.
echo
echo "== WxLayer =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_layer.cpp" -o "$OUT/test_wx_layer.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the weather layer test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_layer.exe" "$ROOT/test/fixtures/wx/server"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the weather layer test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxLayer"

# Weatherscope's legend layout (src/weatherscope/WxLegend.h) against the round-screen rules (addendum 8: G1-G4).
# Its sabotages: python -I test/host/sabotage_wx_legend.py. The board's pixels: test/fixtures/wx/legend_check.py.
echo
echo "== WxLegend =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_legend.cpp" -o "$OUT/test_wx_legend.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope legend test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_legend.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the legend test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxLegend"

# The weather fetch policy (include/WxPolicy.h; docs/wx-device.md WD3): a table and random sequences, one
# line per property. Its sabotages: python -I test/host/sabotage_wx_policy.py
echo
echo "== WxPolicy =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_policy.cpp" -o "$OUT/test_wx_policy.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the weather policy test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_policy.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxPolicy"

# The sweep over the weather, looks 3 and 4 (include/WxSweep.h; docs/wx-device.md WD6): the two colour rules over every
# colour, code and level, and the wedge rendered over a synthetic layer at 16 beam angles. Its sabotage (the opaque
# wedge restored): python -I test/host/sabotage_wx_sweep.py
echo
echo "== WxSweep =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_sweep.cpp" -o "$OUT/test_wx_sweep.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the weather sweep test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_sweep.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxSweep"

# The sweep's wedge, one copy (include/SweepWedge.h; the owner's "one constant", 2026-11-22): the device's FillWedge
# against wxsweep::Rasterise at 1,272 frames, pixel for pixel, and DrawHelpers.h read to prove DrawRadarSweep goes
# through it. Its sabotages (the device's own afterglow, a slice, the peak, main's body, the call):
# python -I test/host/sabotage_sweep_wedge.py
echo
echo "== SweepWedge =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_sweep_wedge.cpp" -o "$OUT/test_sweep_wedge.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the sweep wedge test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_sweep_wedge.exe" "$ROOT/include/DrawHelpers.h"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "SweepWedge"

# The config page's weather legend (include/WxLegendHtml.h; docs/wx-device.md WD8): the HTML the device serves, both
# looks, each swatch against the layer's own colour. Its sabotage (a swatch typed in by hand, one level off):
# python -I test/host/sabotage_wx_legend_html.py. The served page: scripts/check-wx-legend.py --url.
echo
echo "== WxLegendHtml =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_legend_html.cpp" -o "$OUT/test_wx_legend_html.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the weather legend test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_legend_html.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxLegendHtml"

# The config page's weather-look select (include/WxLookSelectHtml.h, wxs2::LookFromStored; docs/wx-device.md K1, K2):
# a shipping setting since 2026-10-29, look A by default, Daniel's labels. Its sabotages (a label one character off;
# absence read as B): python -I test/host/sabotage_wx_look_select.py.
echo
echo "== WxLookSelectHtml =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_look_select.cpp" -o "$OUT/test_wx_look_select.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the weather look select test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_look_select.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 2 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxLookSelectHtml"

# S2, the weather layer's colours (include/WxS2.h; WD4 and its addenda), for BOTH bench looks (A 40 %, B 25 %). The
# planes' colours are read from src/AircraftManager.cpp. Its sabotages: test/host/sabotage_wx_s2.py, run below.
echo
echo "== WxS2 =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_s2.cpp" -o "$OUT/test_wx_s2.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the S2 colour test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_s2.exe" "$ROOT"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the S2 test did not run or could not read the planes' colours (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the S2 sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/sabotage_wx_s2.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "WxS2"

# The avionics look (include/WxAvionics.h; docs/wx-device.md, the ruling of 2026-11-06 and its re-registration): the
# Blipscope's own table, drizzle hidden, the planes' cyan/white, and Weatherscope's table held unchanged by its hash.
# Its sabotages: test/host/sabotage_wx_avionics.py, run below.
echo
echo "== WX avionics =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_avionics.cpp" -o "$OUT/test_wx_avionics.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the avionics test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_avionics.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the avionics test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the avionics sabotages cannot run."
  fail=1
else
  CXX="$CXX" "$PY" "$ROOT/test/host/sabotage_wx_avionics.py"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "WX avionics"

echo
echo "== WX layer switch =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_layer_switch.cpp" -o "$OUT/test_wx_layer_switch.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the weather switch test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_layer_switch.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the weather switch test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
# v19's build: the flag undefined, so no stored value can turn the layer on.
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_layer_off.cpp" -o "$OUT/test_wx_layer_off.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the weather off test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_layer_off.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the weather off test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
bash "$ROOT/scripts/check-no-weather.sh" --selftest >/dev/null
if [ "$?" -ne 0 ]; then
  echo "FAIL: check-no-weather.sh --selftest"
  fail=1
fi
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the weather switch sabotages cannot run."
  fail=1
else
  CXX="$CXX" "$PY" "$ROOT/test/host/sabotage_wx_layer_switch.py"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "WX layer switch"

# The web build's kiosk and the venue's airfield (docs/web-kiosk-airfield.md): KI1-KI3 and KI5 on include/PollCadence.h,
# built as a device and as the web build; AF1-AF2 on tools/web-renderer/web/web_route.h; KW1, the call sites; KI4's
# scan selftest; and the plants, test/host/sabotage_web_kiosk.py. AF3 and KI4's wasm control run in the web workflow.
echo
echo "== Web kiosk and airfield =="
(
  fail=0
for t in test_poll_cadence:include test_poll_cadence_web:include test_web_route:tools/web-renderer/web; do
  name="${t%%:*}"; inc="${t#*:}"
  if ! "$CXX" $FLAGS -I"$ROOT/$inc" "$ROOT/test/host/$name.cpp" -o "$OUT/$name.exe" 2>"$OUT/build.log"; then
    echo "FAIL: $name did not compile"
    cat "$OUT/build.log"
    exit 2
  fi
  "$OUT/$name.exe"
  rc=$?
  if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
    echo "FAIL: $name did not run (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
done
bash "$ROOT/scripts/check-web-only.sh" --selftest >/dev/null
if [ "$?" -ne 0 ]; then
  echo "FAIL: check-web-only.sh --selftest"
  fail=1
fi
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; KW1 and the kiosk sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_web_wiring.py" "$ROOT" --selftest
  [ "$?" -ne 0 ] && fail=1
  CXX="$CXX" "$PY" "$ROOT/test/host/sabotage_web_kiosk.py"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "Web kiosk and airfield"

# The board's own share of a slower pace (docs/poll-share.md): the rule as a device and as the web build; that Update()
# asks it (check_poll_share_wired.py); and the plants (test/host/sabotage_poll_share.py), each with its own red rows.
echo
echo "== The board's own share of a slower pace (PollCadence.h) =="
(
  fail=0
for name in test_poll_share test_poll_share_web; do
  if ! "$CXX" $FLAGS "$ROOT/test/host/$name.cpp" -o "$OUT/$name.exe" 2>"$OUT/build.log"; then
    echo "FAIL: $name did not compile"
    cat "$OUT/build.log"
    exit 2
  fi
  "$OUT/$name.exe"
  rc=$?
  if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
    echo "FAIL: $name did not run (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
done
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the share's wiring check and sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_poll_share_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the wiring check could not read the source (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/sabotage_poll_share.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "the board's own share of a slower pace"

# The night the panel dims for (docs/no-location-dim.md): the rule; that the dim and the auto card ask it with the saved
# location (check_dim_night_wired.py); and the plants (test/host/sabotage_dim_night.py), each with its own red rows.
echo
echo "== The night the panel dims for (DimNight.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_dim_night.cpp" -o "$OUT/test_dim_night.exe" 2>"$OUT/build.log"; then
  echo "FAIL: test_dim_night did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_dim_night.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: test_dim_night did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the dim's wiring check and sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_dim_night_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the wiring check could not read the source (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/sabotage_dim_night.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "the night the panel dims for"

# A percent sign in a saved box (docs/config-percent.md): the library's placeholder routine over the real settings page;
# that the page's file uses the one HtmlEscape (check_config_percent_wired.py); and the plants
# (test/host/sabotage_config_percent.py), each with its own red rows.
echo
echo "== A percent sign in a saved settings box (HtmlEscape.h) =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/test/host/arduino_shim" "$ROOT/test/host/test_config_percent.cpp" \
      -o "$OUT/test_config_percent.exe" 2>"$OUT/build.log"; then
  echo "FAIL: test_config_percent did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_config_percent.exe" "$ROOT/src/ConfigurationWebServer.cpp"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: test_config_percent did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the page's wiring check and sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_config_percent_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the wiring check could not read the source (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/sabotage_config_percent.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "a percent sign in a saved settings box"

# The MQTT task's waits (include/MqttWait.h): the pause and the gaps; that MqttPublisher uses them and the reply wait fits under
# the watchdog (check_mqtt_wait_wired.py); and the plants (test/host/sabotage_mqtt_wait.py), each with its own red rows.
echo
echo "== The MQTT waits: a silent broker cannot hold core 0 (MqttWait.h) =="
(
  fail=0
for name in test_mqtt_wait; do
  if ! "$CXX" $FLAGS "$ROOT/test/host/$name.cpp" -o "$OUT/$name.exe" 2>"$OUT/build.log"; then
    echo "FAIL: $name did not compile"
    cat "$OUT/build.log"
    exit 2
  fi
  "$OUT/$name.exe"
  rc=$?
  if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
    echo "FAIL: $name did not run (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
done
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the MQTT waits' wiring check and sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_mqtt_wait_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the wiring check could not read the source (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/sabotage_mqtt_wait.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "the MQTT waits"

# WD5o, the dot marker's black outline (docs/wx-device.md, WD5 addendum 3): the construction is read from
# src/AircraftManager.cpp and rasterised with LovyanGFX's fillCircle, ported. The bench cannot grade it, since
# markers are triangles by default. Its sabotages: test/host/sabotage_wx_outline.py, run below.
echo
echo "== WX outline =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_wx_outline.cpp" -o "$OUT/test_wx_outline.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the outline test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_outline.exe" "$ROOT"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the outline test did not run or could not read the marker block (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the outline sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/sabotage_wx_outline.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "WX outline"

# The ghosts rule (include/PictureAge.h): a picture older than the one on screen is never merged, and "Look up!" never
# fires from a picture older than MAX_PICTURE_AGE_S on arrival or while the board is past its Aging point. The test
# holds the arithmetic; check_picture_age_wired.py proves ConsumeFetchResult and IsOverhead ask it; the sabotages
# (test/host/sabotage_picture_age.py) break each rule once and must see exactly the named cases go red.
echo
echo "== the ghosts rule: picture age (PictureAge.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_picture_age.cpp" -o "$OUT/test_picture_age.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the picture age tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_picture_age.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the picture age tests did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if ! "$CXX" $FLAGS "$ROOT/test/host/test_http_date.cpp" -o "$OUT/test_http_date.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the HTTP Date tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_http_date.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the HTTP Date tests did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the ghosts rule's wiring check and sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_picture_age_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the wiring check could not read the source (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/sabotage_picture_age.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "the ghosts rule: picture age"

# Emergency codes (include/EmergencyCode.h): an alert needs two reports in a row, at most 5 minutes apart. The test holds the rule;
# check_emergency_wired.py proves every place that acts on an emergency asks it and nothing reads the code itself; the
# sabotages (test/host/sabotage_emergency_code.py) break each part once and must see exactly the named cases go red.
echo
echo "== emergency codes: two reports in a row (EmergencyCode.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_emergency_code.cpp" -o "$OUT/test_emergency_code.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the emergency code tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_emergency_code.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the emergency code tests did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the two-report rule's wiring check and sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_emergency_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the wiring check could not read the source (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/sabotage_emergency_code.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "emergency codes: two reports in a row"

# The gold NEW (include/NewFlags.h): only the three nearest aircraft that qualify carry it. The test holds the rule;
# check_new_flags_wired.py proves DrawRadar asks it, and that NEAR measures with the same distance; the sabotages
# (test/host/sabotage_new_flags.py) break each part once and must see exactly the named cases go red.
echo
echo "== NEW on the three nearest (NewFlags.h) =="
(
  fail=0
if ! "$CXX" $FLAGS "$ROOT/test/host/test_new_flags.cpp" -o "$OUT/test_new_flags.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the NEW flag tests did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_new_flags.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the NEW flag tests did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the NEW flag's wiring check and sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_new_flags_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the wiring check could not read the source (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/sabotage_new_flags.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "NEW on the three nearest"

# The highlight list's matching rule (include/PrefixMatch.h, HIGHLIGHT_FINAL a3) is the watchlist's rule, written twice
# in v21. Every case runs through the matcher AND through the real ClassifyWatchlist, cut out of AircraftManager.cpp by
# extract_classify_watchlist.py (not found exactly once = BLIND, never a pass), so the two copies cannot drift apart
# unseen. -I include and -I $OUT for this binary only: the header comes by -I so sabotage_prefix_match.py (run in the
# full-driver pass) can swap in a planted copy, and $OUT holds the cut .inc.
echo
echo "== highlight matcher = the watchlist's rule (PrefixMatch.h against the real ClassifyWatchlist) =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the watchlist's rule cannot be cut out."
  exit 2
fi
"$PY" -I -B "$ROOT/test/host/extract_classify_watchlist.py" "$ROOT" "$OUT/classify_watchlist_real.inc"
rc=$?
if [ "$rc" -ne 0 ]; then
  echo "FAIL: the matcher test could not see the watchlist's rule (exit $rc)"
  exit 2
fi
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$OUT" "$ROOT/test/host/test_prefix_match.cpp" \
      -o "$OUT/test_prefix_match.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the matcher test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_prefix_match.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 1 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
exit "$fail"
)
note_block $? "highlight matcher = the watchlist's rule"

# T-A1 (HIGHLIGHT_FINAL a5): the highlight list never reaches a tone, an ntfy POST or an MQTT message. The check walks up
# from the three sinks to every function that reaches one, requires that set to equal its FROZEN list (a new alert path
# fails here until someone reads it), and finds no highlight symbol in any of them or in MqttPublisher.cpp. Its control
# (the walker found ProcessAlerts and PublishMqttEvents) failing is BLIND, exit 2: the RIG, never a pass. Its plants:
# python -I test/host/sabotage_highlight_quiet.py (run in the full-driver pass).
echo
echo "== highlight is never an alert: no tone, ntfy or MQTT (scripts/check_highlight_quiet.py) =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the quiet check cannot run."
  exit 2
fi
"$PY" -I -B "$ROOT/scripts/check_highlight_quiet.py" "$ROOT"
rc=$?
if [ "$rc" -ge 2 ]; then
  echo "FAIL: the quiet check could not see the alert code (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
exit "$fail"
)
note_block $? "highlight is never an alert"

# The highlight colors (include/HighlightColors.h) are chosen by this test's written rule, not by hand: each at least
# delta-E 25 from every color the radar already uses, and the table exactly his pick from the rule's choice (teal alone,
# his word of 22 Dec), with an unset hl-color rendering teal. Its control, watchlist amber vs military orange, must be
# refused. -I include for this binary only: the header comes by -I so
# sabotage_highlight_colors.py (the full-driver pass) can swap in a planted copy.
echo
echo "== highlight colors: far from every taken color, chosen by the rule (HighlightColors.h) =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_highlight_colors.cpp" \
      -o "$OUT/test_highlight_colors.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the color test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_highlight_colors.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 1 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
exit "$fail"
)
note_block $? "highlight colors"

echo
echo "== highlight page: the tick rule, the stored form, the custom box, the color index, one airline table, no color choice =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_highlight_page.cpp" \
      -o "$OUT/test_highlight_page.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the page test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_highlight_page.exe" "$ROOT/src/ConfigurationWebServer.cpp"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 1 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
exit "$fail"
)
note_block $? "highlight page"

# The live count under the "Also color" box (the owner's word of 17 Dec: "live count: yes, with the long-entry note").
# highlight_count_page.mjs lifts the page's own script out of src/ConfigurationWebServer.cpp and runs it under node on a
# corpus; test_highlight_count.cpp grades what it shows against the save, computed through include/PrefixMatch.h. No
# node is the RIG, never a pass. Its plants: python -I test/host/sabotage_highlight_count.py (the full-driver pass).
echo
echo "== highlight live count: the page's script against the save's rule (PrefixMatch.h) =="
(
  fail=0
if ! command -v node >/dev/null 2>&1; then
  echo "FAIL: no node found; the page's script cannot run. This is the RIG, not the code."
  exit 2
fi
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_highlight_count.cpp" \
      -o "$OUT/test_highlight_count.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the live-count grader did not compile"
  cat "$OUT/build.log"
  exit 2
fi
node "$ROOT/test/host/highlight_count_page.mjs" "$ROOT/src/ConfigurationWebServer.cpp" "$OUT/highlight_count.txt"
rc=$?
if [ "$rc" -ne 0 ]; then
  echo "FAIL: the page's script could not be lifted or run (exit $rc). This is the RIG, not the code."
  exit 2
fi
"$OUT/test_highlight_count.exe" "$OUT/highlight_count.txt"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -gt 1 ]; then
  echo "FAIL: the binary did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
exit "$fail"
)
note_block $? "highlight live count"

# The black edge, painted from a kept shape (include/MarkerShape.h): pixel for pixel the marker and its 8 black copies.
# "Today" is src/AircraftManager.cpp's own text, cut out by cut_marker.py, which also checks the wiring (W1).
echo
echo "== Marker shapes =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the marker cannot be cut from the source."
  exit 2
fi
"$PY" -I -B "$ROOT/test/host/cut_marker.py" "$ROOT" "$OUT/today_marker.inc"
rc=$?
[ "$rc" -ge 2 ] && { echo "FAIL: the marker could not be cut from the source (exit $rc). This is the RIG, not the code."; exit 2; }
[ "$rc" -ne 0 ] && fail=1
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$OUT" "$ROOT/test/host/test_marker_shape.cpp" -o "$OUT/test_marker_shape.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the marker shape test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_marker_shape.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the marker shape test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
CXX="$CXX" "$PY" -I -B "$ROOT/test/host/sabotage_marker_shape.py"
[ "$?" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "Marker shapes"

# The same scratch through the REAL LovyanGFX (REG_REAL_LGFX.txt, the K stop of 2026-12-13): the port above could not show
# that setBuffer(..., 8) leaves the library writing two bytes a pixel. markershape::AttachScratch sets the depth first;
# check_setbuffer_depth.py makes every setBuffer below 16 bits go through it, and the test holds it to the library with guard
# bytes. The library is .pio/libdeps' copy, its version checked against the pin; none or another version is BLIND (exit 2).
# Unlike the Marker shapes block above, this block does NOT call its sabotage driver (sabotage_marker_scratch_lgfx.py):
# the glob loops (sabotage controls, sabotage drivers in full) already run it twice, and each run builds the library
# again. A third call adds that time and no coverage (fe's ruling, 2026-12-13). The asymmetry is deliberate.
echo
echo "== Marker scratch through the real LovyanGFX =="
(
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the wiring check and the marker cut cannot run."
  exit 2
fi
bash "$ROOT/test/host/run_marker_scratch_lgfx.sh" "$CXX" "$PY" "$OUT"
)
note_block $? "Marker scratch (real LovyanGFX)"

echo
echo "== WX wiring: the switch's default, and GetBytes' body (docs/wx-device.md, WD5b and WD5t4) =="
(
  fail=0
# Read from the source: "wx-layer" is ON by default in both of its readers, and GetBytes holds no String body.
# The selftest plants one break per check in a copy and requires exactly that check to go red.
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the weather wiring cannot be checked."
  fail=1
else
  "$PY" "$ROOT/test/host/check_wx_wiring.py" "$ROOT"
  [ "$?" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/check_wx_wiring.py" "$ROOT" --selftest
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "WX wiring: the switch's default, and GetBytes' body (docs/wx-device.md, WD5b and WD5t4)"

echo
echo "== Config save: no toggle counted that the page never renders (the v20 'left unchanged' fix) =="
(
  fail=0
# Read from the source, for the shipping radar env (platformio.ini, -D only) and the same + WX_LAYER_SHIPS: every
# SaveToggle compiled into a build has a checkbox in that build, so a full-form save counts nothing as "left
# unchanged". The selftest first: each of its plants must turn exactly its own assertion red.
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the config save's vocabulary cannot be checked."
  fail=1
else
  "$PY" "$ROOT/test/host/check_save_vocab.py" "$ROOT" --selftest
  [ "$?" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/check_save_vocab.py" "$ROOT"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "Config save: no toggle counted that the page never renders (the v20 'left unchanged' fix)"

# v21: a setting the store refused is said, never "Saved". The shipping include/CheckedPrefs.h on a made-up store with a
# limit; that /save, /location and /enroll-key use it and answer it first (check_saved_wired.py); and the plants
# (test/host/sabotage_checked_prefs.py), each with its own red rows.
echo
echo "== Config save: a setting that was not stored is said (CheckedPrefs.h) =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/test/host/nvs_shim" -I"$ROOT/test/host/arduino_shim" -I"$ROOT/include" "$ROOT/test/host/test_checked_prefs.cpp" -o "$OUT/test_checked_prefs.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the checked-prefs test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_checked_prefs.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the checked-prefs test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the save handlers' wiring check and sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_saved_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the wiring check could not read the source (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/sabotage_checked_prefs.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "Config save: a setting that was not stored is said"

# v21: a Wi-Fi or factory reset clears the persisted join failure (REG_RESET_JOIN, 2026-12-22). The REAL
# src/FactoryReset.cpp on a namespaced made-up store (test/host/reset_shim/), and the REAL SetupTitle.h choosing the
# setup title from what is left; the plants are test/host/sabotage_reset_join.py, run by the sabotage passes below.
# C++17 for this block only: FactoryReset.cpp uses `if constexpr`, which a compiler older than GCC 7 cannot compile
# (MinGW 5.1.0 is one). That failure is the compiler's, never a pass; CI's g++ builds it.
echo
echo "== Reset: a Wi-Fi or factory reset clears the join failure (FactoryReset.cpp) =="
(
if ! "$CXX" $FLAGS -std=c++17 -I"$ROOT/test/host/reset_shim" -I"$ROOT/include" "$ROOT/test/host/test_reset_join.cpp" \
      "$ROOT/src/FactoryReset.cpp" -o "$OUT/test_reset_join.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the reset-join test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_reset_join.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the reset-join test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "Reset: a Wi-Fi or factory reset clears the join failure"

# v21, H1: a Save that fails does not cost the Wi-Fi that worked. The REAL include/WifiKeep.h against a made-up driver with
# its own RAM and flash, then its call sites read from the source. Its plants: test/host/sabotage_wifi_keep.py, run by the
# sabotage passes.
echo
echo "== Wi-Fi: a Save that fails keeps the network that worked (WifiKeep.h) =="
(
if ! "$CXX" $FLAGS "$ROOT/test/host/test_wifi_keep.cpp" -o "$OUT/test_wifi_keep.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Wi-Fi keep test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wifi_keep.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the Wi-Fi keep test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the wiring check cannot run."
  exit 2
fi
"$PY" -I "$ROOT/test/host/check_wifi_keep_wired.py" "$ROOT" || exit 1
exit "$rc"
)
note_block $? "Wi-Fi: a Save that fails keeps the network that worked"

echo
echo "== the auto card (#427): a silent open, the idle close spares it, and the v20 fixture =="
(
  fail=0
# S1/S3/S4 read AircraftManager.cpp: the auto open makes no claim, count, tone, ntfy, MQTT or NVS write, Update()'s
# 3-minute idle close spares an untouched auto card, and the card asks "Look up!"'s age rule (each with a CONTROL; exit
# 2 = the rig). The fixture check compares against the v20 tag where it resolves, else against the fixture's pinned sha
# (CI's checkout carries no tags).
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the auto card's source checks cannot run."
  fail=1
else
  "$PY" -I "$ROOT/test/host/check_autocard_open.py" "$ROOT"
  rc=$?
  [ "$rc" -eq 2 ] && exit 2
  [ "$rc" -ne 0 ] && fail=1
  # Each rule broken once, here and in AutoCard.h: exactly the named checks go red.
  "$PY" -I "$ROOT/test/host/sabotage_autocard.py" "$ROOT" "$CXX"
  rc=$?
  [ "$rc" -eq 2 ] && exit 2
  [ "$rc" -ne 0 ] && fail=1
  "$PY" -I "$ROOT/test/host/gen_v20_form_checkboxes.py" "$ROOT" --check
  rc=$?
  [ "$rc" -eq 2 ] && exit 2
  [ "$rc" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "the auto card (#427): silent open, idle close spares it, v20 fixture"

# WD5e's bench analysis (scripts/wx-fb-check.py; docs/wx-device.md, WD5 addendum 4) is graded here on synthetic
# frames, one verdict each, so it is known to fail, refuse and go blind before it ever reads a real capture.
echo
echo "== WX frame check (WD5e's analysis, selftest) =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the frame check's selftest cannot run."
  fail=1
else
  "$PY" "$ROOT/scripts/wx-fb-check.py" --selftest
  [ "$?" -ne 0 ] && fail=1
  # Its glyphs come from a fixture, so it needs no .pio. Here the fixture is held to the LovyanGFX version platformio.ini
  # pins and, where a build has fetched the library, to its font.
  "$PY" -I "$ROOT/scripts/wx-fb-check.py" --glyphs
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "WX frame check (WD5e's analysis, selftest)"

# The frame check's highlight test ports include/BadgePlace.h to Python (a THIRD copy of the rule, REG-BADGE-128
# Correction 11). The port is held to the rule itself here: badge_place_dump.cpp is BadgePlace.h with no other logic,
# fed the port's own cases -- every position on the 240 square times every badge set -- and the two are compared WHOLE
# line by whole line. Its sabotage (that the comparison can fail): python -I test/host/sabotage_badge_port.py
echo
echo "== badge port parity: wx-fb-check.py's port of BadgePlace.h against the C++ (every position, every badge set) =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the badge port's parity cannot run."
  exit 2
fi
if ! "$CXX" $FLAGS "$ROOT/test/host/badge_place_dump.cpp" -o "$OUT/badge_place_dump.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the badge-place dump did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$PY" -I "$ROOT/scripts/wx-fb-check.py" --parity "$OUT/badge_place_dump.exe"
rc=$?
if [ "$rc" -gt 1 ]; then
  echo "FAIL: the parity could not run (exit $rc). This is the RIG, not the port."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "badge port parity: wx-fb-check.py's port of BadgePlace.h against the C++ (every position, every badge set)"

# Weatherscope's feed interfaces (src/weatherscope/WxFeeds.h) against fakes, with no Arduino core and no stored
# implementation (docs/weatherscope-stage3.md A6.2, D1). Its sabotage: python -I tools/weatherscope/s32/s32.py d1host --sabotage
echo
echo "== WxFeeds =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_feeds.cpp" -o "$OUT/test_wx_feeds.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope feed-interface test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_feeds.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the feed-interface test did not run or could not read its fixture (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxFeeds"

# The OTA identity record and the accept rule (include/OtaIdentity.h; docs/weatherscope-stage3.md A12.103, A12.104):
# the real heads, every parse rule, and the two matrices over today's identities (test/fixtures/ota/identities.txt,
# which CI's ota-identity job holds equal to the fleet). Its sabotages: python -I test/host/sabotage_ota_identity.py
echo
echo "== OTA identity: the record and the accept rule (OtaIdentity.h) =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_ota_identity.cpp" -o "$OUT/test_ota_identity.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the OTA identity test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_ota_identity.exe" "$ROOT/test/fixtures/ota"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the OTA identity test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "OTA identity: the record and the accept rule (OtaIdentity.h)"

# The model a device names itself by, X-Blip-Model (include/OtaIdentity.h, ota::ModelString; docs/weatherscope-stage4.md
# S4.5): M1 over every row of test/fixtures/ota/identities.txt, so the count follows the fleet, and M1b, a short buffer
# refused rather than cut. Its sabotages: python -I test/host/sabotage_ota_model.py
echo
echo "== OTA model: X-Blip-Model is the OTA identity (OtaIdentity.h) =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_ota_model.cpp" -o "$OUT/test_ota_model.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the OTA model test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_ota_model.exe" "$ROOT/test/fixtures/ota"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the OTA model test did not run or could not read its table (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "OTA model: X-Blip-Model is the OTA identity (OtaIdentity.h)"

# The install decision (include/OtaInstall.h; A1.3's O7 and O10, A12.104): a refused image makes no flash call --
# asserted on a boot HISTORY, since the withdrawn design switches back and a final state would pass it.
# The binary is NOT named after the source: Windows' installer detection makes a 32-bit .exe whose name contains
# "install" (MinGW's) demand elevation, and it exits 126 "Permission denied" without running.
# Its sabotages: python -I test/host/sabotage_ota_install.py
echo
echo "== OTA install: a refused image never touches flash (OtaInstall.h) =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_ota_install.cpp" -o "$OUT/test_ota_decision.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the OTA install test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_ota_decision.exe" "$ROOT/test/fixtures/ota"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the OTA install test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "OTA install: a refused image never touches flash (OtaInstall.h)"

# v21 (include/OtaCerts.h): the store every OTA connection is verified against, read off the real header -- its ten roots
# by DER hash, in order -- and the captured chains (test/fixtures/ota_roots/) verified against it by openssl, trust taken
# only from the store, the clock held at the fixtures' attime. No network. It proves what OpenSSL concludes; the device's
# mbedTLS is checked on the bench. Its plants (test/host/sabotage_ota_roots.py) run in the drivers' passes above.
echo
echo "== OTA roots: the pinned store and the captured chains (OtaCerts.h) =="
(
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the OTA roots check cannot run. This is the RIG, not the code."
  exit 2
fi
"$PY" -I -B "$ROOT/test/host/check_ota_roots.py" "$ROOT" "$OUT"
w=$?
if [ "$w" -ge 2 ]; then
  echo "FAIL: the OTA roots check could not run (exit $w). This is the RIG, not the code."
  exit 2
fi
exit "$w"
)
note_block $? "OTA roots: the pinned store and the captured chains (OtaCerts.h)"

echo
echo "== pre-build patches: which libraries count as declared (docs/prebuild-patches.md, T2) =="
(
  fail=0
# The rule that decides "FATAL" vs "not a dependency" when a patch target is missing. It errs
# toward FATAL: a library is declared if its name appears anywhere in a lib_deps entry.
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the pre-build patch rule cannot be checked."
  fail=1
else
  "$PY" "$ROOT/scripts/prebuild_patch.py" --selftest
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "pre-build patches: which libraries count as declared (docs/prebuild-patches.md, T2)"

# Weatherscope's screen logic (src/weatherscope/WxLogic.h) against its frozen truth tables, docs/weatherscope-stage3.md
# A8.2 and A8.8: 118 named cases, plus RK on the real KDFW crop against ring_ref.py's independent value. Its 24
# sabotages: python -I test/host/sabotage_wx_logic.py
echo
echo "== WxLogic =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_logic.cpp" -o "$OUT/test_wx_logic.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope logic test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_logic.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the logic test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; RK's reference (ring_ref.py --check) cannot be checked."
  fail=1
else
  "$PY" "$ROOT/test/fixtures/wx/ring_ref.py" --check
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "WxLogic"

# Weatherscope's loop crops (test/fixtures/wx/loop/) graded by the device decoder against the encoder's own cells,
# docs/weatherscope-stage3.md A8.10 and A8.13: D2-D4. Its sabotages: python -I test/host/sabotage_wx_loop.py
echo
echo "== WxLoop =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_wx_loop.cpp" -o "$OUT/test_wx_loop.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope loop test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_loop.exe" "$ROOT/test/fixtures/wx/loop"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the loop test did not run or could not read its fixtures (exit $rc). This is the RIG, not the data."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxLoop"

# Weatherscope's town subset (src/weatherscope/WxTowns.h) through LabelText, docs/weatherscope-stage3.md A8.14: D6(b).
# D6(a), regeneration, needs the Census zip: tools/weatherscope/towns/make_towns.py <zip> --check. Its sabotages:
# python -I test/host/sabotage_wx_towns.py <zip>
echo
echo "== WxTowns =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_towns.cpp" -o "$OUT/test_wx_towns.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope towns test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_towns.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the towns test did not run (exit $rc). This is the RIG, not the data."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxTowns"

# Weatherscope's four scenarios (src/weatherscope/WxScenarios.h) through Choose and the text functions, against
# scenarios.py's reference, docs/weatherscope-stage3.md A8.15: K3. Its sabotages:
# python -I test/host/sabotage_wx_scenarios.py
echo
echo "== WxScenarios =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_scenarios.cpp" -o "$OUT/test_wx_scenarios.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope scenarios test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_scenarios.exe" "$ROOT/test/fixtures/wx/loop"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the scenarios test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; K3's reference (scenarios.py --check) cannot be checked."
  fail=1
else
  "$PY" "$ROOT/tools/weatherscope/loop/scenarios.py" --check
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "WxScenarios"

# Weatherscope's loop frames through the device's render path (WxCrop.h + WxRender.h) against render_ref.py's
# screens (test/fixtures/wx/loop/screens.ref.json), docs/weatherscope-stage3.md A8.16: K2. The reference's own
# --check needs a spike checkout: tools/weatherscope/loop/screens_ref.py <spike> --check. Its sabotages:
# python -I test/host/sabotage_wx_loop_render.py
echo
echo "== WxLoopRender =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_loop_render.cpp" -o "$OUT/test_wx_loop_render.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope loop render test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_loop_render.exe" "$ROOT/test/fixtures/wx/loop"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the loop render test did not run or could not read its fixtures (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxLoopRender"

# Weatherscope's screen layer (src/weatherscope/WxScreens.h): the stored-mode cycle, titles and clock,
# docs/weatherscope-stage3.md A8.20 as A9.10 re-registered it: 15 cases, and A12.53's CY8 and CY9: 17. Its sabotages:
# python -I test/host/sabotage_wx_screens.py
echo
echo "== WxScreens =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_screens.cpp" -o "$OUT/test_wx_screens.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope screens test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_screens.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the screens test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxScreens"

# Weatherscope 3.5a's layout rules (src/weatherscope/WxScreens.h, WxRaster.h): labels, rings, the state line,
# the time, the warning texts, the arrow and zoom, docs/weatherscope-stage3.md A9.10: 73 cases. Its sabotages:
# python -I test/host/sabotage_wx_layout.py. Whole frames are the K rows'.
echo
echo "== WxLayout =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_layout.cpp" -o "$OUT/test_wx_layout.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope layout test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_layout.exe" "$ROOT/test/fixtures/wx/loop"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the layout test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxLayout"

# Weatherscope 3.5b's device code (docs/weatherscope-stage3.md A10.11, as A12.39 restates it): the BMPK reader
# (include/BasemapPackage.h), the basemap rasteriser (WxBasemap.h), the fold, the basemap key and the peaks -- the
# test's kCases named cases, in its kFamilies (S4.30: checked every run, so no count is typed here). Its sabotages:
# python -I test/host/sabotage_wx_basemap.py
echo
echo "== WxBasemap =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_basemap.cpp" -o "$OUT/test_wx_basemap.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope basemap test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_basemap.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the basemap test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxBasemap"

# The Blipscope's map layer, step M (docs/blipscope-map-client-steps.md): include/MapLayer.h held to CM1-CM8, CM10 and
# CM11 (160 cases), and CM9, the theme table against the plan's section 4 (check_map_layer.py). Its sabotages:
# python -I test/host/sabotage_map_layer.py (13 plants, each failing exactly its set; run by the driver blocks below).
echo
echo "== MapLayer =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_map_layer.cpp" -o "$OUT/test_map_layer.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the map layer test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_map_layer.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the map layer test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; CM9 cannot run."
  fail=1
else
  "$PY" -I "$ROOT/test/host/check_map_layer.py"
  rc=$?
  [ "$rc" -ge 2 ] && { echo "FAIL: CM9's check did not run (exit $rc). This is the RIG."; exit 2; }
  [ "$rc" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "MapLayer"

# The Blipscope's map fetch, step A (docs/blipscope-map-client-steps.md): include/MapQuery.h and include/MapPolicy.h
# held to CA1-CA11 (42 cases, against the route's bounds read from proxy/src/basemap/), and CA12-CA14 read from the
# source (check_map_fetch.py). Its sabotages: python -I test/host/sabotage_map_fetch.py (23 plants, each failing exactly
# its set; run by the driver blocks below).
echo
echo "== MapFetch =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_map_fetch.cpp" -o "$OUT/test_map_fetch.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the map fetch test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_map_fetch.exe" "$ROOT"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the map fetch test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; CA12-CA14 cannot run."
  fail=1
else
  "$PY" -I "$ROOT/test/host/check_map_fetch.py" "$ROOT"
  rc=$?
  [ "$rc" -ge 2 ] && { echo "FAIL: CA12-CA14's check did not run (exit $rc). This is the RIG."; exit 2; }
  [ "$rc" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "MapFetch"

# The map package's exact-cap boundary (include/BodyCap.h): GetBytes' two size-cap decisions, moved into a header so
# this runs them: exactly cap ACCEPTED and cap + 1 REFUSED, on the Content-Length and the chunked path
# (test_body_cap.cpp), and GetBytes read to prove it holds no cap decision of its own (check_body_cap.py). A package at
# its cap is live (map-server, 2026-11-22). Its sabotages: python -I test/host/sabotage_body_cap.py
echo
echo "== BodyCap =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_body_cap.cpp" -o "$OUT/test_body_cap.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the body cap test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_body_cap.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the body cap test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; BC-SRC cannot run."
  fail=1
else
  "$PY" -I "$ROOT/test/host/check_body_cap.py" "$ROOT"
  rc=$?
  [ "$rc" -ge 2 ] && { echo "FAIL: BC-SRC's check did not run (exit $rc). This is the RIG."; exit 2; }
  [ "$rc" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "BodyCap"

# The screen-speed switch's pure part (include/DispSpeed.h; the owner, 2026-11-28: "switch: in v20", "default: auto"):
# the key's value -> the boot clock (an unreadable value boots STANDARD, never fast), the save (a change reboots once;
# the same value, and a never-saved board's first save of "auto", do not; a value outside the three is refused) and the
# page's shown value (test_disp_speed.cpp, 18 named rows). Its plants: python -I test/host/sabotage_disp_speed.py
echo
echo "== DispSpeed =="
(
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_disp_speed.cpp" -o "$OUT/test_disp_speed.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the screen-speed switch test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_disp_speed.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the screen-speed switch test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "DispSpeed"

# The Blipscope's map draw, step B (docs/blipscope-map-client-steps.md): check_map_draw.py holds CD4 (CB10's refusal is
# present wherever a draw region is, and BLIPSCOPE_MAP_STEP_C is defined nowhere but step C's header); CD1-CD3 join it
# with the draw files. Its sabotages: python -I test/host/sabotage_map_draw.py (run by the driver blocks below).
echo
echo "== MapDraw =="
(
  if [ -z "$PY" ]; then
    echo "FAIL: no WORKING python found; CD4 cannot run."
    exit 1
  fi
  "$PY" -I "$ROOT/test/host/check_map_draw.py" "$ROOT"
  rc=$?
  [ "$rc" -ge 2 ] && { echo "FAIL: the map draw check did not run (exit $rc). This is the RIG."; exit 2; }
  exit "$rc"
)
note_block $? "MapDraw"

# The Blipscope's place names, step B (docs/blipscope-map-client-steps.md, "MapPlaces.h (CB6-CB8)"): include/MapPlaces.h
# held to CB6 (the registered counts over KJAC, KSFO and Bend, every ladder step and 8 rotations, and the rule's
# properties) and CB7 (the anchors against Build's mapping and radarproj::Project): 32 cases. CB8 and CB8b are source
# rows in check_map_draw.py (the MapDraw block). Its sabotages: python -I test/host/sabotage_map_places.py (run by the
# driver blocks below).
echo
echo "== MapPlaces =="
(
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_map_places.cpp" -o "$OUT/test_map_places.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the place-name test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_map_places.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the place-name test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "MapPlaces"

# The Blipscope's composer and stale test, step B (docs/blipscope-map-client-steps.md, "MapCompose.h (CB1-CB5, CB9,
# CB11)" and Q-MC14's re-freeze): include/MapCompose.h held to its 28 rows (step C: CB9 slice and spans) over the KJAC fixture -- S3's order, the byte
# order, no allocation before a package, the key (one Build per changed input, none per frame, a failed Build not
# retried), one compose per weather change, all-or-none allocation with Forget and growth, and the names refused over
# 128 airports. Its sabotages: python -I test/host/sabotage_map_compose.py (run by the driver blocks below).
echo
echo "== MapCompose =="
(
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_map_draw.cpp" -o "$OUT/test_map_draw.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the composer test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_map_draw.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the composer test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "MapCompose"

# The radar map scaled up for a bigger screen (REG-UPSCALE U1, U1c, U1t, U2, C1): include/UpscaleSmooth.h against a double-precision
# reference, on random and edged pictures and the three map fixtures, at scale 2 and 3, with nearest neighbour as the control that must
# fail; and MapCompose.h's Compose at any size.
echo
echo "== the map scaled up smoothly (UpscaleSmooth.h) =="
(
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_upscale_smooth.cpp" -o "$OUT/test_upscale_smooth.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the upscale test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_upscale_smooth.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the upscale test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "the map scaled up smoothly (UpscaleSmooth.h)"

# Step D (docs/blipscope-map-client-steps.md, "Step D" and "Step D's other half"): the page's map section
# (include/MapSettingsHtml.h: DOC2, DNC2, D1's page row), the terrain setting (include/MapTerrain.h: D1; D3 against
# test/host/ref/MapLayer_main.h, main's MapLayer.h before step D) and the town names in the composer (DNP1, DNP2) and S8C (test_map_s8: terrain never moves a line). DOC1
# and DNC1 are in test_config_migration above. Their plants: python -I test/host/sabotage_map_settings.py.
echo
echo "== Step D: the map's settings =="
(
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_map_settings_html.cpp" -o "$OUT/test_map_settings_html.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the map settings page test did not compile"; cat "$OUT/build.log"; exit 2
fi
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" -I"$ROOT/test/host" "$ROOT/test/host/test_map_terrain.cpp" -o "$OUT/test_map_terrain.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the terrain setting test did not compile"; cat "$OUT/build.log"; exit 2
fi
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_map_names.cpp" -o "$OUT/test_map_names.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the town names test did not compile"; cat "$OUT/build.log"; exit 2
fi
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_map_s8.cpp" -o "$OUT/test_map_s8.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the S8 line measure did not compile"; cat "$OUT/build.log"; exit 2
fi
worst=0
for t in "test_map_settings_html.exe" "test_map_terrain.exe $ROOT/test/fixtures/wx" "test_map_names.exe $ROOT/test/fixtures/wx" "test_map_s8.exe $ROOT/test/fixtures/wx"; do
  # shellcheck disable=SC2086
  "$OUT/"$t
  rc=$?
  if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
    echo "FAIL: $t did not run as a test (exit $rc). This is the RIG, not the code."; exit 2
  fi
  [ "$rc" -gt "$worst" ] && worst=$rc
done
exit "$worst"
)
note_block $? "Step D"

# Step C's scope addition (docs/blipscope-map-client-steps.md, "Step C's scope addition: airportsGen moves only when the
# airports CONTENT changes", and its amendment): include/MapAirportsKey.h held to its 13 rows -- an identical refetch,
# empty or listed, is no change; the empty list's hash is kEmptyHash and the boot value; each field the names' obstacles
# read, the order and the length each make a change; a refetch after the clear is one. Its sabotages: python -I
# test/host/sabotage_map_airports.py (run by the driver blocks above).
echo
echo "== MapAirportsKey =="
(
if ! "$CXX" $FLAGS -I"$ROOT/include" "$ROOT/test/host/test_map_airports.cpp" -o "$OUT/test_map_airports.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the airports key test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_map_airports.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the airports key test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "MapAirportsKey"

# Step C, the sweep over the map (docs/blipscope-map-client-steps.md, "Step C: the wedge's green added to the map"; S7):
# include/MapSweep.h held to its 9 rows -- over black the add is today's wedge for every level (CS1, CS3), red and blue
# are kept and green capped (CS2), the weather's drawn codes are untouched (CS4-A/-B), each pixel is added to once and the
# marks cleared (CS5), and Bend's map stays visible under the beam (CS6). Its sabotages: python -I
# test/host/sabotage_map_sweep.py (run by the driver blocks above).
echo
echo "== MapSweep =="
(
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_map_sweep.cpp" -o "$OUT/test_map_sweep.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the sweep test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_map_sweep.exe" "$ROOT/test/fixtures/wx"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the sweep test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "MapSweep"

# Weatherscope 3.5a's K rows: 25 screens through the device's path (WxScenes.h + Compose) against ref35.py's
# independent rendering (test/fixtures/wx/k35.ref.txt, regenerated by ref35.py --k --check), docs/weatherscope-stage3.md
# A9.10 and A9.18: 28 checks; 3.5t t4 (A12.60) adds the 25 in Light against ref35.py --k --theme light (k35l.ref.txt),
# LY (placement, Dark against Light) and LY-X: 79 checks. Its sabotages: python -I test/host/sabotage_wx_k35.py, and
# t4's S-KL, S-LY and S-RPT in python -I test/host/sabotage_wx_light.py
# Weatherscope 3.5b's Bend K rows and replay rows (docs/weatherscope-stage3.md A10.6, A12.41): 21 Bend dry rows and
# 30 Bend loop rows through the device's path against tools/weatherscope/screens/k35b.py's independent rendering
# (test/fixtures/wx/k35b.ref.txt), A12.53's 6 Bend rain rows, 90 replay rows, and 2 controls: 149 checks; 3.5t t4
# (A12.60) adds the 57 in Light against k35b.py --theme light (k35bl.ref.txt), the 90 replay rows in Light, RP-T's
# Bend 15 (one Layer, frames 0-7 Dark and 8-14 Light) and LY's 57: 368 checks.
echo
echo "== WxK35b =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_k35b.cpp" -o "$OUT/test_wx_k35b.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope Bend K test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_k35b.exe" "$ROOT/test/fixtures/wx" "$ROOT/test/fixtures/wx/k35b.ref.txt"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the Bend K test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxK35b"

echo
echo "== WxK35 =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_k35.cpp" -o "$OUT/test_wx_k35.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope K test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_k35.exe" "$ROOT/test/fixtures/wx/loop" "$ROOT/test/fixtures/wx/k35.ref.txt"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the K test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxK35"

# Weatherscope 3.5c's swipe screens (src/weatherscope/WxSwipe.h) against the truth tables frozen in
# docs/weatherscope-stage3.md A12.144, and the 12 screens through the device's path against ref35c.py (the K rows). The
# stored header is held to its record, and the reference to its file and to S-L, here, so neither goes stale quietly.
# Its sabotages: python -I test/host/sabotage_wx_swipe.py
echo
echo "== WxSwipe =="
(
  fail=0
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; WxForecastData.h and ref35c.py cannot be checked."
  fail=1
else
  "$PY" "$ROOT/tools/weatherscope/nws/emit_nws.py" --check
  [ "$?" -ne 0 ] && fail=1
  "$PY" "$ROOT/tools/weatherscope/screens/ref35c.py" --k --check
  [ "$?" -ne 0 ] && fail=1
  "$PY" "$ROOT/tools/weatherscope/screens/ref35c.py" --selftest > "$OUT/ref35c.log" 2>&1
  rc=$?
  grep "^S-L" "$OUT/ref35c.log"
  [ "$rc" -ne 0 ] && fail=1
fi
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_swipe.cpp" -o "$OUT/test_wx_swipe.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope swipe test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_swipe.exe" "$ROOT/test/fixtures/wx/nws/k35c.ref.txt"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the swipe test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxSwipe"

# Weatherscope 3.5a's layer replay: every loop frame through ComposeLayered equal to the full Compose at 57,600 px,
# at 60, 30 and 15 mi, without and with the warning overlay, docs/weatherscope-stage3.md A9.23: 90 rows; 3.5t t4
# (A12.60) adds the same 90 in Light and RP-T's Dallas 15: 195 rows. Its sabotages: python -I
# test/host/sabotage_wx_replay.py, and t4's S-RPT in python -I test/host/sabotage_wx_light.py
echo
echo "== WxReplay =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_replay.cpp" -o "$OUT/test_wx_replay.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope replay test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_replay.exe" "$ROOT/test/fixtures/wx/loop"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the replay test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxReplay"

# Weatherscope 3.5t t4's theme switch (docs/weatherscope-stage3.md A12.60): one Layer through Auto's own path
# (daynight::Decide, then wxtheme::Select), each step's rebuilds counted and their cause named by the LayerKey fields
# that changed: SW1-SW5 and SW-X, 6 checks. Its sabotage: S-RPT in python -I test/host/sabotage_wx_light.py
echo
echo "== WxSwitch =="
(
  fail=0
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_wx_switch.cpp" -o "$OUT/test_wx_switch.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Weatherscope switch test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_wx_switch.exe" "$ROOT/test/fixtures/wx/loop"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the switch test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "WxSwitch"

# Weatherscope 3.5t t4's TH2' (docs/weatherscope-stage3.md A12.60): ref35.py's palette closure on four light scenes
# (the Dallas warning and stale, Dallas loop frame 7, Bend loop frame 14) and its control, 5 checks. Needs no Pillow, so
# it runs before R0. Its sabotage: python -I test/host/sabotage_wx_th2.py
echo
echo "== Weatherscope TH2' (the light reference's palette closure) =="
(
  fail=0
"$PY" -I -B "$ROOT/tools/weatherscope/screens/th2.py"
rc=$?
if [ "$rc" -ge 2 ]; then
  echo "FAIL: TH2' did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "Weatherscope TH2' (the light reference's palette closure)"

# --- the served game config, through the device's parser (GameConfig.h) ------
#
# ParseGameConfig reads /api/v1/missileer/config. Its input here is the SERVER's
# config -- test/fixtures/game-config.json's `config` block, generated from the
# deployed service (test/fixtures/README.md) -- and the version-1 block from git
# history, which it must refuse. Built from src/eam/GameConfig.cpp alone, with
# ArduinoJson from .pio/libdeps (JSON_INCLUDES, above). LAST on purpose: a BLIND
# here exits 2, and no other block is left unrun behind it. Its sabotages and
# predictions: docs/game-config-parse-test.md.
echo
echo "== GameConfig (the served /config, through ParseGameConfig) =="
(
  fail=0
if [ -z "$JSON_INCLUDES" ]; then
  echo "  BLIND: no ArduinoJson under .pio/libdeps (run pio run once)"
  echo "FAIL: the GameConfig test could not be built (BLIND)"
  exit 2
fi
if ! "$CXX" $FLAGS $JSON_INCLUDES \
      "$ROOT/src/eam/GameConfig.cpp" \
      "$ROOT/test/host/test_game_config.cpp" \
      -o "$OUT/test_game_config.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the GameConfig test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_game_config.exe" "$ROOT/test/fixtures/game-config.json" \
  "$ROOT/test/fixtures/game-config-v1.config.json" "$AJSON_PIN"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the GameConfig test did not run, or could not trust its inputs (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "GameConfig (the served /config, through ParseGameConfig)"

# A cut-off blips body is never a smaller sky (map-client's truncated-body answer). Every prefix of a real-shaped body,
# through two readers, the REAL parse gate and the REAL ParseBlips -- both cut out of the firmware by
# extract_blips_parse.py -- must be refused, and the whole body must give its 5 aircraft; then the arm order in
# RunFetchTask and the merge under res->ok are read from the source. ArduinoJson from .pio/libdeps (JSON_INCLUDES),
# pin-checked by the test. Its sabotages: sabotage_truncated_body.py.
echo
echo "== a cut-off blips body: every prefix refused, the whole body parsed, the order wired =="
(
  fail=0
if [ -z "$JSON_INCLUDES" ]; then
  echo "  BLIND: no ArduinoJson under .pio/libdeps (run pio run once)"
  echo "FAIL: the truncated-body test could not be built (BLIND)"
  exit 2
fi
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the parser and the gate cannot be cut out."
  exit 2
fi
"$PY" -I -B "$ROOT/test/host/extract_blips_parse.py" "$ROOT" "$OUT/blips_parse_real.inc"
rc=$?
if [ "$rc" -ne 0 ]; then
  echo "FAIL: the truncated-body test could not see what it checks (exit $rc)"
  exit 2
fi
if ! "$CXX" $FLAGS -DFEATURE_CLOUD_FEED -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -I"$ROOT/test/host/arduino_shim" \
      -I"$ROOT/src" -I"$ROOT/include" $JSON_INCLUDES -I"$OUT" "$ROOT/test/host/test_blips_truncated.cpp" \
      -o "$OUT/test_blips_truncated.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the truncated-body test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_blips_truncated.exe" "$AJSON_PIN"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the truncated-body test did not run, or could not trust its inputs (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
"$PY" -I -B "$ROOT/test/host/check_truncated_body_wired.py" "$ROOT"
rc=$?
if [ "$rc" -ge 2 ]; then
  echo "FAIL: the truncated-body wiring check could not read the source (exit $rc). This is the RIG."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "a cut-off blips body: every prefix refused, the whole body parsed, the order wired"

# Weatherscope's reference controls (docs/weatherscope-stage3.md A12.18): ref35.py's R0 against the reviewer's 3.5a
# mockups and geo35.py's R0b against the Bend mockups, from the pinned fixtures in test/fixtures/wx/r0/. Pillow is
# required (R0a' rests on its polygon rasteriser, pinned in CI); a missing Pillow or a refused pin is the RIG (exit 2),
# never a skip.
echo
echo "== Weatherscope R0 and R0b (the reference's controls, A12.18) =="
(
  fail=0
if [ -z "$PY" ] || ! "$PY" -c "import PIL" >/dev/null 2>&1; then
  echo "FAIL: no python with Pillow; R0 and R0b cannot run. This is the RIG, not the code."
  exit 2
fi
"$PY" -c "import PIL; print('Pillow', PIL.__version__)"
"$PY" -I -B "$ROOT/tools/weatherscope/screens/ref35.py" --r0 "$ROOT/test/fixtures/wx/r0"
rc=$?
if [ "$rc" -eq 2 ]; then echo "FAIL: R0 refused its fixtures (the rig)"; exit 2; fi
[ "$rc" -ne 0 ] && fail=1
"$PY" -I -B "$ROOT/tools/weatherscope/screens/geo35.py" --r0b-fixture "$ROOT/test/fixtures/wx/r0"
rc=$?
if [ "$rc" -eq 2 ]; then echo "FAIL: R0b refused its fixtures (the rig)"; exit 2; fi
[ "$rc" -ne 0 ] && fail=1
  exit "$fail"
)
note_block $? "Weatherscope R0 and R0b (the reference's controls, A12.18)"

echo
echo "== image-compare (#656): the comparator's fixtures and refusals =="
# docs/image-compare.md. The fixtures are committed stores (test/fixtures/image-compare); this needs pyelftools, and
# not the cross-compiler. A missing pyelftools or a crash is the rig (exit 2), never a red.
(
if [ -z "$PY" ] || ! "$PY" -c "import elftools" >/dev/null 2>&1; then
  echo "FAIL: no python with pyelftools; the image-compare selftest cannot run. This is the RIG, not the code."
  exit 2
fi
"$PY" -B "$ROOT/scripts/image-compare.py" selftest
rc=$?
[ "$rc" -eq 0 ] && exit 0
[ "$rc" -eq 1 ] && exit 1
exit 2
)
note_block $? "image-compare selftest (#656)"

# P6 (docs/speed-p5p6.md on weatherscope/speed-p5p6; bench branch bench/speed-p6): the label cache
# (include/LabelCache.h) against today's layout, with the REAL formatters and key: src/AircraftInfoFields.{h,cpp} are
# staged beside test/host/p6_fake/TrackedAircraft.h (as models/TrackedAircraft.h) and built with P6's String shim.
# Its plants (test/host/sabotage_p6_labels.py) run in the drivers' passes above.
echo
echo "== P6: the label cache against today's layout =="
(
P6="$OUT/p6src"
rm -rf "$P6" && mkdir -p "$P6/models" &&
  cp "$ROOT/src/AircraftInfoFields.cpp" "$ROOT/src/AircraftInfoFields.h" "$P6/" &&
  cp "$ROOT/test/host/p6_fake/TrackedAircraft.h" "$P6/models/TrackedAircraft.h" ||
  { echo "FAIL: could not stage P6's sources. This is the RIG, not the code."; exit 2; }
if ! "$CXX" $FLAGS -I"$ROOT/test/host/p6_shim" -I"$ROOT/include" -I"$P6" "$ROOT/test/host/test_p6_labels.cpp" \
       "$P6/AircraftInfoFields.cpp" -o "$OUT/test_p6_labels.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the P6 label test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_p6_labels.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the P6 label test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "P6: the label cache against today's layout"

# Labels default to the type only (the owner's ruling, 2026-11-25; _handoffs/p4/typeonly/REG-type-only.txt). It reads
# the SHIPPING field table and preset buttons from the tree at run time, so it tests them and not a copy. Its plants:
# _handoffs/p4/typeonly/sabotage_type_only.py.
echo
echo "== labels default to the type only =="
(
if ! "$CXX" $FLAGS "$ROOT/test/host/test_type_only_default.cpp" -o "$OUT/test_type_only_default.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the type-only default test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_type_only_default.exe" "$ROOT"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the type-only default test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "labels default to the type only"

# The config page's Aircraft details list marks exactly one option selected, and its hint says what Blipscope Cloud
# sends (the owner, 2026-11-26; _handoffs/p4/privacy/REG-hint-v20.txt). It reads the SHIPPING
# src/ConfigurationWebServer.cpp at run time, so it tests the real <select> and processor lines, not a copy.
echo
echo "== the Aircraft details list: one option selected =="
(
if ! "$CXX" $FLAGS "$ROOT/test/host/test_local_details_select.cpp" -o "$OUT/test_local_details_select.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the Aircraft details list test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_local_details_select.exe" "$ROOT"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the Aircraft details list test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "the Aircraft details list: one option selected"

echo
echo "== strings_elf: the image-level text check's selftest (Q-6b-6) =="
# docs/blipscope-map-client-steps.md Q-6b-4 and Q-6b-6: scripts/strings_elf.py's selftest, on synthetic objects it
# writes itself. It needs python and a readelf (binutils', or the xtensa toolchain's); a missing one is the RIG
# (exit 2), never a red. Wrapped from the start, so its red is listed.
(
if [ -z "$PY" ]; then
  echo "FAIL: no working python; the strings_elf selftest cannot run. This is the RIG, not the code."
  exit 2
fi
RE="$(command -v readelf 2>/dev/null)"
[ -z "$RE" ] && RE="$(ls "$HOME"/.platformio/packages/toolchain-xtensa*/bin/*-readelf* 2>/dev/null | head -1)"
if [ -z "$RE" ]; then
  echo "FAIL: no readelf on PATH or in the xtensa toolchain; the strings_elf selftest cannot run. This is the RIG, not the code."
  exit 2
fi
"$PY" -B "$ROOT/scripts/strings_elf.py" --selftest --readelf "$RE"
rc=$?
[ "$rc" -eq 0 ] && exit 0
[ "$rc" -eq 1 ] && exit 1
exit 2
)
note_block $? "strings_elf: the image-level text check's selftest (Q-6b-6)"

echo
echo "== bench markers, from the other side: the hooks' tags == check-no-bench-hooks.sh's MARKERS =="
# scripts/bench-marker-xcheck.py derives the marker set from the hooks themselves (bench-shaped tags in string literals
# under src/ and include/) and requires it to EQUAL the MARKERS line. So a hook added without its marker, or a marker
# left after its hook is gone, is red here on every PR, not discovered in a release scan. Its two plants are this
# block's controls, each graded on the WHOLE difference line: an unlisted hook must read exactly [zz-bench], and a
# dropped marker exactly the list's last entry. Here-strings, not pipes: under pipefail a `printf | grep -q` can read
# as a failure when grep exits first. A missing python or an instrument failure is the rig (exit 2), never a red.
(
if [ -z "$PY" ]; then
  echo "FAIL: no working python; the bench-marker cross-check cannot run. This is the RIG, not the code."
  exit 2
fi
X="$ROOT/scripts/bench-marker-xcheck.py"
bad=0
out="$("$PY" -I -B "$X" "$ROOT")"; rc=$?
grep -E '^(  DIFF|in the source|MARKER XCHECK|STOP|[0-9]+ source files)' <<< "$out"
[ "$rc" -eq 2 ] && exit 2
if [ "$rc" -eq 0 ] && grep -qx 'MARKER XCHECK: EQUAL' <<< "$out"; then
  echo "  ok   the hooks' tags equal MARKERS"
else
  echo "  FAIL the hooks' tags and MARKERS differ (exit $rc)"; bad=1
fi
out="$("$PY" -I -B "$X" "$ROOT" --plant-hook)"; rc=$?
[ "$rc" -eq 2 ] && { printf '%s\n' "$out"; exit 2; }
want="in the source, not in MARKERS: ['zz-bench']; in MARKERS, not in the source: []"
if [ "$rc" -eq 1 ] && grep -qxF "$want" <<< "$out"; then
  echo "  ok   CONTROL: an unlisted hook reads exactly [zz-bench]"
else
  echo "  FAIL CONTROL: the planted unlisted hook did not read exactly [zz-bench] (exit $rc)"; bad=1
fi
out="$("$PY" -I -B "$X" "$ROOT" --plant-drop)"; rc=$?
[ "$rc" -eq 2 ] && { printf '%s\n' "$out"; exit 2; }
last="$(sed -n "s/^PLANT: MARKERS' last entry \[\(.*\)\] removed.*/\1/p" <<< "$out")"
want="in the source, not in MARKERS: ['$last']; in MARKERS, not in the source: []"
if [ "$rc" -eq 1 ] && [ -n "$last" ] && grep -qxF "$want" <<< "$out"; then
  echo "  ok   CONTROL: a dropped marker reads exactly [$last]"
else
  echo "  FAIL CONTROL: the dropped marker did not read exactly as the list's last entry (exit $rc)"; bad=1
fi
exit "$bad"
)
note_block $? "bench markers, from the other side"

# P5 1b (REG-1b-main): both sweep blends from one table (include/WxSweepLut.h, include/MapSweep.h's Table overload)
# against their per-pixel references: W5c the weather's at all 3,600 angles, W5d the map's over test_map_sweep's
# populations (its W5d counts read against test_map_sweep's printed counts) and W5c's scene. Its plants
# (test/host/sabotage_p5_blend.py) run in the drivers' passes above.
echo
echo "== P5 1b: the table blends against wxsweep::Blend and mapsweep::Blend =="
(
if ! "$CXX" $FLAGS -I"$ROOT/include" -I"$ROOT/src/weatherscope" "$ROOT/test/host/test_p5_blend.cpp" -o "$OUT/test_p5_blend.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the P5 blend test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
# CS6's package is the file test_map_sweep.cpp reads. Its name is written there alone, so it is taken from that file's
# one "/basemap/<name>.bmpk" literal: exactly one, or the RIG (sabotage_p5_blend.py takes it the same way).
CS6_REL="$(grep -o '"/basemap/[A-Za-z0-9_.-]*\.bmpk"' "$ROOT/test/host/test_map_sweep.cpp" | tr -d '"')"
if [ "$(printf '%s\n' "$CS6_REL" | grep -c .)" -ne 1 ]; then
  echo "FAIL: test_map_sweep.cpp does not hold exactly one CS6 package literal. This is the RIG, not the code."
  exit 2
fi
"$OUT/test_p5_blend.exe" "$ROOT/test/fixtures/wx$CS6_REL"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: the P5 blend test did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
exit "$rc"
)
note_block $? "P5 1b: the table blends against wxsweep::Blend and mapsweep::Blend"

# v21 (include/PortalLockdown.h): the setup network refuses /update, /u, /erase, /info and /restart. The test proves which
# paths Refused() takes; check_portal_lockdown.py proves the wiring in include/WiFiManagerHelpers.h, as text (L1-L5). Only
# the bench proves the core honours it. Its plants (test/host/sabotage_portal_lockdown.py) run in the drivers' passes above.
echo
echo "== portal lockdown: the refused setup routes and their wiring =="
(
if ! "$CXX" $FLAGS "$ROOT/test/host/test_portal_lockdown.cpp" -o "$OUT/test_portal_lockdown.exe" 2>"$OUT/build.log"; then
  echo "FAIL: the portal lockdown test did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_portal_lockdown.exe"
t=$?
if [ "$t" -eq 127 ] || [ "$t" -ge 2 ]; then
  echo "FAIL: the portal lockdown test did not run (exit $t). This is the RIG, not the code."
  exit 2
fi
"$PY" -I -B "$ROOT/test/host/check_portal_lockdown.py" "$ROOT"
w=$?
if [ "$w" -ge 2 ]; then
  echo "FAIL: the portal lockdown wiring check could not read the tree (exit $w). This is the RIG, not the code."
  exit 2
fi
[ "$t" -eq 0 ] && [ "$w" -eq 0 ] && exit 0
exit 1
)
note_block $? "portal lockdown: the refused setup routes and their wiring"

# The owner's collection (src/Logbook.cpp, compiled as it ships, on test/host/logbook_shim): read and saved as it always was, and
# never replaced by a short one when it could not be read or memory ran out. C++14: the logbook uses it, and the
# format warning is about a date that cannot be out of range. check_logbook_wired.py: the leaderboard and the page know too.
echo
echo "== The spotting logbook: a saved collection is never lost (Logbook.cpp) =="
(
  fail=0
if ! "$CXX" $FLAGS -std=gnu++14 -Wno-format-truncation -I"$ROOT/test/host/logbook_shim" -I"$ROOT/src" -I"$ROOT/include" \
      "$ROOT/test/host/test_logbook.cpp" "$ROOT/src/Logbook.cpp" -o "$OUT/test_logbook.exe" 2>"$OUT/build.log"; then
  echo "FAIL: test_logbook did not compile"
  cat "$OUT/build.log"
  exit 2
fi
"$OUT/test_logbook.exe"
rc=$?
if [ "$rc" -eq 127 ] || [ "$rc" -ge 2 ]; then
  echo "FAIL: test_logbook did not run (exit $rc). This is the RIG, not the code."
  exit 2
fi
[ "$rc" -ne 0 ] && fail=1
if [ -z "$PY" ]; then
  echo "FAIL: no WORKING python found; the logbook's wiring check and sabotages cannot run."
  fail=1
else
  "$PY" "$ROOT/test/host/check_logbook_wired.py" "$ROOT"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: the wiring check could not read the source (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
  "$PY" "$ROOT/test/host/sabotage_logbook.py" "$ROOT" "$CXX"
  [ "$?" -ne 0 ] && fail=1
fi
  exit "$fail"
)
note_block $? "The spotting logbook: a saved collection is never lost (Logbook.cpp)"

# H0 (v21): a board finds a new router with the same name and password. The REAL SavedWifi.h, the REAL fast join and the REAL
# order of the calls around autoConnect (extract_saved_wifi.py), against a made-up driver. Its plants:
# test/host/sabotage_saved_wifi.py, run by the drivers' passes above. Only the bench proves the closed driver.
echo
echo "== a new router with the same name and password (SavedWifi.h) =="
(
if ! "$PY" -I -B "$ROOT/test/host/extract_saved_wifi.py" "$ROOT" "$OUT/saved_wifi_real.inc"; then
  echo "FAIL: the join path could not be cut out. This is the RIG, not the code."
  exit 2
fi
fail=0
for t in test_saved_wifi test_saved_wifi_p4; do
  if ! "$CXX" $FLAGS -I"$ROOT/test/host/saved_wifi_shim" -I"$ROOT/test/host/arduino_shim" -I"$ROOT/include" -I"$OUT" \
        "$ROOT/test/host/$t.cpp" -o "$OUT/$t.exe" 2>"$OUT/build.log"; then
    echo "FAIL: $t did not compile"
    cat "$OUT/build.log"
    exit 2
  fi
  "$OUT/$t.exe"
  rc=$?
  if [ "$rc" -ge 2 ]; then
    echo "FAIL: $t did not run (exit $rc). This is the RIG, not the code."
    exit 2
  fi
  [ "$rc" -ne 0 ] && fail=1
done
exit "$fail"
)
note_block $? "a new router with the same name and password"

echo
if [ -n "$RIG_BLOCKS$FAILED_BLOCKS" ]; then
  echo "FAILED BLOCKS:"
  printf "%s\n" "$RIG_BLOCKS" | tr "|" "\n" | sed "/^$/d; s/^/  the rig: /"
  printf "%s\n" "$FAILED_BLOCKS" | tr "|" "\n" | sed "/^$/d; s/^/  failed:  /"
fi
if [ "$fail" -eq 0 ]; then
  echo "ALL HOST TESTS PASSED"
else
  echo "HOST TESTS FAILED"
fi
[ -n "$RIG_BLOCKS" ] && exit 2
exit "$fail"

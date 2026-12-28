"""What old data looks like: the sabotages (include/StaleLook.h; registration REG_STALEGLOW, SABOTAGES). Each plants ONE
break into a copy of include/StaleLook.h, src/AircraftManager.cpp or src/models/TrackedAircraft.h and requires the named
instrument to turn red in exactly the cases named, no fewer and no more. The tree itself is never touched.

    python -I sabotage_stale_look.py [<repo-root> <c++ compiler>]
    exit 0 every sabotage as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX, as in sabotage_picture_age.py (run.sh's
--anchors and --control passes run every driver that way). An explicit pair is still honoured.

The host render's sabotages (S-EARLY, S-NOBACK and S-SMALL against the real drawing) are run by the render driver, not
here: this file covers what CI can run.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes

if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "StaleLook.h")
SOURCE = os.path.join("src", "AircraftManager.cpp")
MANAGER = os.path.join("src", "AircraftManager.h")
TRACKED = os.path.join("src", "models", "TrackedAircraft.h")
STEADY = "    if (sweepHidden) return kSteady;\n"
LIVE = "    return paintFade ? paintB : 1.0f;\n"
FROM = "    const int from = belowY > 0 ? belowY : 0;\n"
DERIVED = "constexpr float kSteady = (1.0f + kPaintFloor) / 2.0f;\n"
LAST = "    if (radarDrawn)\n        DrawStaleIndicator(backbuffer);\n"
CIRCLES = "    DrawRadarCircles(backbuffer);\n    // The escalating banner"
FILL = "    backbuffer.fillRoundRect(b.x, b.y, b.w, b.h, STALE_BOX_RADIUS, lgfx::color888(0, 0, 0));\n"
SIZE2 = "    c.setTextSize(2);\n    box = stalelook::BannerBox("
ASKS = "    return stalelook::Blip(sweepHidden, PaintAndFadeActive(),"
FLOOR = "        constexpr float floor = stalelook::kPaintFloor;\n"
BELOW = "            belowY = strip.y + strip.h + STALE_STRIP_GAP;\n"
PROJECT = "    if (!h.on) return nowMs - fixMs;\n"
LATCH = "    if (!h.on) { h.on = true; h.atMs = nowMs; }\n"
RELEASE = "    if (!holds) { h.on = false; return; }\n"
STEP = "    stalelook::StepHold(TrackedAircraft::skyHold, HoldsSky(), now);\n"
# rule 3 on a slow source (docs/slow-poll-hold.md)
HIDDEN_ONLY = "    if (!sweepHidden) return false;\n    if (pollMs <= agingMs) return true;\n"
FAST = "    if (pollMs <= agingMs) return true;\n"
LATE = "    return ageMs >= pollMs + pollMs / 2;\n"
HOLD_ASKS = "DataAgeMs(), CurrentPollIntervalMs(), STALE_AGING_MS); }"
CLOCK = "        float localElapsed = stalelook::ProjectMs(skyHold, millis(), lastSeen) / 1000.0f;\n"
NODATA_WIDEST = '        case Family::NoData: return "NO DATA - 00m";\n'
STALE_WIDEST = '        case Family::Stale:  return "STALE DATA";\n'
DAYS = "constexpr unsigned long kDaysFromS = 100UL * 3600UL;\n"
FED = "stalelook::BannerBox((int)c.textWidth(stalelook::Widest(family, buf)), (int)c.fontHeight(), STALE_PAD_X,"
CENTRED = "    backbuffer.drawString(buf, b.x + (b.w - (int)backbuffer.textWidth(buf)) / 2, b.y + STALE_PAD_Y);\n"
AGING = "    constexpr unsigned long AGING_MS = STALE_AGING_MS;\n"
AGING_AT = "    static constexpr unsigned long STALE_AGING_MS = 75000UL;\n"
JUMPRULE = "    return (long)(fixMs - before.atMs) > 0;\n"
JUMPGATE = "    if (!before.on || after.on) return false;\n"
SNAP = "            if (stalelook::JumpOnRelease(holdBefore, TrackedAircraft::skyHold, t.lastSeen)) t.blendAlpha = 1.0f;\n"
# the jump block as Update holds it: two comment lines, the release test, the loop, the snap (S-JUMPFIRST moves it)
JUMPBLOCK = ("    // THE JUMP (StaleLook.h, rule 3): on the frame the hold releases, every contact with a fix since the stop\n"
             "    // finishes its blend, so it is drawn at its new place on this frame -- no slide from where it was held.\n"
             "    if (holdBefore.on && !TrackedAircraft::skyHold.on)\n"
             "        for (auto& [icao, t] : trackedAircraft)\n" + SNAP)
# rule 5, the from-point keeps flying (REG-OPT1 O)
CARRY_D = "    const double d = (double)velMs * (double)seconds;\n"
CARRY_LAT = "    outLat = (float)((double)lat + d * std::cos(h) / kMetresPerDeg);\n"
CARRY_LON = "    outLon = (float)((double)lon + d * std::sin(h) / (kMetresPerDeg * std::cos((double)lat * kDegToRad)));\n"
CAPTURE = "        blendFromVel = state.velocity;\n        blendFromTrk = state.trueTrack;\n"
SWAPSTATE = "        state = newState;\n"
CARRY_CALL = ("        stalelook::CarryForward(blendFromLat, blendFromLon, blendFromVel, blendFromTrk, carried, fromLat, "
              "fromLon);\n")
CARRIED = "        float carried = stalelook::ProjectMs(skyHold, millis(), lastSeen) / 1000.0f;\n"
# rule 6, a repeated snapshot is not a report (REG_BADGES H28b)
NEWS = "    return h.on && snapshotT > 0 && mergedT > 0 && snapshotT <= mergedT;\n"
ABSENT = "    return endsHold || sinceSeenMs > graceMs;\n"
RUNS_ON = "        if (nothingNew) dataLagAtMergeMs = ageMs;\n        else            mergedEpoch = res->dataEpoch;\n"
SKIPS = "        if (nothingNew) {\n            delete res;\n            return;\n        }\n"
FORGETS = "    mergedEpoch = 0;\n"
OTHER_PLACE = "    mergedEpoch = pictureage::MarkFor(mergedEpoch, mergedPlace, res->place);\n"
ENDS = "        const bool endsHold = TrackedAircraft::skyHold.on && !HoldsSky();\n"
# rule 7, no picture since the start (docs/no-first-picture.md)
WAITS = "    if (merged || !placed || askedMs == 0) return false;\n"
LASTS = "    return (uint32_t)(nowMs - askedMs) >= limitMs;\n"
LADDER = "        return NoPictureYet() ? StaleStage::NoData : StaleStage::Live;"
ASKED = "    if (pictureAskedMs == 0) pictureAskedMs = now ? now : 1;"
AGAIN = "    if (lastGoodDataMs == 0) pictureAskedMs = 0;"
# rule 8, a board with no key (docs/no-first-picture.md, amendment 2)
FIRSTKEY = "    return cloud && !haveKey && refusedLast && late;\n"
SHOWS = "    if (NeedsVerifyLine()) {\n"
ADDRESS = "    if (!NeedsVerifyLine()) return false;\n"
LAST_ANSWER = "        cloudRefusedLast = res->cloudAuthRejected;\n"
FORGET8 = "    cloudRefusedLast = false;"
LATCH_ONLY = "    bool NeedsReverify() const { return cloudAuthLatched; }\n"
NOAGE = "NoPictureYet() ? stalelook::NoPictureLine(buf) : stalelook::Wording(rung, ageS, buf)"

# (label, file, [(old, new)], the instrument that must turn red, its cases that must go red: G ids for the C++ test,
# W ids for the wiring check)
PLANTS = [
    ("S-PULSE the steady rule is skipped", HEADER, [(STEADY, "    (void)sweepHidden;\n")], "test", {"G1", "G1b"}),
    ("S-ALWAYS steady on live data too", HEADER,
     [(LIVE, "    (void)paintFade; (void)paintB; return kSteady;\n")], "test", {"G1c", "G2", "G1b"}),
    ("S-STICKY steady held after fresh data", HEADER,
     [(STEADY, "    static bool held = false;\n    if (sweepHidden) held = true;\n    if (held) return kSteady;\n")],
     "test", {"G2", "G1b"}),
    ("S-STRIP the box ignores the strip", HEADER, [(FROM, "    const int from = 0; (void)belowY;\n")], "test", {"G3"}),
    ("S-EARLY the banner back under the contacts", SOURCE,
     [(LAST, "    (void)radarDrawn;\n"),
      (CIRCLES, "    DrawRadarCircles(backbuffer);\n    DrawStaleIndicator(backbuffer);\n    // The escalating banner")],
     "wired", {"W1"}),
    ("S-NOBACK the box is not filled", SOURCE, [(FILL, "")], "wired", {"W4", "W5"}),
    ("S-SMALL the banner at size 1", SOURCE,
     [(SIZE2, "    c.setTextSize(1);\n    box = stalelook::BannerBox(")], "wired", {"W6"}),
    ("S-ASK the brightness ignores the hidden sweep", SOURCE,
     [(ASKS, "    return stalelook::Blip(false, PaintAndFadeActive(),")], "wired", {"W2"}),
    ("S-RECT a second rect for the drawn box", SOURCE,
     [(FILL, "    backbuffer.fillRoundRect(b.x - 1, b.y, b.w, b.h, STALE_BOX_RADIUS, lgfx::color888(0, 0, 0));\n")],
     "wired", {"W5"}),
    ("S-FLOOR a second 0.30", TRACKED, [(FLOOR, "        constexpr float floor = 0.30f;\n")], "wired", {"W3"}),
    ("S-BELOW the strip is not asked", SOURCE, [(BELOW, "            belowY = 0; (void)strip;\n")], "wired", {"W7"}),
    ("S-LITERAL the steady value typed in", HEADER, [(DERIVED, "constexpr float kSteady = 0.65f;\n")], "wired", {"W3"}),
    ("S-HOLDLESS the projection ignores the hold", HEADER, [(PROJECT, "    (void)h; return nowMs - fixMs;\n")],
     "test", {"H1", "H4", "H5"}),
    ("S-RELATCH the hold re-latches every stopped frame", HEADER, [(LATCH, "    h.on = true; h.atMs = nowMs;\n")],
     "test", {"H1", "H4"}),
    # {H3, V7}: V7 added after its first run (docs/slow-poll-hold.md, amendment 1)
    ("S-STUCK fresh data does not release the hold", HEADER, [(RELEASE, "    if (!holds) return;\n")],
     "test", {"H3", "V7"}),
    # {W9, W13}: POST-HOC (REG-OPT1 17:40Z, fe ruling) -- W13 orders StepHold before the jump, so deleting it reds both
    ("S-UNSTEPPED Update never steps the hold", SOURCE, [(STEP, "")], "wired", {"W9", "W13"}),
    ("S-LIVECLOCK the position reads the live clock", TRACKED,
     [(CLOCK, "        float localElapsed = (millis() - lastSeen) / 1000.0f;\n")], "wired", {"W8"}),
    # Rule 4, "STALE box: d" (REG_STALEGLOW 04:28:02Z, N7; the full red sets amended before any run).
    ("S-NARROW the NO DATA box one character short", HEADER,
     [(NODATA_WIDEST, '        case Family::NoData: return "NO DATA - 0m";\n')], "test", {"N1", "N2", "N3"}),
    ("S-HOURS days only from 1000 h", HEADER, [(DAYS, "constexpr unsigned long kDaysFromS = 1000UL * 3600UL;\n")],
     "test", {"N1", "N3", "N4c"}),
    ("S-SHOWN the box as wide as the shown line", HEADER, [(STALE_WIDEST, ""), (NODATA_WIDEST, "")],
     "test", {"N2", "N4"}),
    ("S-SHOWNBOX the banner measures the shown line", SOURCE,
     [(FED, "stalelook::BannerBox((int)c.textWidth(buf), (int)c.fontHeight(), STALE_PAD_X,")], "wired", {"W11"}),
    ("S-LEFT the line drawn at the box's left pad", SOURCE,
     [(CENTRED, "    backbuffer.drawString(buf, b.x + STALE_PAD_X, b.y + STALE_PAD_Y);\n")], "wired", {"W11"}),
    # S-PIN plants the header and S-LADLIT the ladder: the number has two places now (REG_GHOSTS, amendment A2).
    ("S-PIN a threshold N1 does not enumerate", MANAGER,
     [(AGING_AT, "    static constexpr unsigned long STALE_AGING_MS = 60000UL;\n")], "wired", {"W12"}),
    ("S-LADLIT a second threshold typed into the ladder", SOURCE,
     [(AGING, "    constexpr unsigned long AGING_MS = 60000UL;\n")], "wired", {"W12"}),
    # THE JUMP (REG-OPT1 C5; the R table and W13).
    ("S-NOJUMP the release never jumps", HEADER, [(JUMPRULE, "    (void)fixMs; return false;\n")],
     "test", {"R4", "R7"}),
    ("S-ATSTOP a fix at the stop jumps", HEADER,
     [(JUMPRULE, "    return (long)(fixMs - before.atMs) >= 0;\n")], "test", {"R6"}),
    ("S-ANYFIX every contact jumps on release", HEADER, [(JUMPRULE, "    (void)fixMs; return true;\n")],
     "test", {"R5", "R6", "R7"}),
    ("S-HELDJUMP the jump fires while the hold is on", HEADER,
     [(JUMPGATE, "    if (!before.on) return false;\n    (void)after;\n")], "test", {"R2"}),
    ("S-SLIDE Update never completes the blend", SOURCE, [(SNAP, "            (void)t;\n")], "wired", {"W13"}),
    ("S-JUMPFIRST the jump runs before the hold is stepped", SOURCE, [(STEP + JUMPBLOCK, JUMPBLOCK + STEP)], "wired",
     {"W13"}),
    # RULE 5, THE FROM-POINT KEEPS FLYING (REG-OPT1 O; F rows and W14; red sets registered 18:46:53Z).
    ("S-NOCOS the longitude step ignores the latitude", HEADER,
     [(CARRY_LON, "    outLon = (float)((double)lon + d * std::sin(h) / kMetresPerDeg);\n")], "test", {"F4"}),
    ("S-SQUARED the carry grows with seconds squared", HEADER,
     [(CARRY_D, "    const double d = (double)velMs * (double)seconds * (double)seconds;\n")], "test",
     {"F3", "F4", "F5"}),
    ("S-SWAP the track read from east", HEADER,
     [(CARRY_LAT, CARRY_LAT.replace("std::cos(h)", "std::sin(h)")),
      (CARRY_LON, CARRY_LON.replace("std::sin(h)", "std::cos(h)"))], "test", {"F3", "F4", "F5"}),
    ("S-FROMSTILL the from-point stands still", TRACKED,
     [(CARRY_CALL, "        fromLat = blendFromLat; fromLon = blendFromLon; (void)carried;\n")], "wired", {"W14"}),
    ("S-NEWTRACK the from-point flies the new fix's track", TRACKED,
     [(CAPTURE, ""), (SWAPSTATE, SWAPSTATE + CAPTURE)], "wired", {"W14"}),
    ("S-FROMLIVE the carry reads the live clock", TRACKED,
     [(CARRIED, "        float carried = (millis() - lastSeen) / 1000.0f;\n")], "wired", {"W14"}),
    # RULE 6, A REPEATED SNAPSHOT IS NOT A REPORT (REG_BADGES H28b; P and Q rows, W15, W16; red sets registered H28d).
    ("S-NEVERSEEN a repeated tile is ignored on a live sky too", HEADER,
     [(NEWS, "    (void)h; return snapshotT > 0 && mergedT > 0 && snapshotT <= mergedT;\n")], "test", {"P1"}),
    ("S-REMERGED nothing is ever old news", HEADER,
     [(NEWS, "    (void)h; (void)snapshotT; (void)mergedT; return false;\n")], "test", {"P2", "P3"}),
    ("S-SAMEONLY an older tile counts as news", HEADER, [(NEWS, NEWS.replace("<=", "=="))], "test", {"P3"}),
    ("S-FROZEN a newer tile is ignored too", HEADER,
     [(NEWS, "    return h.on && snapshotT > 0 && mergedT > 0;\n")], "test", {"P4"}),
    ("S-NOTIME a source with no time is compared", HEADER,
     [(NEWS, "    return h.on && mergedT > 0 && snapshotT <= mergedT;\n")], "test", {"P5"}),
    ("S-LINGER the hold's end keeps the grace", HEADER,
     [(ABSENT, "    (void)endsHold; return sinceSeenMs > graceMs;\n")], "test", {"Q4"}),
    ("S-EARLYOUT the grace is one tick short", HEADER, [(ABSENT, ABSENT.replace("> graceMs", ">= graceMs"))], "test",
     {"Q2"}),
    ("S-FLAP no grace at all", HEADER, [(ABSENT, "    (void)endsHold; (void)sinceSeenMs; (void)graceMs; return true;\n")],
     "test", {"Q1", "Q2"}),
    ("S-CREEP the repeated tile is merged anyway", SOURCE, [(SKIPS, "")], "wired", {"W15"}),
    ("S-AGESTEP the age restarts at a repeated tile", SOURCE,
     [(RUNS_ON, "        mergedEpoch = res->dataEpoch;\n")], "wired", {"W15"}),
    ("S-KEEPT a settings save keeps the old tile's time", SOURCE, [(FORGETS, "")], "wired", {"W15"}),
    ("S-OLDPLACE an answer from the old place keeps the mark", SOURCE, [(OTHER_PLACE, "")], "wired", {"W15"}),
    ("S-NOEND the prune never sees the hold end", SOURCE, [(ENDS, "        const bool endsHold = false;\n")], "wired",
     {"W16"}),
    # RULE 7, NO PICTURE SINCE THE START (docs/no-first-picture.md; U rows and W17).
    ("S-FOREVER the rule never fires", HEADER, [(LASTS, "    (void)nowMs; (void)limitMs; return false;\n")], "test",
     {"U5", "U6", "U8", "U9", "U10", "U11", "U12"}),
    ("S-ATONCE the 75 s are ignored", HEADER, [(LASTS, "    (void)nowMs; (void)limitMs; return true;\n")], "test",
     {"U4", "U8", "U9", "U10", "U11", "U12"}),
    ("S-NOPLACE the location is ignored", HEADER,
     [(WAITS, "    (void)placed;\n    if (merged || askedMs == 0) return false;\n")], "test", {"U3"}),
    ("S-UNASKED a board that has not asked counts as waiting", HEADER,
     [(WAITS, "    if (merged || !placed) return false;\n")], "test", {"U2"}),
    ("S-MERGED a merged picture is ignored", HEADER,
     [(WAITS, "    (void)merged;\n    if (!placed || askedMs == 0) return false;\n")], "test", {"U1", "U12"}),
    ("S-EMPTYSKY the ladder answers starting up again", SOURCE, [(LADDER, "        return StaleStage::Live;")], "wired",
     {"W17"}),
    ("S-RESTAMP every request starts the time again", SOURCE, [(ASKED, "    pictureAskedMs = now ? now : 1;")],
     "wired", {"W17"}),
    ("S-NOSECOND a settings save keeps the old time", SOURCE, [(AGAIN, "")], "wired", {"W17"}),
    ("S-ZEROAGE the line gives an age", SOURCE, [(NOAGE, "stalelook::Wording(rung, ageS, buf)")], "wired", {"W17"}),
    # RULE 8, A BOARD WITH NO KEY (amendment 2; U8-U12 and W18).
    ("S-NOVERIFY rule 8 never fires", HEADER,
     [(FIRSTKEY, "    (void)cloud; (void)haveKey; (void)refusedLast; (void)late; return false;\n")], "test", {"U8", "U12"}),
    ("S-TOOSOON the 75 s are ignored", HEADER, [(FIRSTKEY, "    (void)late; return cloud && !haveKey && refusedLast;\n")],
     "test", {"U8", "U12"}),
    ("S-ANYKEY the key is ignored", HEADER, [(FIRSTKEY, "    (void)haveKey; return cloud && refusedLast && late;\n")],
     "test", {"U9"}),
    ("S-NONETWORK the refusal is ignored", HEADER,
     [(FIRSTKEY, "    (void)refusedLast; return cloud && !haveKey && late;\n")], "test", {"U10", "U12"}),
    ("S-ANYSOURCE the source is ignored", HEADER,
     [(FIRSTKEY, "    (void)cloud; return !haveKey && refusedLast && late;\n")], "test", {"U11"}),
    ("S-OLDBANNER the banner asks only for the latch", SOURCE, [(SHOWS, "    if (NeedsReverify()) {\n")], "wired", {"W18"}),
    ("S-NOADDRESS the address row asks only for the latch", SOURCE,
     [(ADDRESS, "    if (!NeedsReverify()) return false;\n")], "wired", {"W18"}),
    ("S-STICKS a request that was not refused does not end it", SOURCE,
     [(LAST_ANSWER, "        if (res->cloudAuthRejected) cloudRefusedLast = true;\n")], "wired", {"W18"}),
    ("S-REMEMBERS a settings save keeps the last answer", SOURCE, [(FORGET8, "")], "wired", {"W18"}),
    ("S-PAGE the settings page is told too", MANAGER,
     [(LATCH_ONLY, "    bool NeedsReverify() const { return cloudAuthLatched || cloudKey.isEmpty(); }\n")], "wired", {"W18"}),
    # RULE 3 ON A SLOW SOURCE (docs/slow-poll-hold.md; V rows, W9, W13, W16).
    ("S-SWEEPONLY the hold follows the sweep on every source", HEADER, [(LATE, "    (void)ageMs; return true;\n")], "test",
     {"V3", "V4", "V6", "V7"}),
    ("S-ONEPOLL late means one poll", HEADER, [(LATE, "    return ageMs >= pollMs;\n")], "test", {"V4", "V6", "V7"}),
    ("S-ALLWAIT the fast sources wait too", HEADER, [(FAST, "    (void)agingMs;\n")], "test", {"V2"}),
    ("S-NOSWEEP the hold ignores the sweep", HEADER, [(HIDDEN_ONLY, "    (void)sweepHidden;\n" + FAST)], "test", {"V1"}),
    ("S-STEPSWEEP Update steps the hold by the sweep", SOURCE, [(STEP, STEP.replace("HoldsSky()", "SweepSuppressed()"))],
     "wired", {"W9", "W13"}),
    ("S-ENDSWEEP the prune ends the hold by the sweep", SOURCE,
     [(ENDS, ENDS.replace("HoldsSky()", "SweepSuppressed()"))], "wired", {"W16"}),
    ("S-SEEDPOLL the rule is given the seed interval", MANAGER,
     [(HOLD_ASKS, HOLD_ASKS.replace("CurrentPollIntervalMs()", "fetchInterval"))], "wired", {"W9"}),
]

TEST = os.path.join("test", "host", "test_stale_look.cpp")
WIRED = os.path.join("test", "host", "check_stale_look_wired.py")
TEST_COUNT = 67
WIRED_READS = (SOURCE, MANAGER, TRACKED, HEADER)


def deps(rel, seen=None):
    """rel and every file it reaches by #include "...", resolved against the including file's directory."""
    seen = set() if seen is None else seen
    if rel in seen:
        return seen
    seen.add(rel)
    text = open(os.path.join(ROOT, rel), encoding="utf-8").read()
    for inc in re.findall(r'^\s*#include\s+"([^"]+)"', text, re.M):
        nxt = os.path.normpath(os.path.join(os.path.dirname(rel), inc))
        if os.path.exists(os.path.join(ROOT, nxt)):
            deps(nxt, seen)
    return seen


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+([FGHNPQRUV]\d+[a-z]?)\s", output, re.M)}


def wired_red(output):
    return {m.group(1) for m in re.finditer(r"^(W\d+) .*: False$", output, re.M)}


def build_and_run(root, tmp, tag):
    exe = os.path.join(tmp, f"t_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, os.path.join(root, TEST), "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe], capture_output=True, text=True)


def run_wired(root):
    return subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), root], capture_output=True, text=True)


def copy_into(root, rels):
    for rel in rels:
        os.makedirs(os.path.join(root, os.path.dirname(rel)), exist_ok=True)
        shutil.copy(os.path.join(ROOT, rel), os.path.join(root, rel))


def main():
    tmp = tempfile.mkdtemp(prefix="sl-sab-")
    try:
        try:
            r0 = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        w0 = run_wired(ROOT)
        if w0.returncode != 0:
            print(f"  RIG: the unplanted wiring check did not pass (exit {w0.returncode})\n{w0.stdout[-600:]}")
            return 2
        print(f"  control: test_stale_look {TEST_COUNT} checks, 0 failures; check_stale_look_wired exit 0")
        test_files = sorted(deps(TEST))
        bad = 0
        for i, (label, rel, edits, instrument, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            planted = original
            for old, new in edits:
                if planted.count(old) != 1:
                    print(f"  RIG {label}: the anchor occurs {planted.count(old)} times: {old!r}")
                    return 2
                planted = planted.replace(old, new)
            root = os.path.join(tmp, f"p{i}")
            copy_into(root, test_files if instrument == "test" else WIRED_READS)
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(planted)
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            if instrument == "test":
                try:
                    r = build_and_run(root, tmp, f"p{i}")
                except sc.Rig:
                    return 2
                got = test_red(r.stdout)
            else:
                r = run_wired(root)
                if r.returncode >= 2:
                    print(f"  RIG {label}: the wiring check could not read the planted copy (exit {r.returncode})")
                    return 2
                got = wired_red(r.stdout)
            ok = r.returncode == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("STALE LOOK SABOTAGES AS PREDICTED" if bad == 0 else f"STALE LOOK SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old)
            for label, rel, edits, _, _ in PLANTS for old, _ in edits]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_stale_look": ("checks", TEST_COUNT), "check_stale_look_wired.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "test_stale_look.exe")
        subprocess.run([CXX, *FLAGS, os.path.join(ROOT, TEST), "-o", exe], capture_output=True, text=True)
        subprocess.run([exe], capture_output=True, text=True)
        subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), ROOT], capture_output=True, text=True)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

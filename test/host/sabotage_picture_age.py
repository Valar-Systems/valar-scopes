"""The ghosts rule's sabotages (include/PictureAge.h; registration REG_GHOSTS, B3 and B6). Each plants ONE break into a copy of
include/PictureAge.h or src/AircraftManager.cpp and requires the named check to turn red in exactly the cases named, no
fewer and no more. The tree itself is never touched.

    python -I sabotage_picture_age.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX, as in sabotage_wx_outline.py (run.sh's
--anchors and --control passes run every driver that way). An explicit pair is still honoured.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes

# run.sh's --anchors, --control and full passes give no arguments: the root is then this file's own repo.
if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "PictureAge.h")
SOURCE = os.path.join("src", "AircraftManager.cpp")
HTTP = os.path.join("src", "HttpRequestManager.cpp")
REFUSE = "    return t > 0 && newestT > 0 && t < newestT;"
FRESH = "    return !aging && lagMs <= ALERT_MAX_PICTURE_AGE_S * 1000UL;"
TOO_OLD = "    return lagMs > MAX_PICTURE_AGE_S * 1000UL;"
SLACK = "    if (!ClockSynced(nowEpoch) || t > nowEpoch + FUTURE_SLACK_S)"
SATURATE = "    return ms > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)ms;"
MERGE_ASKS = "    if (res->ok && pictureage::RefuseOlder(newestPictureT, res->dataEpoch)) {"
MERGE_LIMIT_ASKS = "    if (res->ok && pictureage::RefuseTooOld("
NOW_FOR = "    return ClockSynced(servedEpoch) ? servedEpoch + (long)(msSinceReply / 1000UL) : deviceNow;"
ASKS_TIME = "                /*wantServedTime=*/true);"
COLLECTS = "    const size_t collectCount = wantServedTime ? collectAll : collectAll - 1;"
PARSE_NOW = "CloudFeed::ParseBlips(doc, res->aircraft, res->dataEpoch, pictureNow)"
LAG_NOW = "            dataLagAtMergeMs = pictureage::LagMs(pictureNow, res->dataEpoch);"
BRINGS_TIME = "            res->servedEpoch = result.servedEpoch;"
MARK_FOR = "    return markPlace == answerPlace ? mark : 0;"
SAVE_MOVES = "    ++placeSeq;"
ANSWER_CARRIES = "        res->place = req->place;"
MARKS_ASKED = ("    newestPictureT = pictureage::MarkFor(newestPictureT, mergedPlace, res->place);\n"
               "    mergedEpoch = pictureage::MarkFor(mergedEpoch, mergedPlace, res->place);\n")
OVERHEAD_ASKS = ("    if (!PictureFreshForAlert(tracked))\n        return false;\n"
                 "    return CentreDistanceKm(tracked) <= (float)overheadKm;")

# (label, file, [(old, new)], the cases that must go red: test ids for the header, W ids for the source)
PLANTS = [
    # {N3, N4} and S5's {W7}: POST-HOC (REG_GHOSTS, amendment A1) -- rows added in the same edit, not counted. N3 and N4
    # ask for a refusal, and W7 orders the marks before the ask that S5 removes.
    ("S1 an old picture merges", HEADER, [(REFUSE, "    (void)newestT; (void)t; return false;")],
     {"P1", "P2", "N3", "N4"}),
    ("S2 Look up! from an old picture", HEADER, [(FRESH, "    (void)lagMs; return !aging;")], {"A1", "A2", "I2"}),
    ("S3 Look up! during an outage", HEADER,
     [(FRESH, "    (void)aging; return lagMs <= ALERT_MAX_PICTURE_AGE_S * 1000UL;")], {"A5"}),
    # S8 and S9 are the independence proof: each limit read in the other's place turns red (B6).
    ("S8 the alert reads the merge limit", HEADER, [(FRESH, "    return !aging && lagMs <= MAX_PICTURE_AGE_S * 1000UL;")],
     {"A2", "I2"}),
    ("S9 the merge reads the alert limit", HEADER, [(TOO_OLD, "    return lagMs > ALERT_MAX_PICTURE_AGE_S * 1000UL;")],
     {"M2", "I1"}),
    ("S10 a too-old picture merges", HEADER, [(TOO_OLD, "    (void)lagMs; return false;")],
     {"M1", "D5", "D6", "D7"}),
    ("S4 a future t moves the mark", HEADER, [(SLACK, "    if (!ClockSynced(nowEpoch))")], {"P8", "D10"}),
    ("S7 the lag wraps", HEADER, [(SATURATE, "    return (uint32_t)ms;")], {"L4"}),
    ("S5 the merge does not ask", SOURCE, [(MERGE_ASKS, "    if (false) {")], {"W1", "W7"}),
    ("S6 IsOverhead does not ask", SOURCE, [(OVERHEAD_ASKS, "    return CentreDistanceKm(tracked) <= (float)overheadKm;")],
     {"W2"}),
    ("S11 the merge does not check age", SOURCE, [(MERGE_LIMIT_ASKS, "    if (false && pictureage::RefuseTooOld(")], {"W6"}),
    ("S12 the old place's mark is kept", HEADER, [(MARK_FOR, "    (void)markPlace; (void)answerPlace; return mark;")],
     {"N1", "N2"}),
    ("S13 a mark is never kept", HEADER, [(MARK_FOR, "    (void)mark; (void)markPlace; (void)answerPlace; return 0;")],
     {"N3", "N4"}),
    ("S14 a save does not move the place", SOURCE, [(SAVE_MOVES, "    ;")], {"W7"}),
    ("S15 the answer does not carry its place", SOURCE, [(ANSWER_CARRIES, "        ;")], {"W7"}),
    ("S16 the merge does not ask whose the marks are", SOURCE, [(MARKS_ASKED, "")], {"W7"}),
    # H74: the board's own clock judging a picture, in the rule and at each place that asks it.
    ("S17 the board's clock decides", HEADER,
     [(NOW_FOR, "    (void)servedEpoch; (void)msSinceReply; return deviceNow;")],
     {"D1", "D2", "D3", "D4", "D7", "D9", "D10"}),
    ("S18 the reply's time stands still", HEADER,
     [(NOW_FOR, "    (void)msSinceReply; return ClockSynced(servedEpoch) ? servedEpoch : deviceNow;")], {"D9"}),
    ("S19 no Date is taken for a time", HEADER,
     [(NOW_FOR, "    (void)deviceNow; return servedEpoch + (long)(msSinceReply / 1000UL);")], {"D8"}),
    ("S20 the poll does not ask for the time", SOURCE, [(ASKS_TIME, "                false);")], {"W8"}),
    ("S21 the time is not brought back", SOURCE, [(BRINGS_TIME, "            ;")], {"W8"}),
    ("S22 positions by the board's clock", SOURCE,
     [(PARSE_NOW, "CloudFeed::ParseBlips(doc, res->aircraft, res->dataEpoch, (long)time(nullptr))")], {"W9"}),
    ("S24 Date is listed and never collected", HTTP, [(COLLECTS, "    const size_t collectCount = 4;")], {"W10"}),
    ("S23 the merge's lag by the board's clock", SOURCE,
     [(LAG_NOW, "            dataLagAtMergeMs = pictureage::LagMs((long)time(nullptr), res->dataEpoch);")], {"W9"}),
]

TEST = os.path.join("test", "host", "test_picture_age.cpp")
WIRED = os.path.join("test", "host", "check_picture_age_wired.py")
TEST_COUNT = 41


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+([PLAMIND]\d+)\s", output, re.M)}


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


def main():
    tmp = tempfile.mkdtemp(prefix="pa-sab-")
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
        print(f"  control: test_picture_age {TEST_COUNT} checks, 0 failures; check_picture_age_wired exit 0")
        bad = 0
        for i, (label, rel, edits, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            planted = original
            for old, new in edits:
                if planted.count(old) != 1:
                    print(f"  RIG {label}: the anchor occurs {planted.count(old)} times: {old!r}")
                    return 2
                planted = planted.replace(old, new)
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, os.path.dirname(rel)))
            if rel == HEADER:
                os.makedirs(os.path.join(root, "test", "host"))
                shutil.copy(os.path.join(ROOT, TEST), os.path.join(root, TEST))
            else:   # the wiring check reads both sources: the one not planted goes in as it is
                for other in (SOURCE, HTTP):
                    shutil.copy(os.path.join(ROOT, other), os.path.join(root, other))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(planted)
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            if rel == HEADER:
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
    print("PICTURE AGE SABOTAGES AS PREDICTED" if bad == 0 else f"PICTURE AGE SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, edits, _ in PLANTS for old, _ in edits]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_picture_age": ("checks", TEST_COUNT), "check_picture_age_wired.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "test_picture_age.exe")
        subprocess.run([CXX, *FLAGS, os.path.join(ROOT, TEST), "-o", exe], capture_output=True, text=True)
        subprocess.run([exe], capture_output=True, text=True)
        subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), ROOT], capture_output=True, text=True)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

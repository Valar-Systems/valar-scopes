"""The two-answer rule's sabotages (include/EmergencyCode.h). Each plants ONE break into a copy of the header,
src/AircraftManager.cpp or src/CloudFeed.cpp and requires the named check to turn red in exactly the cases named, no
fewer and no more. The tree itself is never touched.

    python -I sabotage_emergency_code.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX, as in sabotage_picture_age.py.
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

HEADER = os.path.join("include", "EmergencyCode.h")
SOURCE = os.path.join("src", "AircraftManager.cpp")
FEED = os.path.join("src", "CloudFeed.cpp")
NEEDED = "constexpr uint8_t ANSWERS_NEEDED = 2;"
ANON = "constexpr uint8_t ANSWERS_NEEDED_OPENSKY_ANON = 1;"
NEW = "{ return mark == 0 || mark != lastMark; }"
RESET = "        w = Watch();\n        return;"
COUNT = "    if (newPicture && w.answers < 255) w.answers++;"
MISS = "    if (newPicture && !w.on) w.answers = 0;"
MIDDLE = "c[1] >= '5' && c[1] <= '7'"
LENGTH = "    return c[4] == '\\0';"
PHONE = "if (alertEmergency && !tracked.emgNotified && tracked.emergency.on) {"
TAKE = "        const bool newPicture = emergencycode::NewPicture(res->pictureMark, emergencyMark);\n"
MOVE = "        emergencyMark = res->pictureMark;\n"
ABSENT = "            if (!present) emergencycode::Missed(it->second.emergency, newPicture);\n"
LOCAL = "            res->pictureMark = (uint32_t)(uint64_t)(doc[\"now\"].as<double>() * 10.0);\n"
TOKENLESS = "            if (req->token.isEmpty()) res->emergencyNeeds"
FIELD = "        a.squawk = emergencycode::WellFormed(code) ? code : \"\";"

# (label, file, [(old, new)], the cases that must go red: test ids for the header, W ids for the sources)
PLANTS = [
    ("S1 one answer is enough", HEADER, [(NEEDED, "constexpr uint8_t ANSWERS_NEEDED = 1;")],
     {"A1", "A4", "A5", "A6", "P1", "E4"}),
    ("S2 the same picture counts again", HEADER, [(NEW, "{ (void)mark; (void)lastMark; return true; }")], {"P1"}),
    ("S3 a normal code does not end the row", HEADER, [(RESET, "        return;")], {"A4", "A5", "E2", "E3", "E4"}),
    ("S4 a missed report does not break the row", HEADER, [(MISS, "    (void)w; (void)newPicture;")], {"A6"}),
    ("S5 a missed report ends an emergency", HEADER, [(MISS, "    if (newPicture) w = Watch();")], {"E1"}),
    ("S6 any 7x00 is an emergency", HEADER, [(MIDDLE, "c[1] >= '0' && c[1] <= '7'")], {"C2"}),
    ("S7 a longer value passes", HEADER, [(LENGTH, "    return true;")], {"C3", "C5"}),
    ("S8 OpenSky without an account needs two", HEADER, [(ANON, "constexpr uint8_t ANSWERS_NEEDED_OPENSKY_ANON = 2;")], {"O1"}),
    ("S9 the count wraps", HEADER, [(COUNT, "    if (newPicture) w.answers++;")], {"L1"}),
    ("S10 the phone alert reads the code itself", SOURCE,
     [(PHONE, "if (alertEmergency && !tracked.emgNotified && isEmergencySquawk(tracked.state.squawk)) {")], {"W1", "W2"}),
    ("S11 the mark moves before it is compared", SOURCE, [(TAKE + MOVE, MOVE + TAKE)], {"W3"}),
    ("S12 an absent aircraft is not told", SOURCE, [(ABSENT, "")], {"W3"}),
    ("S13 the receiver gives no mark", SOURCE, [(LOCAL, "")], {"W4"}),
    ("S14 every OpenSky board needs one answer", SOURCE, [(TOKENLESS, "            res->emergencyNeeds")], {"W4"}),
    ("S15 the parser takes any text", FEED, [(FIELD, "        a.squawk = code ? code : \"\";")], {"W5"}),
]

TEST = os.path.join("test", "host", "test_emergency_code.cpp")
WIRED = os.path.join("test", "host", "check_emergency_wired.py")
TEST_COUNT = 22


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+([CAPEOL]\d+)\s", output, re.M)}


def wired_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+(W\d)\s", output, re.M)}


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
    tmp = tempfile.mkdtemp(prefix="ec-sab-")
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
        print(f"  control: test_emergency_code {TEST_COUNT} checks, 0 failures; check_emergency_wired exit 0")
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
            else:   # the wiring check reads both sources; the other one goes in unplanted
                other = FEED if rel == SOURCE else SOURCE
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
    print("EMERGENCY CODE SABOTAGES AS PREDICTED" if bad == 0 else f"EMERGENCY CODE SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, edits, _ in PLANTS for old, _ in edits]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_emergency_code": ("checks", TEST_COUNT), "check_emergency_wired.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "test_emergency_code.exe")
        subprocess.run([CXX, *FLAGS, os.path.join(ROOT, TEST), "-o", exe], capture_output=True, text=True)
        subprocess.run([exe], capture_output=True, text=True)
        subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), ROOT], capture_output=True, text=True)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

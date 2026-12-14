"""The board's own share's sabotages (include/PollCadence.h; docs/poll-share.md). Each plants ONE break into a copy of
include/PollCadence.h or src/AircraftManager.cpp and requires the checks to turn red in exactly the cases named, no fewer
and no more. The tree itself is never touched. Every row's cases were written down before the code.

    python -I sabotage_poll_share.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX (run.sh's --anchors and --control passes run
every driver that way).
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

HEADER = os.path.join("include", "PollCadence.h")
SOURCE = os.path.join("src", "AircraftManager.cpp")
CHANGED = "    if (intervalMs != p.intervalMs) {"
SLOWER = "        const bool slower = p.intervalMs != 0 && intervalMs > p.intervalMs;"
WAIT = "        p.waitMs = (!kWeb && slower) ? own % intervalMs : intervalMs;"
WHOLE_AGAIN = "    if (sinceLastMs < p.waitMs) return false;\n    p.waitMs = intervalMs;\n"
READS_ID = "    for (const char* c = id; c != nullptr && *c; ++c) h = (h ^ (uint8_t)*c) * 16777619u;\n    return h;"
THE_ASK = "        if (pollcadence::RequestDue(pollPace, now - lastFetch, CurrentPollIntervalMs(), pollOwn)) {\n"
THE_SET = "    pollOwn = pollcadence::OwnNumber(DeviceIdentity::LeaderboardId().c_str());\n"

# (label, file, old, new, the cases that must go red: test rows for the header, W rows for the source)
PLANTS = [
    ("X1 every change shares, a faster one too", HEADER, SLOWER,
     "        const bool slower = p.intervalMs != 0;", {"P1", "P4"}),
    ("X2 nothing ever shares", HEADER, SLOWER, "        const bool slower = false;", {"P2", "P4", "P5"}),
    ("X3 the share stays the wait for good", HEADER, WHOLE_AGAIN,
     "    if (sinceLastMs < p.waitMs) return false;\n", {"P3", "P5"}),
    ("X4 the share is cut from the old interval", HEADER, WAIT,
     "        p.waitMs = (!kWeb && slower) ? own % p.intervalMs : intervalMs;", {"P2", "P4", "P5"}),
    ("X5 the web build shares too", HEADER, WAIT, "        p.waitMs = slower ? own % intervalMs : intervalMs;", {"P7"}),
    ("X6 the share comes on top of the whole interval", HEADER, WAIT,
     "        p.waitMs = intervalMs + ((!kWeb && slower) ? own % intervalMs : 0);", {"P2", "P4", "P5"}),
    ("X7 the number does not read the id", HEADER, READS_ID, "    (void)id;\n    return h;", {"P5", "P6"}),
    ("X8 the first look shares too", HEADER, SLOWER, "        const bool slower = intervalMs > p.intervalMs;", {"P1"}),
    ("X9 a change is ignored while a share is pending", HEADER, CHANGED,
     "    if (intervalMs != p.intervalMs && p.waitMs == p.intervalMs) {", {"P4"}),
    ("X10 Update keeps the old line", SOURCE, THE_ASK, "        if (now - lastFetch >= CurrentPollIntervalMs()) {\n", {"W1"}),
    ("X11 the number is a constant", SOURCE, THE_SET, "    pollOwn = 7;\n", {"W2"}),
    ("X12 the number is printed", SOURCE, THE_SET,
     THE_SET + '    Serial.printf("[poll] own=%lu\\n", (unsigned long)pollOwn);\n', {"W3"}),
    ("X13 a second way to ask the feed", SOURCE, THE_ASK,
     "        if (now - lastFetch >= 60000UL) RequestFetch();\n" + THE_ASK, {"W1"}),
]

# The suite counts live here and nowhere else (lint_driver_counts.py): the run path and --control both read them.
POLL_CHECKS = 6
WEB_ROWS = ("P7",)   # the web build's test holds this one row
TESTS = {"test_poll_share": POLL_CHECKS, "test_poll_share_web": len(WEB_ROWS)}   # test file -> its checks
WIRED = os.path.join("test", "host", "check_poll_share_wired.py")


def red(output):
    return ({m.group(1) for m in re.finditer(r"^\s*FAIL\s+(P\d)\s", output, re.M)}
            | {m.group(1) for m in re.finditer(r"^(W\d) .*: False$", output, re.M)})


def build_and_run(root, tmp, tag):
    """Both builds of the test. Returns their joined output and the set of exit codes."""
    out, codes = "", set()
    for name in TESTS:
        exe = os.path.join(tmp, f"{name}_{tag}.exe")
        c = subprocess.run([CXX, *FLAGS, os.path.join(root, "test", "host", name + ".cpp"), "-o", exe],
                           capture_output=True, text=True)
        if c.returncode != 0:
            print(f"  RIG {tag}: {name} did not compile\n{c.stderr[-600:]}")
            raise sc.Rig()
        r = subprocess.run([exe], capture_output=True, text=True)
        out += r.stdout
        codes.add(r.returncode)
    return out, codes


def run_wired(root):
    r = subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), root], capture_output=True, text=True)
    return r.stdout, {r.returncode}


def main():
    tmp = tempfile.mkdtemp(prefix="ps-sab-")
    try:
        try:
            out, codes = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if codes != {0} or [int(n) for n in re.findall(r"(\d+) checks, 0 failures", out)] != list(TESTS.values()):
            print(f"  RIG: the unplanted tests did not pass with {list(TESTS.values())} checks\n{out[-600:]}")
            return 2
        out, codes = run_wired(ROOT)
        if codes != {0}:
            print(f"  RIG: the unplanted wiring check did not pass (exit {codes})\n{out[-600:]}")
            return 2
        print("  control: " + ", ".join(f"{name} {n}" for name, n in TESTS.items()) + " checks, 0 failures; check_poll_share_wired exit 0")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, os.path.dirname(rel)))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            if rel == HEADER:
                os.makedirs(os.path.join(root, "test", "host"))
                for name in TESTS:
                    shutil.copy(os.path.join(ROOT, "test", "host", name + ".cpp"), os.path.join(root, "test", "host"))
                try:
                    out, codes = build_and_run(root, tmp, f"p{i}")
                except sc.Rig:
                    return 2
            else:
                out, codes = run_wired(root)
            if codes - {0, 1}:
                print(f"  RIG {label}: a check did not run (exit {sorted(codes)})")
                return 2
            got = red(out)
            ok = 1 in codes and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)})")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("POLL SHARE SABOTAGES AS PREDICTED" if bad == 0 else f"POLL SHARE SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_poll_share": ("checks", POLL_CHECKS), "test_poll_share_web": ("checks", len(WEB_ROWS)),
                 "check_poll_share_wired.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        build_and_run(ROOT, td, "control")
        run_wired(ROOT)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

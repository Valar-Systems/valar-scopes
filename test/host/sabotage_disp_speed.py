"""The screen-speed switch's plants (include/DispSpeed.h; DISP_SPEED_AMEND1 c1df0b66eb72 A3): plant each into a COPY of
include/DispSpeed.h and require exactly its predicted rows of test_disp_speed.cpp to go red -- compared as the whole set
of row NAMES -- every other row staying green. The real header is never written; its sha256 is compared before and
after.
P1 is the one the owner's ruling exists to prevent: an unreadable value booting the FAST clock. P2 restarts the board on
every save, P3 forgets that an absent key reads as "auto" (every customer's first v20 save would restart the board), P4
shows a never-saved board a speed instead of "auto".

    python -I test/host/sabotage_disp_speed.py      exit 0 = as predicted, 1 = not, 2 = rig
"""
import hashlib
import os
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes (run.sh, Q51 and Q57)

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
INC = os.path.join(ROOT, "include")
HDR = os.path.join(INC, "DispSpeed.h")
TEST = os.path.join(ROOT, "test", "host", "test_disp_speed.cpp")
CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

# name: (the rows that must go red, [(anchor, replacement)]), each anchor found exactly once in DispSpeed.h.
SABOTAGES = {
    "P1  an invalid value boots the FAST clock": (["H1-80", "H1-Fast", "H1-empty", "H1-fastsp"], [
        ("    return standardHz;\n",
         "    return s == Stored::Invalid ? fastHz : standardHz;   // SABOTAGE P1\n")]),
    "P2  every written save reboots": (["H2-same", "H2a", "H3-save"], [
        ("inline bool Reboots(Save d) { return d == Save::Changed; }",
         "inline bool Reboots(Save d) { return Writes(d); }   // SABOTAGE P2")]),
    "P3  absent compared raw (absent != auto)": (["H2a", "H3-save"], [
        ("    if (s == Stored::Absent) s = Stored::Auto;   // read as the boot reads it (amendment A1)\n",
         "    // SABOTAGE P3: absent compared raw\n")]),
    "P4  the page shows \"fast\" for a never-saved board": (["H3-page", "H3-save"], [
        ("    case Stored::Absent:\n    case Stored::Auto: return \"auto\";\n",
         "    case Stored::Absent: return \"fast\";   // SABOTAGE P4\n    case Stored::Auto: return \"auto\";\n")]),
}


def sha(path):
    return hashlib.sha256(open(path, "rb").read()).hexdigest()


def plant(src, edits, name):
    out = src
    for anchor, new in edits:
        assert out.count(anchor) == 1, f"{name}: anchor found {out.count(anchor)} times"
        out = out.replace(anchor, new)
    assert out != src, f"{name}: the sabotage did not apply"
    return out


def run(inc, td, tag):
    exe = os.path.join(td, f"t-{tag}.exe")
    b = subprocess.run([CXX] + FLAGS + ["-I", inc, TEST, "-o", exe], capture_output=True, text=True)
    if b.returncode != 0:
        return None, b.stderr
    return subprocess.run([exe], capture_output=True, text=True), ""


def main():
    before = sha(HDR)
    text = sc.read(HDR)
    ok = True
    with tempfile.TemporaryDirectory() as td:
        r, err = run(INC, td, "control")
        if r is None or r.returncode != 0 or len(re.findall(r"^\s*ok\b", r.stdout, re.M)) != OK_COUNT:
            print(f"control (the real header): did not pass -- the rig is broken\n{err}{r.stdout if r else ''}")
            return 2
        print(f"control (the real header): all {OK_COUNT} rows pass")
        for i, (name, (want, edits)) in enumerate(SABOTAGES.items()):
            inc = os.path.join(td, f"s{i}")
            os.makedirs(inc)
            open(os.path.join(inc, "DispSpeed.h"), "w", encoding="utf-8", newline="\n").write(plant(text, edits, name))
            r, err = run(inc, td, f"s{i}")
            if r is None:
                print(f"{name}: did not compile (rig)\n{err}")
                return 2
            red = sorted({m.group(1) for l in r.stdout.splitlines() for m in [re.search(r"FAIL\s+\[([\w-]+)\]", l)] if m})
            good = r.returncode == 1 and red == sorted(want)
            print(f"{name}: exit {r.returncode}; red rows {red or 'none'} (want {sorted(want)}) -> "
                  f"{'AS PREDICTED' if good else 'OFF-PREDICTION'}")
            ok &= good
    same = sha(HDR) == before
    print(f"real DispSpeed.h unchanged: {same}")
    return 0 if ok and same else 1


# --control (#510): this driver's unplanted run alone, its suite against its own count, nothing planted. OK_COUNT is
# the one place the count lives: main()'s unplanted run reads it too.
OK_COUNT = 18
CONTROL_TABLE = {"test_disp_speed": ("ok", OK_COUNT)}


def control():
    with tempfile.TemporaryDirectory() as td:
        run(INC, td, "control")


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(name, os.path.relpath(HDR, ROOT), sc.read(HDR), a)
            for name, (_, edits) in SABOTAGES.items() for a, _ in edits]


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

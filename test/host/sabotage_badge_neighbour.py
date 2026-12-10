"""No radar badge over another aircraft's badges or the screen's fixed boxes: the sabotages (include/BadgePlace.h,
include/ChromeBox.h; registration REG_BADGES). Each plants ONE break into a copy of the header and requires
test_badge_neighbour to turn red in exactly the rows named, no fewer and no more. The tree itself is never touched.

    python -I sabotage_badge_neighbour.py
    exit 0 every sabotage as predicted, 1 otherwise, 2 rig

The compiler is $CXX, else PlatformIO's MinGW. The test runs with --sparse (the same rows on a subset of the same
positions), because it runs once per plant; the run of record is run.sh's own block, the full sweep.

No plant turns these red: N2 and KO2 (the refusal rates) are printed, not graded; NC3 and N1c test the counter, which is
this test's own code, not the firmware's.
The wiring's plants (a second copy of the clock's rect, a second spelling of its row) are in
scripts/check_badge_neighbour_wired.py --plants.
"""
import concurrent.futures
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

TEST = "test/host/test_badge_neighbour.cpp"
BADGE = "include/BadgePlace.h"
CHROME = "include/ChromeBox.h"
FILES = (TEST, BADGE, CHROME, "include/StaleLook.h", "include/TouchWedgePolicy.h", "include/DiscGeometry.h",
         "include/ConnectLayout.h")
PASS_LINE = "badge neighbour: PASS"

COMMIT = "        for (int g = 0; g < a.n; ++g) obstacles[nObstacles++] = Apply(res.p, a.groups[g], a.ax);\n"
FIXED = "    for (int i = 0; i < nFixed; ++i) obstacles[nObstacles++] = fixed[i];\n"
FITS = "        for (int i = 0; i < n && fits; ++i) fits = Fits(Apply(q, groups[i], ax), c, r, inset);\n"
LABELS = "        if (LabelHits(q, groups, n, ax, labels, nLabels) > labels0) continue;\n"
APPLY = "    const Box m = p.mirrored ? Mirror(b, ax) : b;\n"
SORT = "        while (j > 0 && cs[order[j - 1]].key > cs[i].key) { order[j] = order[j - 1]; --j; }\n"
HOME = "    if (k0Clear && (wasHome || Clear(p0, groups, n, ax, obstacles, nObstacles, hold)))\n"
CLOCK = "    if (clockShown) out[n++] = ClockBox(clockTextW, clockTextH, screenSize);\n"
DOTS = "Rect{ DotX(shown, 0, screenSize) - DOT_R_ACTIVE, DotsRowY(screenSize) - DOT_R_ACTIVE,\n"
ROW = "constexpr int CLOCK_ROW_FROM_BOTTOM = 30;\n"

# (name, what it breaks, file, old, new, the rows that must go red)
PLANTS = [
    ("S-N-BLIND", "an aircraft already placed is not an obstacle", BADGE, COMMIT, "", {"N1", "NC2", "J1C"}),
    ("S-N-EDGE", "a move is not tested against the round edge", BADGE, FITS, "", {"N3"}),
    ("S-N-LABEL", "a move may cover more labels", BADGE, LABELS,
     LABELS.replace("> labels0)", "> labels0 + 1000000)"), {"N5"}),
    ("S-N-SPLIT", "a flip takes the right group and leaves the left one", BADGE, APPLY,
     APPLY.replace("p.mirrored ?", "p.mirrored && b.x0 > ax ?"), {"N3", "N4"}),
    ("S-N-ORDER", "aircraft resolved in input order, not key order", BADGE, SORT,
     SORT.replace("cs[order[j - 1]].key > cs[i].key", "order[j - 1] > i"), {"O1"}),
    ("S-N-NOHOLD", "the hold is ignored", BADGE, HOME, "    (void)wasHome; (void)hold;\n    if (k0Clear)\n",
     {"J1C", "J1+"}),
    ("S-N-RESTLESS", "an aircraft with nothing to avoid moves", BADGE, HOME,
     HOME.replace("k0Clear && (", "k0Clear && nObstacles > 0 && ("), {"NC1", "NC2", "J1", "J1C", "NG"}),
    ("S-KO-BLIND", "the fixed boxes are dropped from the list", BADGE, FIXED, "    (void)fixed; (void)nFixed;\n",
     {"KO1", "KO1c", "KO3"}),
    ("S-KO-ALWAYS", "the clock's box is kept while the clock is not drawn", CHROME, CLOCK,
     CLOCK.replace("if (clockShown) ", "(void)clockShown;\n    "), {"KO3"}),
    ("S-KO-DOTS", "the dots' box one pixel too wide", CHROME, DOTS,
     DOTS.replace("DotX(shown, 0, screenSize) - DOT_R_ACTIVE,", "DotX(shown, 0, screenSize) - DOT_R_ACTIVE - 1,"),
     {"KO1c", "KO1n"}),
    ("S-KO-FAR", "a fixed box reaches 40 px past itself", BADGE, FIXED,
     FIXED.replace("= fixed[i];", "= Box{ fixed[i].x0 - 40, fixed[i].y0 - 40, fixed[i].x1 + 40, fixed[i].y1 + 40 };"),
     {"KO1c", "KO4", "NG"}),
    ("S-CR1c", "the clock's row moved one line", CHROME, ROW, ROW.replace("30", "31"), {"CR1"}),
]


def red_rows(output):
    return {m.group(1) for m in re.finditer(r"^FAIL (\S+): ", output, re.M)}


def build(root, exe):
    return subprocess.run([CXX, *FLAGS, os.path.join(root, TEST), "-o", exe], capture_output=True, text=True)


def run_plant(tmp, plant):
    """(lines to print, "ok" / "bad" / "rig")."""
    name, what, rel, old, new, want = plant
    original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
    n = original.count(old)
    if n != 1 or old == new:
        return [f"  RIG  {name}: its anchor occurs {n} times"], "rig"
    root = os.path.join(tmp, name)
    for f in FILES:
        os.makedirs(os.path.join(root, os.path.dirname(f)), exist_ok=True)
        shutil.copy(os.path.join(ROOT, f), os.path.join(root, f))
    target = os.path.join(root, rel)
    with open(target, "w", encoding="utf-8", newline="") as f:
        f.write(original.replace(old, new))
    if open(target, encoding="utf-8", newline="").read() == original:
        return [f"  RIG  {name}: the plant did not apply"], "rig"
    exe = os.path.join(root, "t.exe")
    c = build(root, exe)
    if c.returncode != 0:
        return [f"  RIG  {name}: the planted copy did not compile", c.stderr[-1500:]], "rig"
    r = subprocess.run([exe, "--sparse"], capture_output=True, text=True)
    if r.returncode not in (0, 1) or "badge neighbour: " not in r.stdout:
        return [f"  RIG  {name}: the test did not finish (exit {r.returncode})"], "rig"
    got = red_rows(r.stdout)
    ok = r.returncode == 1 and got == want
    out = [f"  {'ok  ' if ok else 'FAIL'} {name}, {what}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}"]
    out += ["         " + line for line in r.stdout.split("\n") if line.startswith("FAIL ")]
    return out, "ok" if ok else "bad"


def control():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "test_badge_neighbour.exe")
        build(ROOT, exe)
        return subprocess.run([exe, "--sparse"], capture_output=True, text=True)


# --control: this driver's unplanted run alone.
CONTROL_TABLE = {"test_badge_neighbour": ("line", PASS_LINE)}


def anchor_entries():
    return [(name, rel, sc.read(os.path.join(ROOT, rel)), old) for name, _, rel, old, _, _ in PLANTS]


def main():
    try:
        r0 = control()
    except OSError as e:
        print(f"  RIG: the unplanted test did not build or run: {e}")
        return 2
    if r0.returncode != 0 or PASS_LINE not in r0.stdout:
        print(f"  RIG: the unplanted test did not pass (exit {r0.returncode})\n{r0.stdout[-1500:]}")
        return 2
    print("  control: test_badge_neighbour --sparse passes unplanted")
    rigs, bad = sc.Rigs(), 0
    tmp = tempfile.mkdtemp(prefix="bn-sab-")
    try:
        todo = [p for p in PLANTS if not rigs.forced(p[0])]
        with concurrent.futures.ThreadPoolExecutor(max_workers=min(4, os.cpu_count() or 1)) as pool:
            for plant, (lines, state) in zip(todo, pool.map(lambda p: run_plant(tmp, p), todo)):
                print("\n".join(lines))
                if state == "rig":
                    rigs.add(plant[0])
                elif state == "bad":
                    bad += 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print(f"BADGE NEIGHBOUR SABOTAGES AS PREDICTED ({len(PLANTS)} plants)" if bad == 0 and not rigs.names
          else f"BADGE NEIGHBOUR SABOTAGES: {bad} NOT AS PREDICTED")
    return rigs.close(1 if bad else 0)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

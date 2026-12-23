"""The kept marker shapes' sabotages (include/MarkerShape.h): each plants ONE break and requires its row of
test_marker_shape.cpp, or cut_marker.py's W1, to turn red.

    python -I sabotage_marker_shape.py     exit 0 every sabotage as predicted, 1 otherwise, 2 the rig

A plant names the rows that MUST be red and, where the count of unlucky cases decides, rows that MAY be. Any other row
red, or the CONTROL row red, is not as predicted.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]
OK_COUNT = 9   # the test's rows: CONTROL and H1 to H8

H, A = "include/MarkerShape.h", "src/AircraftManager.cpp"
HASH = "    const uint32_t h = (bits.u ^ ((uint32_t)up << 7) ^ k) * 2654435769u;\n"
KEY = "        if (s.state != kEmpty && s.kind == k && s.track == track && s.up == up) {\n"
BLACK = "    for (; i < s.black; ++i) c.drawFastHLine(x + s.run[i].dx(), y + s.run[i].dy(), s.run[i].len(), black);\n"
COLOUR = "    for (; i < s.all; ++i) c.drawFastHLine(x + s.run[i].dx(), y + s.run[i].dy(), s.run[i].len(), colour);\n"
FULL = "        if (full) ++*full;\n        return nullptr;\n"   # Find's full set: counted, then no shape
# Every other null Find returns, each to be counted as full by X13.
NULLS = [("    if (!table) return nullptr;\n", "    if (!table) { if (full) ++*full; return nullptr; }\n"),
         ("    else if (x < kMinPos || y < kMinPos) return nullptr;\n",
          "    else if (x < kMinPos || y < kMinPos) { if (full) ++*full; return nullptr; }\n"),
         ("            return s.state == kKept ? &s : nullptr;\n",
          "            if (s.state != kKept && full) ++*full;\n            return s.state == kKept ? &s : nullptr;\n"),
         ("    return oldest->state == kKept ? oldest : nullptr;\n",
          "    if (oldest->state != kKept && full) ++*full;\n    return oldest->state == kKept ? oldest : nullptr;\n")]
PLANTS = [
    ("X1 one black run a pixel short", H, [(BLACK, BLACK.replace("s.run[i].len(), black", "s.run[i].len() - (i == 0), black"))],
     {"H1", "H2", "H3"}, set()),
    ("X2 the heading left out of the key", H, [(HASH, HASH.replace("bits.u ^ ", "0u * bits.u ^ ")), (KEY, KEY.replace(" && s.track == track", ""))],
     {"H1", "H2", "H3", "H6", "H7"}, set()),
    ("X3 the rotation left out of the key", H, [(HASH, HASH.replace(" ^ ((uint32_t)up << 7)", "")), (KEY, KEY.replace(" && s.up == up", ""))],
     {"H2", "H3"}, {"H1"}),
    ("X4 the whole-pixel rule off", H, [("        if (!(part >= kWholePx && part <= 1.0f - kWholePx)) return false;", "        if (!(part >= 0.0f)) return false;")],
     {"H1"}, {"H2", "H3"}),
    ("X5 the edge rule off", H, [("constexpr int kMinPos = 12; ", "constexpr int kMinPos = -99; ")],
     {"H1", "H2", "H3"}, set()),
    ("X6 the marker's kind left out of the key", H, [(HASH, HASH.replace(" ^ k)", ")")), (KEY, KEY.replace(" && s.kind == k", ""))],
     {"H2", "H3"}, {"H1"}),
    ("X7 the marker painted before its edge", H, [(BLACK, COLOUR.replace("for (; i < s.all;", "for (i = s.black; i < s.all;")),
                                                  (COLOUR, BLACK.replace("for (; i < s.black;", "for (i = 0; i < s.black;"))],
     {"H1", "H2", "H3"}, set()),
    ("X8 a full set draws the wrong shape", H, [(FULL, FULL.replace("return nullptr;", "return set;"))],
     {"H3", "H6"}, {"H2"}),
    ("X9 the 8 copies, the fall-back, removed", A, [("            if (outline && !kept)\n", "            if (false)\n")],
     {"W1"}, set()),
    ("X10 the website is given a table", A, [("#ifndef BLIPSCOPE_WEB_RENDERER\n    // The kept marker shapes,", "#if 1\n    // The kept marker shapes,")],
     {"W1"}, set()),
    # The marker changed in AircraftManager.cpp and not here: what the next person to restyle an aircraft will do.
    ("X11 the heavy's dart made a pixel longer in one place only", A, [("        dart(8.0f, 4.0f, 2.5f);", "        dart(9.0f, 4.0f, 2.5f);")],
     {"H1", "H2", "H3"}, set()),
    # The [health] frame line's edge=<drawn>/<copies>/<full> (docs/marker-shape.md).
    ("X12 the full count dropped", H, [(FULL, "        (void)full;   // still named: -Wextra would refuse an unused parameter\n        return nullptr;\n")],
     {"H3", "H6"}, set()),
    ("X13 every null counted as a full set", H, NULLS,
     {"H3", "H8"}, {"H6", "H7"}),
    ("X14 a kept shape counted as a copy", A, [("if (!kept) ++edgeCopies;", "if (kept) ++edgeCopies;")],
     {"W1"}, set()),
]


def red(output):
    return set(re.findall(r"^\s*FAIL\s+(\S+)", output, re.M))


def run(tmp, include):
    """Cuts, builds and runs against tmp/src and `include`. Returns (red rows, exit codes, output)."""
    inc = os.path.join(tmp, "today_marker.inc")
    if os.path.exists(inc):
        os.remove(inc)
    cut = subprocess.run([sys.executable, "-I", "-B", os.path.join(ROOT, "test", "host", "cut_marker.py"), tmp, inc], capture_output=True, text=True)
    if cut.returncode > 1 or not os.path.exists(inc):
        raise sc.Rig("cut_marker.py: " + cut.stdout[-300:] + cut.stderr[-300:])
    exe = os.path.join(tmp, "t.exe")
    c = subprocess.run([CXX, *FLAGS, "-I", include, "-I", tmp, "-I", os.path.join(ROOT, "test", "host"),
                        os.path.join(ROOT, "test", "host", "test_marker_shape.cpp"), "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        raise sc.Rig("the test did not compile: " + c.stderr[-600:])
    r = subprocess.run([exe], capture_output=True, text=True)
    out = cut.stdout + r.stdout
    if r.returncode > 1 or len(re.findall(r"^\s*(?:ok|FAIL)\s", r.stdout, re.M)) != OK_COUNT:
        raise sc.Rig(f"the test did not report {OK_COUNT} rows (exit {r.returncode}): " + r.stdout[-300:])
    return red(out), (cut.returncode, r.returncode), out


def tree(tmp):
    """A copy of the two files a plant may change."""
    for p in (H, A):
        os.makedirs(os.path.join(tmp, os.path.dirname(p)), exist_ok=True)
        shutil.copyfile(os.path.join(ROOT, p), os.path.join(tmp, p))


def main():
    bad = 0
    with tempfile.TemporaryDirectory(prefix="ms-sab-") as tmp:
        tree(tmp)
        try:
            got, codes, out = run(tmp, os.path.join(tmp, "include"))
        except sc.Rig as e:
            print(f"  RIG: the unplanted run: {e}")
            return 2
        if got or codes != (0, 0):
            print(f"  RIG: the unplanted run is red: {sorted(got)}, exits {codes}\n{out}")
            return 2
        print(f"  ok   unplanted: {OK_COUNT} rows and W1, none red")
        for label, path, edits, must, may in PLANTS:
            tree(tmp)
            src = planted = sc.read(os.path.join(ROOT, path))
            for old, new in edits:
                if src.count(old) != 1 or old == new:
                    print(f"  RIG {label}: the anchor occurs {src.count(old)} times, or the edit changes nothing")
                    return 2
            # Both anchors are replaced at once, so one edit's new text can never be another's anchor.
            at = sorted((src.index(old), old, new) for old, new in edits)
            for i, old, new in reversed(at):
                planted = planted[:i] + new + planted[i + len(old):]
            with open(os.path.join(tmp, path), "w", encoding="utf-8", newline="\n") as f:
                f.write(planted)
            assert sc.read(os.path.join(tmp, path)) != src, "the plant did not apply"
            try:
                got, codes, _ = run(tmp, os.path.join(tmp, "include"))
            except sc.Rig as e:
                print(f"  RIG {label}: {e}")
                return 2
            ok = must <= got <= (must | may)
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (must {sorted(must)}" + (f", may {sorted(may)}" if may else "") + ")")
            bad += not ok
    print("MARKER SHAPE SABOTAGES AS PREDICTED" if not bad else f"MARKER SHAPE SABOTAGES: {bad} NOT AS PREDICTED")
    return 1 if bad else 0


def anchor_entries():
    return [(label, path, sc.read(os.path.join(ROOT, path)), old) for label, path, edits, _, _ in PLANTS for old, _ in edits]


CONTROL_TABLE = {"cut_marker.py": ("line", "ok    W1"), "test_marker_shape": ("ok", OK_COUNT)}


def control():
    with tempfile.TemporaryDirectory(prefix="ms-ctl-") as tmp:
        tree(tmp)
        run(tmp, os.path.join(tmp, "include"))


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

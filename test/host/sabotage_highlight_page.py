"""The settings page's list rules' sabotages (registration REG_HIGHLIGHT 2026-12-17T20:46:19Z, H3; teal only,
2026-12-22T20:20:05Z). Each plants ONE change into a copy of a header or of the page source and requires
test_highlight_page.cpp to turn red in exactly the checks named. The test reads the page source from its argument: each
run is given its own tree's copy. The tree is never touched: the files' sha256 are read before and after, and a
change is the RIG.

  P1  HasEntry tests a prefix, not equality            -> T5
  P2  HasEntry compares case-sensitively               -> T1 T3 T4
  P3  Canonical drops duplicates with case folded       -> C1
  P5  ColorIndexOf accepts COUNT (the "1")             -> I9
  P6  ColorIndexOf refuses ""                          -> I1
  P7  NthToken returns the (n+1)-th entry              -> N1 N2
  P8  HL_BOX_HTML without its %HLA_ placeholder        -> A5
  P9  CustomOnly compares case-sensitively             -> U1
  P10 one hl-color radio put back on the page          -> P1 P2

    python -I sabotage_highlight_page.py [<repo-root> <c++ compiler>]   exit 0 as predicted, 1 otherwise, 2 the rig
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes, Rigs

if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

MATCH = os.path.join("include", "PrefixMatch.h")
COLORS = os.path.join("include", "HighlightColors.h")
AIRLINES = os.path.join("include", "HighlightAirlines.h")
TEST = os.path.join("test", "host", "test_highlight_page.cpp")
PAGE = os.path.join("src", "ConfigurationWebServer.cpp")
SOURCES = (MATCH, COLORS, AIRLINES, TEST, PAGE)
TEST_COUNT = 33

# (label, file, old, new, the checks that must go red)
PLANTS = [
    ("P1 HasEntry a prefix test", MATCH,
     "        if (len > 0 && SameFolded(start, len, code)) return true;\n",
     "        if (len > 0) {\n"
     "            size_t i = 0;\n"
     "            while (code[i] != '\\0' && Fold(start[i]) == Fold(code[i])) ++i;\n"
     "            if (code[i] == '\\0') return true;\n"
     "        }\n",
     {"T5"}),
    ("P2 HasEntry case-sensitive", MATCH,
     "        if (len > 0 && SameFolded(start, len, code)) return true;\n",
     "        if (len > 0 && SameExact(start, len, code, strlen(code))) return true;\n",
     {"T1", "T3", "T4"}),
    ("P3 Canonical duplicates case-folded", MATCH,
     "            if (l2 > 0 && SameExact(s2, l2, start, len)) skip = true;\n",
     "            if (l2 > 0 && l2 == len) {\n"
     "                bool eq = true;\n"
     "                for (size_t i = 0; i < len; ++i) eq = eq && Fold(s2[i]) == Fold(start[i]);\n"
     "                if (eq) skip = true;\n"
     "            }\n",
     {"C1"}),
    ("P5 ColorIndexOf accepts COUNT", COLORS,
     "    if (s[1] != '\\0' || s[0] < '0' || s[0] >= '0' + COUNT) return false;\n",
     "    if (s[1] != '\\0' || s[0] < '0' || s[0] > '0' + COUNT) return false;\n",
     {"I9"}),
    ("P6 ColorIndexOf refuses the empty text", COLORS,
     "        out = 0;\n        return true;\n",
     "        return false;\n",
     {"I1"}),
    ("P7 NthToken one past", MATCH,
     "        if (k == n) return true;\n",
     "        if (k == n + 1) return true;\n",
     {"N1", "N2"}),
    ("P8 the box markup without its placeholder", AIRLINES,
     '"\\" %HLA_" code "%><span>"',
     '"\\"><span>"',
     {"A5"}),
    ("P9 CustomOnly case-sensitive", MATCH,
     "        for (int c = 0; c < n && !skip; ++c) skip = SameFolded(start, len, codes[c]);\n",
     "        for (int c = 0; c < n && !skip; ++c) skip = SameExact(start, len, codes[c], strlen(codes[c]));\n",
     {"U1"}),
    ("P10 a color radio back on the page", PAGE,
     "                </fieldset>\n                %WXSECTION%\n",
     '                    <label class="check"><input name="hl-color" type="radio" value="0" %HLC_0%><span style="background:%HLS_0%"></span></label>\n'
     "                </fieldset>\n                %WXSECTION%\n",
     {"P1", "P2"}),
    ("P11 the four-color reply back on a refused hl-color", PAGE,
     '                          "Saved the other settings, but the color choice was NOT SAVED: this firmware has one color, teal.");\n',
     '                          "Saved the other settings, but the color choice was NOT SAVED: it must be one of the four "\n                          "colors.");\n',
     {"P3"}),
]


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+(\w+)\s", output, re.M)}


def build_and_run(src_root, tmp, tag):
    exe = os.path.join(tmp, f"t_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, "-I" + os.path.join(src_root, "include"), os.path.join(src_root, TEST), "-o", exe],
                       capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe, os.path.join(src_root, PAGE)], capture_output=True, text=True)


def shas():
    return {rel: hashlib.sha256(open(os.path.join(ROOT, rel), "rb").read()).hexdigest() for rel in SOURCES}


def plant(i, label, rel, old, new, want, tmp):
    original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
    if original.count(old) != 1:
        print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old.strip()[:70]!r}")
        raise sc.Rig()
    root = os.path.join(tmp, f"p{i}")
    for other in SOURCES:
        os.makedirs(os.path.dirname(os.path.join(root, other)), exist_ok=True)
        shutil.copy(os.path.join(ROOT, other), os.path.join(root, other))
    target = os.path.join(root, rel)
    open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
    if open(target, encoding="utf-8", newline="").read() == original:
        print(f"  RIG {label}: the plant did not apply")
        raise sc.Rig()
    r = build_and_run(root, tmp, f"p{i}")
    if r.returncode >= 2 or not sc.COUNT.search(r.stdout):
        print(f"  RIG {label}: the planted test did not run (exit {r.returncode})")
        raise sc.Rig()
    got = test_red(r.stdout)
    ok = r.returncode == 1 and got == want
    print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
    return ok


def main():
    before = shas()
    rigs = sc.Rigs()
    tmp = tempfile.mkdtemp(prefix="hp-sab-")
    bad = 0
    try:
        try:
            r0 = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        print(f"  control: test_highlight_page {TEST_COUNT} checks, 0 failures")
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            ok = rigs.run(label, plant, i, label, rel, old, new, want, tmp)
            if ok is False:
                bad += 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if shas() != before:
        print("  RIG: a tree file's bytes changed during the run")
        return 2
    print("  the tree's five files: the same bytes after as before")
    print("HIGHLIGHT PAGE SABOTAGES AS PREDICTED" if bad == 0 and not rigs.names
          else f"HIGHLIGHT PAGE SABOTAGES: {bad} NOT AS PREDICTED")
    return rigs.close(0 if bad == 0 else 1)


def anchor_entries():
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


CONTROL_TABLE = {"test_highlight_page": ("checks", TEST_COUNT)}


def control():
    with tempfile.TemporaryDirectory() as td:
        try:
            build_and_run(ROOT, td, "control")
        except sc.Rig:
            pass


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

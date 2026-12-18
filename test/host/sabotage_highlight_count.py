"""The live count's sabotages (registration REG_HIGHLIGHT 2026-12-17T23:56:45Z, LIVE COUNT). Each plants ONE change into a
copy of the page source or of PrefixMatch.h, lifts and runs the planted page's script (highlight_count_page.mjs), and
requires test_highlight_count.cpp to turn red in exactly the cases named. The tree is never touched: the files' sha256 are
read before and after, and a change is the RIG. Needs node: none found is the RIG, never a skip.

  S1  the page trims with JS trim(), not IsSpace's six      -> nbsp_dup nbsp_long
  S2  the page measures an entry in UTF-16 units, not bytes -> nbsp_long two_byte_16 four_byte_16
  S3  the page drops duplicates with case folded            -> box_typed_case typed_case
  S4  the page ignores the ticked boxes                     -> box_only box_typed_case nbsp_dup n17_box
  S5  PrefixMatch.h's IsSpace without '\\v' (the save moves) -> vtab
  S6  the over sentence says "delete", not "remove"         -> n17 n17_box many_then_long long_then_many

    python -I sabotage_highlight_count.py [<repo-root> <c++ compiler>]   exit 0 as predicted, 1 otherwise, 2 the rig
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

PAGE = os.path.join("src", "ConfigurationWebServer.cpp")
MATCH = os.path.join("include", "PrefixMatch.h")
TEST = os.path.join("test", "host", "test_highlight_count.cpp")
LIFT = os.path.join("test", "host", "highlight_count_page.mjs")
SOURCES = (PAGE, MATCH, TEST, LIFT)
TEST_COUNT = 32

# (label, file, old, new, the checks that must go red)
PLANTS = [
    ("S1 the page trims with trim()", PAGE,
     "                          while(b<e&&sp(t[b])) b++;\n"
     "                          while(e>b&&sp(t[e-1])) e--;\n"
     "                          t=t.slice(b,e);\n",
     "                          t=t.trim();\n",
     {"nbsp_dup", "nbsp_long"}),
    ("S2 the page counts UTF-16 units", PAGE,
     "if(!l&&en.encode(t).length>15) l=t;",
     "if(!l&&t.length>15) l=t;",
     {"nbsp_long", "two_byte_16", "four_byte_16"}),
    ("S3 the page dedupes with case folded", PAGE,
     "if(t&&u.indexOf(t)<0){",
     "if(t&&u.map(function(x){ return x.toLowerCase(); }).indexOf(t.toLowerCase())<0){",
     {"box_typed_case", "typed_case"}),
    ("S4 the page ignores the ticked boxes", PAGE,
     "                        for(i=0;i<q.length;i++) s+=','+q[i].value;\n",
     "",
     {"box_only", "box_typed_case", "nbsp_dup", "n17_box"}),
    ("S5 IsSpace without the vertical tab", MATCH,
     "c == '\\v' || ",
     "",
     {"vtab"}),
    ("S6 the over sentence says delete", PAGE,
     "' of 16 entries used: remove '",
     "' of 16 entries used: delete '",
     {"n17", "n17_box", "many_then_long", "long_then_many"}),
]


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+(\w+)\s", output, re.M)}


def node():
    found = shutil.which("node")
    if not found:
        print("  RIG: no node found; the page's script cannot run")
        raise sc.Rig()
    return found


def build_and_run(src_root, tmp, tag):
    exe = os.path.join(tmp, f"t_{tag}.exe")
    results = os.path.join(tmp, f"r_{tag}.txt")
    c = subprocess.run([CXX, *FLAGS, "-I" + os.path.join(src_root, "include"), os.path.join(src_root, TEST), "-o", exe],
                       capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the grader did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    n = subprocess.run([node(), os.path.join(src_root, LIFT), os.path.join(src_root, PAGE), results],
                       capture_output=True, text=True)
    if n.returncode != 0:
        print(f"  RIG {tag}: the page's script was not lifted or did not run (exit {n.returncode})\n{n.stdout[-600:]}"
              f"{n.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe, results], capture_output=True, text=True)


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
        print(f"  RIG {label}: the planted grader did not run (exit {r.returncode})")
        raise sc.Rig()
    got = test_red(r.stdout)
    ok = r.returncode == 1 and got == want
    print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
    return ok


def main():
    before = shas()
    rigs = sc.Rigs()
    tmp = tempfile.mkdtemp(prefix="hc-sab-")
    bad = 0
    try:
        try:
            r0 = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted grader did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        print(f"  control: test_highlight_count {TEST_COUNT} checks, 0 failures")
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            ok = rigs.run(label, plant, i, label, rel, old, new, want, tmp)
            if ok is False:
                bad += 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if shas() != before:
        print("  RIG: a tree file's bytes changed during the run")
        return 2
    print("  the tree's four files: the same bytes after as before")
    print("HIGHLIGHT COUNT SABOTAGES AS PREDICTED" if bad == 0 and not rigs.names
          else f"HIGHLIGHT COUNT SABOTAGES: {bad} NOT AS PREDICTED")
    return rigs.close(0 if bad == 0 else 1)


def anchor_entries():
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


CONTROL_TABLE = {"test_highlight_count": ("checks", TEST_COUNT)}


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

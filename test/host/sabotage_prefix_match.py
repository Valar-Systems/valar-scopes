"""The highlight matcher's sabotages (HIGHLIGHT_FINAL a3; registration REG_HIGHLIGHT, H1). Each plants ONE break into a
copy of include/PrefixMatch.h or src/AircraftManager.cpp and requires test_prefix_match.cpp to turn red in exactly the
checks named, no fewer and no more. The tree itself is never touched: both files' sha256 are read before and after, and a
change is the RIG.

  S1  the matcher drops its empty-field guard          -> K5M
  S2  the callsign's leading spaces are not skipped    -> K10M
  S3  the field is not case-folded                     -> K3M
  S4  match anywhere in the field, not as a prefix     -> K2M K11M
  S5  the first type hit returns Category at once      -> K7M
  S6  a too-long entry is cut to 15 and kept           -> PA5
  S7  a 17th entry is accepted (Ok; it cannot be stored in 16 slots, so it is dropped) -> PA6 PA7
  S8  ClassifyWatchlist's copy drops "&& !callsign.isEmpty()" (FINAL a3's own sabotage) -> K5W
      (the guard acts only on an EMPTY watchlist entry, which Initialise never stores; K5 builds its list directly)

    python -I sabotage_prefix_match.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise,
                                                                       2 the rig

With no arguments the root is this file's own repo and the compiler is $CXX (run.sh's --anchors, --control and full
passes run every driver that way). A plant that cannot be graded is recorded and the next one runs (sabotage_common's
Rigs); the driver then exits 2.
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes, and Rigs

if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "PrefixMatch.h")
MANAGER = os.path.join("src", "AircraftManager.cpp")
SOURCES = (HEADER, MANAGER)

# (label, file, old, new, the checks that must go red)
PLANTS = [
    ("S1 no empty-field guard", HEADER,
     "    if (field == nullptr || field[0] == '\\0') return false;  // an empty field never matches\n",
     "    if (field == nullptr) return false;\n",
     {"K5M"}),
    ("S2 the callsign's leading spaces kept", HEADER,
     "    const char* cs = SkipSpace(callsign);\n",
     "    const char* cs = callsign;\n",
     {"K10M"}),
    ("S3 the field not case-folded", HEADER,
     "        if (Fold(field[i]) != Fold(entry[i])) return false;\n",
     "        if (field[i] != Fold(entry[i])) return false;\n",
     {"K3M"}),
    ("S4 a match anywhere, not a prefix", HEADER,
     "    return StartsWithFolded(field, entry);\n",
     "    for (const char* f = field; *f != '\\0'; ++f)\n"
     "        if (StartsWithFolded(f, entry)) return true;\n"
     "    return false;\n",
     {"K2M", "K11M"}),
    ("S5 the first type hit returns Category", HEADER,
     "        if (Matches(e, type)) category = true;\n",
     "        if (Matches(e, type)) return Class::Category;\n",
     {"K7M"}),
    ("S6 a too-long entry cut and kept", HEADER,
     "        if (len > (size_t)MAX_LEN) return Refuse(out, bad, count, ParseResult::TooLong);\n",
     "        if (len > (size_t)MAX_LEN) len = (size_t)MAX_LEN;\n",
     {"PA5"}),
    ("S7 a 17th entry accepted", HEADER,
     "        if (len > 0 && count == MAX_ENTRIES) return Refuse(out, bad, count, ParseResult::TooMany);\n",
     "        // S7: a 17th entry accepted\n",
     {"PA6", "PA7"}),
    ("S8 the watchlist's empty-callsign guard dropped", MANAGER,
     "        if (callsign.startsWith(w) && !callsign.isEmpty()) return WatchClass::Specific;\n",
     "        if (callsign.startsWith(w)) return WatchClass::Specific;\n",
     {"K5W"}),
]

TEST = os.path.join("test", "host", "test_prefix_match.cpp")
EXTRACT = os.path.join("test", "host", "extract_classify_watchlist.py")
INC = "classify_watchlist_real.inc"
TEST_COUNT = 31


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+(\w+)\s", output, re.M)}


def build_and_run(src_root, tmp, tag):
    """Lift ClassifyWatchlist out of src_root, build the test against src_root's header, run it."""
    inc_dir = os.path.join(tmp, f"inc_{tag}")
    os.makedirs(inc_dir)
    x = subprocess.run([sys.executable, "-I", "-B", os.path.join(ROOT, EXTRACT), src_root, os.path.join(inc_dir, INC)],
                       capture_output=True, text=True)
    if x.returncode != 0:
        print(f"  RIG {tag}: the lift could not find ClassifyWatchlist (exit {x.returncode})\n{x.stdout[-600:]}")
        raise sc.Rig()
    exe = os.path.join(tmp, f"t_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, "-I" + os.path.join(src_root, "include"), "-I" + inc_dir, os.path.join(ROOT, TEST),
                        "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe], capture_output=True, text=True)


def shas():
    return {rel: hashlib.sha256(open(os.path.join(ROOT, rel), "rb").read()).hexdigest() for rel in SOURCES}


def plant(i, label, rel, old, new, want, tmp):
    """One plant into a copy; returns True when its red set is exactly `want`, exit 1. Raises sc.Rig when ungradable."""
    original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
    if original.count(old) != 1:
        print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old.strip()[:70]!r}")
        raise sc.Rig()
    planted = original.replace(old, new)
    root = os.path.join(tmp, f"p{i}")
    for other in SOURCES:
        os.makedirs(os.path.dirname(os.path.join(root, other)), exist_ok=True)
        shutil.copy(os.path.join(ROOT, other), os.path.join(root, other))
    target = os.path.join(root, rel)
    open(target, "w", encoding="utf-8", newline="").write(planted)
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
    tmp = tempfile.mkdtemp(prefix="pm-sab-")
    bad = 0
    try:
        try:
            r0 = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        print(f"  control: test_prefix_match {TEST_COUNT} checks, 0 failures; the lift exit 0")
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            ok = rigs.run(label, plant, i, label, rel, old, new, want, tmp)
            if ok is False:
                bad += 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if shas() != before:
        print("  RIG: a tree file's bytes changed during the run")
        return 2
    print("  the tree's PrefixMatch.h and AircraftManager.cpp: the same bytes after as before")
    print("PREFIX MATCH SABOTAGES AS PREDICTED" if bad == 0 and not rigs.names
          else f"PREFIX MATCH SABOTAGES: {bad} NOT AS PREDICTED")
    return rigs.close(0 if bad == 0 else 1)


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_prefix_match": ("checks", TEST_COUNT), "extract_classify_watchlist.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        try:
            build_and_run(ROOT, td, "control")
        except sc.Rig:
            pass   # the recorder holds the suite that failed; control_mode grades it against the table


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

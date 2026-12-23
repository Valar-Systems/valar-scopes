"""The kept marker scratch's sabotages (include/MarkerShape.h's AttachScratch, REG_REAL_LGFX.txt, the K stop of 2026-12-13):
each plants ONE break and requires its rows to turn red, through run_marker_scratch_lgfx.sh exactly as run.sh calls it.
The rows are S1 S2 S3 from check_setbuffer_depth.py and A C1 C2 L G K from test_marker_scratch_lgfx.cpp.

    python -I sabotage_marker_scratch_lgfx.py     exit 0 every sabotage as predicted, 1 otherwise, 2 the rig

Each plant runs in a temp copy of the tree (platformio.ini, include/, src/ and the runner's files). The library is the real
tree's .pio/libdeps copy, which the runner is given as its LIBROOT. A plant's red set must EQUAL its registered set: no row
may be red by luck, because each of these breaks has one known effect on the library.
  Y1 today's single setBuffer line: the panel stays 16-bit, so the library writes two bytes a pixel, past the end of px.
  Y2 the reversed order: setColorDepth after setBuffer deletes px and allocates the library's own buffer, so nothing
     reaches px.
  Y3 a second call site: an 8-bit setBuffer outside AttachScratch. Only the wiring check sees it, and it must.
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
# shutil.which reads PATH. A bare "bash" goes through CreateProcess's search on Windows, which looks in System32 (WSL's
# launcher) before PATH.
BASH = shutil.which("bash") or "bash"
OK_COUNT = 9   # the rows: S1 S2 S3 (the wiring check), A C1 C2 L G K (the test)

RUNNER = "test/host/run_marker_scratch_lgfx.sh"
FILES = [RUNNER, "test/host/check_setbuffer_depth.py", "test/host/cut_marker.py", "test/host/test_marker_scratch_lgfx.cpp",
         "test/host/lgfx_host/linux/fb.h", "platformio.ini"]
DIRS = ["include", "src"]

H, A = "include/MarkerShape.h", "src/AircraftManager.cpp"
BODY = "    s.deleteSprite();\n    s.setColorDepth(8);\n    s.setBuffer(px, kSide, kSide, 8);\n"
SITE = "        markershape::AttachScratch(markerScratch, markerScratchPx);   // the depth first: see MarkerShape.h\n"
PLANTS = [
    ("Y1 today's single setBuffer line", H, BODY, "    s.setBuffer(px, kSide, kSide, 8);\n",
     {"S2", "L", "G", "K"}),
    ("Y2 the reversed order", H, BODY, "    s.deleteSprite();\n    s.setBuffer(px, kSide, kSide, 8);\n    s.setColorDepth(8);\n",
     {"S2", "A", "L", "G", "K"}),
    ("Y3 a second call site", A, SITE,
     SITE + "        markerScratch.setBuffer(markerScratchPx, markershape::kSide, markershape::kSide, 8);\n",
     {"S1"}),
]


def posix(p):
    """A path bash can take: on Windows, dirname splits only at '/'."""
    return str(p).replace("\\", "/")


def red(output):
    return set(re.findall(r"^\s*FAIL\s+(\S+)", output, re.M))


def run(tree_dir, out):
    """The runner on `tree_dir`, with the real tree's library. Returns (red rows, exit code, output). Raises sc.Rig, its
    reason printed, when the runner is the rig or its rows are not OK_COUNT."""
    r = subprocess.run([BASH, posix(os.path.join(tree_dir, RUNNER)), posix(CXX), posix(sys.executable), posix(out), posix(ROOT)],
                       capture_output=True, text=True, encoding="utf-8", errors="replace")
    rows = re.findall(r"^\s*(?:ok|FAIL)\s+(\S+)", r.stdout, re.M)
    why = None
    if r.returncode not in (0, 1):
        why = f"the runner is the rig (exit {r.returncode})"
    elif len(rows) != OK_COUNT:
        why = f"the runner reported {len(rows)} rows, not {OK_COUNT}"
    elif (r.returncode == 0) != (not red(r.stdout)):
        why = f"the runner's exit {r.returncode} disagrees with its red rows {sorted(red(r.stdout))}"
    if why:
        print(f"  RIG: {why}:\n{r.stdout[-1200:]}{r.stderr[-600:]}")
        raise sc.Rig(why)
    return red(r.stdout), r.returncode, r.stdout


def tree(tmp):
    """A copy of what the runner reads, from the real tree."""
    for d in DIRS:
        shutil.copytree(os.path.join(ROOT, d), os.path.join(tmp, d), dirs_exist_ok=True)
    for f in FILES:
        os.makedirs(os.path.join(tmp, os.path.dirname(f)), exist_ok=True)
        shutil.copyfile(os.path.join(ROOT, f), os.path.join(tmp, f))


def restore(tmp):
    """The two files a plant may change, back to the real tree's bytes."""
    for p in (H, A):
        shutil.copyfile(os.path.join(ROOT, p), os.path.join(tmp, p))


def plant(tmp, out, label, path, old, new):
    restore(tmp)
    src = sc.read(os.path.join(ROOT, path))
    if src is None or src.count(old) != 1 or old == new:
        why = f"{label}: the anchor occurs {0 if src is None else src.count(old)} times, or the edit changes nothing"
        print(f"  RIG {why}")
        raise sc.Rig(why)
    with open(os.path.join(tmp, path), "w", encoding="utf-8", newline="\n") as f:
        f.write(src.replace(old, new))
    if sc.read(os.path.join(tmp, path)) == src:
        print(f"  RIG {label}: the plant did not apply")
        raise sc.Rig(f"{label}: the plant did not apply")
    got, _, text = run(tmp, out)
    return got, text


def main():
    bad = 0
    rigs = sc.Rigs()
    with tempfile.TemporaryDirectory(prefix="msl-sab-") as tmp:
        work, out = os.path.join(tmp, "tree"), os.path.join(tmp, "out")
        tree(work)
        try:
            got, code, text = run(work, out)
        except sc.Rig as e:
            print(f"  RIG: the unplanted run: {e}")
            return 2
        if got or code != 0:
            print(f"  RIG: the unplanted run is red: {sorted(got)}, exit {code}\n{text}")
            return 2
        print(f"  ok   unplanted: {OK_COUNT} rows, none red")
        for label, path, old, new, must in PLANTS:
            result = rigs.run(label, plant, work, out, label, path, old, new)
            if result is None:
                continue
            got, text = result
            ok = got == must
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (must be exactly {sorted(must)})")
            for line in text.splitlines():
                if re.match(r"^\s*FAIL\s+\S", line):
                    print("         " + line.strip())
            bad += not ok
        restore(work)
    print("MARKER SCRATCH SABOTAGES AS PREDICTED" if not bad else f"MARKER SCRATCH SABOTAGES: {bad} NOT AS PREDICTED")
    return rigs.close(1 if bad else 0)


def anchor_entries():
    return [(label, path, sc.read(os.path.join(ROOT, path)), old) for label, path, old, _, _ in PLANTS]


CONTROL_TABLE = {"run_marker_scratch_lgfx.sh": ("ok", OK_COUNT)}


def control():
    with tempfile.TemporaryDirectory(prefix="msl-ctl-") as tmp:
        work = os.path.join(tmp, "tree")
        tree(work)
        run(work, os.path.join(tmp, "out"))


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

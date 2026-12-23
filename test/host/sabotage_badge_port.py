"""wx-fb-check.py's port of include/BadgePlace.h, held to the C++ (REG-BADGE-128 Corrections 11-12). The frame check's
highlight test needs the boxes BadgePlace.h places the tags in, so it carries a Python port of the rule -- a THIRD copy.
run.sh's "badge port parity" block compares the port with the rule itself (test/host/badge_place_dump.cpp, built from
BadgePlace.h) over every position and badge set. This driver proves that comparison can fail: each plant breaks the
port in an IN-MEMORY copy of scripts/wx-fb-check.py, run as if it were the real file, and the parity must see it. The
real file's sha256 is compared before and after. An unplanted run must pass first, or nothing here means anything.

    python -I test/host/sabotage_badge_port.py      exit 0 = as predicted, 1 = not, 2 = rig    (the compiler: $CXX)

  P-mirror   bp_mirror's "+ 1" dropped             -> differences == EXACTLY the control's mirror + walk cases (every
                                                      non-identity case's boxes are 1 px narrower; identity is untouched)
  P-trunc    the walk's two lround_f32( -> int(    -> 0 < differences <= the control's walk cases (only the walk rounds)
  P-even     lround_f32's body -> round(v)         -> refuses at load: the lround pin's AssertionError

The neighbour step's candidates and the selftest's scenes (docs/wx-device.md, "The neighbour step and the frame
checker"), each with PlaceAll's parity untouched. The order and the flip plants use candidates no scene takes, so the
selftest stays green under both: only the comparison with the C++ can see them.
  P-order    K12 and K13 swapped in the table      -> EVERY candidate case differs, no scene does, selftest green
  P-flip     K8 not flipped                        -> the same
  P-cand-fit every candidate taken as fitting      -> differences == EXACTLY the control's cases with one that does not
  P-scene-k  MR2a's mover told another candidate   -> exactly 1 scene differs, no candidate case does
"""
import contextlib
import hashlib
import io
import os
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]
CHECKER = os.path.join(ROOT, "scripts", "wx-fb-check.py")
DUMP = os.path.join(ROOT, "test", "host", "badge_place_dump.cpp")
# Every position on the 240 square, times the 18 badge sets (1-3 tags, times no special tag or a 3- or 4-letter one,
# with or without NEW): the case count Correction 11 registered. The one place it lives.
CASES = 240 * 240 * 18
CANDIDATE_CASES = 80 * 80 * 18   # every third column and row, the same badge sets
SCENES = 6

MIRROR = "    return (2 * ax - (b[2] - 1), b[1], 2 * ax - b[0] + 1, b[3])\n"
WALK = "        ox, oy = lround_f32(f32(vx * tt)), lround_f32(f32(vy * tt))\n"
BODY = ("    a = math.floor(abs(v) + 0.5)\n"
        "    return int(a) if v >= 0 else -int(a)\n")
PLANTS = {
    "P-mirror": [(MIRROR, "    return (2 * ax - (b[2] - 1), b[1], 2 * ax - b[0], b[3])   # SABOTAGE P-mirror\n")],
    "P-trunc": [(WALK, "        ox, oy = int(f32(vx * tt)), int(f32(vy * tt))   # SABOTAGE P-trunc\n")],
    "P-even": [(BODY, "    return round(v)   # SABOTAGE P-even\n")],
}
ROWS = "BP_ROWS = (0, -1, 1, 0, -1, 1, -2, 2, -2, 2, -3, 3, -3, 3)\n"
FLIP = "BP_FLIP = (False, False, False, True, True, True, False, False, True, True, False, False, True, True)\n"
FIT = "    return all(bp_fits(bp_apply(p, g, ax), c, r, inset) for g in groups)\n"
SCENE_K = '    "MR2a": [((105, 28), ("NEAR",), 0), ((119, 34), ("HIGH",), 2)],\n'
STEP_PLANTS = {
    "P-order": [(ROWS, "BP_ROWS = (0, -1, 1, 0, -1, 1, -2, 2, -2, 2, -3, 3, 3, -3)   # SABOTAGE P-order\n")],
    "P-flip": [(FLIP, "BP_FLIP = (False, False, False, True, True, True, False, False, False, True, False, False, True, "
                      "True)   # SABOTAGE P-flip\n")],
    "P-cand-fit": [(FIT, "    return True   # SABOTAGE P-cand-fit\n")],
    "P-scene-k": [(SCENE_K, '    "MR2a": [((105, 28), ("NEAR",), 0), ((119, 34), ("HIGH",), 1)],   # SABOTAGE P-scene-k\n')],
}


def sha(p):
    return hashlib.sha256(open(p, "rb").read()).hexdigest()


def build(exe):
    return subprocess.run([CXX, *FLAGS, DUMP, "-o", exe], capture_output=True, text=True)


def run_port(text, exe):
    """The parity of a checker whose source is `text`, run as the real file: ("ran", cases, differences, paths, the
    dump's echo), or ("refused", the message) when it will not load."""
    ns = {"__name__": "badge_port_sabotage", "__file__": CHECKER}
    try:
        with contextlib.redirect_stdout(io.StringIO()):
            exec(compile(text, CHECKER, "exec"), ns)
    except AssertionError as e:
        return ("refused", str(e))
    cases, diff, paths, dumped, _ = ns["parity"](exe, ns["load_source"]())
    return ("ran", cases, diff, paths, dumped)


def run_step(text, exe, selftest=False):
    """The neighbour step's two comparisons of a checker whose source is `text`: (candidate cases, differences, cases
    with a candidate off the disc, the dump's echo), (scenes, the differing ones' names, the echo), the selftest's
    exit."""
    ns = {"__name__": "badge_port_sabotage", "__file__": CHECKER}
    with contextlib.redirect_stdout(io.StringIO()):
        exec(compile(text, CHECKER, "exec"), ns)
        src = ns["load_source"]()
        rc = ns["selftest"](src) if selftest else None
    n, diffs, dumped = ns["parity_scenes"](exe, src)
    return ns["parity_candidates"](exe, src), (n, [d[0] for d in diffs], dumped), rc


def plant(text, name, edits):
    for old, new in edits:
        if text.count(old) != 1:
            raise RuntimeError(f"{name}: the anchor occurs {text.count(old)} times")
        text = text.replace(old, new)
    return text


def main():
    before = sha(CHECKER)
    src = sc.read(CHECKER)
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "badge_place_dump.exe")
        b = build(exe)
        if b.returncode != 0:
            print(f"  RIG: badge_place_dump.cpp did not compile ({CXX})\n{b.stderr[-800:]}"); return 2
        r = run_port(src, exe)
        if r[0] != "ran" or r[1] != CASES or r[2] != 0 or r[4] != r[1] or r[3]["fallback"] != 0 \
                or min(r[3]["identity"], r[3]["mirror"], r[3]["walk"]) == 0:
            print(f"control (the real port): not as registered ({r}) -- the rig is broken"); return 2
        ctl = r[3]
        print(f"control (the real port): {r[1]} cases, 0 differences; " + ", ".join(f"{k} {v}" for k, v in ctl.items()))
        want = {
            "P-mirror": (lambda r: r[0] == "ran" and r[2] == ctl["mirror"] + ctl["walk"],
                         f"differences == {ctl['mirror'] + ctl['walk']} (mirror + walk)"),
            "P-trunc": (lambda r: r[0] == "ran" and 0 < r[2] <= ctl["walk"], f"0 < differences <= {ctl['walk']} (walk)"),
            "P-even": (lambda r: r[0] == "refused" and "lround pin" in r[1], "refused at load by the lround pin"),
        }
        bad = 0
        for name, edits in PLANTS.items():
            try:
                planted = plant(src, name, edits)
            except RuntimeError as e:
                print(f"  RIG {e}"); return 2
            assert planted != src, f"{name}: the sabotage did not apply"
            r = run_port(planted, exe)
            ok = want[name][0](r)
            bad += not ok
            got = f"refused: {r[1]}" if r[0] == "refused" else f"{r[1]} cases, {r[2]} differences"
            print(f"  {'ok  ' if ok else 'FAIL'} {name}: {got} (want {want[name][1]})")

        s = run_step(src, exe, selftest=True)
        unfit = s[0][2]
        if s != ((CANDIDATE_CASES, 0, unfit, CANDIDATE_CASES), (SCENES, [], SCENES), 0) or not unfit:
            print(f"control (the real port's candidates and scenes): not as registered ({s}) -- the rig is broken")
            return 2
        print(f"control (the real port): {CANDIDATE_CASES} candidate cases, 0 differences, {unfit} with one off the disc; "
              f"{SCENES} scenes, 0 differences; the selftest passes")
        every = (CANDIDATE_CASES, [], 0)          # candidate differences, the scenes that differ, the selftest's exit
        step_want = {"P-order": every, "P-flip": every, "P-cand-fit": (unfit, [], None), "P-scene-k": (0, ["MR2a"], None)}
        for name, edits in STEP_PLANTS.items():
            try:
                planted = plant(src, name, edits)
            except RuntimeError as e:
                print(f"  RIG {e}"); return 2
            assert planted != src, f"{name}: the sabotage did not apply"
            (n, diff, _, dumped), (scenes, off, sdumped), rc = run_step(planted, exe, step_want[name][2] is not None)
            ok = (diff, off, rc) == step_want[name] and n == dumped == CANDIDATE_CASES and scenes == sdumped == SCENES
            got = f"{diff} candidate cases and scenes {off} differ, selftest exit {rc}"
            if name in ("P-order", "P-flip"):     # and PlaceAll's own parity does not move
                own = run_port(planted, exe)[2]
                ok = ok and own == 0
                got += f", PlaceAll's parity {own}"
            bad += not ok
            print(f"  {'ok  ' if ok else 'FAIL'} {name}: {got} (want {step_want[name]})")
    after = sha(CHECKER)
    print(f"real scripts/wx-fb-check.py unchanged: {before == after} ({after[:12]})")
    print("BADGE PORT SABOTAGES AS PREDICTED" if not bad and before == after else
          f"BADGE PORT SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if not bad and before == after else 1


# --control: this driver's unplanted run alone -- the dump must build and run clean on the real port's cases.
CONTROL_TABLE = {"badge_place_dump": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "badge_place_dump.exe")
        build(exe)
        run_port(sc.read(CHECKER), exe)


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    text = sc.read(CHECKER)
    return [(name, "scripts/wx-fb-check.py", text, old) for name, edits in {**PLANTS, **STEP_PLANTS}.items()
            for old, _ in edits]


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

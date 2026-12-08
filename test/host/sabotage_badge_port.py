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

MIRROR = "    return (2 * ax - (b[2] - 1), b[1], 2 * ax - b[0] + 1, b[3])\n"
WALK = "        ox, oy = lround_f32(f32(vx * tt)), lround_f32(f32(vy * tt))\n"
BODY = ("    a = math.floor(abs(v) + 0.5)\n"
        "    return int(a) if v >= 0 else -int(a)\n")
PLANTS = {
    "P-mirror": [(MIRROR, "    return (2 * ax - (b[2] - 1), b[1], 2 * ax - b[0], b[3])   # SABOTAGE P-mirror\n")],
    "P-trunc": [(WALK, "        ox, oy = int(f32(vx * tt)), int(f32(vy * tt))   # SABOTAGE P-trunc\n")],
    "P-even": [(BODY, "    return round(v)   # SABOTAGE P-even\n")],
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
    return [(name, "scripts/wx-fb-check.py", text, old) for name, edits in PLANTS.items() for old, _ in edits]


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

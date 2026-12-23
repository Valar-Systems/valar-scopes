"""Two texts an owner should not see (docs/follow-line-and-tab.md) and a Save that says nothing (docs/save-other-tab.md):
the sabotages. Each plants ONE break into a copy of
src/AircraftManager.cpp or src/ConfigurationWebServer.cpp and requires check_follow_line_and_tab.py to turn red in exactly
the row named. The tree itself is never touched. Every plant's row was written down before the code.

    python -I sabotage_follow_line_and_tab.py [<repo-root> [<c++ compiler>]]   exit 0 as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo (run.sh's --anchors and --control passes run every driver that way). The
compiler is not used: this driver plants no compiled code.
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
    ROOT = sys.argv[1]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

SOURCE = os.path.join("src", "AircraftManager.cpp")
HEADER = os.path.join("src", "AircraftManager.h")
PAGE = os.path.join("src", "ConfigurationWebServer.cpp")
READS = (SOURCE, HEADER, PAGE)
CHECK = os.path.join("test", "host", "check_follow_line_and_tab.py")
CALL = "#ifdef FOLLOW_BENCH\n    DrawFollowHud(backbuffer);\n#endif\n"
BODY = "#ifdef FOLLOW_BENCH\nvoid AircraftManager::DrawFollowHud("
SAYS = "leaderboard below to compare"
PLACE = '                <div class="stand">%LB_STANDING%</div>\n'
SWITCH = '                    <summary>Spotting leaderboard <input name="lb-enabled" type="checkbox" %LB_ENABLED%></summary>\n'

# (label, file, [(old, new)], the row that must go red)
PLANTS = [
    ("S1 the call is back outside the bench's #ifdef", SOURCE, [(CALL, "    DrawFollowHud(backbuffer);\n")], {"T1"}),
    ("S2 the body is compiled for everyone", SOURCE, [(BODY, BODY.replace("#ifdef FOLLOW_BENCH", "#if 1"))], {"T1"}),
    ("S3 the sentence names the old tab again", PAGE,
     [(SAYS, "leaderboard under Location &amp; Radar to compare")], {"T2"}),
    ("S4 the sentence moves to after its switch", PAGE, [(PLACE, ""), (SWITCH, SWITCH + PLACE)], {"T2"}),
    # S5-S9 are planted in a browser too: test/host/save_other_tab.mjs --sabotage.
    ("S5 the refused box is not heard in the capture phase", PAGE,
     [("}, true);   // capture: this event does not bubble", "}, false);")], {"T3"}),
    ("S6 the folds stay closed", PAGE, [("d.open = true;", ";")], {"T3"}),
    ("S7 the tab is not opened", PAGE, [("showSection(sec.dataset.sec.split(' ')[0]);", ";")], {"T3"}),
    ("S8 the browser's message is cancelled", PAGE,
     [("if (refused) return;", "e.preventDefault(); if (refused) return;")], {"T3"}),
    ("S9 every refused box is acted on", PAGE, [("if (refused) return;", "")], {"T3"}),
]


def run_check(root):
    r = subprocess.run([sys.executable, "-I", os.path.join(ROOT, CHECK), root], capture_output=True, text=True)
    return r.stdout, r.returncode


def main():
    out, code = run_check(ROOT)
    if code != 0:
        print(f"  RIG: the unplanted check did not pass (exit {code})\n{out[-600:]}")
        return 2
    print("  control: check_follow_line_and_tab exit 0")
    tmp, bad = tempfile.mkdtemp(prefix="fl-sab-"), 0
    try:
        for i, (label, rel, edits, want) in enumerate(PLANTS):
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, "src"))
            for other in READS:
                shutil.copy(os.path.join(ROOT, other), os.path.join(root, other))
            target = os.path.join(root, rel)
            original = planted = open(target, encoding="utf-8", newline="").read()
            for old, new in edits:
                if planted.count(old) != 1:
                    print(f"  RIG {label}: the anchor occurs {planted.count(old)} times: {old!r}")
                    return 2
                planted = planted.replace(old, new)
            assert planted != original, "the plant did not apply"
            open(target, "w", encoding="utf-8", newline="").write(planted)
            out, code = run_check(root)
            if code not in (0, 1):
                print(f"  RIG {label}: the check did not run (exit {code})\n{out[-400:]}")
                return 2
            got = {m.group(1) for m in re.finditer(r"^(T\d) .*: False$", out, re.M)}
            ok = code == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)})")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("FOLLOW LINE AND TAB SABOTAGES AS PREDICTED" if bad == 0
          else f"FOLLOW LINE AND TAB SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchors in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, edits, _ in PLANTS for old, _ in edits]


# --control: this driver's unplanted run alone, nothing planted.
CONTROL_TABLE = {"check_follow_line_and_tab.py": ("exit", 0)}


def control():
    run_check(ROOT)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

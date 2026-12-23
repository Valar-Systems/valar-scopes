"""The settings page's percent sign: its sabotages (include/HtmlEscape.h; docs/config-percent.md). Each plants ONE break into
a copy of the tree's file and requires the checks to turn red in exactly the rows named, no fewer and no more. The tree
itself is never touched. Every plant's rows were written down before the code.

    python -I sabotage_config_percent.py [<repo-root> <c++ compiler>]   exit 0 all as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX (run.sh's --anchors and --control passes run
every driver that way).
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
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "HtmlEscape.h")
SOURCE = os.path.join("src", "ConfigurationWebServer.cpp")
INI = "platformio.ini"
TEST = "test_config_percent"
TEST_SRC = os.path.join("test", "host", TEST + ".cpp")
WIRED = os.path.join("test", "host", "check_config_percent_wired.py")
PERCENT = """            case '%': out += "&#37;";  break;"""
AMP = """            case '&': out += "&amp;";  break;"""
INCLUDE = '#include "HtmlEscape.h"'
ONE_BOX = 'const String loc0Name = HtmlEscape(prefs.getString("loc0-name", ""));'
SCREENS = 'const String eamScreens = HtmlEscape(prefs.isKey("eam-screens")'
ALSO = "return HtmlEscape(custom);"
PIN = "ESP32Async/ESPAsyncWebServer @ 3.11.1"

# (label, file, old, new, the rows that must go red: H rows for the header, E rows for the page's file and the pin)
PLANTS = [
    ("P1 the percent sign is not escaped", HEADER, PERCENT, "", {"H1", "H2", "H3"}),
    ("P2 it becomes the wrong character", HEADER, PERCENT, PERCENT.replace("&#37;", "&#36;"), {"H4"}),
    ("P3 the ampersand is not escaped", HEADER, AMP, "", {"H4"}),
    ("P4 the page's file has its own HtmlEscape again", SOURCE, INCLUDE,
     INCLUDE + "\nstatic String HtmlEscape(const String& in) { return in; }", {"E1"}),
    ("P5 one box is read without it", SOURCE, ONE_BOX, 'const String loc0Name = prefs.getString("loc0-name", "");', {"E2"}),
    ("P6 the library moves to another version", INI, PIN, PIN.replace("3.11.1", "3.12.0"), {"E3"}),
    ("P7 Missileer's screens box is read without it", SOURCE, SCREENS, SCREENS.replace("HtmlEscape(", "String("), {"E4"}),
    ("P8 the Also color box is served without it", SOURCE, ALSO, "return custom;", {"E5"}),
]

# The suite count lives here and nowhere else (lint_driver_counts.py): the run path and --control both read it.
PERCENT_CHECKS = 5


def red(output):
    return ({m.group(1) for m in re.finditer(r"^\s*FAIL\s+(H\d)\s", output, re.M)}
            | {m.group(1) for m in re.finditer(r"^(E\d) .*: False$", output, re.M)})


def build_and_run(include, tmp, tag):
    """The test built against `include`'s HtmlEscape.h, over the real page."""
    exe = os.path.join(tmp, f"{TEST}_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, "-I" + include, "-I" + os.path.join(ROOT, "test", "host", "arduino_shim"),
                        os.path.join(ROOT, TEST_SRC), "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: {TEST} did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    r = subprocess.run([exe, os.path.join(ROOT, SOURCE)], capture_output=True, text=True)
    return r.stdout, r.returncode


def run_wired(root):
    r = subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), root], capture_output=True, text=True)
    return r.stdout, r.returncode


def main():
    tmp = tempfile.mkdtemp(prefix="cp-sab-")
    try:
        try:
            out, code = build_and_run(os.path.join(ROOT, "include"), tmp, "control")
        except sc.Rig:
            return 2
        if code != 0 or f"{PERCENT_CHECKS} checks, 0 failures" not in out:
            print(f"  RIG: the unplanted test did not pass with {PERCENT_CHECKS} checks\n{out[-600:]}")
            return 2
        out, code = run_wired(ROOT)
        if code != 0:
            print(f"  RIG: the unplanted wiring check did not pass (exit {code})\n{out[-600:]}")
            return 2
        print(f"  control: {TEST} {PERCENT_CHECKS} checks, 0 failures; check_config_percent_wired exit 0")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            for keep in ([HEADER] if rel == HEADER else [SOURCE, INI, TEST_SRC]):
                os.makedirs(os.path.join(root, os.path.dirname(keep)), exist_ok=True)
                shutil.copy(os.path.join(ROOT, keep), os.path.join(root, keep))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            if rel == HEADER:
                try:
                    out, code = build_and_run(os.path.join(root, "include"), tmp, f"p{i}")
                except sc.Rig:
                    return 2
            else:
                out, code = run_wired(root)
            if code not in (0, 1):
                print(f"  RIG {label}: a check did not run (exit {code})")
                return 2
            got = red(out)
            ok = code == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)})")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("CONFIG PERCENT SABOTAGES AS PREDICTED" if bad == 0 else f"CONFIG PERCENT SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {TEST: ("checks", PERCENT_CHECKS), "check_config_percent_wired.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        build_and_run(os.path.join(ROOT, "include"), td, "control")
        run_wired(ROOT)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

"""A Wi-Fi or factory reset clears the persisted join failure: its sabotages (src/FactoryReset.cpp). Each plants ONE
break into a copy of src/FactoryReset.cpp and requires test_reset_join's checks to turn red in exactly the cases named,
no fewer and no more. The tree itself is never touched. Every row's cases were written down before the code
(REG_RESET_JOIN, 2026-12-22T22:15:52Z).

    python -I sabotage_reset_join.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX (run.sh's --anchors and --control passes run
every driver that way). The REAL FactoryReset.cpp uses `if constexpr`, so a compiler older than GCC 7 cannot build it:
there every build is the RIG, which is the compiler's failure and never a pass.
"""
import os
import re
import subprocess
import sys
import tempfile
import shutil

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes

if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++", "-std=c++17"]

SOURCE = os.path.join("src", "FactoryReset.cpp")
TEST = "test_reset_join"
CHECKS = 10
CLEAR = "        if (ClearNamespace(wifinvs::JOIN_NS))\n            note(wifinvs::JOIN_NS);\n"

FORGET = ("            wifikeep::BeforeForget();   // H1: or a driver on RAM forgets only the RAM copy\n"
          "            forgetWifiCredentials();\n")

# (label, file, old, new, the checks that must go red)
PLANTS = [
    ("PL1 the join record is not cleared", SOURCE, CLEAR, "", {"J1", "J2", "J3", "J5", "J7"}),
    ("PL2 the join record is cleared by the factory tier only", SOURCE, CLEAR,
     "        if (tier == Tier::Factory && ClearNamespace(wifinvs::JOIN_NS))\n            note(wifinvs::JOIN_NS);\n",
     {"J1", "J3", "J5", "J7"}),
    ("PL3 only the last failure is removed, by key; the counter stays", SOURCE, CLEAR,
     "        {\n            Preferences p;\n            if (p.begin(wifinvs::JOIN_NS, false)) {\n"
     '                p.remove("lastfail");\n                p.end();\n            }\n        }\n'
     "        note(wifinvs::JOIN_NS);\n",
     {"J3", "J7"}),
    ("PL4 the settings are cleared by the Wi-Fi tier too", SOURCE, CLEAR,
     CLEAR + "        ClearNamespace(\"config\", PRESERVE_KEY);\n", {"J4"}),
    ("PL5 the driver is put on flash after the credentials are forgotten", SOURCE, FORGET,
     "            forgetWifiCredentials();\n            wifikeep::BeforeForget();\n", {"J6"}),
    ("PL6 only a factory reset puts the driver on flash", SOURCE, FORGET,
     "            if (tier == Tier::Factory) wifikeep::BeforeForget();\n            forgetWifiCredentials();\n", {"J6"}),
]


def red(output):
    return {m.group(1) for m in re.finditer(r"^  FAIL ([CJ]\d)\b", output, re.M)}


def build_and_run(root, tmp, tag):
    """The test against root's FactoryReset.cpp. Returns its output and the set of its exit codes."""
    exe = os.path.join(tmp, f"{TEST}_{tag}.exe")
    host = os.path.join(ROOT, "test", "host")
    c = subprocess.run([CXX, *FLAGS, "-I" + os.path.join(host, "reset_shim"), "-I" + os.path.join(ROOT, "include"),
                        os.path.join(host, TEST + ".cpp"), os.path.join(root, SOURCE), "-o", exe],
                       capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: {TEST} did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    r = subprocess.run([exe], capture_output=True, text=True)
    return r.stdout, {r.returncode}


def main():
    tmp = tempfile.mkdtemp(prefix="rj-sab-")
    try:
        try:
            out, codes = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if codes != {0} or f"{CHECKS} checks, 0 failures" not in out:
            print(f"  RIG: the unplanted test did not pass with {CHECKS} checks\n{out[-600:]}")
            return 2
        print(f"  control: {TEST} {CHECKS} checks, 0 failures")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, "src"))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            try:
                out, codes = build_and_run(root, tmp, f"p{i}")
            except sc.Rig:
                return 2
            if codes - {0, 1}:
                print(f"  RIG {label}: the test did not run (exit {sorted(codes)})\n{out[-400:]}")
                return 2
            got = red(out)
            ok = 1 in codes and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)})")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("RESET JOIN SABOTAGES AS PREDICTED" if bad == 0 else f"RESET JOIN SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, against its own table, nothing planted.
CONTROL_TABLE = {TEST: ("checks", CHECKS)}


def control():
    with tempfile.TemporaryDirectory() as td:
        build_and_run(ROOT, td, "control")


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

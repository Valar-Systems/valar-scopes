"""A Save that fails does not cost the Wi-Fi that worked (include/WifiKeep.h, H1): its sabotages. Each plants ONE break into
a copy of the files and requires test_wifi_keep's W rows and check_wifi_keep_wired.py's K rules to turn red in exactly the
cases named, no fewer and no more. The tree itself is never touched. The cases were written down before the first run.

    python -I sabotage_wifi_keep.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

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

RULE = os.path.join("include", "WifiKeep.h")
ESP = os.path.join("include", "WifiKeepEsp.h")
GLUE = os.path.join("include", "WiFiManagerHelpers.h")
APP = os.path.join("src", "main.cpp")
RESET = os.path.join("src", "FactoryReset.cpp")
WATCHDOG = os.path.join("src", "NetWatchdog.cpp")
PAGE = os.path.join("src", "ConfigurationWebServer.cpp")
TESTDIR = os.path.join("test", "host")
TEST = "test_wifi_keep"
WIRED = "check_wifi_keep_wired"
CHECKS = 17
RULES = 6

ONLY = "{ return tries && networkSaved && !credsOnHost; }"
ASK = "            wifikeep::AtSaveNow(tries, saved);\n"
KEEP = "  if (connected) wifikeep::AfterJoinNow();\n"
FORGET = "            wifikeep::BeforeForget();"
MARK = "                    if (s.failedSinceSave && wifikeep::TheState().held) wifikeep::MarkOldKept(true);\n"
CLEAR = "    if (connected) wifikeep::MarkOldKept(false);\n"
STORE_THEN_WRITE = ("    else if (!d.StoreInFlash()) k = Kept::StorageRefused;\n"
                    "    else if (!d.Write(c)) k = Kept::WriteRefused;\n")

# (label, file, old, new, the W rows and K rules that must go red)
PLANTS = [
    ("P1 every Save counts, also one that starts no try", RULE, ONLY, "{ (void)tries; return networkSaved && !credsOnHost; }", {"W1"}),
    ("P2 a new unit waits for the join too", RULE, ONLY, "{ (void)networkSaved; return tries && !credsOnHost; }", {"W1", "W8"}),
    ("P3 the 4-inch is not left out", RULE, ONLY, "{ (void)credsOnHost; return tries && networkSaved; }", {"W1", "W11"}),
    ("P4 the pair goes to flash at once, as before", RULE, ONLY, "{ (void)tries; (void)networkSaved; (void)credsOnHost; return false; }",
     {"W1", "W2", "W3", "W4", "W5", "W6", "W12", "W13", "W14", "W15", "W16"}),
    ("P5 the write comes before the driver is back on flash", RULE, STORE_THEN_WRITE,
     "    else if (!d.Write(c)) k = Kept::WriteRefused;\n    else if (!d.StoreInFlash()) k = Kept::StorageRefused;\n", {"W6", "W7", "W9"}),
    ("P6 nobody asks which network it joined", RULE, "    else if (!d.JoinedTo(c)) k = Kept::OtherNetwork;\n", "", {"W12"}),
    ("P7 the password's copy stays behind", RULE, "    d.Wipe(c);   //", "    //", {"W15"}),
    ("P8 a refused RAM setting is not said", RULE, "    if (!d.StoreInRam()) return false;\n", "    d.StoreInRam();\n", {"W14"}),
    ("P9 a refused write is called a write", RULE, "    else if (!d.Write(c)) k = Kept::WriteRefused;\n", "    else d.Write(c);\n", {"W13"}),
    ("P10 a join writes when nothing was held back", RULE, "    if (!s.held) return Kept::NotHeld;\n", "", {"W11"}),
    ("P11 only the first Save sets RAM", RULE, "    if (!d.StoreInRam()) return false;\n", "    if (s.held) return true;\n    if (!d.StoreInRam()) return false;\n", {"W16"}),
    ("P12 the callback asks only under a condition", GLUE, ASK, "            if (stationOn) wifikeep::AtSaveNow(tries, saved);\n", {"K2"}),
    ("P13 the driver's present pair decides, not what was saved", GLUE, ASK, "            wifikeep::AtSaveNow(tries, wm.getWiFiSSID(true).length() != 0);\n", {"K2"}),
    ("P14 the joined network is never kept", APP, KEEP, "", {"K3"}),
    ("P15 it is kept only after a Save that had a name", APP, KEEP, "  if (connected && saveHadName) wifikeep::AfterJoinNow();\n", {"K3"}),
    ("P16 only a factory reset reaches flash", RESET, FORGET, "            if (tier == Tier::Factory) wifikeep::BeforeForget();", {"K4"}),
    ("P17 somebody else sets the storage", WATCHDOG, "    WiFi.mode(WIFI_OFF);\n", "    WiFi.mode(WIFI_OFF);\n    esp_wifi_set_storage(WIFI_STORAGE_RAM);\n", {"K5"}),
    ("P18 a new unit that joined late says it went back", GLUE, MARK, MARK.replace(" && wifikeep::TheState().held", ""), {"K6"}),
    ("P19 a join from the setup page leaves the line up", APP, CLEAR, "", {"K6"}),
    ("P20 the page names a button it does not have", PAGE, "it had. To change them, use Reset WiFi.", "it had. To change them, use Reset Wi-Fi.", {"K7"}),
    ("P21 one page's button is renamed", PAGE, '<div class="mt"><button type="button" id="resetwifi" class="btn-danger">Reset WiFi<',
     '<div class="mt"><button type="button" id="resetwifi" class="btn-danger">Reset Wi-Fi<', {"K7"}),
]


def red(output):
    return {m.group(1) for m in re.finditer(r"^  FAIL ([WK]\d+)\b", output, re.M)}


def build_and_run(root, tmp, tag):
    """The test and the wiring check on root's files. Returns (their output, the set of their exit codes)."""
    exe = os.path.join(tmp, f"{TEST}_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, os.path.join(root, TESTDIR, TEST + ".cpp"), "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: {TEST} did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    r = subprocess.run([exe], capture_output=True, text=True)
    w = subprocess.run([sys.executable, "-I", os.path.join(ROOT, TESTDIR, WIRED + ".py"), root], capture_output=True, text=True)
    return r.stdout + w.stdout, {r.returncode, w.returncode}


def main():
    tmp = tempfile.mkdtemp(prefix="wk-sab-")
    try:
        try:
            out, codes = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if codes != {0} or f"{CHECKS} checks, 0 failures" not in out or f"{RULES} checks, 0 failures" not in out:
            print(f"  RIG: unplanted, {TEST} did not pass with {CHECKS} checks and {WIRED} with {RULES}\n{out[-600:]}")
            return 2
        print(f"  control: {TEST} {CHECKS} checks, {WIRED} {RULES}, 0 failures")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            for f in (RULE, ESP, GLUE, APP, RESET, WATCHDOG, PAGE, os.path.join(TESTDIR, TEST + ".cpp")):
                os.makedirs(os.path.dirname(os.path.join(root, f)), exist_ok=True)
                shutil.copy(os.path.join(ROOT, f), os.path.join(root, f))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            try:
                out, codes = build_and_run(root, tmp, f"p{i}")
            except sc.Rig:
                return 2
            if codes - {0, 1}:
                print(f"  RIG {label}: a check did not run (exit {sorted(codes)})\n{out[-400:]}")
                return 2
            got = red(out)
            ok = 1 in codes and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)})")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("WIFI KEEP SABOTAGES AS PREDICTED" if bad == 0 else f"WIFI KEEP SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, against its own table, nothing planted.
CONTROL_TABLE = {TEST: ("checks", CHECKS), WIRED + ".py": ("checks", RULES)}


def control():
    with tempfile.TemporaryDirectory() as td:
        build_and_run(ROOT, td, "control")


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

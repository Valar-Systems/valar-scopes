"""H0's sabotages (include/SavedWifi.h and its one call in src/main.cpp; test_saved_wifi.cpp).
Each plants ONE break into a COPY and requires the named checks to turn red exactly as predicted, no fewer and no more. The
tree is never touched, and nothing is deleted: the scratch directory's path is printed.

  src/main.cpp:
  A1  the call is missing                    -> S1-S6 W1: every board that asks for a router that is gone, as before H0
  A2  the call comes after autoConnect       -> S1 S3 S4 S5 S6: only the start after it finds the new router
  A3  H0's first form: WiFiManager gets the name and password -> D1 D2 D3 F1 W1
  include/SavedWifi.h:
  B1  the driver isn't started afresh        -> S1 S3 S4: it is still connecting and refuses the write
  B2  a board without a saved address too    -> W2
  B3  the channel stays                      -> W1
  B4  the empty config is written first      -> D1 D2
  B5  a refused write is not said            -> W3
  B6  the 4-inch too                         -> P2
  B7  it expects a running driver            -> W4

    python -I test/host/sabotage_saved_wifi.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise,
                                                                              2 rig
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
APP, HEADER = os.path.join("src", "main.cpp"), os.path.join("include", "SavedWifi.h")
HOST = os.path.join("test", "host")
SUITES = {"test_saved_wifi": 23, "test_saved_wifi_p4": 2}   # the 1.28's checks, the 4-inch's

CALL = "    savedwifi::ForgetOldRouter();\n"
AUTO = "    connected = wm.autoConnect(WiFiManagerHelpers::WiFiManagerName().c_str());\n"
FIRST_FORM = ("    { wifi_config_t c; esp_wifi_get_config(WIFI_IF_STA, &c); char n[33] = {}; char p[65] = {};\n"
              "      std::memcpy(n, c.sta.ssid, 32); std::memcpy(p, c.sta.password, 64); wm.preloadWiFi(String(n), String(p)); }\n")
AFRESH = "    WiFi.mode(WIFI_OFF);\n    WiFi.mode(WIFI_STA);\n"
PLANTS = [
    ("A1 the call is missing", APP, CALL + AUTO, AUTO, {"S1", "S2", "S3", "S4", "S5", "S6", "W1"}),
    ("A2 the call comes after autoConnect", APP, CALL + AUTO, AUTO + CALL, {"S1", "S3", "S4", "S5", "S6"}),
    ("A3 the first form", APP, CALL, FIRST_FORM, {"D1", "D2", "D3", "F1", "W1"}),
    ("B1 the driver isn't started afresh", HEADER, AFRESH, "", {"S1", "S3", "S4"}),
    ("B2 a board without a saved address too", HEADER, " || !conf.sta.bssid_set)", ")", {"W2"}),
    ("B3 the channel stays", HEADER, "    conf.sta.channel = 0;\n", "", {"W1"}),
    ("B4 the empty config is written first", HEADER, AFRESH,
     AFRESH + "    { wifi_config_t none = {}; esp_wifi_set_config(WIFI_IF_STA, &none); }\n", {"D1", "D2"}),
    ("B5 a refused write is not said", HEADER, "    if (!ok) Serial.println(", "    if (false) Serial.println(", {"W3"}),
    ("B7 it expects a running driver", HEADER, "    WiFi.mode(WIFI_STA);   // the saved", "    // the saved", {"W4"}),
    ("B6 the 4-inch too", HEADER, "    if (variant::WIFI_CREDS_ON_HOST) return Freed::NothingToDo;", "    ", {"P2"}),
]

def run_all(root, tag):
    """The cut, then both builds. Returns their red checks and the counts that were printed."""
    inc = os.path.join(root, "cut")
    os.makedirs(inc, exist_ok=True)
    e = subprocess.run([sys.executable, "-I", "-B", os.path.join(root, HOST, "extract_saved_wifi.py"), root,
                        os.path.join(inc, "saved_wifi_real.inc")], capture_output=True, text=True)
    if e.returncode != 0:
        print(f"  RIG {tag}: the cut failed\n{e.stdout[-300:]}")
        raise sc.Rig()
    red = set()
    for suite, count in SUITES.items():
        exe = os.path.join(root, f"{suite}_{tag}.exe")
        c = subprocess.run([CXX, *FLAGS, "-I" + os.path.join(root, HOST, "saved_wifi_shim"), "-I" + os.path.join(root, HOST, "arduino_shim"), "-I" + os.path.join(root, "include"), "-I" + inc,
                            os.path.join(root, HOST, suite + ".cpp"), "-o", exe], capture_output=True, text=True)
        if c.returncode != 0:
            print(f"  RIG {tag}: {suite} did not compile\n{c.stderr[-600:]}")
            raise sc.Rig()
        r = subprocess.run([exe], capture_output=True, text=True)
        if r.returncode not in (0, 1) or f"test_saved_wifi: {count} checks" not in r.stdout:
            print(f"  RIG {tag}: {suite} did not run its {count} checks (exit {r.returncode})")
            raise sc.Rig()
        red |= set(re.findall(r"^\s*FAIL (\w+) ", r.stdout, re.M))
    return red


def scratch():
    tmp = tempfile.mkdtemp(prefix="saved-wifi-sab-")
    os.makedirs(os.path.join(tmp, HOST))
    os.makedirs(os.path.join(tmp, "src"))
    shutil.copy(os.path.join(ROOT, APP), os.path.join(tmp, APP))
    shutil.copytree(os.path.join(ROOT, "include"), os.path.join(tmp, "include"))
    for name in ("extract_saved_wifi.py", "test_saved_wifi.cpp", "test_saved_wifi_p4.cpp"):
        shutil.copy(os.path.join(ROOT, HOST, name), os.path.join(tmp, HOST, name))
    for name in ("saved_wifi_shim", "arduino_shim"):
        shutil.copytree(os.path.join(ROOT, HOST, name), os.path.join(tmp, HOST, name))
    return tmp


def main():
    bad = 0
    try:
        tmp = scratch()
        print(f"  scratch (left in place): {tmp}")
        if run_all(tmp, "control"):
            print("  RIG: the unplanted test did not pass")
            return 2
        print("  control: both boards pass")
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            path = os.path.join(tmp, rel)
            original = open(path, "rb").read()
            text = original.decode("utf-8").replace("\r\n", "\n")
            if text.count(old) != 1 or text.replace(old, new) == text:
                print(f"  RIG {label}: the anchor occurs {text.count(old)} times")
                return 2
            open(path, "wb").write(text.replace(old, new).encode("utf-8"))
            red = run_all(tmp, f"p{i}")
            open(path, "wb").write(original)
            ok = red == want
            bad += not ok
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(red)} (want {sorted(want)})")
    except sc.Rig:
        return 2
    print("SAVED WI-FI SABOTAGES AS PREDICTED" if bad == 0 else f"SAVED WI-FI SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


CONTROL_TABLE = {"extract_saved_wifi.py": ("exit", 0), **{suite: ("checks", count) for suite, count in SUITES.items()}}


def control():
    try:
        run_all(scratch(), "control")
    except sc.Rig:
        pass   # the recorder holds the suite that failed; control_mode grades it against the table


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

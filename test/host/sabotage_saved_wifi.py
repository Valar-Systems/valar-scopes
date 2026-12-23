"""H0's sabotages (include/SavedWifi.h and its two calls in src/main.cpp; test_saved_wifi.cpp).
Each plants ONE break into a COPY and requires the named checks to turn red exactly as predicted, no fewer and no more. The
tree is never touched, and nothing is deleted: the scratch directory's path is printed.

  src/main.cpp:
  A1  HandOver is not called            -> S1-S6, F1: every board that is tied to a router that is gone, as before H0
  A2  TakeBack is not called            -> F1 F2 F3
  A3  HandOver comes after autoConnect  -> as A1
  A4  TakeBack comes before autoConnect -> as A1
  include/SavedWifi.h:
  B1  persistent(true) is dropped       -> F1 F3
  B2  the pair stays in WiFiManager     -> F2 F3
  B3  the key loses its last character  -> K5
  B4  HandOver also runs on a 4-inch    -> P2
  B5  TakeBack also runs on a 4-inch    -> P2 P3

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
SUITES = {"test_saved_wifi": 18, "test_saved_wifi_p4": 3}   # the 1.28's checks, the 4-inch's

HAND, TAKE = "    savedwifi::HandOver(wm);\n", "    savedwifi::TakeBack(wm);\n"
AUTO = "    connected = wm.autoConnect(WiFiManagerHelpers::WiFiManagerName().c_str());\n"
STUCK = {"S1", "S2", "S3", "S4", "S5", "S6", "F1"}
PLANTS = [
    ("A1 HandOver is not called", APP, HAND + AUTO, AUTO, STUCK),
    ("A2 TakeBack is not called", APP, AUTO + TAKE, AUTO, {"F1", "F2", "F3"}),
    ("A3 HandOver comes after autoConnect", APP, HAND + AUTO, AUTO + HAND, STUCK),
    ("A4 TakeBack comes before autoConnect", APP, AUTO + TAKE, TAKE + AUTO, STUCK),
    ("B1 persistent(true) is dropped", HEADER, "    WiFi.persistent(true);\n", "", {"F1", "F3"}),
    ("B2 the pair stays in WiFiManager", HEADER, '    wm.preloadWiFi(String(""), String(""));\n', "    (void)wm;\n",
     {"F2", "F3"}),
    ("B3 the key loses its last character", HEADER, "std::memcpy(pass, conf.sta.password, sizeof conf.sta.password);",
     "std::memcpy(pass, conf.sta.password, sizeof conf.sta.password - 1);", {"K5"}),
    ("B4 HandOver also runs on a 4-inch", HEADER, "    if (variant::WIFI_CREDS_ON_HOST) return false;\n", "", {"P2"}),
    ("B5 TakeBack also runs on a 4-inch", HEADER, "    if (variant::WIFI_CREDS_ON_HOST) return;\n", "", {"P2", "P3"}),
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

"""The settings page's "not stored" answer: its sabotages (include/CheckedPrefs.h). Each plants ONE break into a copy of
include/CheckedPrefs.h, src/ConfigurationWebServer.cpp or src/AircraftManager.cpp and requires the checks to turn red in exactly the cases named,
no fewer and no more. The tree itself is never touched. Every row's cases were written down before the code.

    python -I sabotage_checked_prefs.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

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

HEADER = os.path.join("include", "CheckedPrefs.h")
SOURCE = os.path.join("src", "ConfigurationWebServer.cpp")
MANAGER = os.path.join("src", "AircraftManager.cpp")
COUNT = "        ++tally_.refused;\n"
STORES = ("        esp_err_t err = _started ? nvs_set_str(_handle, key, value.c_str()) : ESP_ERR_NVS_INVALID_HANDLE;\n"
          "        if (err == ESP_OK) err = nvs_commit(_handle);\n        return Note(key, err);\n")
WHY = '    const char* why = t.noRoom ? "memory full. " : "";'
ABSENT = "        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;\n        else if (err == ESP_OK)"
SAVE_PREFS = '        checkedprefs::CheckedPrefs prefs;   // counts every write the store refuses; answered below, before "Saved"\n'
SAVE_SAYS = ("            if (checkedprefs::Refusal(prefs.Writes(), why, sizeof why)) {\n"
             '                request->send(checkedprefs::REFUSED_STATUS, "text/plain", why);\n')
KEY_SAYS = '        if (checkedprefs::RefusalOf(prefs.Writes(), "key", why, sizeof why)) {\n'
LOC_PREFS = "        checkedprefs::CheckedPrefs prefs;\n        prefs.begin(\"config\", false);\n        if (prefs.putString(\"latitude\""
LOC_SAYS = '        if (checkedprefs::RefusalOf(prefs.Writes(), "location", why, sizeof why)) {\n'
OVERRIDE = '        if (keyStored) prefs.remove("cloud-key");\n'
ABSENT_READ = '    const String value = prefs.isKey(key) ? prefs.getString(key, "") : String();\n'
OWN_KEY = '        cloudKey = configServer.GetStoredString("cloud-key-fac");\n'
SPEED = "            if (stored && dispspeed::Reboots(d)) {\n"

# (label, file, old, new, the cases that must go red: test rows for the header, W rows for the source)
PLANTS = [
    ("X1 refused writes are not counted", HEADER, COUNT, "", {"S3", "S4", "S5", "S6", "S7", "S8"}),
    ("X2 an empty value counts as refused (the core's own rule)", HEADER, STORES,
     STORES.replace("        return Note(key, err);\n",
                    "        if (err == ESP_OK && value.length() == 0) err = ESP_FAIL;\n        return Note(key, err);\n"), {"S2"}),
    ("X3 the memory is always blamed", HEADER, WHY, '    const char* why = "memory full. ";', {"S5", "S6"}),
    ("X4 a store that cannot be opened counts nothing", HEADER, STORES, "        if (!_started) return false;\n" + STORES, {"S6"}),
    ("X5 a key that was never there counts as a failed removal", HEADER, ABSENT, "        if (err == ESP_OK)", {"S7"}),
    ("X6 /save on the core's own class", SOURCE, SAVE_PREFS, "        Preferences prefs;\n", {"W1"}),
    ("X7 /save: the refusal is answered after another answer", SOURCE, SAVE_SAYS,
     '            if (badCoord.length()) { request->send(200, "text/plain", "Saved the other settings"); return; }\n' + SAVE_SAYS,
     {"W2"}),
    ("X8 /save: the refusal is answered with 200", SOURCE, SAVE_SAYS,
     SAVE_SAYS.replace("checkedprefs::REFUSED_STATUS", "200"), {"W2"}),
    ("X9 /enroll-key answers without looking", SOURCE, KEY_SAYS, "        if (false) {\n", {"W3"}),
    ("X10 /enroll-key: the override goes whatever became of the key", SOURCE, OVERRIDE, '        prefs.remove("cloud-key");\n', {"W3"}),
    ("X11 the screen-speed restart without looking", SOURCE, SPEED, "            if (dispspeed::Reboots(d)) {\n", {"W4"}),
    ("X12 a settings name of 16 characters", SOURCE, '        SaveToggle("lookup-alert");\n',
     '        SaveToggle("lookup-alert");\n        SaveToggle("lookup-alert-two");\n', {"W5"}),
    ("X13 /location on the core's own class", SOURCE, LOC_PREFS, LOC_PREFS.replace("checkedprefs::CheckedPrefs", "Preferences"), {"W1"}),
    ("X14 /location answers without looking", SOURCE, LOC_SAYS, "        if (false) {\n", {"W6"}),
    ("X15 an absent setting reads as a dash", SOURCE, ABSENT_READ, ABSENT_READ.replace("String();", 'String("-");'), {"W7"}),
    ("X16 an empty override no longer means the device's own key", MANAGER, OWN_KEY, "", {"W7"}),
    ("X17 a third reader asks whether the override exists", MANAGER, OWN_KEY,
     '        if (configServer.prefs.isKey("cloud-key")) return;\n' + OWN_KEY, {"W7"}),
]

TEST = "test_checked_prefs"
CHECKS = 22
WIRED = os.path.join("test", "host", "check_saved_wired.py")
ALSO_READ = [SOURCE, MANAGER, os.path.join("src", "AircraftInfoFields.cpp"), os.path.join("include", "DispSpeed.h")]


def red(output):
    return ({m.group(1) for m in re.finditer(r"^FAIL  (S\d)\s", output, re.M)}
            | {m.group(1) for m in re.finditer(r"^(W\d) .*: False$", output, re.M)})


def build_and_run(root, tmp, tag):
    """The test against root's header. Returns its output and the set of its exit codes."""
    exe = os.path.join(tmp, f"{TEST}_{tag}.exe")
    host = os.path.join(ROOT, "test", "host")
    c = subprocess.run([CXX, *FLAGS, "-I" + os.path.join(host, "nvs_shim"), "-I" + os.path.join(host, "arduino_shim"),
                        "-I" + os.path.join(root, "include"), os.path.join(host, TEST + ".cpp"), "-o", exe],
                       capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: {TEST} did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    r = subprocess.run([exe], capture_output=True, text=True)
    return r.stdout, {r.returncode}


def run_wired(root):
    r = subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), root], capture_output=True, text=True)
    return r.stdout, {r.returncode}


def main():
    tmp = tempfile.mkdtemp(prefix="cp-sab-")
    try:
        try:
            out, codes = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if codes != {0} or len(re.findall(r"^PASS  ", out, re.M)) != CHECKS or "checked prefs: 0 failures" not in out:
            print(f"  RIG: the unplanted test did not pass with {CHECKS} checks\n{out[-600:]}")
            return 2
        out, codes = run_wired(ROOT)
        if codes != {0}:
            print(f"  RIG: the unplanted wiring check did not pass (exit {codes})\n{out[-600:]}")
            return 2
        print(f"  control: {TEST} {CHECKS} checks, 0 failures; check_saved_wired exit 0")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            for d in ("include", "src"):
                os.makedirs(os.path.join(root, d))
            for f in ALSO_READ:
                shutil.copy(os.path.join(ROOT, f), os.path.join(root, f))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            try:
                out, codes = build_and_run(root, tmp, f"p{i}") if rel == HEADER else run_wired(root)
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
    print("CHECKED PREFS SABOTAGES AS PREDICTED" if bad == 0 else f"CHECKED PREFS SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_checked_prefs": ("exit", 0), "check_saved_wired.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        build_and_run(ROOT, td, "control")
        run_wired(ROOT)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

"""When the setup screen may name a failed join (include/JoinFailure.h SaveAttempt): its sabotages. Each plants ONE break into
a copy of the tree's files and requires test_join_failure's F rows to turn red in exactly the cases named, no fewer and no
more. The tree itself is never touched.

    python -I sabotage_join_verdict.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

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

RULE = os.path.join("include", "JoinFailure.h")
TITLE = os.path.join("include", "SetupTitle.h")
WATCH = os.path.join("include", "SaveWatch.h")
GLUE = os.path.join("include", "WiFiManagerHelpers.h")
APP = os.path.join("src", "main.cpp")
TESTDIR = os.path.join("test", "host")
TEST = "test_join_failure"
CHECKS = 89

DROPPED = "        if (wasLetIn && reason != R_HANDSHAKE_TIMEOUT) rejections = 0;"
MISSED = "        if (missing && !sawRouter) return R_NO_AP_FOUND;\n"
LIMIT = "        if (saved && !over && !verdict.given() && (int32_t)(nowMs - savedMs) >= (int32_t)LIMIT_MS)"
JOINED = "    if (connected) WiFiManagerHelpers::RecordJoinOutcome(true);\n    Serial"

# Every row that begins with a Save shows JOINING... at that step.
AFTER_A_SAVE = {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F11b",
                "F14", "F15", "F15b", "F18", "F19", "F20b", "F21", "F23", "F24", "F25", "F26", "F31",
                "F34", "F35", "F36", "F37", "F32", "F40", "F42", "F47"}

# (label, file, old, new, the F rows that must go red)
PLANTS = [
    ("V1 one rejection is enough", RULE, "if (rejections >= 2 &&", "if (rejections >= 1 &&", {"F4", "F5", "F8", "F9", "F11", "F14", "F18", "F20b", "F21", "F23", "F25", "F26", "F31", "F40", "F51", "F53"}),
    ("V2 a 2 is a rejection again", RULE, "        case R_AUTH_FAIL:\n", "        case R_AUTH_FAIL:\n        case R_AUTH_EXPIRE:\n", {"F1", "F6", "F8", "F13", "F15", "F23", "F34"}),
    ("V4 there is no time limit", RULE, LIMIT, LIMIT.replace("saved &&", "false &&"), {"F3", "F5", "F6", "F7", "F10", "F11b", "F14", "F15", "F15b", "F18", "F24", "F34", "F36", "F37", "F33", "F47", "F52"}),
    ("V5 the limit is 1 s shorter", RULE, " + 10000;", " + 9000;", {"F10", "F34", "F35", "F36"}),
    ("V6 a Save does not start again", RULE, "        *this = SaveAttempt();\n        saved = true;\n", "        saved = true;\n", {"F11", "F11b", "F51", "F53"}),
    ("V7 a missed network outranks everything but a rejection", RULE, "        if (weak) return R_HANDSHAKE_TIMEOUT;\n" + MISSED,
     "        if (missing) return R_NO_AP_FOUND;\n        if (weak) return R_HANDSHAKE_TIMEOUT;\n", {"F7", "F15", "F15b"}),
    ("V8 what came before the START counts", RULE, "        counting = stationOn;\n", "        counting = true; (void)stationOn;\n", {"F20b"}),
    ("V9 a START is always needed", RULE, "        counting = stationOn;\n", "        counting = false; (void)stationOn;\n", {"F21"}),
    ("V10 being let in clears the rejections at once", RULE, "        letIn = true;\n", "        letIn = true;\n        rejections = 0;\n", {"F25", "F26"}),
    ("V11 being let in and dropped clears nothing", RULE, DROPPED, DROPPED.replace("wasLetIn &&", "false && wasLetIn &&"), {"F14"}),
    ("V12 being let in is remembered past the next reason", RULE, "        letIn = false;\n        if (Classify", "        if (Classify", {"F26"}),
    ("V14 a join does not end the attempt", RULE, "        *this = SaveAttempt();\n        saved = was;\n        over = true;\n", "        (void)was;\n", {"F31", "F32", "F35", "F37", "F52"}),
    ("V15 the title from before the Save stays up", TITLE, "    if (saveSeen) return { JOINING, false, false };\n", "", AFTER_A_SAVE),
    ("V26 the title is SETUP after a Save too", TITLE, "return { JOINING, false, false };", "return { SETUP, false, false };", AFTER_A_SAVE),
    ("V27 JOINING... is amber", TITLE, "return { JOINING, false, false };", "return { JOINING, true, false };", {"F42"}),
    ("V28 JOINING... counts as a failure to store", TITLE, "return { JOINING, false, false };", "return { JOINING, false, true };", AFTER_A_SAVE),
    ("V29 JOINING... shows with saved Wi-Fi and no Save", TITLE, "    if (saveSeen) return { JOINING", "    if (saveSeen || saved) return { JOINING", {"F41"}),
    ("V30 the next reason takes the message down", RULE, "        letIn = false;\n        if (Classify", "        letIn = false;\n        verdict = Verdict{ Why::None, 0 };\n        if (Classify", {"F9", "F26", "F40"}),
    ("V32 a phone may always cover the title", TITLE, "return !saveSeen || v.given(); }", "(void)saveSeen; (void)v; return true; }", {"F44"}),
    ("V33 the watcher does not ask", GLUE, "if (phoneMayCover) {", "if (true) {", {"F45"}),
    ("V34 a phone that was not drawn is not counted as seen", GLUE, "                    shownConnected = true;   // also when not drawn: a phone that is still here must not cover the verdict\n                    if (phoneMayCover) {\n",
     "                    if (phoneMayCover) {\n                        shownConnected = true;\n", {"F45"}),
    ("V35 the watcher does not store the verdict it draws", GLUE, "                    if (s.failedSinceSave) PersistJoinFailure(v.reason);\n", "", {"F43"}),
    ("V36 the watcher gives no clock", GLUE, "VerdictNow(millis(), ", "VerdictNow(0, ", {"F46", "F53"}),
    ("V37 our own disconnect counts as a router's answer", RULE, "reason != R_ASSOC_LEAVE && reason != R_STA_LEAVING) other", "reason != R_STA_LEAVING) other", {"F47"}),
    ("V38 every Save is an attempt", RULE, "{ return name || (password && networkSaved); }", "{ (void)name; (void)password; (void)networkSaved; return true; }", {"F48", "F50"}),
    ("V39 a password alone always is one", RULE, "return name || (password && networkSaved);", "(void)networkSaved; return name || password;", {"F48"}),
    ("V40 a password for the saved network is none", RULE, "return name || (password && networkSaved);", "(void)password; (void)networkSaved; return name;", {"F48"}),
    ("V41 the callback does not ask", GLUE, "if (tries) savewatch::With(", "savewatch::With(", {"F49"}),
    ("V42 the callback passes what was saved at boot", GLUE, "wm.getWiFiSSID(true).length() != 0);", "saved);", {"F49"}),
    ("V31 the watcher stores whatever it draws", GLUE, "if (s.failedSinceSave) PersistJoinFailure(v.reason);", "PersistJoinFailure(v.reason);", {"F43"}),
    ("V16 rejections must come in a row", RULE, "        if (reason == R_HANDSHAKE_TIMEOUT) weak = true;\n",
     "        if (reason != R_ASSOC_LEAVE && reason != R_STA_LEAVING) rejections = 0;\n        if (reason == R_HANDSHAKE_TIMEOUT) weak = true;\n", {"F18", "F23"}),
    ("V17 the join is not recorded before the restart", APP, JOINED, "    Serial", {"F22"}),
    ("V18 the Save does not ask whether the station is on", GLUE, "stationOn = (WiFi.getMode() & WIFI_MODE_STA) != 0;", "stationOn = false;", {"F27"}),
    ("V3 a second Save keeps the first one's clock", RULE, "        *this = SaveAttempt();\n        saved = true;\n        counting = stationOn;\n        savedMs = nowMs;\n",
     "        const uint32_t first = saved ? savedMs : nowMs;\n        *this = SaveAttempt();\n        saved = true;\n        counting = stationOn;\n        savedMs = first;\n", {"F11b", "F36"}),
    ("V13 the limit's own count of tries is six", RULE, "TRIES = 5;", "TRIES = 6;", {"F3", "F5", "F6", "F7", "F10", "F11b", "F14", "F15", "F15b", "F18", "F24", "F34", "F36", "F37", "F47"}),
    ("V19 STA_STOP speaks to the attempt again", APP, "        Serial.println(\"[WiFi] STA stopped\");\n",
     "        savewatch::With([](joinfail::SaveAttempt& a) { a.GotAddress(); });\n        Serial.println(\"[WiFi] STA stopped\");\n", {"F28"}),
    ("V23 WiFiManager makes six tries", GLUE, "setConnectRetries(joinfail::TRIES)", "setConnectRetries(6)", {"F38"}),
    ("V24 WiFiManager's tries are 20 s long", GLUE, "setConnectTimeout(joinfail::TRY_SECONDS)", "setConnectTimeout(20)", {"F38"}),
    ("V25 the clock is compared unsigned", RULE, "(int32_t)(nowMs - savedMs) >= (int32_t)LIMIT_MS", "nowMs - savedMs >= LIMIT_MS", {"F39"}),
    ("V43 the station being off says nothing", RULE, "if (rejections != 0 && !verdict.given()) verdict = Verdict{ Why::TriesOver, rejection };", "", {"F51", "F53"}),
    ("V44 the station off is enough on its own", RULE, "if (rejections != 0 && !verdict.given()) verdict = Verdict{ Why::TriesOver, rejection };",
     "if (saved && !over && !verdict.given()) verdict = Verdict{ Why::TriesOver, Strongest() };", {"F51", "F52"}),
    ("V47 main.cpp asks without the station", APP, "savewatch::VerdictNow(millis(), (WiFi.getMode() & WIFI_MODE_STA) != 0, saveSeen)", "savewatch::VerdictNow(millis(), saveSeen)", {"F54"}),
    ("V46 the watcher says the station is always on", GLUE, "VerdictNow(millis(), (WiFi.getMode() & WIFI_MODE_STA) != 0, saveSeen)", "VerdictNow(millis(), true, saveSeen)", {"F53"}),
    ("V20 the asynchronous scan is on", GLUE, "        wm.setPreSaveConfigCallback([&wm, saved]() {\n", "        wm._asyncScan = true;\n        wm.setPreSaveConfigCallback([&wm, saved]() {\n", {"F29"}),
    ("V21 every caller has an attempt of its own", WATCH, "    fn(TheAttempt());\n", "    static joinfail::SaveAttempt own;\n    fn(own);\n", {"F33", "F53"}),
    ("V22 the lock is not let go", WATCH, "    portEXIT_CRITICAL(&Mux());\n", "", {"F33"}),
]


def red(output):
    return {m.group(1) for m in re.finditer(r"^  FAIL (F\d+b?)\b", output, re.M)}


def build_and_run(root, tmp, tag):
    """The test against root's files. Returns its output and the set of its exit codes."""
    exe = os.path.join(tmp, f"{TEST}_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, os.path.join(root, TESTDIR, TEST + ".cpp"), "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: {TEST} did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    r = subprocess.run([exe, root], capture_output=True, text=True)
    return r.stdout, {r.returncode}


def main():
    tmp = tempfile.mkdtemp(prefix="jv-sab-")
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
            for f in (RULE, TITLE, WATCH, GLUE, APP, os.path.join(TESTDIR, TEST + ".cpp")):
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
                print(f"  RIG {label}: the test did not run (exit {sorted(codes)})\n{out[-400:]}")
                return 2
            got = red(out)
            ok = 1 in codes and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)})")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("JOIN VERDICT SABOTAGES AS PREDICTED" if bad == 0 else f"JOIN VERDICT SABOTAGES: {bad} NOT AS PREDICTED")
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

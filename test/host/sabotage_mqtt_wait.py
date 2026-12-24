"""The MQTT waits' sabotages (include/MqttWait.h). Each plants ONE break into a copy of the header, MqttPublisher or main.cpp
and requires the checks to turn red in exactly the cases named, no fewer and no more. The tree itself is never touched.

    python -I sabotage_mqtt_wait.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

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

HEADER = os.path.join("include", "MqttWait.h")
PUB_H = os.path.join("src", "MqttPublisher.h")
PUB = os.path.join("src", "MqttPublisher.cpp")
MAIN = os.path.join("src", "main.cpp")
WIRED_FILES = (HEADER, PUB_H, PUB, MAIN)
PAUSE = "        if (n <= 0) Pause();\n"
WAIT = "constexpr uint16_t REPLY_WAIT_S = 4;"
GROW = "    r.nextGapMs = r.nextGapMs >= GAP_MAX_MS / 2 ? GAP_MAX_MS : r.nextGapMs * 2;\n"
MADE = "    r.gapMs = GAP_FIRST_MS;\n    r.nextGapMs = GAP_FIRST_MS;\n"
SET_WAIT = "    client.setSocketTimeout(mqttwait::REPLY_WAIT_S);\n"
TICK = "    static void PauseOneTick() { vTaskDelay(1); }\n"

# (label, file, old, new, the cases that must go red: M rows of the test, W rows of the wiring check)
PLANTS = [
    ("X1 PubSubClient gets a plain client again", PUB_H, "    mqttwait::PausingClient<WiFiClient, PauseOneTick> net;\n",
     "    WiFiClient net;\n", {"W1"}),
    ("X2 no pause", HEADER, PAUSE, "", {"M1", "M3"}),
    ("X3 a pause when data is waiting too", HEADER, PAUSE, "        Pause();\n", {"M2"}),
    ("X4 the pause is a yield", PUB_H, TICK, "    static void PauseOneTick() { yield(); }\n", {"W1"}),
    ("X5 the reply wait is the library's 15 s", HEADER, WAIT, "constexpr uint16_t REPLY_WAIT_S = 15;", {"W3"}),
    ("X6 the reply wait is 8 s: one wait fits, two do not", HEADER, WAIT, "constexpr uint16_t REPLY_WAIT_S = 8;", {"W3"}),
    ("X7 the reply wait is never set", PUB, SET_WAIT, "", {"W2"}),
    ("X8 the watchdog is cut to 5 s", MAIN, "    .timeout_ms = 10000,\n", "    .timeout_ms = 5000,\n", {"W3"}),
    ("X9 the gap never grows", HEADER, GROW, "", {"M5", "M6", "M7"}),
    ("X10 a connection does not start the count again", HEADER, MADE, "    r.gapMs = GAP_FIRST_MS;\n", {"M8"}),
    ("X11 a dropped connection is tried again at once", HEADER, MADE, "    r.gapMs = 0;\n    r.nextGapMs = GAP_FIRST_MS;\n", {"M8"}),
    ("X12 the gap counts from the start of the try", PUB, "            net.setConnectionTimeout(3000);",
     "            mqttwait::Failed(retry, millis());\n            net.setConnectionTimeout(3000);", {"W4"}),
    ("X13 new settings wait out the old gap", PUB, "            mqttwait::NewSettings(retry);", "           ", {"W4"}),
    ("X14 the clock's wrap ends a gap early", HEADER, "return nowMs - r.endedMs >= r.gapMs;",
     "return nowMs >= r.endedMs + r.gapMs;", {"M10"}),
]

# The suite counts live here and nowhere else (lint_driver_counts.py): the run path and --control both read them.
WAIT_CHECKS = 10
TESTS = {"test_mqtt_wait": WAIT_CHECKS}   # test file -> its checks
WIRED = os.path.join("test", "host", "check_mqtt_wait_wired.py")


def red(output):
    return ({m.group(1) for m in re.finditer(r"^\s*FAIL\s+(M\d+)\s", output, re.M)}
            | {m.group(1) for m in re.finditer(r"^(W\d) .*: False$", output, re.M)})


def build_and_run(root, tmp, tag):
    """The test, built and run. Returns its output and the set of exit codes."""
    out, codes = "", set()
    for name in TESTS:
        exe = os.path.join(tmp, f"{name}_{tag}.exe")
        c = subprocess.run([CXX, *FLAGS, os.path.join(root, "test", "host", name + ".cpp"), "-o", exe],
                           capture_output=True, text=True)
        if c.returncode != 0:
            print(f"  RIG {tag}: {name} did not compile\n{c.stderr[-600:]}")
            raise sc.Rig()
        r = subprocess.run([exe], capture_output=True, text=True)
        out += r.stdout
        codes.add(r.returncode)
    return out, codes


def run_wired(root):
    r = subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), root], capture_output=True, text=True)
    return r.stdout, {r.returncode}


def main():
    tmp = tempfile.mkdtemp(prefix="mq-sab-")
    try:
        try:
            out, codes = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if codes != {0} or [int(n) for n in re.findall(r"(\d+) checks, 0 failures", out)] != list(TESTS.values()):
            print(f"  RIG: the unplanted test did not pass with {list(TESTS.values())} checks\n{out[-600:]}")
            return 2
        out, codes = run_wired(ROOT)
        if codes != {0}:
            print(f"  RIG: the unplanted wiring check did not pass (exit {codes})\n{out[-600:]}")
            return 2
        print("  control: " + ", ".join(f"{name} {n}" for name, n in TESTS.items()) + " checks, 0 failures; check_mqtt_wait_wired exit 0")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, "test", "host"))
            for f in WIRED_FILES + tuple(os.path.join("test", "host", n + ".cpp") for n in TESTS):
                os.makedirs(os.path.dirname(os.path.join(root, f)), exist_ok=True)
                shutil.copy(os.path.join(ROOT, f), os.path.join(root, f))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            out, codes = run_wired(root)
            if rel == HEADER:
                try:
                    out2, codes2 = build_and_run(root, tmp, f"p{i}")
                except sc.Rig:
                    return 2
                out, codes = out + out2, codes | codes2
            if codes - {0, 1}:
                print(f"  RIG {label}: a check did not run (exit {sorted(codes)})")
                return 2
            got = red(out)
            ok = 1 in codes and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)})")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("MQTT WAIT SABOTAGES AS PREDICTED" if bad == 0 else f"MQTT WAIT SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_mqtt_wait": ("checks", WAIT_CHECKS), "check_mqtt_wait_wired.py": ("exit", 0)}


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

#!/usr/bin/env python3
"""Cut the firmware's real join path for test_saved_wifi.cpp, so the test runs THAT and not a copy of it:

  FAST   include/WiFiManagerHelpers.h: ForgetFastAp, RememberFastAp and TryFastJoin, with their two limits
  BOOT   src/main.cpp: from TryFastJoin() to the line before StopSetupWatcher(), so the ORDER of the calls around autoConnect
         is run, not matched

    python -I test/host/extract_saved_wifi.py <repo root> <out.inc>
Exit 0 written; 2 BLIND: a piece was not found exactly once.
"""
import os
import re
import sys


def blind(why):
    print("BLIND: " + why)
    sys.exit(2)


def read(root, rel):
    with open(os.path.join(root, rel), encoding="utf-8") as f:
        return f.read().replace("\r\n", "\n")


def between(text, start, end, name):
    if text.count(start) != 1:
        blind(f"{name}: its first line was found {text.count(start)} times")
    i = text.index(start)
    j = text.find(end, i)
    if j < 0:
        blind(f"{name}: its end was not found")
    return text[i:j]


def main():
    root, out = sys.argv[1:]
    helpers, app = read(root, "include/WiFiManagerHelpers.h"), read(root, "src/main.cpp")
    limits = re.findall(r"^ +constexpr +\w+ +(?:FAST_MIN_RSSI|FAST_JOIN_MS) += .*;.*$", helpers, re.M)
    if len(limits) != 2:
        blind(f"FAST: {len(limits)} limits found, need 2")
    fast = between(helpers, "    inline void ForgetFastAp()\n", "    // ---- boot-time touch-to-forget", "FAST")
    boot = between(app, "  bool connected = WiFiManagerHelpers::TryFastJoin();\n",
                   "    // The portal is over: stop the setup screen's watcher", "BOOT")
    if boot.count("wm.autoConnect(") != 1:
        blind("BOOT: need one wm.autoConnect( in it")
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("#ifdef SAVED_WIFI_FAST\nnamespace detail {\nusing wifinvs::FAST_NS;\n" + "\n".join(limits) + "\n}\n" + fast
                + "#endif\n#ifdef SAVED_WIFI_BOOT\n" + boot + "  }\n#endif\n")
    print("  the fast join and main.cpp's join block were cut out")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""The settings page's escaping is WIRED (include/HtmlEscape.h; docs/config-percent.md). test_config_percent.cpp proves the
rule over the page's text; this proves the page's file uses it.

  E1  src/ConfigurationWebServer.cpp includes HtmlEscape.h and defines no HtmlEscape of its own.
  E2  Every free-text box the test fills is served, on the radar page, from a value read through HtmlEscape.
  E3  platformio.ini pins the ESPAsyncWebServer version the test's routine was transcribed from.
  E4  Missileer's screens box is read through HtmlEscape too.
  E5  The Highlight list's "Also color" box (HL_CUSTOM), put together where the page asks for it, is served through HtmlEscape.

CONTROL: the test names at least 10 boxes and each is served somewhere, so reading nothing cannot pass.

    python -I test/host/check_config_percent_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import re
import sys

LIBRARY = "ESP32Async/ESPAsyncWebServer @ 3.11.1"


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    root = sys.argv[1]
    try:
        src = open(f"{root}/src/ConfigurationWebServer.cpp", encoding="utf-8").read()
        test = open(f"{root}/test/host/test_config_percent.cpp", encoding="utf-8").read()
        ini = open(f"{root}/platformio.ini", encoding="utf-8").read()
    except OSError as e:
        print(f"RIG: a file cannot be read ({type(e).__name__})")
        return 2
    listed = re.search(r"BOXES\[\] = \{(.*?)\};", test, re.S)
    boxes = re.findall(r'"([A-Z0-9_]+)"', listed.group(1)) if listed else []
    served = {b: set(re.findall(r'if \(var == "' + b + r'"\)\s*return (\w+);', src)) for b in boxes}
    if len(boxes) < 10 or not all(served.values()):
        print(f"RIG: CONTROL blind: {len(boxes)} boxes read, not served: {[b for b in boxes if not served[b]]}")
        return 2
    print(f"CONTROL: {len(boxes)} boxes, each served from a named value: True")

    start = src.find("// read all values up front")
    radar = src[start:src.find("#elif defined(FEATURE_EAM)", start)] if start >= 0 else ""   # the radar page's reads
    e1 = '#include "HtmlEscape.h"' in src and re.search(r"\bString HtmlEscape\(const String", src) is None
    raw = []
    for box in boxes:
        reads = [r for value in served[box] for r in re.findall(r"\bString " + value + r" = (\w+)", radar)]
        if not reads:
            print(f"RIG: CONTROL blind: {box}'s value is not read in the radar page's block")
            return 2
        if set(reads) != {"HtmlEscape"}:
            raw.append(box)
    e3 = re.search(r"^\s*" + re.escape(LIBRARY) + r"\s*$", ini, re.M) is not None
    screens = re.findall(r"\bString eamScreens = (\w+)", src)
    e4 = screens == ["HtmlEscape"]
    own = re.findall(r'if \(var == "HL_CUSTOM"\) \{(.*?)\n {16}\}', src, re.S)
    if len(own) != 1:
        print(f"RIG: CONTROL blind: HL_CUSTOM is served in {len(own)} places")
        return 2
    e5 = re.findall(r"\breturn\s+([^;]+);", own[0]) == ["HtmlEscape(custom)"]
    for name, ok in (("E1 the page's file uses the one HtmlEscape, from its header", e1),
                     ("E2 every free-text box is read through it", not raw),
                     ("E3 the library is the version the test's routine came from", e3),
                     ("E4 Missileer's screens box is read through it too", e4),
                     ("E5 the Also color box is served through it", e5)):
        print(f"{name}: {ok}")
    if raw:
        print("   not escaped: " + ", ".join(raw))
    return 0 if (e1 and not raw and e3 and e4 and e5) else 1


if __name__ == "__main__":
    sys.exit(main())

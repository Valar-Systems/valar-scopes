#!/usr/bin/env python3
"""The settings page's escaping is WIRED (include/HtmlEscape.h; docs/config-percent.md). test_config_percent.cpp proves the
rule over the page's text; this proves the page's file uses it.

  E1  src/ConfigurationWebServer.cpp includes HtmlEscape.h and defines no HtmlEscape of its own.
  E2  Every free-text box the test fills is served from a value read through HtmlEscape, in every edition that has it.
  E3  platformio.ini pins the ESPAsyncWebServer version the test's routine was transcribed from.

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

    e1 = '#include "HtmlEscape.h"' in src and re.search(r"\bString HtmlEscape\(const String", src) is None
    raw = []
    for box in boxes:
        for value in served[box]:
            reads = re.findall(r"\bString " + value + r" = (\w+)", src)
            if not reads or set(reads) != {"HtmlEscape"}:
                raw.append(f"{box} from {value}")
    e3 = re.search(r"^\s*" + re.escape(LIBRARY) + r"\s*$", ini, re.M) is not None
    for name, ok in (("E1 the page's file uses the one HtmlEscape, from its header", e1),
                     ("E2 every free-text box is read through it", not raw),
                     ("E3 the library is the version the test's routine came from", e3)):
        print(f"{name}: {ok}")
    if raw:
        print("   not escaped: " + ", ".join(raw))
    return 0 if (e1 and not raw and e3) else 1


if __name__ == "__main__":
    sys.exit(main())

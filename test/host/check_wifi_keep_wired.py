#!/usr/bin/env python3
"""H1's three call sites and the one file that may set where the Wi-Fi driver keeps its config (include/WifiKeep.h),
read from the source with its comments gone. test_wifi_keep.cpp proves the rule; this proves the firmware asks it.

  K2  the one pre-save callback calls wifikeep::AtSaveNow(tries, saved) once, outside any condition, and `saved` is the
      answer from before the setup screen opened. There is no second pre-save callback.
  K3  main.cpp calls wifikeep::AfterJoinNow() once, on `if (connected)` and nothing else, after the portal and before the
      restart that follows a join.
  K4  factoryreset::Perform calls wifikeep::BeforeForget() right before it forgets the credentials, for both tiers.
      (That it runs first is test_reset_join's J6.)
  K5  esp_wifi_set_storage is called only in include/WifiKeepEsp.h, once for RAM and once for flash.

    python -I test/host/check_wifi_keep_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import os
import re
import sys

TOKENS = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])\'|//[^\n]*|/\*.*?\*/', re.S)


def code(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        s = TOKENS.sub(lambda m: " " if m.group(0).startswith(("//", "/*")) else m.group(0), f.read())
    return re.sub(r"\s+", " ", s)


def body(s, start):
    """From the brace at or after start to its partner."""
    i = s.index("{", start)
    depth = 0
    for j in range(i, len(s)):
        depth += {"{": 1, "}": -1}.get(s[j], 0)
        if depth == 0:
            return s[i:j + 1]
    raise ValueError("no closing brace")


def main():
    root = sys.argv[1]
    glue = code(os.path.join(root, "include", "WiFiManagerHelpers.h"))
    app = code(os.path.join(root, "src", "main.cpp"))
    reset = code(os.path.join(root, "src", "FactoryReset.cpp"))
    bad = []
    n = 0

    def check(ok, rule, what):
        nonlocal n
        n += 1
        if not ok:
            bad.append(rule)
            print(f"  FAIL {rule} {what}")

    PRE = "wm.setPreSaveConfigCallback("
    if PRE not in glue or "wm.autoConnect(" not in app or "void Perform(" not in reset:
        print("  RIG: an anchor is gone")
        return 2
    cb = body(glue, glue.index(PRE))
    inner = cb[1:-1]
    at = inner.find("wifikeep::AtSaveNow(tries, saved);")
    depth = inner[:at].count("{") - inner[:at].count("}") if at >= 0 else -1
    before = inner[:at].rstrip()[-1:] if at >= 0 else ""
    check(glue.count(PRE) == 1 and glue.count("wifikeep::AtSaveNow(") == 1 and depth == 0 and before == ";"
          and "[&wm, saved]" in glue and "const bool saved = haveSavedCredentials();" in glue,
          "K2", "the pre-save callback does not ask at every Save, with what was saved when the screen opened")

    CALL = "if (connected) wifikeep::AfterJoinNow();"
    k = app.find(CALL)
    portal, restart = app.find("wm.autoConnect("), app.find("if (WiFiManagerHelpers::PortalProvisioned()) { if (connected)")
    check(app.count("wifikeep::AfterJoinNow(") == 1 and restart > 0 and portal < k < restart and app[:k].rstrip()[-1:] == ";",
          "K3", "the joined network is not kept between the portal and the restart, on every join")

    perform = body(reset, reset.index("void Perform("))
    check(reset.count("wifikeep::BeforeForget(") == 1
          and "if (forgetWifiCredentials) { wifikeep::BeforeForget(); forgetWifiCredentials();" in perform
          and "tier ==" not in perform[perform.index("return;"):perform.find("if (forgetWifiCredentials)")],
          "K4", "a reset does not put the driver on flash right before it forgets")

    calls = {}
    for top in ("src", "include"):
        for d, _, files in os.walk(os.path.join(root, top)):
            for f in files:
                if f.endswith((".h", ".cpp", ".ino", ".inc")):
                    p = os.path.join(d, f)
                    found = re.findall(r"\besp_wifi_set_storage\((\w+)\)", code(p))
                    if found:
                        calls[os.path.relpath(p, root).replace(os.sep, "/")] = sorted(found)
    check(calls == {"include/WifiKeepEsp.h": ["WIFI_STORAGE_FLASH", "WIFI_STORAGE_RAM"]},
          "K5", f"esp_wifi_set_storage is called at {calls}")

    print(f"{n} checks, {len(bad)} failures")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

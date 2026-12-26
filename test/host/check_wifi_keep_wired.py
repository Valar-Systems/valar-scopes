#!/usr/bin/env python3
"""H1's three call sites and the one file that may set where the Wi-Fi driver keeps its config (include/WifiKeep.h),
read from the source with its comments gone. test_wifi_keep.cpp proves the rule; this proves the firmware asks it.

  K2  the one pre-save callback calls wifikeep::AtSaveNow(tries, saved) once, outside any condition, and `saved` is the
      answer from before the setup screen opened. There is no second pre-save callback.
  K3  main.cpp calls wifikeep::AfterJoinNow() once, for every join and nothing else, after the portal and before the
      restart that follows a join, and keeps its answer.
  K4  factoryreset::Perform calls wifikeep::BeforeForget() right before it forgets the credentials, for both tiers, and
      BeforeForget asks the rule (BeforeErase). (That it runs first is test_reset_join's J6.)
  K6  the mark for the settings page ("oldkept") is set in one place, when a failure since a Save is drawn AND the Save was held in
      RAM. In one other place, on a join from the setup page before the restart, it is cleared, or set if the network was not saved.
  K7  the settings page carries fe's sentence, word for word, once; the button it names is spelled that way on every page;
      both v21 pages (Blipscope, Weatherscope) answer OLD_WIFI from the mark; the mark is a yes or no.
  K5  esp_wifi_set_storage is called only in include/WifiKeepEsp.h, once for RAM and once for flash.
  K8  the driver's own storage is opened in one place, WifiKeepEsp.h's InFlash, which prints nothing.
  K9  the screen after a join says "Wi-Fi saved" only on that answer, else "Wi-Fi not saved" for 4 s; both words in one place.

    python -I test/host/check_wifi_keep_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import os
import re
import sys

TOKENS = re.compile(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])\'|//[^\n]*|/\*.*?\*/', re.S)


LINE = ("The last Wi-Fi details you entered did not work when they were tried, so this device kept the ones it had. "
        "To change them, use Reset WiFi.")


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
    esp = code(os.path.join(root, "include", "WifiKeepEsp.h"))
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

    CALL = "const bool wifiSaved = !connected || wifikeep::AfterJoinNow();"
    k = app.find(CALL)
    portal, restart = app.find("wm.autoConnect("), app.find("if (WiFiManagerHelpers::PortalProvisioned()) { if (connected)")
    check(app.count("wifikeep::AfterJoinNow(") == 1 and restart > 0 and portal < k < restart and app[:k].rstrip()[-1:] == ";",
          "K3", "the joined network is not kept between the portal and the restart, on every join")

    perform = body(reset, reset.index("void Perform("))
    check(reset.count("wifikeep::BeforeForget(") == 1
          and "if (forgetWifiCredentials) { wifikeep::BeforeForget(); forgetWifiCredentials();" in perform
          and "BeforeErase(TheState(), d);" in body(esp, esp.index("inline void BeforeForget()"))
          and "tier ==" not in perform[perform.index("return;"):perform.find("if (forgetWifiCredentials)")],
          "K4", "a reset does not put the driver on flash right before it forgets")

    calls, opens = {}, {}
    for top in ("src", "include"):
        for d, _, files in os.walk(os.path.join(root, top)):
            for f in files:
                if f.endswith((".h", ".cpp", ".ino", ".inc")):
                    p = os.path.join(d, f)
                    text, name = code(p), os.path.relpath(p, root).replace(os.sep, "/")
                    found = re.findall(r"\besp_wifi_set_storage\((\w+)\)", text)
                    if found:
                        calls[name] = sorted(found)
                    found = re.findall(r'"(nvs\.net80211|sta\.ssid|sta\.pswd)"', text)
                    if found:
                        opens[name] = sorted(found)
    check(calls == {"include/WifiKeepEsp.h": ["WIFI_STORAGE_FLASH", "WIFI_STORAGE_RAM"]},
          "K5", f"esp_wifi_set_storage is called at {calls}")
    inflash = body(esp, esp.index("Stored InFlash(")) if "Stored InFlash(" in esp else "print"
    check(opens == {"include/WifiKeepEsp.h": ["nvs.net80211", "sta.pswd", "sta.ssid"]} and "print" not in inflash
          and "log_" not in inflash and inflash.count("WipeBytes(") == 2,
          "K8", f"the driver's storage is named at {opens}, or its reader prints or keeps what it read")

    joined = body(app, app.index("if (WiFiManagerHelpers::PortalProvisioned()) { if (connected)")) if restart > 0 else ""
    check(glue.count("MarkOldKept(") == 1 and app.count("MarkOldKept(") == 1
          and "if (s.failedSinceSave && wifikeep::TheState().held) wifikeep::MarkOldKept(true);" in glue
          and "if (connected) wifikeep::MarkOldKept(!wifiSaved);" in joined and "ESP.restart();" in joined,
          "K6", "the mark is not set only for a held Save that failed, or not cleared by a join from the setup page")

    check(app.count('"Wi-Fi saved"') == 1 and app.count('"Wi-Fi not saved"') == 1
          and 'const char* const line = wifiSaved ? "Wi-Fi saved" : "Wi-Fi not saved";' in joined
          and 'DrawSplash(tft, backbuffer, line, "Starting up..."); delay(wifiSaved ? 1200 : 4000); ESP.restart();' in joined,
          "K9", "the screen after a join does not say whether the network was saved")

    page = code(os.path.join(root, "src", "ConfigurationWebServer.cpp"))
    buttons = re.findall(r'id="resetwifi"[^>]*>([^<]*)<', page)
    check(page.count("wk.textContent='" + LINE + "';") == 1 and "if('%OLD_WIFI%'==='1'){" in page
          and len(buttons) >= 9 and set(buttons) == {"Reset WiFi"}
          and page.count('if (var == "OLD_WIFI") return wifikeep::OldKept() ? "1" : "";') == 2
          and re.findall(r'p\.(put\w+|get\w+)\("oldkept"', esp) == ["putBool", "getBool"],
          "K7", "the settings page's line, its button or its answer is not as ruled")

    print(f"{n} checks, {len(bad)} failures")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

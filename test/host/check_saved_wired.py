#!/usr/bin/env python3
"""The settings page says when a setting was not stored, and its handlers are WIRED to say it (include/CheckedPrefs.h).
test_checked_prefs.cpp proves the store's answer is kept; this proves src/ConfigurationWebServer.cpp asks for it, read
from the source by brace matching.

  W1  Every page handler that writes settings declares a checkedprefs::CheckedPrefs, and no setting is written anywhere
      else in the file. The handlers are exactly /location, /save and /enroll-key: a fourth one is a decision.
  W2  /save: the first answer after the writes is the refusal, with its own status, and it returns. Nothing is answered
      before the writes are done.
  W3  /enroll-key: the old override goes only once the new key is in the store, and "verified" comes after the refusal.
  W4  The screen-speed restart is raised once, and only when the new value was stored.
  W5  No settings name is longer than the 15 characters the store takes. Such a name is never stored, and from v21 on
      it would make every save answer NOT SAVED.
  W6  /location: the refusal comes before the reply that echoes the position.
  W7  /enroll-key REMOVES the override, and that is right only while an absent "cloud-key" means "use the device's own
      key". So: AircraftManager takes the override through GetStoredString and, when it is empty, takes "cloud-key-fac";
      GetStoredString gives an empty text for a key that is not there; the page reads it with an empty default; and
      these are its only two readers in src/ and include/. A third one is a decision.

CONTROLS: /save's body holds TrySaveCoord, /enroll-key's holds wellFormed and /location's holds ParseLocation, and the
names found include one from each place they are written, so a reader that finds nothing cannot pass.

    python -I test/host/check_saved_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import os
import re
import sys

WRITE = r"\bprefs\.(?:put\w+|remove|clear)\("
MAX_NAME = 15
# Read over whole files here, so a "/*" or "//" inside a text (a URL, a route) must not start a comment: texts are
# matched first and kept, comments are dropped. check_picture_age_wired.py's simpler rule is for one function's body.
TOKENS = re.compile(r'R"(\w*)\(.*?\)\1"|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])\'|//[^\n]*|/\*.*?\*/', re.S)


def code(s):
    """s without its comments."""
    return TOKENS.sub(lambda m: " " if m.group(0).startswith(("//", "/*")) else m.group(0), s)


def handlers(src):
    """route -> its handler's body, comments gone and white space folded."""
    out = {}
    for m in re.finditer(r'server\.on\("(/[^"]*)", HTTP_POST, \[&\]\(AsyncWebServerRequest\* request\) \{', src):
        depth = 0
        for j in range(m.end() - 1, len(src)):
            depth += {"{": 1, "}": -1}.get(src[j], 0)
            if depth == 0:
                out[m.group(1)] = re.sub(r"\s+", " ", code(src[m.end() - 1:j + 1]))
                break
    return out


def after_writes(body):
    """What follows the one prefs.end(), or None."""
    return body.split("prefs.end();")[1] if body.count("prefs.end();") == 1 else None


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    text = {}
    for rel in ("src/ConfigurationWebServer.cpp", "src/AircraftInfoFields.cpp", "include/DispSpeed.h", "src/AircraftManager.cpp"):
        try:
            text[rel] = open(f"{sys.argv[1]}/{rel}", encoding="utf-8").read()
        except OSError as e:
            print(f"RIG: cannot read {rel} ({type(e).__name__})")
            return 2
    src = text["src/ConfigurationWebServer.cpp"]
    h = handlers(src)
    for route, word in (("/save", "TrySaveCoord"), ("/enroll-key", "wellFormed"), ("/location", "ParseLocation")):
        if word not in h.get(route, ""):
            print(f"RIG: CONTROL blind: {route}'s handler was not found, or holds no {word}")
            return 2
    save, enroll, location = h["/save"], h["/enroll-key"], h["/location"]

    names = re.findall(r'\b(?:TrySaveParam|TrySaveCoord|SaveToggle|prefs\.putString|prefs\.remove)\("([^"]*)"', code(src))
    names += re.findall(r'\{ "([^"]+)",\s*"[^"]*",\s*(?:true|false)', text["src/AircraftInfoFields.cpp"])
    names += re.findall(r'\bkKey = "([^"]*)"', text["include/DispSpeed.h"])
    missing = {"map-terrain", "latitude", "lookup-alert", "cloud-key-fac", "info-route", "disp-speed"} - set(names)
    if missing:
        print(f"RIG: CONTROL blind: these names were not found: {sorted(missing)}")
        return 2
    print(f"CONTROLS: the three handlers were found; {len(set(names))} settings names read")

    writers = {r for r, b in h.items() if re.search(WRITE, b)}
    in_handlers = sum(len(re.findall(WRITE, b)) for b in h.values())
    in_file = len(re.findall(WRITE, code(src)))
    w1 = (writers == {"/location", "/save", "/enroll-key"} and in_handlers == in_file
          and all(h[r].count("checkedprefs::CheckedPrefs prefs;") == 1
                  and len(re.findall(r"\bPreferences\b", h[r])) == 0 for r in writers))

    tail = after_writes(save)
    said = "if (checkedprefs::Refusal(prefs.Writes(), why, sizeof why)) { " \
           'request->send(checkedprefs::REFUSED_STATUS, "text/plain", why); return; }'
    w2 = (tail is not None and said in tail and "request->send(" not in save.split("prefs.end();")[0]
          and "request->send(" not in tail.split(said)[0] and "return" not in tail.split(said)[0])

    order = ['const bool keyStored = prefs.putString("cloud-key-fac", key);',
             'if (keyStored) prefs.remove("cloud-key");', "prefs.end();",
             'if (checkedprefs::RefusalOf(prefs.Writes(), "key", why, sizeof why)) { '
             'request->send(checkedprefs::REFUSED_STATUS, "text/plain", why); return; }',
             "configChanged = true;", 'request->send(200, "text/plain", "verified");']
    at = [enroll.find(s) for s in order]
    w3 = (all(a >= 0 for a in at) and at == sorted(at) and all(enroll.count(s) == 1 for s in order)
          and len(re.findall(WRITE, enroll)) == 2)

    w4 = (save.count("const bool stored = dispspeed::Writes(d) && prefs.putString(dispspeed::kKey, p->value());") == 1
          and save.count("if (stored && dispspeed::Reboots(d)) { dispSpeedRestart = true;") == 1
          and save.count("dispSpeedRestart = true") == 1)

    long_names = sorted({n for n in names if len(n) > MAX_NAME})
    if long_names:
        print(f"  over {MAX_NAME} characters: {', '.join(long_names)}")
    w5 = not long_names

    order = ["prefs.end();", 'if (checkedprefs::RefusalOf(prefs.Writes(), "location", why, sizeof why)) { '
             "request->send(checkedprefs::REFUSED_STATUS,", "configChanged = true;", "request->send(200,"]
    at = [location.find(s) for s in order]
    w6 = all(a >= 0 for a in at) and at == sorted(at) and all(location.count(s) == 1 for s in order)

    fold = {rel: re.sub(r"\s+", " ", code(text[rel])) for rel in ("src/AircraftManager.cpp", "src/ConfigurationWebServer.cpp")}
    readers = []
    for top in ("src", "include"):
        for d, _, files in os.walk(os.path.join(sys.argv[1], top)):
            for f in sorted(files):
                if f.endswith((".cpp", ".h")):
                    readers += [f] * len(re.findall(r'\b(?:GetStoredString|getString|getType|isKey)\("cloud-key"',
                                                    code(open(os.path.join(d, f), encoding="utf-8").read())))
    w7 = (fold["src/AircraftManager.cpp"].count(
              'cloudKey = configServer.GetStoredString("cloud-key"); cloudKey.trim(); if (cloudKey.isEmpty()) { '
              'cloudKey = configServer.GetStoredString("cloud-key-fac");') == 1
          and fold["src/ConfigurationWebServer.cpp"].count(
              'const String value = prefs.isKey(key) ? prefs.getString(key, "") : String(); prefs.end(); return value;') == 1
          and fold["src/ConfigurationWebServer.cpp"].count('prefs.getString("cloud-key", "")') == 1
          and sorted(readers) == ["AircraftManager.cpp", "ConfigurationWebServer.cpp"])

    for name, ok in (("W1 the three handlers that write settings use the checked store, and nothing else writes one", w1),
                     ("W2 /save answers a refused setting first", w2),
                     ("W3 /enroll-key: the override goes after the key is stored, \"verified\" after the refusal", w3),
                     ("W4 the screen-speed restart needs its value stored", w4),
                     ("W5 every settings name fits the store", w5),
                     ("W6 /location answers a refused position first", w6),
                     ("W7 an absent override means the device's own key, for both of its readers", w7)):
        print(f"{name}: {ok}")
    return 0 if (w1 and w2 and w3 and w4 and w5 and w6 and w7) else 1


if __name__ == "__main__":
    sys.exit(main())

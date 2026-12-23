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
  W6  /location: the position is written as a pair (putPair), and the refusal comes before the reply that echoes it.
  W7  /enroll-key REMOVES the override, and that is right only while an absent "cloud-key" means "use the device's own
      key". So: AircraftManager takes the override through GetStoredString and, when it is empty, takes "cloud-key-fac";
      GetStoredString gives an empty text for a key that is not there; the page reads it with an empty default; and
      these are its only two readers in src/ and include/. A third one is a decision.
  W8  A latitude/longitude key (the 8 in ConfigMigration.h's COORD_KEYS: the main pair and the three profiles') reaches
      the store only through CheckedPrefs::putPair, so a refused longitude never leaves a new latitude beside an old
      one unsaid: (a) outside CheckedPrefs.h no write names one as a literal, nor does TrySaveParam or SaveToggle;
      (b) ReadCoord writes nothing and is called only by TrySaveCoordPair; (c) TrySaveCoordPair's one write is its
      putPair; (d) it is called 9 times for "latitude"/"longitude" and once for each profile, and no TrySaveCoord is
      left; (e) /location's one write is its putPair; (f) THE ONE EXEMPTION: ConfigMigration.cpp's 4-dp rewrite, one
      write over COORD_KEYS. It rewrites a coordinate to the SAME place, so a refused rewrite leaves the older text of
      that place, never two places.
  W9  A store with a longitude and no latitude (what a refused put-back, or a power cut inside one, leaves) boots to
      the location prompt: AircraftManager reads both through GetStoredString and needs both for hasLocation. The boot
      itself is NOT run on the host; this pins the line that decides it.

CONTROLS: /save's body holds TrySaveCoordPair, /enroll-key's holds wellFormed and /location's holds ParseLocation, and the
names found include one from each place they are written; COORD_KEYS, ReadCoord, TrySaveCoordPair and the migration's
coordinate loop are found. So a reader that finds nothing cannot pass. (How MANY of each is W8's question, not the
control's: a plant that drops one call must turn W8 red, not blind the reader.)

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


COORDS = ["latitude", "longitude", "loc0-lat", "loc0-lon", "loc1-lat", "loc1-lon", "loc2-lat", "loc2-lon"]


def lambda_body(s, name):
    """The body of `auto <name> = [...](...) {...};` in s (comments gone, white space folded), or None."""
    m = re.search(r"\bauto " + name + r" = \[[^\]]*\]\([^)]*\) \{", s)
    if not m:
        return None
    depth = 0
    for j in range(m.end() - 1, len(s)):
        depth += {"{": 1, "}": -1}.get(s[j], 0)
        if depth == 0:
            return s[m.end() - 1:j + 1]
    return None


def after_writes(body):
    """What follows the one prefs.end(), or None."""
    return body.split("prefs.end();")[1] if body.count("prefs.end();") == 1 else None


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    text = {}
    for rel in ("src/ConfigurationWebServer.cpp", "src/AircraftInfoFields.cpp", "include/DispSpeed.h", "src/AircraftManager.cpp",
                "src/ConfigMigration.cpp", "include/ConfigMigration.h"):
        try:
            text[rel] = open(f"{sys.argv[1]}/{rel}", encoding="utf-8").read()
        except OSError as e:
            print(f"RIG: cannot read {rel} ({type(e).__name__})")
            return 2
    src = text["src/ConfigurationWebServer.cpp"]
    h = handlers(src)
    for route, word in (("/save", "TrySaveCoordPair("), ("/enroll-key", "wellFormed"), ("/location", "ParseLocation")):
        if word not in h.get(route, ""):
            print(f"RIG: CONTROL blind: {route}'s handler was not found, or holds no {word}")
            return 2
    save, enroll, location = h["/save"], h["/enroll-key"], h["/location"]

    keys = re.search(r"constexpr CoordKey COORD_KEYS\[\] = \{(.*?)\};", code(text["include/ConfigMigration.h"]), re.S)
    coord_keys = re.findall(r'\{ "([^"]+)", (?:true|false) \}', keys.group(1)) if keys else []
    mig = re.sub(r"\s+", " ", code(text["src/ConfigMigration.cpp"]))
    loop_at = mig.find("for (const CoordKey& ck : COORD_KEYS) {")
    read_coord, save_pair = lambda_body(save, "ReadCoord"), lambda_body(save, "TrySaveCoordPair")
    if not coord_keys or loop_at < 0 or read_coord is None or save_pair is None:
        print("RIG: CONTROL blind: COORD_KEYS, the migration's coordinate loop, ReadCoord or TrySaveCoordPair was not found")
        return 2

    names = re.findall(r'\b(?:TrySaveParam|SaveToggle|prefs\.putString|prefs\.remove)\("([^"]*)"', code(src))
    for a, b in re.findall(r'\b(?:TrySaveCoordPair\(|prefs\.putPair\()"([^"]*)", (?:&\w+, )?"([^"]*)"', code(src)):
        names += [a, b]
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

    order = ['prefs.putPair("latitude", &sLa, "longitude", &sLo);', "prefs.end();",
             'if (checkedprefs::RefusalOfPair(prefs.Writes(), "location", why, sizeof why)) { '
             "request->send(checkedprefs::REFUSED_STATUS,", "configChanged = true;", "request->send(200,"]
    at = [location.find(s) for s in order]
    w6 = all(a >= 0 for a in at) and at == sorted(at) and all(location.count(s) == 1 for s in order)

    # W8. (a) every .cpp/.h in src/ and include/ but CheckedPrefs.h: no write with a coordinate key as a literal.
    lit = "|".join(re.escape(k) for k in COORDS)
    stray = []
    for top in ("src", "include"):
        for d, _, files in os.walk(os.path.join(sys.argv[1], top)):
            for f in sorted(files):
                if not f.endswith((".cpp", ".h")) or f == "CheckedPrefs.h":
                    continue
                body = code(open(os.path.join(d, f), encoding="utf-8").read())
                stray += [f"{f}: {m}" for m in re.findall(
                    r'\b(?:\w+(?:\.|->)(?:put\w*|remove)|nvs_set_\w+|nvs_erase_key|TrySaveParam|SaveToggle)\('
                    r'(?:[^,()"]*,\s*)?"(?:' + lit + r')"', body)
                    if "putPair(" not in m]
    if stray:
        print("  a coordinate key written outside putPair: " + "; ".join(sorted(set(stray))))
    # (f) the migration: exactly one write in the whole file whose key is ck.key, and it is the loop's only write.
    loop = None
    if loop_at >= 0:
        depth = 0
        for j in range(loop_at + len("for (const CoordKey& ck : COORD_KEYS) {") - 1, len(mig)):
            depth += {"{": 1, "}": -1}.get(mig[j], 0)
            if depth == 0:
                loop = mig[loop_at:j + 1]
                break
    w8 = (coord_keys == COORDS and not stray
          and not re.search(WRITE, read_coord) and not re.search(r"\.(?:put\w*|remove)\(", read_coord)
          and save.count("ReadCoord(") == 2 and save_pair.count("ReadCoord(") == 2
          and len(re.findall(WRITE, save_pair)) == 1 and save_pair.count("prefs.putPair(") == 1
          and save.count('TrySaveCoordPair("latitude", "longitude");') == 9
          and all(save.count(f'TrySaveCoordPair("loc{n}-lat", "loc{n}-lon");') == 1 for n in range(3))
          and save.count("TrySaveCoordPair(") == 12 and "TrySaveCoord(" not in code(src)
          and len(re.findall(WRITE, location)) == 1 and location.count('prefs.putPair("latitude", &sLa, "longitude", &sLo);') == 1
          and loop is not None and len(re.findall(WRITE, loop)) == 1 and loop.count("prefs.putString(ck.key, f);") == 1
          and len(re.findall(r"\bput\w*\(\s*ck\.key", mig)) == 1 and len(re.findall(r"\bremove\(\s*ck\.key", mig)) == 0)

    am = re.sub(r"\s+", " ", code(text["src/AircraftManager.cpp"]))
    w9 = (am.count('const String latStr = configServer.GetStoredString("latitude");') == 1
          and am.count('const String lonStr = configServer.GetStoredString("longitude");') == 1
          and am.count("hasLocation = latStr.length() > 0 && lonStr.length() > 0;") == 1)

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
                     ("W6 /location writes the position as a pair and answers a refused one first", w6),
                     ("W7 an absent override means the device's own key, for both of its readers", w7),
                     ("W8 a latitude/longitude key is written only through putPair (one named exemption)", w8),
                     ("W9 a longitude without a latitude boots to the location prompt (the line that decides it)", w9)):
        print(f"{name}: {ok}")
    return 0 if (w1 and w2 and w3 and w4 and w5 and w6 and w7 and w8 and w9) else 1


if __name__ == "__main__":
    sys.exit(main())

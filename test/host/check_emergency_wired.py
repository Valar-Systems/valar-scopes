#!/usr/bin/env python3
"""The two-answer rule is WIRED (include/EmergencyCode.h). test_emergency_code.cpp proves the rule; this proves the
firmware asks it, and that nothing acts on an emergency any other way. Read from the source, comments removed.

  W1  No firmware file compares a code with "7600" or "7700", or names isEmergencySquawk, except to WORD an alert that
      is already on: the only code comparisons are the two descriptors ("7500", "7600"), each in its own function.
  W2  Exactly six places read emergency.on: the arrival chirp, the marker, the flash and tone, the aircraft of the day,
      the phone alert and the Home Assistant event.
  W3  ConsumeFetchResult counts: Seen( for the new contact and for the known one, Missed( for an absent one before the
      eviction decides, and newPicture is taken from the mark BEFORE the mark is moved.
  W4  RunFetchTask gives each of the three sources its own mark, and the one-answer rule only to a token-less OpenSky.
  W5  ParseBlips takes field 10 through WellFormed.

    python -I test/host/check_emergency_wired.py <repo root>     exit 0 wired; 1 a rule not wired; 2 the rig
"""
import os
import re
import sys


def strip(s):
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def body(src, name):
    m = re.search(r"\n[A-Za-z_][\w:<>,\s\*&]*\b" + re.escape(name) + r"\s*\([^)]*\)\s*(const\s*)?\{", src)
    if not m:
        return None
    depth = 0
    for j in range(m.end() - 1, len(src)):
        depth += {"{": 1, "}": -1}.get(src[j], 0)
        if depth == 0:
            return src[m.end() - 1:j + 1]
    return None


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    root, files = sys.argv[1], {}
    for top in ("src", "include"):
        for d, _, names in os.walk(os.path.join(root, top)):
            for n in names:
                if n.endswith((".cpp", ".h")):
                    p = os.path.join(d, n)
                    files[os.path.relpath(p, root).replace(os.sep, "/")] = strip(
                        open(p, encoding="utf-8", errors="replace").read().replace("\r\n", "\n"))
    am, cf = files.get("src/AircraftManager.cpp"), files.get("src/CloudFeed.cpp")
    if am is None or cf is None:
        print("RIG: src/AircraftManager.cpp or src/CloudFeed.cpp is missing")
        return 2
    fn = {n: body(am, "AircraftManager::" + n) for n in
          ("ConsumeFetchResult", "RunFetchTask", "DrawEmergencyAlert", "SendEmergencyNotification")}
    fn["ParseBlips"] = body(cf, "ParseBlips")
    # CONTROLS: each body was found and holds a word only it would hold, so nothing passes by reading nothing.
    for n, word in (("ConsumeFetchResult", "graceMs"), ("RunFetchTask", "ParseBlips"), ("DrawEmergencyAlert", "ringRadius"),
                    ("SendEmergencyNotification", "QueueNtfyPost"), ("ParseBlips", "dataEpoch")):
        if fn[n] is None or word not in fn[n]:
            print(f"RIG: CONTROL blind: {n}'s body was not found, or holds no {word}")
            return 2

    red = []

    def row(name, ok, why):
        print(f"  {'ok  ' if ok else 'FAIL'}  {name} {why}")
        if not ok:
            red.append(name)

    code_cmp = [(f, m.group(0)) for f, s in files.items() if f != "include/EmergencyCode.h"
                for m in re.finditer(r'isEmergencySquawk|[=!]=\s*"7[567]00"|"7[567]00"\s*[=!]=', s)]
    words = sum(len(re.findall(r'==\s*"7[56]00"', fn[n])) for n in ("DrawEmergencyAlert", "SendEmergencyNotification"))
    row("W1", len(code_cmp) == 4 and words == 4, f"code comparisons outside the rule: {len(code_cmp)}, all four of them descriptors: {words}")
    reads = sum(len(re.findall(r"emergency\.on\b(?!\s*=[^=])", s)) for s in files.values())
    row("W2", reads == 6, f"places that read emergency.on: {reads}, want 6")

    c = fn["ConsumeFetchResult"]
    i_new, i_move = c.find("emergencycode::NewPicture(res->pictureMark, emergencyMark)"), c.find("emergencyMark = res->pictureMark;")
    i_seen = [m.start() for m in re.finditer(r"emergencycode::Seen\(", c)]
    i_miss, i_drop = c.find("if (!present) emergencycode::Missed("), c.find("stalelook::DropAbsent(")
    row("W3", 0 <= i_new < i_move and len(i_seen) == 2 and i_move < i_seen[0] and 0 <= i_miss < i_drop,
        "newPicture, then the mark, then Seen twice; Missed before the eviction")

    t = fn["RunFetchTask"]
    marks = [bool(re.search(p, t)) for p in (r"pictureMark = \(uint32_t\)res->dataEpoch;", r'pictureMark = [^;]*doc\["now"\]',
                                             r'pictureMark = doc\["time"\]')]
    anon = re.findall(r"([^\n]*)ANSWERS_NEEDED_OPENSKY_ANON", t)
    after_time = t.find('doc["time"]') >= 0 and t.find("ANSWERS_NEEDED_OPENSKY_ANON") > t.find('doc["time"]')
    row("W4", all(marks) and len(anon) == 1 and "if (req->token.isEmpty())" in anon[0] and after_time,
        f"marks from cloud, receiver, OpenSky: {marks}; the one-answer rule set {len(anon)} time(s)")
    p = fn["ParseBlips"]
    row("W5", bool(re.search(r"row\[10\]", p)) and "emergencycode::WellFormed(" in p and len(re.findall(r"a\.squawk\s*=", p)) == 1,
        "field 10 through WellFormed")
    print(f"emergency wiring: {5 - len(red)} of 5 hold")
    return 1 if red else 0


if __name__ == "__main__":
    sys.exit(main())

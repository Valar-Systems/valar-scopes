#!/usr/bin/env python3
"""S1 (#427): the auto card's open path is SILENT and is not the owner's action.

AircraftManager::AutoOpenCard() must call none of the things a tap-open or an alert does: no logbook claim, no usage
count (both are the owner's actions; a usage change would also need the README + support-page disclosure), no tone,
no ntfy, no MQTT, no NVS write (it changes no saved setting). Read from the source, by brace matching.

CONTROL: the same extractor must find ClaimTappedAircraft in HandleTap()'s body, so an extractor that reads nothing
cannot pass S1 by finding nothing.

S3: Update()'s 3-minute idle close leaves an UNTOUCHED auto card alone. That close runs before UpdateAutoCard and
measures from the last touch, and an auto card opens only after a quiet spell, so without the exclusion it would shut
every auto card on its first frame. The condition holding CARD_IDLE_CLOSE_MS must name autoCardOpen. CONTROL: that
condition is found. (There is no S2: it guarded a Follow path that cannot run while a card is open. Registration,
the 08:02Z append.)

S4: the card follows "Look up!"'s age rule. UpdateAutoCard asks PictureFreshForAlert once, in the candidate row, for that
contact. Only there: an open card is never shut by this rule. CONTROL: the candidate row is found.

    python -I test/host/check_autocard_open.py <repo root>   exit 0 pass; 1 a forbidden call, S3 or S4 off; 2 the rig (a
                                                             function or condition not found, a control blind)
"""
import re
import sys

FORBIDDEN = ("ClaimTappedAircraft", "usageStore.CardOpened", "PlayTone", "QueueNtfyPost", "mqtt.", "prefs.put",
             "putString")


def body(src, name):
    m = re.search(r"\n[A-Za-z_][\w:<>,\s\*&]*\bAircraftManager::" + re.escape(name) + r"\s*\([^)]*\)\s*(const\s*)?\{",
                  src)
    if not m:
        return None
    i = m.end() - 1
    depth = 0
    for j in range(i, len(src)):
        if src[j] == "{":
            depth += 1
        elif src[j] == "}":
            depth -= 1
            if depth == 0:
                return src[i:j + 1]
    return None


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    try:
        src = open(f"{sys.argv[1]}/src/AircraftManager.cpp", encoding="utf-8").read()
    except OSError as e:
        print(f"RIG: cannot read src/AircraftManager.cpp ({type(e).__name__})")
        return 2
    tap = body(src, "HandleTap")
    if tap is None or "ClaimTappedAircraft" not in strip_comments(tap):
        print("RIG: CONTROL blind: HandleTap's body was not found, or holds no ClaimTappedAircraft")
        return 2
    print("CONTROL: HandleTap's body found, and it claims (ClaimTappedAircraft): True")
    auto = body(src, "AutoOpenCard")
    if auto is None:
        print("RIG: AircraftManager::AutoOpenCard() not found")
        return 2
    code = strip_comments(auto)
    hits = [f for f in FORBIDDEN if f in code]
    print(f"S1 AutoOpenCard(): {code.count(chr(10)) + 1} lines read; forbidden calls found: "
          f"{', '.join(hits) if hits else 'none'}")
    # S3: the idle close's condition, from "if (inDetail" up to the "{" that opens its body, must name autoCardOpen.
    upd = body(src, "Update")
    if upd is None:
        print("RIG: AircraftManager::Update() not found")
        return 2
    ucode = strip_comments(upd)
    m = re.search(r"if \(inDetail\b[^{]*?CARD_IDLE_CLOSE_MS[^{]*\{", ucode)
    if m is None:
        print("RIG: CONTROL blind: Update()'s idle-close condition (inDetail ... CARD_IDLE_CLOSE_MS) was not found")
        return 2
    spares = "autoCardOpen" in m.group(0) and "autoCard.touched" in m.group(0)
    print(f"S3 Update() idle close: condition found: True; it spares an untouched auto card: {spares}")
    uac = body(src, "UpdateAutoCard")
    uac = strip_comments(uac) if uac else ""
    row = re.search(r"cand\[n\+\+\] = \{[^;]*\};", uac)
    if row is None:
        print("RIG: CONTROL blind: UpdateAutoCard's candidate row (cand[n++] = {...};) was not found")
        return 2
    asks = uac.count("PictureFreshForAlert") == 1 and "!PictureFreshForAlert(kv.second)" in row.group(0)
    print(f"S4 UpdateAutoCard's candidate row: found: True; it asks the Look up! age rule: {asks}")
    return 1 if (hits or not spares or not asks) else 0


if __name__ == "__main__":
    sys.exit(main())

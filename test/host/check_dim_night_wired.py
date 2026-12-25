#!/usr/bin/env python3
"""The dimming's night is WIRED (include/DimNight.h; docs/no-location-dim.md). test_dim_night.cpp proves the rule; this
proves AircraftManager asks it, with the saved-location flag, read from the source by brace matching.

  D1  UpdateBrightness takes its night from dimnight::IsNight(synced, hasLocation, ...), and asks the sun no other way.
  D2  The auto card does the same, with its own clock test.

CONTROLS: UpdateBrightness's body holds brightcarry::Remember and the auto card's holds autocard::Gate, so an extractor
that reads nothing cannot pass by finding nothing.

    python -I test/host/check_dim_night_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_picture_age_wired import body, strip_comments   # one extractor for these checks

SUN = "[&] { return isNightNow(lat, lon, utc); }"
DIM = "nightoverride::Resolve(dimnight::IsNight(synced, hasLocation, " + SUN + "));"
CARD = "g.night = nightoverride::Resolve(dimnight::IsNight(g.clockSynced, hasLocation, " + SUN + "));"


def flat(s):
    return re.sub(r"\s+", " ", strip_comments(s)).replace("( ", "(")   # a call broken after its "(" reads the same


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    try:
        src = open(f"{sys.argv[1]}/src/AircraftManager.cpp", encoding="utf-8").read()
    except OSError as e:
        print(f"RIG: cannot read src/AircraftManager.cpp ({type(e).__name__})")
        return 2
    dim, card = body(src, "UpdateBrightness"), body(src, "UpdateAutoCard")
    if dim is None or "brightcarry::Remember" not in flat(dim) or card is None or "autocard::Gate" not in flat(card):
        print("RIG: CONTROL blind: UpdateBrightness's or UpdateAutoCard's body was not found, or is not the one meant")
        return 2
    print("CONTROLS: UpdateBrightness holds brightcarry::Remember, UpdateAutoCard holds autocard::Gate: True")
    dim, card = flat(dim), flat(card)
    d1 = dim.count("const bool night = " + DIM) == 1 and dim.count("isNightNow(") == 1
    d2 = card.count(CARD) == 1 and card.count("isNightNow(") == 1
    for name, ok in (("D1 the dim's night needs a saved location", d1),
                     ("D2 the auto card's night needs a saved location", d2)):
        print(f"{name}: {ok}")
    return 0 if (d1 and d2) else 1


if __name__ == "__main__":
    sys.exit(main())

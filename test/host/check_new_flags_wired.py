#!/usr/bin/env python3
"""NEW on the three nearest is WIRED (include/NewFlags.h). test_new_flags.cpp proves the rule; this proves DrawRadar asks
it, read from the source by brace matching.

  W1  ONE flag. rc.claimFlag is set once, from newflags::Has. The word's width, the word and the gold ring all hang on
      it, and DrawRadar reads `claimable` once: in the pass that asks the rule.
  W2  The pass hands newflags::Qualifies the four real values (logbookEnabled, the contact's claimable and onGround, and
      the view: ZoomCulled, the test the drawing loop culls by, and MarkerOnGlass, so an aircraft past the edge never
      takes one of the three places) and offers the shared distance with the contact's address.
  W3  NEAR and NEW cannot name different aircraft as the nearest: both measure with centreD2, and nothing else in
      DrawRadar measures a distance.

CONTROL: DrawRadar's body holds gRadarContacts.clear, so an extractor that reads nothing cannot pass by finding nothing.

    python -I test/host/check_new_flags_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_picture_age_wired import body, strip_comments   # one extractor for both checks


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    try:
        src = open(f"{sys.argv[1]}/src/AircraftManager.cpp", encoding="utf-8").read()
    except OSError as e:
        print(f"RIG: cannot read src/AircraftManager.cpp ({type(e).__name__})")
        return 2
    raw = body(src, "DrawRadar")
    if raw is None or "gRadarContacts.clear" not in strip_comments(raw):
        print("RIG: CONTROL blind: DrawRadar's body was not found, or holds no gRadarContacts.clear")
        return 2
    print("CONTROL: DrawRadar holds gRadarContacts.clear: True")
    d = re.sub(r"\s+", " ", strip_comments(raw))

    gold = r"lgfx::color888\(255, 215, 0\)"
    sets = re.findall(r"\brc\.claimFlag = ([^;]*);", d)
    marks = re.search(r"if \(claimFlag\) \{ [^{}]*\{[^{}]*\}[^{}]* badge\(\"NEW\", b\.x0, b\.y0, " + gold +
                      r"\); backbuffer\.drawCircle\(x, y, 7, " + gold + r"\); \}", d)
    w1 = (sets == ["newflags::Has(nearestNew, e.first.c_str())"]
          and d.count("const bool claimFlag = rc.claimFlag;") == 1
          and d.count('if (rc.claimFlag) rc.newW = (int)backbuffer.textWidth("NEW");') == 1
          and marks is not None and d.count('"NEW"') == 2 and len(re.findall(gold, d)) == 2
          and len(re.findall(r"\bclaimable\b", d)) == 1)
    w2 = (d.count("if (newflags::Qualifies(logbookEnabled, t.claimable, t.state.onGround, [&] { "
                  "auto [la, lo] = RadarBlipPosition(t); auto [bx, by] = ProjectCoordinateToScreen(la, lo); "
                  "return !ZoomCulled(bx, by) && badgeplace::MarkerOnGlass(bx, by, discC, discR); })) newflags::Offer(nearestNew, centreD2(t), e.first.c_str());") == 1
          and d.count("newflags::Qualifies(") == 1 and d.count("newflags::Offer(") == 1)
    w3 = (d.count("auto centreD2 = [&](const TrackedAircraft& t)") == 1 and d.count("const float d2 = centreD2(t);") == 1
          and d.count("centreD2(t)") == 2 and d.count("* clat") == 1)
    for name, ok in (("W1 one flag: the word, its width and the ring hang on newflags::Has, and nothing else reads claimable", w1),
                     ("W2 the pass asks the rule with the four real values and offers the shared distance", w2),
                     ("W3 NEAR and NEW measure with one distance", w3)):
        print(f"{name}: {ok}")
    return 0 if (w1 and w2 and w3) else 1


if __name__ == "__main__":
    sys.exit(main())

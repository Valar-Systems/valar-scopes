#!/usr/bin/env python3
"""Is the radar's badge step WIRED, and do the clock, the page dots and the remedy row come from one place each?

The neighbour step (include/BadgePlace.h, ResolveAll) and the keep-out rects (include/ChromeBox.h) are graded on the
host by test/host/test_badge_neighbour.cpp. That test cannot see whether the FIRMWARE calls them: a DrawRadar that
went back to placing one aircraft at a time, or a DrawClock that drew at its own literal row again, would leave every
host row green while the glass showed tags over each other and under the clock. This reads the firmware's own text.

Rows (REG_BADGES (H15); W from (F), KO5 and CR2 as (H9) re-worded them), each read from the function's body with its
comments removed, brace-matched from its definition:
  W0  BadgePlace.h's ResolveAll calls PlaceAvoiding.
  W1  DrawRadar calls badgeplace::ResolveAll exactly once, inside an "if (firstPass)" block, before the draw loop
      ("for (size_t ci ...") and before the first badge( call.
  W2  DrawRadar calls no badgeplace::PlaceAll; every badgeplace::Apply in it takes `at`; `at` is assigned only from
      gBadgeAt[...].p.
  W3  The draw loop calls no RadarBlipPosition, AircraftLabelBox or PlaceAll, and none of its textWidth calls measures
      a badge (tags[...], SpecialAircraft::Tag(...), "NEW").
  W4  Only an aircraft on the glass has badges: DrawRadar's onGlass is badgeplace::MarkerOnGlass at the position it draws,
      it alone lets rc.sc and the highlight tags be set, and the pass that chooses NEW asks MarkerOnGlass too.
  K1  DrawClock calls chromebox::ClockShown( and chromebox::ClockBox(, draws at cbox.x0 / cbox.y0, and has no
      "SCREEN_SIZE -" arithmetic.
  K2  DrawScreenIndicator calls chromebox::DotsRowY( and chromebox::DotX(, uses DOT_R_ACTIVE and DOT_R_IDLE, and has
      no "SCREEN_SIZE -", "* 6" or "* 12".
  K3  DrawStats' clockRow and DrawRouteGlobe's CLOCK_Y are chromebox::ClockRowY(SCREEN_SIZE), and the WHOLE file
      (comments included) matches SCREEN_SIZE - 30 / SCREEN_SIZE - UI_PX(30) zero times.
  K4  BadgeKeepOuts calls StaleBanner(, StaleRemedy(, touchCap.Box(, chromebox::ClockShown(, CarouselCount() and
      chromebox::KeepOuts(, and none of ClockBox(, DotsBox(, DotX(, ClockRowY(, DotsRowY(, nor "SCREEN_SIZE -".
  K5  DrawStaleIndicator calls StaleRemedy( and no ChordWidthPx(.
  K6  DrawRadar calls BadgeKeepOuts( exactly once, inside the same firstPass block as ResolveAll, before it.
A row whose function or loop is missing prints UNREADABLE, which is a failure.

Exit 0 when every row passes, 1 when any fails, 2 on a usage or setup error.

--plants DIR: first the tree itself must pass every row (the anchor); then each plant is applied to a COPY under DIR
and must turn EXACTLY its row red: S-KO-TWICE (BadgeKeepOuts computes the clock rect itself) -> K4, S-KO-SPELL
(DrawStats' row spelled SCREEN_SIZE - UI_PX(30)) -> K3, S-GLASS-TAG, -SPECIAL and -NEW (each kind of badge given to an
aircraft past the edge again) -> W4. A plant that does not apply, or turns any other row, fails.
"""
import argparse
import os
import re
import shutil
import sys

CPP = "src/AircraftManager.cpp"
BADGE_H = "include/BadgePlace.h"


def strip_comments(s):
    """The text with // and /* */ comments removed; string and character literals kept whole."""
    out = []
    i, n = 0, len(s)
    while i < n:
        c = s[i]
        if c == "/" and i + 1 < n and s[i + 1] == "/":
            j = s.find("\n", i)
            if j < 0:
                break
            i = j
            continue
        if c == "/" and i + 1 < n and s[i + 1] == "*":
            j = s.find("*/", i + 2)
            out.append(" ")
            i = n if j < 0 else j + 2
            continue
        if c in "\"'":
            j = i + 1
            while j < n and s[j] != c and s[j] != "\n":
                j += 2 if s[j] == "\\" else 1
            out.append(s[i:j + 1])
            i = j + 1
            continue
        out.append(c)
        i += 1
    return "".join(out)


def match_brace(s, open_idx):
    """Index of the } closing the { at open_idx (s has no comments), or -1."""
    depth = 0
    i, n = open_idx, len(s)
    while i < n:
        c = s[i]
        if c in "\"'":
            j = i + 1
            while j < n and s[j] != c and s[j] != "\n":
                j += 2 if s[j] == "\\" else 1
            i = j + 1
            continue
        if c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return i
        i += 1
    return -1


def body(code, head_re):
    """The text between the braces of the first definition matching head_re, or None."""
    m = re.search(head_re, code, re.M)
    if not m:
        return None
    k = m.end()
    while k < len(code) and code[k] != "{":
        if code[k] == ";":
            return None   # a declaration, not a definition
        k += 1
    if k >= len(code):
        return None
    e = match_brace(code, k)
    return None if e < 0 else code[k + 1:e]


def member(code, name):
    return body(code, r"^[\w:<>,\*&\s]*?\bAircraftManager::" + name + r"\s*\(")


def block_after(text, pos):
    """(start, end) of the {...} block whose { is the first one at or after pos."""
    k = text.find("{", pos)
    if k < 0:
        return None
    e = match_brace(text, k)
    return None if e < 0 else (k, e)


def first_pass_block_holding(text, pos):
    for m in re.finditer(r"\bif\s*\(\s*firstPass\s*\)\s*\{", text):
        blk = block_after(text, m.start())
        if blk and blk[0] < pos < blk[1]:
            return blk
    return None


def rows(root):
    raw = open(os.path.join(root, CPP), encoding="utf-8").read()
    code = strip_comments(raw)
    bph = strip_comments(open(os.path.join(root, BADGE_H), encoding="utf-8").read())
    res = {}

    def put(row, ok, why):
        res[row] = ("PASS" if ok else "FAIL", why)

    def unreadable(row, why):
        res[row] = ("UNREADABLE", why)

    # W0
    ra = body(bph, r"^\s*inline\s+void\s+ResolveAll\s*\(")
    if ra is None:
        unreadable("W0", "no ResolveAll in BadgePlace.h")
    else:
        put("W0", "PlaceAvoiding(" in ra, "ResolveAll calls PlaceAvoiding")

    dr = member(code, "DrawRadar")
    loop = None
    if dr is not None:
        lm = re.search(r"for\s*\(\s*size_t\s+ci\b[^{]*", dr)
        if lm:
            blk = block_after(dr, lm.start())
            if blk:
                loop = (lm.start(), blk[1], dr[blk[0] + 1:blk[1]])
    # W1
    if dr is None:
        unreadable("W1", "no DrawRadar")
    else:
        calls = [m.start() for m in re.finditer(r"badgeplace::ResolveAll\s*\(", dr)]
        first_badge = re.search(r"(?<![\w.:>])badge\s*\(", dr)
        ok = (len(calls) == 1 and first_pass_block_holding(dr, calls[0]) is not None and loop is not None
              and calls[0] < loop[0] and (first_badge is None or calls[0] < first_badge.start()))
        put("W1", ok, "ResolveAll calls %d, in firstPass block %s, before the loop %s" % (
            len(calls), bool(calls) and first_pass_block_holding(dr, calls[0]) is not None,
            bool(calls) and loop is not None and calls[0] < loop[0]))
    # W2
    if dr is None:
        unreadable("W2", "no DrawRadar")
    else:
        place_all = len(re.findall(r"badgeplace::PlaceAll\s*\(", dr))
        applies = re.findall(r"badgeplace::Apply\s*\(\s*([A-Za-z_]\w*)", dr)
        assigns = re.findall(r"(?<![\w.>])at\s*=(?!=)\s*([^;]+);", dr)
        ok = (place_all == 0 and len(applies) > 0 and all(a == "at" for a in applies) and len(assigns) > 0
              and all(re.fullmatch(r"gBadgeAt\[\s*\w+\s*\]\.p", a.strip()) for a in assigns))
        put("W2", ok, "PlaceAll %d, Apply %d (all at: %s), at assigned %d (all gBadgeAt: %s)" % (
            place_all, len(applies), all(a == "at" for a in applies), len(assigns),
            all(re.fullmatch(r"gBadgeAt\[\s*\w+\s*\]\.p", a.strip()) for a in assigns)))
    # W3
    if loop is None:
        unreadable("W3", "no draw loop over the records")
    else:
        lb = loop[2]
        bad = [w for w in ("RadarBlipPosition(", "AircraftLabelBox(", "PlaceAll(") if w in lb]
        measured = [a for a in re.findall(r"textWidth\(\s*([^)]*)\)", lb)
                    if re.match(r"(rc\.)?tags\[|SpecialAircraft::Tag\(|\"NEW\"", a.strip())]
        put("W3", not bad and not measured, "loop calls %s, badge widths measured %d" % (bad or "none", len(measured)))
    # W4
    if dr is None:
        unreadable("W4", "no DrawRadar")
    else:
        f = re.sub(r"\s+", " ", dr)
        one = f.count("const bool onGlass = badgeplace::MarkerOnGlass(x, y, discC, discR);") == 1
        special = re.findall(r"\brc\.sc = ([^;]*);", f) == ["onGlass ? SpecialClassOf(tracked) : SpecialAircraft::Class::None"]
        tags = (f.count("if (displayHighlight && onGlass) { if (e.first == nearestIcao) rc.tags") == 1
                and len(re.findall(r"rc\.tags\[rc\.n\+\+\]", f)) == 3)
        new = f.count("return !ZoomCulled(bx, by) && badgeplace::MarkerOnGlass(bx, by, discC, discR);") == 1
        put("W4", one and special and tags and new, "onGlass %s, special %s, highlight %s, NEW %s" % (one, special, tags, new))
    # K1
    dc = member(code, "DrawClock")
    if dc is None:
        unreadable("K1", "no DrawClock")
    else:
        need = ["chromebox::ClockShown(", "chromebox::ClockBox(", "cbox.x0", "cbox.y0"]
        miss = [w for w in need if w not in dc]
        lit = len(re.findall(r"SCREEN_SIZE\s*-", dc))
        put("K1", not miss and lit == 0, "missing %s, SCREEN_SIZE- %d" % (miss or "none", lit))
    # K2
    di = member(code, "DrawScreenIndicator")
    if di is None:
        unreadable("K2", "no DrawScreenIndicator")
    else:
        need = ["chromebox::DotsRowY(", "chromebox::DotX(", "DOT_R_ACTIVE", "DOT_R_IDLE"]
        miss = [w for w in need if w not in di]
        lit = len(re.findall(r"SCREEN_SIZE\s*-|\*\s*6\b|\*\s*12\b", di))
        put("K2", not miss and lit == 0, "missing %s, literal arithmetic %d" % (miss or "none", lit))
    # K3
    ds = member(code, "DrawStats")
    dg = member(code, "DrawRouteGlobe")
    if ds is None or dg is None:
        unreadable("K3", "no DrawStats or no DrawRouteGlobe")
    else:
        a = re.search(r"\bclockRow\s*=\s*chromebox::ClockRowY\(\s*SCREEN_SIZE\s*\)", ds) is not None
        b = re.search(r"\bCLOCK_Y\s*=\s*chromebox::ClockRowY\(\s*SCREEN_SIZE\s*\)", dg) is not None
        lit = len(re.findall(r"SCREEN_SIZE\s*-\s*(?:UI_PX\(\s*)?30\b", raw))
        put("K3", a and b and lit == 0, "DrawStats %s, DrawRouteGlobe %s, file literal %d" % (a, b, lit))
    # K4
    bk = member(code, "BadgeKeepOuts")
    if bk is None:
        unreadable("K4", "no BadgeKeepOuts")
    else:
        need = ["StaleBanner(", "StaleRemedy(", "touchCap.Box(", "chromebox::ClockShown(", "CarouselCount()",
                "chromebox::KeepOuts("]
        miss = [w for w in need if w not in bk]
        own = [w for w in ("ClockBox(", "DotsBox(", "DotX(", "ClockRowY(", "DotsRowY(") if w in bk]
        lit = len(re.findall(r"SCREEN_SIZE\s*-", bk))
        put("K4", not miss and not own and lit == 0, "missing %s, own rect calls %s, SCREEN_SIZE- %d" % (
            miss or "none", own or "none", lit))
    # K5
    dsi = member(code, "DrawStaleIndicator")
    if dsi is None:
        unreadable("K5", "no DrawStaleIndicator")
    else:
        put("K5", "StaleRemedy(" in dsi and "ChordWidthPx(" not in dsi,
            "StaleRemedy %s, ChordWidthPx %s" % ("StaleRemedy(" in dsi, "ChordWidthPx(" in dsi))
    # K6
    if dr is None:
        unreadable("K6", "no DrawRadar")
    else:
        kc = [m.start() for m in re.finditer(r"\bBadgeKeepOuts\s*\(", dr)]
        rc = [m.start() for m in re.finditer(r"badgeplace::ResolveAll\s*\(", dr)]
        ok = False
        if len(kc) == 1 and len(rc) == 1:
            bk_blk = first_pass_block_holding(dr, kc[0])
            ok = bk_blk is not None and bk_blk == first_pass_block_holding(dr, rc[0]) and kc[0] < rc[0]
        put("K6", ok, "BadgeKeepOuts calls %d, same firstPass block as ResolveAll and before it: %s" % (len(kc), ok))
    return res


ORDER = ["W0", "W1", "W2", "W3", "W4", "K1", "K2", "K3", "K4", "K5", "K6"]

PLANTS = [
    # (name, file, old, new, the one row it must turn red)
    ("S-KO-TWICE", CPP,
     "    const int clockH = c.fontHeight() > 0 ? c.fontHeight() : 8;\n",
     "    const int clockH = c.fontHeight() > 0 ? c.fontHeight() : 8;\n"
     "    const chromebox::Rect clockSelf = chromebox::ClockBox((int)c.textWidth(\"88:88\"), clockH, SCREEN_SIZE);\n",
     "K4"),
    ("S-KO-SPELL", CPP,
     "const int clockRow = chromebox::ClockRowY(SCREEN_SIZE);",
     "const int clockRow = SCREEN_SIZE - UI_PX(30);",
     "K3"),
    ("S-GLASS-TAG", CPP, "if (displayHighlight && onGlass) {", "if (displayHighlight) {", "W4"),
    ("S-GLASS-SPECIAL", CPP, "rc.sc = onGlass ? SpecialClassOf(tracked) : SpecialAircraft::Class::None;",
     "rc.sc = SpecialClassOf(tracked);", "W4"),
    ("S-GLASS-NEW", CPP, "return !ZoomCulled(bx, by) && badgeplace::MarkerOnGlass(bx, by, discC, discR);",
     "return !ZoomCulled(bx, by);", "W4"),
]


def show(res):
    for r in ORDER:
        st, why = res[r]
        print("%s %s: %s" % (r, st, why))
    return all(res[r][0] == "PASS" for r in ORDER)


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--root", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
    ap.add_argument("--plants", metavar="DIR", help="run the plants on copies under DIR (must not exist)")
    a = ap.parse_args()
    for f in (CPP, BADGE_H):
        if not os.path.isfile(os.path.join(a.root, f)):
            print("SETUP: %s missing under %s" % (f, a.root))
            return 2
    res = rows(a.root)
    ok = show(res)
    print("RESULT %s" % ok)
    if not a.plants:
        return 0 if ok else 1
    if not ok:
        print("PLANTS: not run (the tree itself is red, so no plant can be read)")
        return 1
    if os.path.exists(a.plants):
        print("SETUP: %s exists; give a new directory" % a.plants)
        return 2
    good = 0
    for name, rel, old, new, row in PLANTS:
        dst = os.path.join(a.plants, name)
        for f in (CPP, BADGE_H):
            os.makedirs(os.path.dirname(os.path.join(dst, f)), exist_ok=True)
            shutil.copyfile(os.path.join(a.root, f), os.path.join(dst, f))
        p = os.path.join(dst, rel)
        before = open(p, "rb").read().decode("utf-8")
        if before.count(old) != 1:
            print("PLANT %s: NOT APPLIED (anchor count %d)" % (name, before.count(old)))
            continue
        after = before.replace(old, new)
        assert after != before
        open(p, "wb").write(after.encode("utf-8"))
        red = [r for r in ORDER if rows(dst)[r][0] != "PASS"]
        hit = red == [row]
        good += 1 if hit else 0
        print("PLANT %s: red rows %s, expected [%s] -> %s" % (name, red, row, "PASS" if hit else "FAIL"))
    print("PLANTS %d of %d" % (good, len(PLANTS)))
    return 0 if good == len(PLANTS) else 1


if __name__ == "__main__":
    sys.exit(main())

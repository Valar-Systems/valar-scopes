#!/usr/bin/env python3
"""What old data looks like is WIRED (include/StaleLook.h; registration REG_STALEGLOW, W rows). test_stale_look.cpp
proves the rule; this proves AircraftManager draws through it, read from the source by brace matching.

  W1  the stale banner is painted LAST on the radar: DrawStaleIndicator has exactly one call, in Draw(), after Draw's
      last DrawFollowDeclineToast and before its last DrawTouchUnavailable; DrawRadar does not call it.
  W2  one test hides the sweep and stops the pulse: DrawRadar reads `const bool sweepHidden = SweepSuppressed();` once
      and passes it to RadarBlipBrightness, which returns stalelook::Blip(sweepHidden, ...).
  W3  one floor: StaleLook.h derives kSteady from kPaintFloor; PaintBrightness reads stalelook::kPaintFloor and states
      no 0.30 of its own; no 0.65 literal in the code that makes the stale look -- StaleLook.h, PaintBrightness,
      RadarBlipBrightness, StaleBanner, DrawStaleIndicator and DrawRadar. SCOPED, not file-wide: AircraftManager.cpp
      holds an unrelated 0.65 (DrawVisualAlert's breathing ring, `0.35f + 0.65f * breathe`), and CONTROL W3c requires
      the unscoped file to still show one, so the scoping is proven to exclude something real. If that ring's numbers
      ever change, W3c goes RIG (exit 2) and says so: re-point the control, do not drop it.
  W4  the banner has its box: DrawStaleIndicator fills a rounded box before it draws the text.
  W5  one rect: the box DrawStaleIndicator fills and outlines is StaleBanner's, and stalelook::BannerBox is called
      exactly once in AircraftManager.cpp, inside StaleBanner.
  W6  larger text: StaleBanner sets text size 2 before it measures the box.
  W7  clear of the touch strip: StaleBanner asks touchCap.Box and passes the strip's bottom to BannerBox.
  W8  the hold reaches the position: TrackedAircraft declares one static stalelook::Hold skyHold, and PredictPosition
      takes its elapsed time from stalelook::ProjectMs(skyHold, millis(), lastSeen), with no millis() - lastSeen of
      its own.
  W9  the hold is stepped once a frame, by rule 3's one test: AircraftManager.cpp calls stalelook::StepHold exactly
      once, inside Update, as StepHold(TrackedAircraft::skyHold, HoldsSky(), now), before Update's AdvanceSweep() and
      before its ConsumeFetchResult(). HoldsSky() is AircraftManager.h's one line, stalelook::HoldsSky of the sweep's
      own test, the picture's age, the CURRENT poll interval and STALE_AGING_MS (docs/slow-poll-hold.md).
  W10 the wording is rule 4's (StaleLook.h, "STALE box: d"): StaleBanner takes it from stalelook::Wording(rung, ageS,
      buf), and formats nothing itself but NEEDS VERIFY (one snprintf).
  W11 the box holds its place: BannerBox is fed the canvas width of stalelook::Widest(family, buf), and
      DrawStaleIndicator centres the line in that box.
  W12 the ladder's thresholds that test_stale_look.cpp's enumeration (N1) transcribes: AircraftManager.h's one
      STALE_AGING_MS, 75000UL, which CurrentStaleStage's AGING_MS takes ("Look up!" reads the same number), and
      NODATA_MS from TrackedAircraft::MAX_DR_SECONDS, which is 600.0f.
  W13 the jump (REG-OPT1): Update copies the hold before stepping it (`const stalelook::Hold holdBefore =
      TrackedAircraft::skyHold;`), and right after StepHold, before AdvanceSweep, completes the blend of every
      contact stalelook's JumpOnRelease names (`t.blendAlpha = 1.0f`); the file calls it exactly once.
  W14 the from-point keeps flying (REG-OPT1 O, rule 5): TrackedAircraft::Update captures `blendFromVel =
      state.velocity;` and `blendFromTrk = state.trueTrack;` once each, both before its one `state = newState;`, and
      GetDisplayPosition carries the from-point by ONE stalelook::CarryForward(blendFromLat, blendFromLon,
      blendFromVel, blendFromTrk, carried, ...), carried from stalelook::ProjectMs(skyHold, millis(), lastSeen) with
      the MAX_DR_SECONDS cap and no millis() - lastSeen of its own, and blends from the carried point. W8 stays
      scoped to PredictPosition.
  W15 a repeated snapshot changes nothing while the sky is held (rule 6a, REG_BADGES H28b): ConsumeFetchResult asks
      stalelook::NothingNew(TrackedAircraft::skyHold, res->dataEpoch, mergedEpoch) once. When it says so, the age runs on
      (dataLagAtMergeMs = ageMs, taken before the anchor moves) and the merged t stays; otherwise mergedEpoch takes the
      snapshot's. It returns before the first aircraft is touched. Initialise() forgets the merged t, and an answer
      for another place than the merged one finds none (pictureage::MarkFor, once, before the ask), so the first
      snapshot after a settings save is always merged.
  W16 the freeze's end removes the absent (rule 6b): the prune's one test is stalelook::DropAbsent(endsHold, now -
      it->second.lastSeen, graceMs), with endsHold = TrackedAircraft::skyHold.on && !HoldsSky(), read after this
      merge's age is set.
  W17 no picture since the start (rule 7, docs/no-first-picture.md): CurrentStaleStage and IsDataStale, with nothing
      merged, answer from NoPictureYet(), which asks stalelook::NoPictureYet once with STALE_AGING_MS; RequestFetch stamps
      pictureAskedMs once, before anything else; Initialise clears it only while nothing has been merged; and
      StaleBanner takes the line with no age from stalelook::NoPictureLine.
  W18 a board with no key (rule 8, docs/no-first-picture.md, amendment 2): NeedsVerifyLine() is NeedsReverify() or
      stalelook::NeedsFirstKey, asked once, of the cloud source, cloudKey, cloudRefusedLast and SweepSuppressed();
      StaleBanner and StaleRemedy ask it; cloudRefusedLast is taken from every cloud picture request and forgotten by
      Initialise; and NeedsReverify(), which the settings page reads, is the 15-minute latch alone.

CONTROLS: Draw holds DrawScreenIndicator, DrawRadar holds DrawRadarCircles and StaleBanner holds CurrentStaleStage,
so an extractor that reads nothing cannot pass by finding nothing.

    python -I test/host/check_stale_look_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import re
import sys


def body(src, name):
    """The braces of AircraftManager::<name>'s definition (parameters may hold parentheses, e.g. char (&buf)[24])."""
    for m in re.finditer(r"\bAircraftManager::" + re.escape(name) + r"\s*\(", src):
        line_start = src.rfind("\n", 0, m.start()) + 1
        if not re.match(r"[A-Za-z_]", src[line_start:m.start()] or "x"):
            continue   # a call, not a definition at the start of a line
        depth, i = 0, m.end() - 1
        while i < len(src):
            if src[i] == "(":
                depth += 1
            elif src[i] == ")":
                depth -= 1
                if depth == 0:
                    break
            i += 1
        j = i + 1
        while j < len(src) and src[j] in " \t\nconst":
            j += 1
        if j >= len(src) or src[j] != "{":
            continue   # a declaration
        depth = 0
        for k in range(j, len(src)):
            if src[k] == "{":
                depth += 1
            elif src[k] == "}":
                depth -= 1
                if depth == 0:
                    return src[j:k + 1]
    return None


def code_only(s):
    """Comments removed and the insides of string and char literals blanked, newlines kept: so a // inside a URL
    cannot cut a line, and a brace inside a string or a comment cannot unbalance the brace matching."""
    out, i, n = [], 0, len(s)
    while i < n:
        ch = s[i]
        if s.startswith("//", i):
            while i < n and s[i] != "\n":
                i += 1
        elif s.startswith("/*", i):
            j = s.find("*/", i + 2)
            j = n if j < 0 else j + 2
            out.append("\n" * s.count("\n", i, j))
            i = j
        elif ch in "\"'":
            out.append(ch)
            i += 1
            while i < n and s[i] != ch:
                if s[i] == "\\":
                    out.append("  ")
                    i += 2
                    continue
                out.append("\n" if s[i] == "\n" else " ")
                i += 1
            out.append(ch)
            i += 1
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def member(src, sig):
    """The braces of the one inline member whose definition opens with `sig` (which ends in its "{"); "" when it
    is absent or not unique, so a check built on it fails rather than passing on nothing."""
    if src.count(sig) != 1:
        return ""
    k0, depth = src.find(sig) + len(sig) - 1, 0
    for k in range(k0, len(src)):
        if src[k] == "{":
            depth += 1
        elif src[k] == "}":
            depth -= 1
            if depth == 0:
                return src[k0:k + 1]
    return ""


def read(root, rel):
    return code_only(open(f"{root}/{rel}", encoding="utf-8").read())


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    root = sys.argv[1]
    try:
        am = read(root, "src/AircraftManager.cpp")
        amh = read(root, "src/AircraftManager.h")
        ta = read(root, "src/models/TrackedAircraft.h")
        sl = read(root, "include/StaleLook.h")
    except OSError as e:
        print(f"RIG: cannot read a source ({type(e).__name__})")
        return 2
    draw, radar = body(am, "Draw"), body(am, "DrawRadar")
    banner, ind = body(am, "StaleBanner"), body(am, "DrawStaleIndicator")
    blip = body(am, "RadarBlipBrightness")
    for name, b, token in (("Draw", draw, "DrawScreenIndicator("), ("DrawRadar", radar, "DrawRadarCircles("),
                           ("StaleBanner", banner, "CurrentStaleStage()")):
        if b is None or token not in b:
            print(f"RIG: CONTROL blind: {name}'s body was not found, or holds no {token}")
            return 2
    if ind is None or blip is None:
        print("RIG: DrawStaleIndicator's or RadarBlipBrightness's body was not found")
        return 2
    print("CONTROLS: Draw holds DrawScreenIndicator, DrawRadar holds DrawRadarCircles, "
          "StaleBanner holds CurrentStaleStage: True")

    calls = len(re.findall(r"\bDrawStaleIndicator\(backbuffer\);", am))
    at = draw.find("DrawStaleIndicator(backbuffer);")
    w1 = (calls == 1 and at >= 0 and draw.rfind("DrawFollowDeclineToast(backbuffer);") < at
          < draw.rfind("DrawTouchUnavailable(backbuffer);") and "DrawStaleIndicator(" not in radar)

    w2 = (radar.count("const bool sweepHidden = SweepSuppressed();") == 1
          and "RadarBlipBrightness(tracked, sweepHidden)" in radar
          and re.search(r"return\s+stalelook::Blip\(sweepHidden,", blip) is not None)

    pb = ta[ta.find("float PaintBrightness("):]
    pb = pb[:pb.find("\n    }") + 6] if "float PaintBrightness(" in ta else ""
    literal = re.compile(r"\b0\.65f?\b")
    if not literal.search(am):
        print("RIG: CONTROL W3c blind: AircraftManager.cpp, unscoped, holds no 0.65 any more (the alert ring's "
              "`0.35f + 0.65f * breathe` was the one this control stood on): re-point the control, do not drop it")
        return 2
    print("CONTROL W3c: the unscoped AircraftManager.cpp holds a 0.65 outside the stale-look code: True")
    scoped = (sl, pb, blip, banner, ind, radar)
    w3 = ("constexpr float kSteady = (1.0f + kPaintFloor) / 2.0f;" in sl
          and "stalelook::kPaintFloor" in pb and "0.30" not in pb
          and not any(literal.search(s) for s in scoped))

    fill, text = ind.find("fillRoundRect("), ind.find("drawString(buf")
    w4 = 0 <= fill < text

    w5 = (re.search(r"if \(!StaleBanner\(backbuffer, buf, colour, b\)\)", ind) is not None
          and "fillRoundRect(b.x, b.y, b.w, b.h," in ind and "drawRoundRect(b.x, b.y, b.w, b.h," in ind
          and am.count("stalelook::BannerBox(") == 1 and banner.count("stalelook::BannerBox(") == 1)

    size2, measure = banner.find("c.setTextSize(2);"), banner.find("stalelook::BannerBox(")
    w6 = 0 <= size2 < measure

    w7 = ("touchCap.Box(c," in banner and "belowY = strip.y + strip.h + STALE_STRIP_GAP;" in banner
          and re.search(r"BannerBox\([^;]*\bbelowY\b", banner) is not None)

    pp_at = ta.find("std::pair<float, float> PredictPosition() const {")
    pp = ""
    if pp_at >= 0:
        depth, k0 = 0, ta.find("{", pp_at)
        for k in range(k0, len(ta)):
            if ta[k] == "{":
                depth += 1
            elif ta[k] == "}":
                depth -= 1
                if depth == 0:
                    pp = ta[k0:k + 1]
                    break
    w8 = (ta.count("static inline stalelook::Hold skyHold;") == 1
          and pp.count("stalelook::ProjectMs(skyHold, millis(), lastSeen)") == 1
          and re.search(r"millis\(\)\s*-\s*lastSeen", pp) is None)

    upd = body(am, "Update")
    step = "stalelook::StepHold(TrackedAircraft::skyHold, HoldsSky(), now);"
    holds = ("bool HoldsSky() const { return stalelook::HoldsSky(SweepSuppressed(), DataAgeMs(), "
             "CurrentPollIntervalMs(), STALE_AGING_MS); }")
    w9 = False
    if upd is not None:
        s_at, a_at, c_at = upd.find(step), upd.find("AdvanceSweep();"), upd.find("ConsumeFetchResult();")
        w9 = (am.count("stalelook::StepHold(") == 1 and upd.count(step) == 1
              and re.sub(r"\s+", " ", amh).count(holds) == 1 and 0 <= s_at < a_at and s_at < c_at)

    before = "const stalelook::Hold holdBefore = TrackedAircraft::skyHold;"
    jump = "if (stalelook::JumpOnRelease(holdBefore, TrackedAircraft::skyHold, t.lastSeen)) t.blendAlpha = 1.0f;"
    w13 = False
    if upd is not None:
        b_at, s_at, j_at, a_at = upd.find(before), upd.find(step), upd.find(jump), upd.find("AdvanceSweep();")
        w13 = (am.count("stalelook::JumpOnRelease(") == 1 and upd.count(jump) == 1 and upd.count(before) == 1
               and 0 <= b_at < s_at < j_at < a_at)

    upd_t = member(ta, "void Update(const Aircraft& newState, unsigned long now) {")
    gdp = member(ta, "std::pair<float, float> GetDisplayPosition() const {")
    vel, trk, swap = "blendFromVel = state.velocity;", "blendFromTrk = state.trueTrack;", "state = newState;"
    carry = ("stalelook::CarryForward(blendFromLat, blendFromLon, blendFromVel, blendFromTrk, carried, fromLat, "
             "fromLon);")
    w14 = (upd_t.count(vel) == 1 and upd_t.count(trk) == 1 and upd_t.count(swap) == 1
           and upd_t.find(vel) < upd_t.find(swap) and upd_t.find(trk) < upd_t.find(swap)
           and gdp.count("float carried = stalelook::ProjectMs(skyHold, millis(), lastSeen) / 1000.0f;") == 1
           and "if (carried > MAX_DR_SECONDS) carried = MAX_DR_SECONDS;" in gdp
           and re.search(r"millis\(\)\s*-\s*lastSeen", gdp) is None
           and gdp.count(carry) == 1 and ta.count("stalelook::CarryForward(") == 1
           and "fromLat + t * (deadLat - fromLat)" in gdp and "fromLon + t * (deadLon - fromLon)" in gdp
           and "blendFromLat + t" not in gdp and "blendFromLon + t" not in gdp)

    w10 = banner.count("stalelook::Wording(rung, ageS, buf)") == 1 and banner.count("snprintf(") == 1

    w11 = (re.search(r"BannerBox\(\(int\)c\.textWidth\(stalelook::Widest\(family, buf\)\)", banner) is not None
           and "drawString(buf, b.x + (b.w - (int)backbuffer.textWidth(buf)) / 2, b.y + STALE_PAD_Y);" in ind)

    stage = body(am, "CurrentStaleStage")
    w12 = (stage is not None and "constexpr unsigned long AGING_MS = STALE_AGING_MS;" in stage
           and amh.count("static constexpr unsigned long STALE_AGING_MS = 75000UL;") == 1
           and "(unsigned long)(TrackedAircraft::MAX_DR_SECONDS * 1000.0f)" in stage
           and ta.count("static constexpr float MAX_DR_SECONDS = 600.0f;") == 1)

    cfr, init = body(am, "ConsumeFetchResult"), body(am, "Initialise")
    if cfr is None or "trackedAircraft.erase(it)" not in cfr or init is None or "lastFetch = millis()" not in init:
        print("RIG: CONTROL blind: ConsumeFetchResult holds no prune, or Initialise was not read")
        return 2
    ask = "const bool nothingNew = stalelook::NothingNew(TrackedAircraft::skyHold, res->dataEpoch, mergedEpoch);"
    keep = re.search(r"if \(nothingNew\)\s*dataLagAtMergeMs = ageMs;\s*else\s*mergedEpoch = res->dataEpoch;", cfr)
    out = re.search(r"if \(nothingNew\) \{\s*delete res;\s*return;\s*\}", cfr)
    first = cfr.find("for (auto& ac : res->aircraft)")
    place = "    mergedEpoch = pictureage::MarkFor(mergedEpoch, mergedPlace, res->place);\n"
    w15 = (cfr.count(ask) == 1 and am.count("stalelook::NothingNew(") == 1 and keep is not None and out is not None
           and cfr.count("ageMs = gap + dataLagAtMergeMs;") == 1
           and cfr.find("ageMs = gap + dataLagAtMergeMs;") < cfr.find("lastGoodDataMs = now;")
           and cfr.find(ask) < keep.start() < out.start() < first and am.count("mergedEpoch = ") == 3
           and cfr.count(place) == 1 and cfr.find(place) < cfr.find(ask)
           and init.count("mergedEpoch = 0;") == 1)

    ends = "const bool endsHold = TrackedAircraft::skyHold.on && !HoldsSky();"
    drop = "if (!present && stalelook::DropAbsent(endsHold, now - it->second.lastSeen, graceMs))"
    w16 = (cfr.count(ends) == 1 and cfr.count(drop) == 1 and am.count("stalelook::DropAbsent(") == 1
           and 0 <= cfr.find("lastGoodDataMs = now;") < cfr.find(ends) < cfr.find(drop)
           < cfr.find("trackedAircraft.erase(it)"))

    stale, asks, fetch = body(am, "IsDataStale"), body(am, "NoPictureYet") or "", body(am, "RequestFetch") or ""
    if stale is None or "lastGoodDataMs == 0" not in stale or "lastGoodDataMs == 0" not in stage:
        print("RIG: CONTROL blind: IsDataStale or CurrentStaleStage has no nothing-merged case")
        return 2
    first = "if (pictureAskedMs == 0) pictureAskedMs = now ? now : 1;"
    rule = "return stalelook::NoPictureYet(lastGoodDataMs != 0, hasLocation, pictureAskedMs, millis(), STALE_AGING_MS);"
    line = "NoPictureYet() ? stalelook::NoPictureLine(buf) : stalelook::Wording(rung, ageS, buf)"
    w17 = (re.search(r"if \(lastGoodDataMs == 0\)\s*return NoPictureYet\(\) \? StaleStage::NoData : StaleStage::Live;",
                     stage) is not None
           and re.search(r"if \(lastGoodDataMs == 0\)\s*return NoPictureYet\(\);", stale) is not None
           and am.count("stalelook::NoPictureYet(") == 1 and rule in asks
           and re.match(r"\{?\s*const unsigned long now = millis\(\);\s*" + re.escape(first), fetch) is not None
           and len(re.findall(r"\bpictureAskedMs = ", am)) == 2
           and init.count("if (lastGoodDataMs == 0) pictureAskedMs = 0;") == 1 and banner.count(line) == 1)

    verify, remedy = body(am, "NeedsVerifyLine") or "", body(am, "StaleRemedy") or ""
    asked8 = ("return NeedsReverify() || stalelook::NeedsFirstKey(useCloudSource, !cloudKey.isEmpty(), cloudRefusedLast, "
              "SweepSuppressed());")
    w18 = (asked8 in re.sub(r"\s+", " ", verify) and am.count("stalelook::NeedsFirstKey(") == 1
           and banner.count("if (NeedsVerifyLine()) {") == 1 and "NeedsReverify()" not in banner
           and remedy.count("if (!NeedsVerifyLine()) return false;") == 1 and "NeedsReverify()" not in remedy
           and re.search(r"if \(res->kind == FetchKind::Feed && useCloudSource\) \{\s*cloudRefusedLast = res->cloudAuthRejected;",
                         am) is not None
           and init.count("cloudRefusedLast = false;") == 1 and len(re.findall(r"\bcloudRefusedLast = ", am)) == 2
           and re.search(r"bool NeedsReverify\(\) const \{ return cloudAuthLatched; \}", amh) is not None)

    rows = (("W1 the banner is painted last on the radar, before only the touch strip", w1),
            ("W2 one test hides the sweep and stops the pulse", w2),
            ("W3 one floor, and no literal steady value", w3),
            ("W4 the banner fills its box before its text", w4),
            ("W5 one rect for the drawn box", w5),
            ("W6 the banner measures at text size 2", w6),
            ("W7 the banner sits below the touch strip", w7),
            ("W8 the hold reaches every drawn position", w8),
            ("W9 the hold is stepped once a frame by rule 3's own test", w9),
            ("W10 the wording is rule 4's", w10),
            ("W11 the box holds its place: the family's width, the line centred", w11),
            ("W12 the ladder's thresholds are the ones N1 enumerates", w12),
            ("W13 the jump: the release frame completes every fresh contact's blend", w13),
            ("W14 the from-point keeps flying at the old fix's speed and track", w14),
            ("W15 a repeated snapshot changes nothing while the sky is held", w15),
            ("W16 the freeze's end removes the absent", w16),
            ("W17 no picture since the start is NO DATA, not an empty sky", w17),
            ("W18 a board with no key says NEEDS VERIFY", w18))
    for name, ok in rows:
        print(f"{name}: {ok}")
    return 0 if all(ok for _, ok in rows) else 1


if __name__ == "__main__":
    sys.exit(main())

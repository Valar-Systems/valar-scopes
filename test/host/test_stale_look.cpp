// What old data looks like (include/StaleLook.h; registration REG_STALEGLOW, rows G1-G3). The names are the
// registration's. Every count is printed; a bare PASS is not a result.
//
//   G1   a simulated sweep over STALE frames (sweep hidden): exactly ONE distinct brightness, and it is kSteady
//   G1c  CONTROL: the same sweep over FRESH frames still varies (> 1 distinct). 1 here means the simulation is blind
//   G1b  old data is steady whatever the settings: fade off, sweep hidden -> kSteady; fade off, live -> 1.0
//   G2   the TRANSITION: the first fresh frame after a stale run returns the fade's own value for that frame
//   G3   the banner's box over every string the banner can show, with and without the touch strip: on the glass by
//        the disc's text rule, and overlapping the strip by 0 px. CONTROL G3c: placed as if the strip were absent
//        while it shows, the same sweep finds an overlap (> 0), so the overlap count can see one
//   H0   before the sweep stops, every contact's projection is now minus its fix, as before the hold existed
//   H1   THE HOLD: across every stopped frame each contact is drawn at one place, the one of the first stopped frame.
//        CONTROL H1c: before the stop every frame moves every contact, so the distinct count can see motion
//   H2   the hold latches on the first stopped frame;  H3  the first fresh frame releases it
//   H4   a fix merged while still stopped is drawn at the fix;  H5  the arithmetic survives millis()'s wrap
//   N1   rule 4, "STALE box: d": EVERY reachable wording, each rung over its reachable ages (Aging [75, 599] s, NoData
//        [600 s, the device's 32-bit age maximum]), counted, and each fits its family's fixed box
//   N2   the 1.28's three boxes, exactly as registered;  N3  the big screens' boxes at the STALE cap (cells TRANSCRIBED
//        from b7's weatherscope/sharp-layer 303b1663457c, the weaker form: the strong form reads ui::kStaleCellW)
//   N4   one stale episode, every age in order: the box moves exactly ONCE, at NO DATA. CONTROL N4c: today's rule
//        (the box as wide as the shown line) on the same ages moves at the sweep stop, and 6 times in all
//   R1-R7 the jump (rule 3): JumpOnRelease only on the release frame, only for a fix after the stop
//   F1-F5 rule 5, the from-point keeps flying (REG-OPT1 O): CarryForward at zero speed and zero time (the start,
//        bitwise), due north, due east at 60 N (the cos-of-latitude scaling), and 2 s + 3 s == 5 s with a CONTROL
//        that the carry moved
//   P1-P5 rule 6a, nothing new (REG_BADGES H28b): only while the sky is held, and only for a snapshot no newer than
//        the one merged
//   Q1-Q4 rule 6b, the absent: the grace is kept live, to the millisecond, and dropped at the hold's end
//
// The fade is TRANSCRIBED here from TrackedAircraft::PaintBrightness (1.0 at the pass, falling linearly to the floor
// over one period), with the floor read from StaleLook.h -- the one place TrackedAircraft reads it too. The real
// drawing's proof is the host render (REG_STALEGLOW R2/R3); this file proves the rule.
// Text metrics are Font0's (glcdfont: 6 px advance, 8 px line, times the text size), as the strip test fakes them.
#include "../../include/StaleLook.h"
#include "../../include/TouchWedgeCap.h"
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>
#include <vector>

static int checks = 0, failures = 0;
static void ck(bool ok, const char* w) { ++checks; if (!ok) { ++failures; std::printf("  FAIL  %s\n", w); } }

using stalelook::Blip;
using stalelook::kSteady;
using stalelook::kPaintFloor;

static const unsigned long PERIOD_MS = 5000;   // AircraftManager::SWEEP_PERIOD_MS
static const unsigned long FRAME_MS = 50;      // 20 frames a second
static const unsigned long PHASE_MS = 1234;    // when the beam first crosses the contact

// PaintBrightness, transcribed: the contact was last painted at the latest beam crossing at or before t.
static float Fade(unsigned long t)
{
    if (t < PHASE_MS) return 1.0f;   // never painted yet
    const unsigned long last = PHASE_MS + ((t - PHASE_MS) / PERIOD_MS) * PERIOD_MS;
    float b = 1.0f - (float)(t - last) / (float)PERIOD_MS;
    if (b < kPaintFloor) b = kPaintFloor;
    if (b > 1.0f) b = 1.0f;
    return b;
}

// Font0 at a text size, as the strip test's recording canvas does it.
struct FakeCanvas {
    int size = 1;
    void setTextSize(int s) { size = s; }
    int fontHeight() const { return 8 * size; }
    int textWidth(const char* s) const { return 6 * size * (int)std::strlen(s); }
};

// The ladder's thresholds, TRANSCRIBED from AircraftManager.h's STALE_AGING_MS (75000) and CurrentStaleStage's NODATA_MS
// (TrackedAircraft::MAX_DR_SECONDS, 600 s); check_stale_look_wired.py pins both in the source, so a change there fails
// there. The age is DataAgeMs(), an unsigned long of ms: 32 bits on the device, so its maximum is 4,294,967 s (49 d).
static const unsigned long AGING_S = 75, NODATA_S = 600;
static const unsigned long MAX_AGE_S = 0xFFFFFFFFUL / 1000UL;

// A monospace canvas at a cell size: SharpMono's textWidth is the cell's width per character (UiScale.h).
struct MonoCanvas {
    int cw, ch;
    int fontHeight() const { return ch; }
    int textWidth(const char* s) const { return cw * (int)std::strlen(s); }
};

// The banner's box by rule 4: the family's widest wording's width, whatever is shown.
template <class C>
static stalelook::Rect FamilyBox(const C& c, stalelook::Family f, const char* shown, int padX, int padY, int below,
                                 int screen)
{
    return stalelook::BannerBox(c.textWidth(stalelook::Widest(f, shown)), c.fontHeight(), padX, padY, below, screen);
}

static bool SameRect(const stalelook::Rect& a, const stalelook::Rect& b)
{
    return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
}

static int Overlap(const stalelook::Rect& a, const touchwedge::StripBox& b)
{
    const int x0 = a.x > b.x ? a.x : b.x, x1 = (a.x + a.w) < (b.x + b.w) ? (a.x + a.w) : (b.x + b.w);
    const int y0 = a.y > b.y ? a.y : b.y, y1 = (a.y + a.h) < (b.y + b.h) ? (a.y + a.h) : (b.y + b.h);
    return (x1 > x0 && y1 > y0) ? (x1 - x0) * (y1 - y0) : 0;
}

int main()
{
    std::printf("== what old data looks like (StaleLook.h) ==\n");
    std::printf("  kPaintFloor %.2f, kSteady %.2f\n", (double)kPaintFloor, (double)kSteady);

    // ---- G1 / G1c / G2: three sweep periods of fresh frames, three of stale, then fresh again.
    const unsigned long N = 3 * PERIOD_MS / FRAME_MS;   // 300 frames
    std::set<float> fresh, stale;
    unsigned long t = 0;
    for (unsigned long i = 0; i < N; ++i, t += FRAME_MS) fresh.insert(Blip(false, true, Fade(t)));
    for (unsigned long i = 0; i < N; ++i, t += FRAME_MS) stale.insert(Blip(true, true, Fade(t)));
    const float back = Blip(false, true, Fade(t));   // the first fresh frame after the stale run
    std::printf("  G1  stale frames %lu: distinct %u, value %.4f\n", N, (unsigned)stale.size(),
                stale.empty() ? -1.0 : (double)*stale.begin());
    std::printf("  G1c fresh frames %lu: distinct %u\n", N, (unsigned)fresh.size());
    std::printf("  G2  first fresh frame at t=%lu ms: %.4f, the fade's own %.4f\n", t, (double)back, (double)Fade(t));
    ck(stale.size() == 1 && *stale.begin() == kSteady, "G1 stale frames hold one brightness, kSteady");
    ck(fresh.size() > 1, "G1c CONTROL: fresh frames vary (1 = the simulation is blind)");
    ck(back == Fade(t) && back != kSteady, "G2 the first fresh frame returns the fade's own value, not kSteady");

    // ---- G1b: one rule whatever the fade setting.
    std::set<float> offStale, offLive;
    for (unsigned long i = 0; i < N; ++i) {
        offStale.insert(Blip(true, false, Fade(i * FRAME_MS)));
        offLive.insert(Blip(false, false, Fade(i * FRAME_MS)));
    }
    std::printf("  G1b fade off: stale distinct %u (%.4f), live distinct %u (%.4f)\n", (unsigned)offStale.size(),
                (double)*offStale.begin(), (unsigned)offLive.size(), (double)*offLive.begin());
    ck(offStale.size() == 1 && *offStale.begin() == kSteady, "G1b fade off, sweep hidden: kSteady");
    ck(offLive.size() == 1 && *offLive.begin() == 1.0f, "G1b fade off, live: 1.0 as before");

    // ---- N1: EVERY reachable wording (rule 4), each rung over its reachable ages.
    const int SCREEN = 240, PAD_X = 4, PAD_Y = 3, GAP = 2;   // AircraftManager.cpp's STALE_PAD_X/Y, STALE_STRIP_GAP
    FakeCanvas c;
    c.setTextSize(2);
    char b[24];
    std::set<std::string> staleSet, noDataSet;
    unsigned long wrongFamily = 0, misfit = 0, firstDaysAt = 0;
    std::string firstDays, lastNoData;
    auto take = [&](stalelook::Rung rung, unsigned long ageS, stalelook::Family want, std::set<std::string>& into) {
        const stalelook::Family f = stalelook::Wording(rung, ageS, b);
        if (f != want) ++wrongFamily;
        if (c.textWidth(b) > c.textWidth(stalelook::Widest(f, b))) ++misfit;
        into.insert(b);
    };
    take(stalelook::Rung::Stale, 0, stalelook::Family::Stale, staleSet);
    for (unsigned long a = AGING_S; a < NODATA_S; ++a) take(stalelook::Rung::Aging, a, stalelook::Family::Stale, staleSet);
    for (unsigned long a = NODATA_S; a <= MAX_AGE_S; ++a) {
        take(stalelook::Rung::NoData, a, stalelook::Family::NoData, noDataSet);
        if (firstDaysAt == 0 && b[std::strlen(b) - 1] == 'd') { firstDaysAt = a; firstDays = b; }
        if (a == MAX_AGE_S) lastNoData = b;
    }
    size_t widestStale = 0, widestNoData = 0;
    for (const std::string& s : staleSet) widestStale = s.size() > widestStale ? s.size() : widestStale;
    for (const std::string& s : noDataSet) widestNoData = s.size() > widestNoData ? s.size() : widestNoData;
    std::printf("  N1  STALE family %u wordings (widest %u ch); NO DATA %u wordings (widest %u ch) over ages %lu..%lu s\n",
                (unsigned)staleSet.size(), (unsigned)widestStale, (unsigned)noDataSet.size(), (unsigned)widestNoData,
                NODATA_S, MAX_AGE_S);
    std::printf("  N1  first days wording \"%s\" at %lu s; last \"%s\"; wrong family %lu, misfits %lu\n",
                firstDays.c_str(), firstDaysAt, lastNoData.c_str(), wrongFamily, misfit);
    ck(staleSet.size() == 10 && widestStale == 10, "N1 STALE family: 10 wordings, widest 10 characters");
    ck(noDataSet.size() == 195 && widestNoData == 13, "N1 NO DATA: 195 wordings (50 m, 99 h, 46 d), widest 13");
    ck(firstDaysAt == 360000UL && firstDays == "NO DATA - 4d", "N1 days from exactly 100 h: \"NO DATA - 4d\"");
    ck(lastNoData == "NO DATA - 49d", "N1 the 32-bit age's last wording is \"NO DATA - 49d\"");
    ck(wrongFamily == 0 && misfit == 0, "N1 every wording is in its family and fits its family's box");

    // ---- G3: every string the banner can show (N1's sets and NEEDS VERIFY), in its rule-4 box, on the 240 frame.
    std::vector<std::string> texts(staleSet.begin(), staleSet.end());
    texts.insert(texts.end(), noDataSet.begin(), noDataSet.end());
    texts.push_back("NEEDS VERIFY");
    auto familyOf = [](const std::string& s) -> stalelook::Family {
        return s.rfind("STALE", 0) == 0 ? stalelook::Family::Stale
             : s.rfind("NO DATA", 0) == 0 ? stalelook::Family::NoData : stalelook::Family::Verify;
    };
    const touchwedge::StripBox strip =
        touchwedge::StripBoxFor(c, touchwedge::StripFor("0000000000000000"), SCREEN);   // EXAMPLE -- not a real device
    c.setTextSize(2);
    std::printf("  strip box at 240: x %d y %d w %d h %d\n", strip.x, strip.y, strip.w, strip.h);
    int offGlass = 0, overlapPx = 0, controlPx = 0, cases = 0;
    for (const std::string& s : texts) {
        for (int shown = 0; shown < 2; ++shown) {
            const int below = shown ? strip.y + strip.h + GAP : 0;
            const stalelook::Rect r = FamilyBox(c, familyOf(s), s.c_str(), PAD_X, PAD_Y, below, SCREEN);
            ++cases;
            if (discgeom::ChordWidthPx(r.y, r.h, SCREEN) < r.w) ++offGlass;
            if (shown) {
                overlapPx += Overlap(r, strip);
                controlPx += Overlap(FamilyBox(c, familyOf(s), s.c_str(), PAD_X, PAD_Y, 0, SCREEN), strip);
            }
        }
    }
    std::printf("  G3  %d placements (%u strings x strip hidden/shown): off the glass %d, strip overlap px %d\n",
                cases, (unsigned)texts.size(), offGlass, overlapPx);
    std::printf("  G3c CONTROL, strip shown but ignored: overlap px %d\n", controlPx);
    ck(cases == 2 * (int)texts.size() && offGlass == 0, "G3 every banner box is on the glass");
    ck(overlapPx == 0, "G3 no banner box overlaps the touch strip");
    ck(controlPx > 0, "G3c CONTROL: ignoring the strip does overlap it (0 = the overlap count is blind)");

    // ---- N2: the 1.28's three boxes, as registered (REG_STALEGLOW 04:28:02Z), and none is the fallback.
    {
        const stalelook::Rect st = FamilyBox(c, stalelook::Family::Stale, "STALE 5m", PAD_X, PAD_Y, 0, SCREEN);
        const stalelook::Rect nd = FamilyBox(c, stalelook::Family::NoData, "NO DATA - 4d", PAD_X, PAD_Y, 0, SCREEN);
        const stalelook::Rect nv = FamilyBox(c, stalelook::Family::Verify, "NEEDS VERIFY", PAD_X, PAD_Y, 0, SCREEN);
        std::printf("  N2  1.28: STALE (%d, %d, %d, %d); NO DATA (%d, %d, %d, %d); NEEDS VERIFY (%d, %d, %d, %d)\n", st.x,
                    st.y, st.w, st.h, nd.x, nd.y, nd.w, nd.h, nv.x, nv.y, nv.w, nv.h);
        ck(SameRect(st, { 56, 22, 128, 22 }) && SameRect(nd, { 38, 37, 164, 22 }) && SameRect(nv, { 44, 31, 152, 22 }),
           "N2 the 1.28's boxes are (56, 22, 128, 22), (38, 37, 164, 22) and NEEDS VERIFY's (44, 31, 152, 22)");
        ck(st.y + st.h <= SCREEN / 2 && nd.y + nd.h <= SCREEN / 2 && nv.y + nv.h <= SCREEN / 2,
           "N2 none of the three is BannerBox's fallback (each found a row in the upper half)");
    }

    // ---- N3: the big screens at the STALE cap. Cells TRANSCRIBED from 303b1663457c's UiScale.h formula at its caps
    // (2.1 26 px, 2.8 20, 4-inch 21); the pads scaled by S = screen / 240, the larger box.
    {
        struct Panel { const char* name; int screen, cw, ch; stalelook::Rect st, nd; };
        const Panel panels[] = {
            { "2.1", 480, 22, 30, { 122, 34, 236, 42 }, { 89, 57, 302, 42 } },
            { "2.8", 480, 17, 23, { 147, 21, 186, 35 }, { 122, 34, 237, 35 } },
            { "4-inch", 720, 18, 24, { 258, 16, 204, 42 }, { 231, 26, 258, 42 } },
        };
        for (const Panel& p : panels) {
            const MonoCanvas m{ p.cw, p.ch };
            const int S = p.screen / 240, px = PAD_X * S, py = PAD_Y * S;
            const stalelook::Rect st = FamilyBox(m, stalelook::Family::Stale, "STALE DATA", px, py, 0, p.screen);
            const stalelook::Rect nd = FamilyBox(m, stalelook::Family::NoData, "NO DATA - 10m", px, py, 0, p.screen);
            int bad = 0;
            for (const std::string& s : texts) {
                const stalelook::Family f = familyOf(s);
                const stalelook::Rect r = FamilyBox(m, f, s.c_str(), px, py, 0, p.screen);
                if (m.textWidth(s.c_str()) > r.w - 2 * px) ++bad;
                if (discgeom::ChordWidthPx(r.y, r.h, p.screen) < r.w || r.y + r.h > p.screen / 2) ++bad;
            }
            std::printf("  N3  %s (cell %dx%d): STALE (%d, %d, %d, %d); NO DATA (%d, %d, %d, %d); misfits %d of %u\n",
                        p.name, p.cw, p.ch, st.x, st.y, st.w, st.h, nd.x, nd.y, nd.w, nd.h, bad, (unsigned)texts.size());
            char what[120];
            std::snprintf(what, sizeof what, "N3 %s: the two boxes as registered, every wording fits, no fallback", p.name);
            ck(SameRect(st, p.st) && SameRect(nd, p.nd) && bad == 0, what);
        }
    }

    // ---- N4 / N4c: one stale episode, every age in order (the strip hidden), counting the box's moves.
    {
        const unsigned long FIRST_STALE_S = 45;   // any age before AGING_S: STALE DATA has one wording
        int moves = 0, movesToday = 0;
        unsigned long movedAt = 0;
        std::vector<unsigned long> todayAt;
        stalelook::Rect prev{}, prevToday{};
        int prevW = -1, prevTodayW = -1;
        stalelook::Rect cache[2]{};
        int cacheW[2] = { -1, -1 };
        auto boxFor = [&](int textW, int slot) -> stalelook::Rect {
            if (cacheW[slot] != textW) {
                cacheW[slot] = textW;
                cache[slot] = stalelook::BannerBox(textW, c.fontHeight(), PAD_X, PAD_Y, 0, SCREEN);
            }
            return cache[slot];
        };
        for (unsigned long a = FIRST_STALE_S; a <= MAX_AGE_S; ++a) {
            const stalelook::Rung rung = a < AGING_S ? stalelook::Rung::Stale
                                       : a < NODATA_S ? stalelook::Rung::Aging : stalelook::Rung::NoData;
            const stalelook::Family f = stalelook::Wording(rung, a, b);
            const int w = c.textWidth(stalelook::Widest(f, b)), wToday = c.textWidth(b);
            const stalelook::Rect r = boxFor(w, 0);
            const stalelook::Rect t2 = boxFor(wToday, 1);
            if (prevW >= 0 && !SameRect(r, prev)) { ++moves; movedAt = a; }
            if (prevTodayW >= 0 && !SameRect(t2, prevToday)) { ++movesToday; todayAt.push_back(a); }
            prev = r; prevW = w; prevToday = t2; prevTodayW = wToday;
        }
        std::printf("  N4  ages %lu..%lu s: the rule-4 box moves %d time(s), at %lu s\n", FIRST_STALE_S, MAX_AGE_S, moves,
                    movedAt);
        std::printf("  N4c CONTROL today's rule: %d moves, at", movesToday);
        for (unsigned long a : todayAt) std::printf(" %lu", a);
        std::printf(" s\n");
        ck(moves == 1 && movedAt == NODATA_S, "N4 exactly ONE move per stale episode, at NO DATA (600 s)");
        const std::vector<unsigned long> wantToday = { 75, 600, 3600, 36000, 360000, 864000 };
        ck(todayAt == wantToday, "N4c CONTROL: today's rule moves at the sweep stop (75 s), 6 times in all");
    }

    // ---- H: THE HOLD (rule 3). Frames every FRAME_MS; the sweep is hidden over [STOP_MS, BACK_MS), as the host
    // render's timeline has it; three contacts whose fixes all predate the stop.
    const unsigned long STOP_MS = 100200, BACK_MS = 150200, FIRST_MS = 30000, LAST_MS = 152000;
    const unsigned long fix[3] = { 25000, 27500, 30000 };
    stalelook::Hold hold;
    std::set<unsigned long> liveP[3], heldP[3];
    unsigned long liveFrames = 0, heldFrames = 0, changedBefore = 0, latchedAt = 0, backP[3] = { 0, 0, 0 };
    bool latched = false, backOn = true;
    for (unsigned long now = FIRST_MS; now <= LAST_MS; now += FRAME_MS) {
        const bool hidden = now >= STOP_MS && now < BACK_MS;
        stalelook::StepHold(hold, hidden, now);
        if (hidden && !latched) { latched = true; latchedAt = hold.atMs; }
        if (now < STOP_MS) ++liveFrames;
        if (hidden) ++heldFrames;
        if (now == BACK_MS) backOn = hold.on;
        for (int k = 0; k < 3; ++k) {
            const unsigned long p = stalelook::ProjectMs(hold, now, fix[k]);
            if (now < STOP_MS) { liveP[k].insert(p); if (p != now - fix[k]) ++changedBefore; }
            if (hidden) heldP[k].insert(p);
            if (now == BACK_MS) backP[k] = p;
        }
    }
    std::printf("  H0  before the stop: %lu frames x 3 contacts, projections not now-minus-fix: %lu\n", liveFrames,
                changedBefore);
    std::printf("  H1  stopped frames %lu: distinct projections per contact %u / %u / %u (held at %lu / %lu / %lu ms)\n",
                heldFrames, (unsigned)heldP[0].size(), (unsigned)heldP[1].size(), (unsigned)heldP[2].size(),
                heldP[0].empty() ? 0UL : *heldP[0].begin(), heldP[1].empty() ? 0UL : *heldP[1].begin(),
                heldP[2].empty() ? 0UL : *heldP[2].begin());
    std::printf("  H1c CONTROL before the stop: distinct per contact %u / %u / %u of %lu frames\n",
                (unsigned)liveP[0].size(), (unsigned)liveP[1].size(), (unsigned)liveP[2].size(), liveFrames);
    std::printf("  H2  the hold latched at %lu ms (the first stopped frame is %lu)\n", latchedAt, STOP_MS);
    std::printf("  H3  first fresh frame %lu: hold %s, projections %lu / %lu / %lu\n", BACK_MS, backOn ? "ON" : "off",
                backP[0], backP[1], backP[2]);
    ck(changedBefore == 0, "H0 before the stop every projection is now minus the fix, as before");
    bool heldOne = heldFrames > 1;
    for (int k = 0; k < 3; ++k) heldOne = heldOne && heldP[k].size() == 1 && *heldP[k].begin() == STOP_MS - fix[k];
    ck(heldOne, "H1 every stopped frame draws each contact at one place: its projection on the first stopped frame");
    bool liveMoves = liveFrames > 1;
    for (int k = 0; k < 3; ++k) liveMoves = liveMoves && liveP[k].size() == liveFrames;
    ck(liveMoves, "H1c CONTROL: before the stop every frame moves every contact (1 = the simulation is blind)");
    ck(latchedAt == STOP_MS, "H2 the hold latches on the first stopped frame, not before or after");
    ck(!backOn && backP[0] == BACK_MS - fix[0] && backP[1] == BACK_MS - fix[1] && backP[2] == BACK_MS - fix[2],
       "H3 the first fresh frame releases the hold: projections are now minus the fix again");

    // H4: a fix merged while the sweep is still hidden is drawn at the fix, and stays there while it is hidden.
    stalelook::Hold h4;
    stalelook::StepHold(h4, true, STOP_MS);
    stalelook::StepHold(h4, true, 120000);
    const unsigned long p4a = stalelook::ProjectMs(h4, 125000, 120000);
    stalelook::StepHold(h4, true, 140000);
    const unsigned long p4b = stalelook::ProjectMs(h4, 140000, 120000);
    std::printf("  H4  a fix at 120000 ms inside a hold from %lu: projections %lu, %lu\n", STOP_MS, p4a, p4b);
    ck(p4a == 0 && p4b == 0, "H4 a fix newer than the stop is drawn at the fix, nothing projected past the stop");

    // H5: across millis()'s wrap. The fix is 0x1000 ms before the wrap and the stop 0x800 ms after it.
    stalelook::Hold h5;
    stalelook::StepHold(h5, true, 0x800UL);
    const unsigned long p5 = stalelook::ProjectMs(h5, 0x2000UL, ULONG_MAX - 0xFFFUL);
    std::printf("  H5  across the wrap: %lu ms (want %lu)\n", p5, 0x1800UL);
    ck(p5 == 0x1800UL, "H5 the hold's arithmetic survives millis()'s wrap");

    // R: THE JUMP (REG-OPT1 C5). JumpOnRelease(before, after, fix): only on the release frame, only for a fix after
    // the stop.
    {
        stalelook::Hold off, on;
        on.on = true;
        on.atMs = 100000UL;
        ck(!stalelook::JumpOnRelease(off, off, 120000UL), "R1 no hold, no jump");
        ck(!stalelook::JumpOnRelease(on, on, 120000UL), "R2 the hold still on: no jump, even for a fix after the stop");
        ck(!stalelook::JumpOnRelease(off, on, 120000UL), "R3 the frame the hold latches: no jump");
        ck(stalelook::JumpOnRelease(on, off, 120000UL), "R4 the release frame, a fix after the stop: the jump");
        ck(!stalelook::JumpOnRelease(on, off, 90000UL), "R5 the release frame, a fix before the stop: left as it was");
        ck(!stalelook::JumpOnRelease(on, off, 100000UL), "R6 the release frame, a fix AT the stop: not after it");
        stalelook::Hold w;   // the stop 0x1000 ms before millis() wraps
        w.on = true;
        w.atMs = ULONG_MAX - 0xFFFUL;
        ck(stalelook::JumpOnRelease(w, off, 0x10UL) && !stalelook::JumpOnRelease(w, off, ULONG_MAX - 0x1FFFUL),
           "R7 across the wrap: a fix after the wrap is after the stop; a fix before the stop is not");
        std::printf("  R   the jump's table: 7 cases" "\n");
    }

    // F: THE FROM-POINT (rule 5, REG-OPT1 O). CarryForward is PredictPosition's flat-earth step, worked in double.
    {
        float la = 0.0f, lo = 0.0f;
        stalelook::CarryForward(51.5f, -0.12f, 0.0f, 45.0f, 30.0f, la, lo);
        std::printf("  F1  zero speed: %.7f, %.7f\n", (double)la, (double)lo);
        ck(la == 51.5f && lo == -0.12f, "F1 zero speed: the start, bitwise");

        stalelook::CarryForward(51.5f, -0.12f, 200.0f, 45.0f, 0.0f, la, lo);
        std::printf("  F2  zero time: %.7f, %.7f\n", (double)la, (double)lo);
        ck(la == 51.5f && lo == -0.12f, "F2 zero time: the start, bitwise");

        stalelook::CarryForward(50.0f, 8.0f, 111.32f, 0.0f, 10.0f, la, lo);
        std::printf("  F3  due north 1113.2 m: %.7f, %.7f (want 50.0100000, 8.0000000)\n", (double)la, (double)lo);
        ck(std::fabs((double)la - 50.01) <= 4e-6 && lo == 8.0f,
           "F3 due north: 0.01 deg of latitude, the longitude untouched");

        stalelook::CarryForward(60.0f, 8.0f, 111.32f, 90.0f, 10.0f, la, lo);
        std::printf("  F4  due east 1113.2 m at 60 N: %.7f, %.7f (want 60.0000000, 8.0200000)\n", (double)la,
                    (double)lo);
        ck(la == 60.0f && std::fabs((double)lo - 8.02) <= 2e-6,
           "F4 due east at 60 N: twice F3's step, by cos of the start latitude");

        float a2 = 0.0f, o2 = 0.0f, a23 = 0.0f, o23 = 0.0f, a5 = 0.0f, o5 = 0.0f;
        stalelook::CarryForward(60.0f, 8.0f, 200.0f, 90.0f, 2.0f, a2, o2);
        stalelook::CarryForward(a2, o2, 200.0f, 90.0f, 3.0f, a23, o23);
        stalelook::CarryForward(60.0f, 8.0f, 200.0f, 90.0f, 5.0f, a5, o5);
        const double dLat = std::fabs((double)a23 - (double)a5), dLon = std::fabs((double)o23 - (double)o5);
        const double moved = (double)o5 - 8.0;
        std::printf("  F5  2 s + 3 s vs 5 s: |dlat| %.2e, |dlon| %.2e deg; the 5 s carry moved lon %.7f deg\n",
                    dLat, dLon, moved);
        ck(dLat <= 2e-6 && dLon <= 2e-6 && moved > 0.001, "F5 2 s then 3 s is 5 s (CONTROL: the carry moved)");
    }

    // P: RULE 6a (REG_BADGES H28b). NothingNew(hold, the snapshot's t, the t last merged).
    {
        stalelook::Hold off, on;
        on.on = true;
        on.atMs = 100000UL;
        ck(!stalelook::NothingNew(off, 5000L, 5000L), "P1 not held: a repeated snapshot is merged, as ever");
        ck(stalelook::NothingNew(on, 5000L, 5000L), "P2 held: the same snapshot again says nothing new");
        ck(stalelook::NothingNew(on, 4990L, 5000L), "P3 held: an older snapshot says nothing new");
        ck(!stalelook::NothingNew(on, 5001L, 5000L), "P4 held: a newer snapshot is news, however old it is");
        ck(!stalelook::NothingNew(on, 0L, 5000L) && !stalelook::NothingNew(on, 5000L, 0L),
           "P5 held: a source that states no time, or nothing merged since the settings were read, is news");
        std::printf("  P   nothing new: 5 cases\n");
    }

    // Q: RULE 6b. DropAbsent(endsHold, ms since it was last seen, the grace).
    {
        ck(!stalelook::DropAbsent(false, 5000UL, 10000UL), "Q1 live, inside the grace: kept");
        ck(!stalelook::DropAbsent(false, 10000UL, 10000UL), "Q2 live, at exactly the grace: kept");
        ck(stalelook::DropAbsent(false, 10001UL, 10000UL), "Q3 live, past the grace: dropped");
        ck(stalelook::DropAbsent(true, 5000UL, 10000UL), "Q4 the hold ends without it: dropped, grace or not");
        std::printf("  Q   the absent: 4 cases\n");
    }

    // U: RULE 7, no picture since the start (docs/no-first-picture.md).
    {
        const unsigned long L = AGING_S * 1000UL, T = 9000UL;   // asked 9 s after the start
        const uint32_t top = 0xFFFFFF00u;                       // asked just before millis() wraps
        ck(!stalelook::NoPictureYet(true, true, T, T + 10 * L, L), "U1 a picture was merged: never");
        ck(!stalelook::NoPictureYet(false, true, 0, 10 * L, L), "U2 nothing asked for yet: never");
        ck(!stalelook::NoPictureYet(false, false, T, T + 10 * L, L), "U3 no location saved: never");
        ck(!stalelook::NoPictureYet(false, true, T, T + L - 1, L), "U4 1 ms before the limit: still starting up");
        ck(stalelook::NoPictureYet(false, true, T, T + L, L), "U5 at the limit: no picture");
        ck(stalelook::NoPictureYet(false, true, top, (uint32_t)(top + L), L), "U6 at the limit, across the wrap");
        char b[24];
        const stalelook::Family f = stalelook::NoPictureLine(b);
        ck(f == stalelook::Family::NoData && std::string(b) == "NO DATA", "U7 the line: NO DATA, no age, in NO DATA's box");
        std::printf("  U   no picture since the start: 7 cases\n");
    }

    // U8-U12: RULE 8, a board with no key (docs/no-first-picture.md, amendment 2). The glass second by second: a request
    // every 15 s, its answer 1 s later. 'n' nothing, 'D' NO DATA, 'V' NEEDS VERIFY.
    {
        enum Answer { Refused, NoNetwork, Picture };
        const unsigned long L = AGING_S * 1000UL;
        struct Glass {
            bool cloud, haveKey;
            unsigned long asked = 0;
            bool merged = false, refusedLast = false;
            Glass(bool c, bool k) : cloud(c), haveKey(k) {}
            char At(unsigned long nowMs, Answer a, unsigned long limit)
            {
                const unsigned long s = nowMs / 1000UL;
                if (s % 15 == 1 && asked == 0) asked = nowMs;
                if (s % 15 == 2) { refusedLast = a == Refused; if (a == Picture) merged = true; }
                const bool late = stalelook::NoPictureYet(merged, true, asked, nowMs, limit);
                if (stalelook::NeedsFirstKey(cloud, haveKey, refusedLast, late)) return 'V';
                return late ? 'D' : 'n';
            }
        };
        auto all = [&](bool cloud, bool haveKey, Answer a, char after) {
            Glass g(cloud, haveKey);
            for (unsigned long s = 1; s <= 14 * 60; ++s)
                if (g.At(s * 1000UL, a, L) != (s * 1000UL >= 1000UL + L ? after : 'n')) return false;
            return true;
        };
        ck(all(true, false, Refused, 'V'), "U8 no key, refused: NEEDS VERIFY from 75 s, never NO DATA before it");
        ck(all(true, true, Refused, 'D'), "U9 a key that is refused: not by this rule");
        ck(all(true, false, NoNetwork, 'D'), "U10 no key and no network: NO DATA");
        ck(all(false, false, Refused, 'D'), "U11 own receiver or OpenSky: never");
        Glass g(true, false);
        bool ok = true;
        for (unsigned long s = 1; s <= 480; ++s) {
            const Answer a = s < 120 ? Refused : s < 240 ? NoNetwork : s < 360 ? Refused : Picture;
            const char want = s < 76 ? 'n' : s < 122 ? 'V' : s < 242 ? 'D' : s < 362 ? 'V' : 'n';
            ok = ok && g.At(s * 1000UL, a, L) == want;
        }
        ck(ok, "U12 the network goes and comes back, then a picture");
        std::printf("  U   a board with no key: 5 cases\n");
    }

    // V: A SLOW SOURCE (rule 3, docs/slow-poll-hold.md). OpenSky with no account is asked every 217.6 s.
    {
        const unsigned long AG = AGING_S * 1000UL, SLOW = 217600UL, LATE = 326400UL;
        ck(!stalelook::HoldsSky(false, 10000UL, 5000UL, AG), "V1 the sweep turns: no hold");
        bool fast = true;
        for (unsigned long poll : { 1000UL, 5000UL, 15000UL, 22000UL, 60000UL, 75000UL })
            fast = fast && stalelook::HoldsSky(true, AG, poll, AG);
        ck(fast, "V2 a poll of 75 s or faster: held as soon as the sweep stops");
        ck(!stalelook::HoldsSky(true, 217000UL, SLOW, AG), "V3 a 217.6 s poll, 217 s old: not held");
        ck(!stalelook::HoldsSky(true, LATE - 1, SLOW, AG), "V4 1 ms before one and a half polls: not held");
        ck(stalelook::HoldsSky(true, LATE, SLOW, AG), "V5 at one and a half polls: held");

        // Frames every 100 ms. The answers merge 5, 2, 9 and 4 s after their asks, as real ones vary; then one ask is never
        // answered and the next is.
        const unsigned long merges[5] = { 5000UL, SLOW + 2000UL, 2 * SLOW + 9000UL, 3 * SLOW + 4000UL, 5 * SLOW + 5000UL };
        stalelook::Hold h;
        unsigned long heldInGood = 0, began = 0, last = merges[0];
        bool releasedAt = false;
        int k = 0;
        for (unsigned long now = merges[0]; now <= merges[4]; now += 100UL) {
            if (k < 4 && now >= merges[k + 1]) { ++k; last = merges[k]; }
            const unsigned long age = now - last;
            stalelook::StepHold(h, stalelook::HoldsSky(age >= AG, age, SLOW, AG), now);
            if (now < merges[3] && h.on) ++heldInGood;
            if (now >= merges[3] && h.on && began == 0) began = age;
            if (now == merges[4]) releasedAt = !h.on;
        }
        std::printf("  V   a slow source: held frames over three good polls %lu; after a missed one the hold begins at %lu ms\n",
                    heldInGood, began);
        ck(heldInGood == 0 && k == 4, "V6 three polls answered in turn: no frame is held");
        ck(began == LATE && releasedAt, "V7 a missed poll: held from one and a half polls, released by the next answer");
    }

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

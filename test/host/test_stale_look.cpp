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
//
// The fade is TRANSCRIBED here from TrackedAircraft::PaintBrightness (1.0 at the pass, falling linearly to the floor
// over one period), with the floor read from StaleLook.h -- the one place TrackedAircraft reads it too. The real
// drawing's proof is the host render (REG_STALEGLOW R2/R3); this file proves the rule.
// Text metrics are Font0's (glcdfont: 6 px advance, 8 px line, times the text size), as the strip test fakes them.
#include "../../include/StaleLook.h"
#include "../../include/TouchWedgeCap.h"
#include <climits>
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

    // ---- G3: every string the banner's formats can produce, at text size 2, on the 240 frame.
    std::vector<std::string> texts = { "STALE DATA", "NEEDS VERIFY" };
    char b[24];
    for (unsigned long m = 0; m < 10; ++m) { std::snprintf(b, sizeof b, "STALE %lum", m); texts.push_back(b); }
    for (unsigned long h = 0; h < 100; ++h) { std::snprintf(b, sizeof b, "STALE %luh", h); texts.push_back(b); }
    for (unsigned long m = 0; m < 60; ++m) { std::snprintf(b, sizeof b, "NO DATA - %lum", m); texts.push_back(b); }
    for (unsigned long h = 1; h < 1000; ++h) { std::snprintf(b, sizeof b, "NO DATA - %luh", h); texts.push_back(b); }
    const int SCREEN = 240, PAD_X = 4, PAD_Y = 3, GAP = 2;   // AircraftManager.cpp's STALE_PAD_X/Y, STALE_STRIP_GAP
    FakeCanvas c;
    const touchwedge::StripBox strip =
        touchwedge::StripBoxFor(c, touchwedge::StripFor("0000000000000000"), SCREEN);   // EXAMPLE -- not a real device
    std::printf("  strip box at 240: x %d y %d w %d h %d\n", strip.x, strip.y, strip.w, strip.h);
    int offGlass = 0, overlapPx = 0, controlPx = 0, cases = 0;
    for (const std::string& s : texts) {
        c.setTextSize(2);
        const int tw = c.textWidth(s.c_str()), th = c.fontHeight();
        for (int shown = 0; shown < 2; ++shown) {
            const int below = shown ? strip.y + strip.h + GAP : 0;
            const stalelook::Rect r = stalelook::BannerBox(tw, th, PAD_X, PAD_Y, below, SCREEN);
            ++cases;
            if (discgeom::ChordWidthPx(r.y, r.h, SCREEN) < r.w) ++offGlass;
            if (shown) {
                overlapPx += Overlap(r, strip);
                controlPx += Overlap(stalelook::BannerBox(tw, th, PAD_X, PAD_Y, 0, SCREEN), strip);
            }
        }
    }
    for (const char* s : { "STALE DATA", "STALE 1m", "NO DATA - 10m", "NEEDS VERIFY" }) {
        c.setTextSize(2);
        const stalelook::Rect r = stalelook::BannerBox(c.textWidth(s), c.fontHeight(), PAD_X, PAD_Y, 0, SCREEN);
        std::printf("  box \"%s\": x %d y %d w %d h %d\n", s, r.x, r.y, r.w, r.h);
    }
    std::printf("  G3  %d placements (%u strings x strip hidden/shown): off the glass %d, strip overlap px %d\n",
                cases, (unsigned)texts.size(), offGlass, overlapPx);
    std::printf("  G3c CONTROL, strip shown but ignored: overlap px %d\n", controlPx);
    ck(cases == 2 * (int)texts.size() && offGlass == 0, "G3 every banner box is on the glass");
    ck(overlapPx == 0, "G3 no banner box overlaps the touch strip");
    ck(controlPx > 0, "G3c CONTROL: ignoring the strip does overlap it (0 = the overlap count is blind)");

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

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

#pragma once

// WHAT OLD DATA LOOKS LIKE (the owner, 2026-12-08 21:13Z, 21:17Z and 22:48Z; REG_STALEGLOW). Three rules live here, once:
//
// 1. THE BRIGHTNESS. On live data a contact's brightness falls from 1.0 at the beam's pass to kPaintFloor one sweep
//    period later (TrackedAircraft::PaintBrightness), so it lights up as the beam crosses it. Once the data is old the
//    sweep is hidden (AircraftManager::SweepSuppressed(): stage Aging or NoData), but the beam kept turning unseen and
//    the contacts kept lighting up as if it were passing. While the sweep is hidden they now hold ONE steady
//    brightness, kSteady, and the moment fresh data hides nothing they take the fade's own value again -- the beam
//    never stopped turning, so the pulse comes back in phase. kSteady is the midpoint of the fade's own range: no
//    per-board number, and inside the 0.30-1.0 range scripts/wx-fb-check.py models a contact's ink in.
//
// 2. THE BANNER'S BOX. The STALE / NO DATA / NEEDS VERIFY line is painted last on the radar screen, on a solid dark
//    box. BannerBox() is the ONE computation of that box: what DrawStaleIndicator fills and outlines is what the badge
//    placement keeps tags out of (b7's condition (a): two computations of one rect is a second path). It takes the
//    canvas's own text metrics and padding, so on a panel that scales the UI the box is in that panel's own pixels.
//
// 3. THE HOLD. "From the moment the sweep stops, aircraft hold their place until fresh data arrives. Before that they
//    keep moving as now." A contact is drawn where its last fix projects to (TrackedAircraft::PredictPosition), and
//    ProjectMs() is how far past the fix. Live, that is now minus the fix, exactly as before. StepHold() latches the
//    time of the first frame the sweep is hidden; from that frame every contact is projected only to that time, so
//    the whole picture holds still, and the first frame the sweep is not hidden releases it. A fix that merged AFTER
//    the hold began (data that arrived but is still too old to bring the sweep back) is drawn at the fix: nothing is
//    projected past the stop. One hold for the whole sky, so every screen that draws or hit-tests a contact agrees.
//
// Header-only, including only DiscGeometry.h (itself pure), so test/host/test_stale_look.cpp compiles it as is.

#include "DiscGeometry.h"

namespace stalelook {

// The paint fade's dimmest point. TrackedAircraft::PaintBrightness clamps to it; nothing else may restate 0.30.
constexpr float kPaintFloor = 0.30f;

// Old data's one steady brightness: the midpoint of [kPaintFloor, 1.0].
constexpr float kSteady = (1.0f + kPaintFloor) / 2.0f;

// A contact's brightness this frame. sweepHidden: the frame's SweepSuppressed(), read once per frame. paintFade: the
// fade setting is on (displaySweep && displayFade). paintB: the contact's PaintBrightness for this frame. Old data is
// steady whatever the settings (fe, 2026-12-08: one rule).
inline float Blip(bool sweepHidden, bool paintFade, float paintB)
{
    if (sweepHidden) return kSteady;
    return paintFade ? paintB : 1.0f;
}

struct Rect { int x, y, w, h; };

// The banner's box, centred on the screen's column.
//   textW, textH  the shown line's textWidth and fontHeight, from the canvas, at the banner's text size
//   padX, padY    the padding inside the box on each side
//   belowY        the first row the box may take: 0, or the touch strip's bottom plus a gap while that strip shows
// Its top is the highest row at or below belowY, in the upper half, where the disc's chord holds the whole box
// (discgeom::ChordWidthPx, the rule StripTopY and the disc's text use). When no upper-half row holds it, the box sits
// at belowY or across the centre, whichever is lower, where the disc is widest.
inline Rect BannerBox(int textW, int textH, int padX, int padY, int belowY, int screenSize)
{
    const int w = textW + 2 * padX;
    const int h = textH + 2 * padY;
    const int c = screenSize / 2;
    const int from = belowY > 0 ? belowY : 0;
    int top = -1;
    for (int y = from; y + h <= c; ++y)
        if (discgeom::ChordWidthPx(y, h, screenSize) >= w) { top = y; break; }
    if (top < 0) top = from > c - h / 2 ? from : c - h / 2;
    return Rect{ c - w / 2, top, w, h };
}

// The hold (rule 3). on: the sweep is hidden this frame and was on the frame that latched atMs.
struct Hold {
    bool on = false;
    unsigned long atMs = 0;   // millis() on the first frame the sweep was hidden
};

// Once a frame, on the loop task, before anything reads a position. sweepHidden: the frame's SweepSuppressed().
inline void StepHold(Hold& h, bool sweepHidden, unsigned long nowMs)
{
    if (!sweepHidden) { h.on = false; return; }
    if (!h.on) { h.on = true; h.atMs = nowMs; }
}

// How far past its fix, in ms, a contact is drawn this frame. fixMs: the contact's lastSeen. The differences are taken
// in unsigned arithmetic, as millis() wraps.
inline unsigned long ProjectMs(const Hold& h, unsigned long nowMs, unsigned long fixMs)
{
    if (!h.on) return nowMs - fixMs;
    const long toStop = (long)(h.atMs - fixMs);
    return toStop > 0 ? (unsigned long)toStop : 0UL;   // a fix newer than the stop is drawn at the fix
}

}  // namespace stalelook

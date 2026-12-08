#pragma once

// THE SHARP LAYER: how the 240 px design is drawn on a bigger panel at the panel's own pixels, instead of being drawn
// at 240 and doubled (the big-screens plan, section 2; REG-SHARP-LAYER, 2026-12-08).
//
// One number does the work: SHARP_SCALE, the 240 design's scale on this panel -- 1 on the 1.28, 2 at 480 (the 2.1 and
// 2.8), 3 at 720. It is a PREPROCESSOR number: the env sets it (-DSHARP_SCALE=2 on blipscope-pro-s3-21; the host render
// sets it per size), it is 1 when unset, and the static_assert below holds it to SCREEN_SIZE / 240, so a big panel
// that forgets it does not compile. The rules (below) decide text, strokes and touch from the panel's diameter in mm;
// on every panel built so far the "share of today's screen" term is the smaller one for text and strokes, so they
// come out at exactly SHARP_SCALE times today's -- which is what the code draws.
//
// THE 1.28 COMPILES TODAY'S SOURCE. At SHARP_SCALE 1 every macro (include/UiScaleMacros.h) expands to the token the code had before the
// layer -- UI_PX(9) is 9, .UI_LINE( is .drawLine( -- and every other change is an `#if SHARP_SCALE > 1` whose #else is
// the old line, verbatim. So the compiler is handed today's code, not code an optimiser has to fold back into it.
// The first version relied on `if constexpr (S == 1)` branches inside new BandCanvas helpers, value for value the
// old calls, and the 1.28's image still moved by 400 B: new functions change inlining even when no value changes
// (REG-SHARP-LAYER Correction 16). tools/host-render/check_s1_values.py checks the token rewrite against the base;
// B2 checks the built image. This comment is not the proof.
//
// AND AT 1 THIS HEADER IS NOT INCLUDED AT ALL. BandCanvas.h and AircraftManager.cpp take UiScaleMacros.h, which has
// no includes and hands the compiler no token at 1, and include this file only `#if SHARP_SCALE > 1`: the macro-only
// version still moved the 1.28's code (9 functions' fill and encodings, REG-SHARP-LAYER Correction 18), and the
// rule functions and the static_assert below were the only tokens it still added. So at 1 the static_assert runs
// from src/ui_scale_check.cpp, a translation unit of its own compiled in every env whose filter starts from +<*>:
// a 480 env that forgets -DSHARP_SCALE still does not compile (Correction 20).
//
// The retired 412 and 466 px SKUs (s3-146, s3-175) divide to 1 and draw as they did.

#include "UiScaleMacros.h"   // SHARP_SCALE (1 when unset) and the call-site macros; no includes of its own
#include "Layout.h"

static_assert(SHARP_SCALE == ((SCREEN_SIZE / 240) > 0 ? (SCREEN_SIZE / 240) : 1),
              "SHARP_SCALE must be this panel's SCREEN_SIZE / 240: set -DSHARP_SCALE in the env");


namespace ui {

// ---- the rules (big-screens section 2), as numbers a test can hold -------------------------------------------------
// Text: the cap is the smaller of today's share of the screen (7.3 px of cap per 240 px of diameter) and the text-size
// step's limit in mm (the owner's 2.0 mm of 2026-12-08, step 0 of ui::kTextSteps below), floored to whole px because
// the limit is an upper one. Strokes: the smaller of 0.5 mm and 1 px per 240 px, with a 2-px floor on the big
// screens. Touch: a tap is the smaller of 7 mm and 28/240 of the diameter, a swipe the smaller of 10 mm and 40/240.
// pxPerMm is the panel's: SCREEN_SIZE / its active diameter in mm (variant::PANEL_MM).
constexpr int CapPx(int screenPx, double pxPerMm, double capMaxMm)
{
    const double share = 7.3 * screenPx / 240.0, mm = capMaxMm * pxPerMm;
    return (int)(mm < share ? mm : share);
}
constexpr int StrokePx(int screenPx, double pxPerMm)
{
    const double share = screenPx / 240.0, mm = 0.5 * pxPerMm;
    const double v = mm < share ? mm : share;
    const int px = (int)(v + 0.5);
    return screenPx <= 240 ? (px < 1 ? 1 : px) : (px < 2 ? 2 : px);
}
constexpr double TapPx(int screenPx, double pxPerMm)
{
    return (7.0 * pxPerMm) < (28.0 * screenPx / 240.0) ? (7.0 * pxPerMm) : (28.0 * screenPx / 240.0);
}
constexpr double SwipePx(int screenPx, double pxPerMm)
{
    return (10.0 * pxPerMm) < (40.0 * screenPx / 240.0) ? (10.0 * pxPerMm) : (40.0 * screenPx / 240.0);
}

}  // namespace ui

// ---- above 1 only: the scale as a C++ constant, and smooth text. At SHARP_SCALE 1 none of this exists, so a ui::S left
// in the 1.28's code is a compile error rather than a constant an optimiser has to fold. ----------------------------
#if SHARP_SCALE > 1

namespace ui {
constexpr int S = SHARP_SCALE;
// A stroke on this panel: S px (the rule above gives exactly that on the 2.1, the 2.8 and the 4-inch).
constexpr int Stroke() { return S; }
}  // namespace ui

// THE SIZE STEPS, read from ONE place (the owner, 2026-12-08 16:52Z, 17:31Z and 17:40Z; REG-SHARP-CAPS and
// REG-SHARP-STEP1). For every bigger screen: planes are the 240 design times S (the 1.28's share of the screen), text
// is the smooth font only (never Font0 enlarged), and the capitals have an upper limit in mm. In v22 customers get
// "Text size" and "Plane size" in fixed steps (Standard, Large, Larger); no setting ships in v21, so the step is a
// constant here and step 0 is today's default. A step holds only physical limits, never a per-board pixel number:
// the cap in px follows from the panel's own SCREEN_SIZE and variant::PANEL_MM. Text step 0 is the owner's 2.0 mm
// (2.1: 14 px, where the share rule binds; 2.8: 13 px; 4-inch: 14 px). The plane-size step joins this table in its
// own change; until then planes are the 240 design times S.
namespace ui {
struct TextStep {
    double capMaxMm;   // the capitals' upper limit
};
constexpr TextStep kTextSteps[] = {
    {2.0},   // 0, Standard: the owner's pick of 2026-12-08
};
constexpr int kTextStep = 0;   // no setting in v21
}  // namespace ui

// SHARP_CAP_PX: a HOST-RENDER override only (tools/host-render/build.sh CAP_PX=), for pictures at a cap no step has.
// A device env may not pin a cap: that would be a per-board number.
#if defined(SHARP_CAP_PX) && !defined(BLIPSCOPE_HOST_RENDER)
#error "SHARP_CAP_PX is a host-render override; a device takes its cap from ui::kTextSteps and variant::PANEL_MM"
#endif
namespace ui {
#ifdef SHARP_CAP_PX
constexpr int kCapPx = SHARP_CAP_PX;
#else
constexpr int kCapPx = CapPx(SCREEN_SIZE, SCREEN_SIZE / variant::PANEL_MM, kTextSteps[kTextStep].capMaxMm);
#endif
// The cell has Font0's proportions, round(6c/7) x round(8c/7) -- the same formula as cell_for in
// tools/fonts/make_sharp_mono.py.
constexpr int kCellW = (6 * kCapPx + 3) / 7;
constexpr int kCellH = (8 * kCapPx + 3) / 7;
}  // namespace ui

// SharpMono (include/SharpMonoFont.h, generated): anti-aliased glyphs on cells of Font0's proportions at the cap
// (kCellW x kCellH), so textWidth is kCellW per character and fontHeight kCellH, and the layout code's boxes follow.
// On for the 2.1/2.8 family (S3_21) and the 4-inch (P4_40), where the build links the real LovyanGFX (a device, or
// the host render); the web renderer's recorder has no VLW fonts and keeps Font0.
// SHARP TEXT GATE begin (REG-SHARP-STEP1 row G preprocesses these lines on their own)
#if (defined(BLIPSCOPE_VARIANT_S3_21) || defined(BLIPSCOPE_VARIANT_P4_40)) && \
    (!defined(BLIPSCOPE_WEB_RENDERER) || defined(BLIPSCOPE_HOST_RENDER))
#define UI_SHARP_TEXT 1
#else
#define UI_SHARP_TEXT 0
#endif
// SHARP TEXT GATE end

namespace ui {
constexpr bool kSharpText = UI_SHARP_TEXT && (S == 2 || S == 3);
}

#if UI_SHARP_TEXT
#include <LovyanGFX.hpp>
#include "SharpMonoFont.h"
namespace ui {
// The font, loaded once from flash, chosen by the cap (kCapPx: 14 and 21 are the S = 2 and S = 3 fonts; 13 is the
// 2.8's at 2.0 mm; 18 was a picture's). Its line metrics are pinned to the cell after loading -- yAdvance kCellH, ascent
// kCapPx, descent kCellH - kCapPx (8S, 7S and S when the cap is 7S) -- because the loader widens them to the tallest
// glyph, and the layout's line height is the cell's.
// Glyph ink may overhang the cell above and below, as any font's ascenders and descenders do.
// The first-call statics below are NOT synchronised: right while only the loop task draws text (true of every edition
// today). A second task that draws text needs a guard here first.
inline const lgfx::IFont* SharpFont()
{
    static_assert(kCapPx == 13 || kCapPx == 14 || kCapPx == 18 || kCapPx == 21,
                  "no SharpMono font at this cap (ui::kCapPx): add it to tools/fonts/make_sharp_mono.py");
    static lgfx::PointerWrapper data;
    static lgfx::VLWfont font;
    static bool tried = false, ok = false;
    if (!tried) {
        tried = true;
        if constexpr (kCapPx == 21) data.set(kSharpMono3, sizeof kSharpMono3);
        else if constexpr (kCapPx == 18) data.set(kSharpMonoCap18, sizeof kSharpMonoCap18);
        else if constexpr (kCapPx == 13) data.set(kSharpMonoCap13, sizeof kSharpMonoCap13);
        else data.set(kSharpMono2, sizeof kSharpMono2);
        ok = font.loadFont(&data);
        if (ok) {
            font.yAdvance = (uint16_t)kCellH;
            font.maxAscent = (uint16_t)kCapPx;
            font.maxDescent = (uint16_t)(kCellH - kCapPx);
        }
    }
    return ok ? static_cast<const lgfx::IFont*>(&font) : static_cast<const lgfx::IFont*>(&lgfx::fonts::Font0);
}
}  // namespace ui
#endif  // UI_SHARP_TEXT

#endif  // SHARP_SCALE > 1

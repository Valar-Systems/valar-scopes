#pragma once

// THE SHARP LAYER: how the 240 px design is drawn on a bigger panel at the panel's own pixels, instead of being drawn
// at 240 and doubled (the big-screens plan, section 2; REG-SHARP-LAYER, 2026-12-08).
//
// One number does the work: S, the 240 design's scale on this panel -- 1 on the 1.28, 2 at 480 (the 2.1 and 2.8), 3
// at 720. A design length is Px(n) = n * S. The rules (below) decide text, strokes and touch from the panel's
// diameter in mm; on every panel built so far the "share of today's screen" term is the smaller one for text and
// strokes, so they come out at exactly S times today's -- which is what the code draws.
//
// THE 1.28 IS UNCHANGED BY CONSTRUCTION. Every helper here and in BandCanvas has an `if constexpr (ui::S == 1)`
// branch that is the call the code made before, with the same arguments; the rest is not compiled there, and the
// smooth font's data is not included at all. That is a claim the byte-identity proof (REG-SHARP-LAYER B2) tests on
// the built image; this comment is not the proof.
//
// The retired 412 and 466 px SKUs (s3-146, s3-175) divide to S = 1 and draw as they did.

#include "Layout.h"

namespace ui {

constexpr int S = (SCREEN_SIZE / 240) > 0 ? (SCREEN_SIZE / 240) : 1;

// A length on the 240 design, in this panel's pixels. Pxf for the float lengths (the darts). Every scaled number in a
// call site is written as Px(literal) / Pxf(literal), so tools/host-render/check_s1_values.py can rewrite the call
// back to its S == 1 form and compare it with the base, line for line.
constexpr int Px(int designPx) { return designPx * S; }
constexpr float Pxf(float designPx) { return designPx * (float)S; }

// ---- the rules (big-screens section 2), as numbers a test can hold -------------------------------------------------
// Text: the smaller of a 3.8 mm cap and today's share of the screen (7.3 px of cap per 240 px of diameter), floored
// at 2 px of stroke. Strokes: the smaller of 0.5 mm and 1 px per 240 px, with a 2-px floor on the big screens. Touch:
// a tap is the smaller of 7 mm and 28/240 of the diameter, a swipe the smaller of 10 mm and 40/240.
// pxPerMm is the panel's: SCREEN_SIZE / its active diameter in mm.
constexpr double CapPx(int screenPx, double pxPerMm)
{
    return (3.8 * pxPerMm) < (7.3 * screenPx / 240.0) ? (3.8 * pxPerMm) : (7.3 * screenPx / 240.0);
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

// A stroke on this panel: S px (the rule above gives exactly that on the 1.28, the 2.1, the 2.8 and the 4-inch).
constexpr int Stroke() { return S; }

}  // namespace ui

// ---- smooth text ----------------------------------------------------------------------------------------------------
// SharpMono (include/SharpMonoFont.h, generated): anti-aliased glyphs on cells of exactly 6S x 8S px, so textWidth is
// 6S per character and fontHeight 8S -- Font0's metrics times S, and the layout code's boxes scale with it.
// On only where a cell exists (S = 2, 3) and the build links the real LovyanGFX (a device, or the host render); the
// web renderer's recorder has no VLW fonts and keeps Font0.
#if defined(BLIPSCOPE_VARIANT_S3_21) && (!defined(BLIPSCOPE_WEB_RENDERER) || defined(BLIPSCOPE_HOST_RENDER))
#define UI_SHARP_TEXT 1
#else
#define UI_SHARP_TEXT 0
#endif

namespace ui {
constexpr bool kSharpText = UI_SHARP_TEXT && (S == 2 || S == 3);
}

#if UI_SHARP_TEXT
#include <LovyanGFX.hpp>
#include "SharpMonoFont.h"
namespace ui {
// The font, loaded once from flash. Its line metrics are pinned to the cell after loading -- yAdvance 8S, ascent 7S,
// descent S -- because the loader widens them to the tallest glyph, and the layout's line height is the cell's.
// Glyph ink may overhang the cell above and below, as any font's ascenders and descenders do.
// The first-call statics below are NOT synchronised: right while only the loop task draws text (true of every edition
// today). A second task that draws text needs a guard here first.
inline const lgfx::IFont* SharpFont()
{
    static lgfx::PointerWrapper data;
    static lgfx::VLWfont font;
    static bool tried = false, ok = false;
    if (!tried) {
        tried = true;
        if constexpr (S == 3) data.set(kSharpMono3, sizeof kSharpMono3);
        else data.set(kSharpMono2, sizeof kSharpMono2);
        ok = font.loadFont(&data);
        if (ok) {
            font.yAdvance = (uint16_t)(8 * S);
            font.maxAscent = (uint16_t)(7 * S);
            font.maxDescent = (uint16_t)S;
        }
    }
    return ok ? static_cast<const lgfx::IFont*>(&font) : static_cast<const lgfx::IFont*>(&lgfx::fonts::Font0);
}
}  // namespace ui
#endif

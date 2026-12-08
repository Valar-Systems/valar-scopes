#pragma once

// THE SHARP LAYER: how the 240 px design is drawn on a bigger panel at the panel's own pixels, instead of being drawn
// at 240 and doubled (the big-screens plan, section 2; REG-SHARP-LAYER, 2026-12-08).
//
// One number does the work: UI_SCALE, the 240 design's scale on this panel -- 1 on the 1.28, 2 at 480 (the 2.1 and
// 2.8), 3 at 720. It is a PREPROCESSOR number: the env sets it (-DUI_SCALE=2 on blipscope-pro-s3-21; the host render
// sets it per size), it is 1 when unset, and the static_assert below holds it to SCREEN_SIZE / 240, so a big panel
// that forgets it does not compile. The rules (below) decide text, strokes and touch from the panel's diameter in mm;
// on every panel built so far the "share of today's screen" term is the smaller one for text and strokes, so they
// come out at exactly UI_SCALE times today's -- which is what the code draws.
//
// THE 1.28 COMPILES TODAY'S SOURCE. At UI_SCALE 1 every macro below expands to the token the code had before the
// layer -- UI_PX(9) is 9, .UI_LINE( is .drawLine( -- and every other change is an `#if UI_SCALE > 1` whose #else is
// the old line, verbatim. So the compiler is handed today's code, not code an optimiser has to fold back into it.
// The first version relied on `if constexpr (S == 1)` branches inside new BandCanvas helpers, value for value the
// old calls, and the 1.28's image still moved by 400 B: new functions change inlining even when no value changes
// (REG-SHARP-LAYER Correction 16). tools/host-render/check_s1_values.py checks the token rewrite against the base;
// B2 checks the built image. This comment is not the proof.
//
// The retired 412 and 466 px SKUs (s3-146, s3-175) divide to 1 and draw as they did.

#include "Layout.h"

#ifndef UI_SCALE
#define UI_SCALE 1
#endif
static_assert(UI_SCALE == ((SCREEN_SIZE / 240) > 0 ? (SCREEN_SIZE / 240) : 1),
              "UI_SCALE must be this panel's SCREEN_SIZE / 240: set -DUI_SCALE in the env");

// A length on the 240 design, in this panel's pixels (UI_PXF for the float lengths: the darts), and the draw calls the
// layer changes. Above 1: the length times UI_SCALE, and BandCanvas's sharp members. At 1: today's tokens exactly.
// UI_PX(n) is then n with NO added parentheses, as the code had it, so its argument is a literal, a name, or a whole
// initializer -- never a sum inside a larger expression (check_s1_values.py reports one, since the base had brackets).
#if UI_SCALE > 1
#define UI_PX(n)  ((n) * UI_SCALE)
#define UI_PXF(n) ((n) * (float)UI_SCALE)
#define UI_LINE   strokeLine
#define UI_CIRCLE strokeCircle
#define UI_RECT   strokeRect
#define UI_DOT    dot
#define UI_TEXT   setTextRole
#else
#define UI_PX(n)  n
#define UI_PXF(n) n
#define UI_LINE   drawLine
#define UI_CIRCLE drawCircle
#define UI_RECT   drawRect
#define UI_DOT    fillCircle
#define UI_TEXT   setTextSize
#endif

namespace ui {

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

}  // namespace ui

// ---- above 1 only: the scale as a C++ constant, and smooth text. At UI_SCALE 1 none of this exists, so a ui::S left
// in the 1.28's code is a compile error rather than a constant an optimiser has to fold. ----------------------------
#if UI_SCALE > 1

namespace ui {
constexpr int S = UI_SCALE;
// A stroke on this panel: S px (the rule above gives exactly that on the 2.1, the 2.8 and the 4-inch).
constexpr int Stroke() { return S; }
}  // namespace ui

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
#endif  // UI_SHARP_TEXT

#endif  // UI_SCALE > 1

#pragma once

#include "LGFX.h"
#include "UiScale.h"

// Banded-rendering facade over a single band-height LGFX_Sprite.
//
// The radar/list/detail draw code is written in absolute 240x240 screen coordinates.
// To halve the framebuffer's RAM (a full 240x240x8-bit sprite is ~56 KB, which on the
// single-core ESP32-C3 leaves too little contiguous heap for a TLS handshake) we render
// the screen in horizontal bands using a sprite only one band tall, pushing each band
// to its screen rows. LovyanGFX has no drawing-origin offset of its own, so this thin
// wrapper forwards every draw call to the band sprite while shifting Y up by the band's
// top. Drawing that falls outside the band is clipped by the sprite automatically.
//
// Only the small set of primitives the draw code actually uses is exposed; colour and
// string arguments are forwarded as-is (templated) so LovyanGFX's own overload
// resolution is unchanged -- the wrapper only adjusts Y.
class BandCanvas {
public:
    BandCanvas(LGFX_Sprite& sprite, int offsetY) : s_(sprite), oy_(offsetY) {}

    // Escape hatches for the sites that blit another sprite onto the band (the photo card, and the weather layer).
    LGFX_Sprite& sprite() const { return s_; }
    int offsetY() const { return oy_; }

    // fills the whole band (no coordinates) -> forward unchanged
    template <typename T> void fillScreen(const T& color) { s_.fillScreen(color); }

    // coordinate-bearing primitives: shift Y by the band top
    template <typename T>
    int32_t drawString(const T& str, int32_t x, int32_t y) { return s_.drawString(str, x, y - oy_); }
    template <typename T>
    void drawLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, const T& color) { s_.drawLine(x0, y0 - oy_, x1, y1 - oy_, color); }
    template <typename T>
    void drawCircle(int32_t x, int32_t y, int32_t r, const T& color) { s_.drawCircle(x, y - oy_, r, color); }
    template <typename T>
    void fillCircle(int32_t x, int32_t y, int32_t r, const T& color) { s_.fillCircle(x, y - oy_, r, color); }
    template <typename T>
    void fillTriangle(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int32_t x2, int32_t y2, const T& color) {
        s_.fillTriangle(x0, y0 - oy_, x1, y1 - oy_, x2, y2 - oy_, color);
    }
    template <typename T>
    void fillRect(int32_t x, int32_t y, int32_t w, int32_t h, const T& color) { s_.fillRect(x, y - oy_, w, h, color); }
    template <typename T>
    void drawRect(int32_t x, int32_t y, int32_t w, int32_t h, const T& color) { s_.drawRect(x, y - oy_, w, h, color); }
    template <typename T>
    void fillRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, const T& color) { s_.fillRoundRect(x, y - oy_, w, h, r, color); }
    template <typename T>
    void drawRoundRect(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, const T& color) { s_.drawRoundRect(x, y - oy_, w, h, r, color); }
    template <typename T>
    void drawFastHLine(int32_t x, int32_t y, int32_t w, const T& color) { s_.drawFastHLine(x, y - oy_, w, color); }
    template <typename T>
    void drawFastVLine(int32_t x, int32_t y, int32_t h, const T& color) { s_.drawFastVLine(x, y - oy_, h, color); }
    // Gauge/dial arcs. Angles in degrees, 0 = 3 o'clock, growing clockwise (LovyanGFX convention).
    template <typename T>
    void fillArc(int32_t x, int32_t y, int32_t r0, int32_t r1, float a0, float a1, const T& color) { s_.fillArc(x, y - oy_, r0, r1, a0, a1, color); }
    template <typename T>
    void drawArc(int32_t x, int32_t y, int32_t r0, int32_t r1, float a0, float a1, const T& color) { s_.drawArc(x, y - oy_, r0, r1, a0, a1, color); }

    // text/state setters and queries: no coordinates -> forward unchanged
    template <typename T> void setTextColor(const T& color) { s_.setTextColor(color); }
    // Today's text: Font0 at a size. Where the sharp layer has its own font, Font0 is selected again here, so a screen
    // the layer has not converted yet draws exactly as it did (the font is sprite state, and a converted screen sets
    // SharpMono).
    void setTextSize(float size)
    {
        if constexpr (ui::kSharpText) s_.setFont(&lgfx::fonts::Font0);
        s_.setTextSize(size);
    }

    // ---- the sharp layer (include/UiScale.h). On the 1.28 (S == 1) each is the call it replaces, argument for
    // argument; the big-screen branch is not compiled there. ----

    // Text by its size on the 240 design (1 = today's setTextSize(1)). On a big screen: SharpMono, whose cells are
    // Font0's times S, so widths and heights measured after this scale with the layout.
    void setTextRole(int designSize)
    {
        if constexpr (ui::S == 1) {
            s_.setTextSize((float)designSize);
        }
#if UI_SHARP_TEXT   // SharpFont() exists only here: a discarded constexpr branch still has to name it
        else if constexpr (ui::kSharpText) {
            if (designSize == 1) {
                s_.setFont(ui::SharpFont());
                s_.setTextSize(1.0f);
            } else {   // no SharpMono cell at this size yet: today's font, scaled
                s_.setFont(&lgfx::fonts::Font0);
                s_.setTextSize((float)(designSize * ui::S));
            }
        }
#endif
        else {
            s_.setTextSize((float)(designSize * ui::S));
        }
    }
    // A line of the layout's stroke: 1 px on the 1.28, S px anti-aliased on a big screen.
    template <typename T>
    void strokeLine(int32_t x0, int32_t y0, int32_t x1, int32_t y1, const T& color)
    {
        if constexpr (ui::S == 1) s_.drawLine(x0, y0 - oy_, x1, y1 - oy_, color);
        else s_.drawWideLine(x0, y0 - oy_, x1, y1 - oy_, ui::S * 0.5f, color);
    }
    // A circle outline of radius r (in this panel's px) and the layout's stroke, centred on r. Its outer edge is
    // r + S/2, so a ring of radius SCREEN_SIZE/2 - 1 (the radar's outer ring) reaches one pixel past the panel's left
    // and top edges at 480 and 720; the sprite clips it.
    template <typename T>
    void strokeCircle(int32_t x, int32_t y, int32_t r, const T& color)
    {
        if constexpr (ui::S == 1) s_.drawCircle(x, y - oy_, r, color);
        else s_.fillArc(x, y - oy_, r + ui::S / 2, r - (ui::S - 1) / 2, 0.0f, 360.0f, color);
    }
    // A rectangle outline of the layout's stroke, drawn inward from (x, y, w, h).
    template <typename T>
    void strokeRect(int32_t x, int32_t y, int32_t w, int32_t h, const T& color)
    {
        if constexpr (ui::S == 1) {
            s_.drawRect(x, y - oy_, w, h, color);
        } else {
            for (int i = 0; i < ui::S; ++i) s_.drawRect(x + i, y - oy_ + i, w - 2 * i, h - 2 * i, color);
        }
    }
    // A filled dot of radius r (in this panel's px): anti-aliased on a big screen.
    template <typename T>
    void dot(int32_t x, int32_t y, int32_t r, const T& color)
    {
        if constexpr (ui::S == 1) s_.fillCircle(x, y - oy_, r, color);
        else s_.fillSmoothCircle(x, y - oy_, r, color);
    }
    template <typename T> int32_t textWidth(const T& str) { return s_.textWidth(str); }
    int32_t fontHeight() { return s_.fontHeight(); }

private:
    LGFX_Sprite& s_;
    int oy_;
};

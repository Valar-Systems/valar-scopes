#pragma once

#include <Arduino.h>
#include "LGFX.h"       // LGFX + LGFX_Sprite
#include "Layout.h"     // SCREEN_SIZE, SCREEN_SIZE_DIV_2
#include "Board.h"      // board::DisplayFlush
#include "OtaUpdater.h" // FW_VERSION
#include "BuildIdentity.h" // BuildIdentity::PRODUCT_WORDMARK

// The Valar Systems boot identity -- the FIRST thing this device ever draws, and the
// frame every other boot message renders inside.
//
// IT IS A FRAME, NOT A SCREEN. The wordmark is painted once, ~150 ms after reset, and
// then STAYS PUT for the whole of boot: the status line beneath it changes ("Connecting
// to WiFi...", then the host/IP) while the wordmark itself never moves or disappears.
// That is why the layout below is computed from a fixed block rather than per-call --
// if the wordmark shifted when a status line appeared it would visibly jump, which is
// exactly what a brand mark must not do. Verified on hardware: drawn as a separate
// screen it flashed past in a fraction of a second and the two WiFi screens that
// followed carried all the dwell time, so the wordmark now owns that time instead.
//
// Because it persists, there is no minimum-display timer. Nothing paints over it until
// the app's first real frame, so it cannot be a flash, and boot spends no artificial
// time on it.
//
// WHY IT SITS WHERE IT DOES IN setup(): the panel is usable within ~100 ms of reset
// (BoardPreInit + tft.init), but the old ordering blocked on `while (!Serial && ...)`
// for up to 3 s BEFORE touching the display -- and on a wall wart there is no USB CDC
// host, so that wait always ran in full and the screen stayed dark for its duration.
// Painting the wordmark ahead of that wait costs nothing and buys back the window.
//
// It is deliberately a WORDMARK, not a logo: at 240 px round, inside an inscribed
// square of only ~170 px, letterforms read and glyph-art does not.
//
// COST: no allocation of any kind. It draws with the built-in GLCD font through the
// same path every other boot screen uses (BootScreen.h), so it adds no heap and no
// sprite -- which matters because the C3-class contiguous-heap budget is what the TLS
// handshake later competes for. See CLAUDE.md "three hard constraints".
//
// NOT A CREDITS SCREEN: data-source attribution (adsb.lol ODbL, Mictronics ODC-By,
// OurAirports, photo credits) lives on the config page and /credits. Nothing
// third-party belongs here, and there is no slot for it by design.

namespace splash {

// THE WORDMARK IS THE PRODUCT NAME NOW, with "VALAR SYSTEMS" as the maker's mark
// beneath it. The customer bought a Blipscope, not a Valar Systems, and the name
// they say to a friend should be the one the device says back.
//
// The scale is COMPUTED, not tabled, because the edition names differ in length by
// nearly a third: BLIPSCOPE is 9 glyphs, CLAUDESCOPE is 11. At the built-in 6x8
// GLCD font, scale 3 makes those 162 px and 198 px -- the first fits the ~170 px
// inscribed square of a 240 px round panel and the second runs off the curve. A
// hardcoded scale would therefore be correct for the edition it was chosen on and
// silently wrong for the next one, which is precisely the class of bug a round
// panel hides until someone flashes that SKU and looks at it.
constexpr int GLYPH_W = 6;
constexpr int GLYPH_H = 8;

// 70% of the panel: inside the inscribed square (~71%) of a round display, and
// harmless on a square one.
constexpr int MAX_WORDMARK_W = (SCREEN_SIZE * 7) / 10;

// sizeof-1 rather than strlen so the whole thing stays compile-time.
constexpr int PRODUCT_LEN = (int)(sizeof(BuildIdentity::PRODUCT_WORDMARK) - 1);

// Largest scale that still fits. Recursive so it is constexpr on every toolchain.
constexpr int FitScale(int len, int start)
{
    return (start > 1 && len * GLYPH_W * start > MAX_WORDMARK_W)
             ? FitScale(len, start - 1)
             : start;
}

constexpr int PRODUCT_SCALE = FitScale(PRODUCT_LEN, (SCREEN_SIZE >= 320) ? 4 : 3);
constexpr int STATUS_SCALE  = (SCREEN_SIZE >= 320) ? 2 : 1;

// FitScale bottoms out at 1, so this fires only when a name cannot fit even at the
// smallest legible size. That is a naming decision, not a layout one, and it should
// stop a build rather than reach a round panel and run off the curve where nobody
// sees it until that SKU is flashed and looked at.
static_assert(PRODUCT_LEN * GLYPH_W * PRODUCT_SCALE <= MAX_WORDMARK_W,
              "product wordmark does not fit this panel even at scale 1 -- shorten it");
constexpr int MAKER_SCALE   = STATUS_SCALE;   // the maker's mark rides with the small text

constexpr int PRODUCT_H   = GLYPH_H * PRODUCT_SCALE;
constexpr int MAKER_H     = GLYPH_H * MAKER_SCALE;
constexpr int STATUS_H    = GLYPH_H * STATUS_SCALE;
constexpr int GAP_MAKER   = 4;   // product -> maker's mark: tight, they are one lockup
constexpr int GAP_VERSION = 6;   // maker's mark -> version
constexpr int GAP_STATUS  = 14;  // version -> status block
constexpr int GAP_LINE    = 6;   // between status lines

} // namespace splash

// Draw the wordmark, the firmware version, and up to three status lines beneath it.
//
// Call with no status for the very first paint, then re-call with status text as boot
// progresses -- the wordmark lands in the same place every time, so only the lines
// underneath appear to change.
// Composed off-screen and landed in one blit wherever a full framebuffer exists, for the
// same reason DrawCenteredScreen is (see BootScreen.h): drawing direct means fillScreen()
// clears to black and the glyphs arrive a beat later, so every repaint is a black flash.
//
// This used to be SPD2010-only, on the reasoning that everywhere else the splash is drawn
// once and a single flash is invisible. That reasoning was exactly as true of
// DrawCenteredScreen -- right up until it was put on a once-per-second countdown, where it
// became a strobe that read as a fault and cost a real acceptance run. The splash is
// explicitly documented above as re-callable as boot progresses, so it is one call site
// away from the same failure. Fixed here rather than rediscovered there.
inline void DrawSplash([[maybe_unused]] LGFX& tft, [[maybe_unused]] LGFX_Sprite& fb,
                       const char* s0 = nullptr, const char* s1 = nullptr, const char* s2 = nullptr)
{
    using namespace splash;

    const int lines = (s0 ? 1 : 0) + (s1 ? 1 : 0) + (s2 ? 1 : 0);

    // Centre the WHOLE block (wordmark + version + any status lines) on the screen, so
    // the composition stays balanced whether or not a status line is present.
    int blockH = PRODUCT_H + GAP_MAKER + MAKER_H + GAP_VERSION + STATUS_H;
    if (lines > 0)
        blockH += GAP_STATUS + lines * STATUS_H + (lines - 1) * GAP_LINE;

    const int yTop = SCREEN_SIZE_DIV_2 - blockH / 2;

    auto paint = [&](auto& g) {
        int y = yTop;

        g.fillScreen(lgfx::color888(0, 0, 0));

        // Product name, full brightness. drawCenterString takes the TOP of the text.
        g.setTextColor(lgfx::color888(255, 255, 255));
        g.setTextSize(PRODUCT_SCALE);
        g.drawCenterString(BuildIdentity::PRODUCT_WORDMARK, SCREEN_SIZE_DIV_2, y);
        y += PRODUCT_H + GAP_MAKER;

        // Maker's mark: present, subordinate, and clearly a different tier -- dimmer
        // than the product name and brighter than the version, so the three lines
        // read as a hierarchy rather than as three labels of equal weight.
        g.setTextColor(lgfx::color888(170, 170, 170));
        g.setTextSize(MAKER_SCALE);
        g.drawCenterString("VALAR SYSTEMS", SCREEN_SIZE_DIV_2, y);
        y += MAKER_H + GAP_VERSION;

        // Version, dimmer -- present for support, subordinate to the brand. Single source of
        // truth: the same FW_VERSION int the OTA gate compares against, so what the screen
        // says can never drift from what the updater believes.
        char version[8];
        snprintf(version, sizeof(version), "v%d", FW_VERSION);
        g.setTextSize(STATUS_SCALE);
        g.setTextColor(lgfx::color888(110, 110, 110));
        g.drawCenterString(version, SCREEN_SIZE_DIV_2, y);
        y += STATUS_H;

        // Status lines, in the same green the boot screens have always used.
        if (lines > 0) {
            y += GAP_STATUS;
            g.setTextColor(lgfx::color888(0, 255, 0));
            for (const char* s : { s0, s1, s2 }) {
                if (!s) continue;
                g.drawCenterString(s, SCREEN_SIZE_DIV_2, y);
                y += STATUS_H + GAP_LINE;
            }
        }

    };

    // The buffer check is not paranoia. Composing means a sprite that failed to allocate
    // produces NOTHING -- paint into an unallocated sprite, push nothing, black screen --
    // where the old direct path would still have drawn the wordmark. A black screen on a
    // healthy board is the single most expensive symptom this product has (see
    // INCOMING-INSPECTION.md section 0), and the splash is the one thing that says "the
    // SoC is alive" before anything else runs. So if the framebuffer is not there, say so
    // on the panel directly rather than silently saying nothing.
    if constexpr (!variant::BANDED_RENDER) {
        if (fb.getBuffer() != nullptr) {
            board::BeginFrame(tft, fb);
            paint(fb);
            board::Present(tft, fb, 0);   // REG-F5 S1: pushSprite everywhere but the 4-inch, which shows it 3x
        } else {
            paint(tft);
        }
    } else {
        paint(tft);   // banded board: the backbuffer is a half-height band, not a frame
    }

    // Leave the text state as every other boot screen expects it -- on BOTH surfaces.
    // This used to be a single call on whichever object was being drawn to, which was
    // also the object every other boot screen used. That is no longer true: composing
    // means the scale is left on the sprite while some callers still draw to the panel,
    // so restoring only one of them would leak PRODUCT_SCALE into the next screen.
    tft.setTextSize(1);
    fb.setTextSize(1);
    board::DisplayFlush(tft); // RGB panels: make it visible (no-op on SPI SKUs)
}

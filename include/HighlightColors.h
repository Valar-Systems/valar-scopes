#pragma once
// The color of "Color these aircraft": ONE color, teal. hl-color stores an index into TABLE, so "" and "0" are the
// only values it accepts now.
//
// NOT CHOSEN BY HAND. test/host/test_highlight_colors.cpp runs a rule fixed before its first run (REG_HIGHLIGHT
// 2026-12-17T20:25:14Z) over a pool of 14 candidates and gets four, each at least delta-E 25 (CIE76, on the RGB565 the
// panel holds) from every color the radar already gives a meaning to, and from each other. The owner looked at the four
// on the glass (22 Dec) and kept teal: "On the glass, red reads pink like the FAST/HIGH/NEAR tags, gold reads orange
// like military, and blue is too dark to read." The choice is off the settings page by his word ("Take the color
// choice off the settings page for now. It can come back later with colors that pass the same test on the glass."),
// and hl-color is kept for that later set. The test requires this table to be exactly his pick from the rule's four.
//
// Changing a value here fails that test. Adding a color to the radar means adding it to the test's TAKEN list, which is
// a transcription and cannot see one added later.
#include <stdint.h>

namespace hlcolor {

struct Rgb {
    uint8_t r, g, b;
};

constexpr int COUNT = 1;
constexpr Rgb TABLE[COUNT] = {
    {40, 200, 140},  // C8, teal: his pick on the glass (22 Dec)
};

// ColorIndexOf -- the ONE rule for an hl-color text, stored or posted (fe 20:29:20Z, default 2): "" means index 0;
// exactly one digit 0..COUNT-1 is that index; anything else is refused, never coerced. The load then colors nothing
// (and says so on serial); the save answers NOT SAVED.
inline bool ColorIndexOf(const char* s, uint8_t& out) {
    if (s == nullptr || s[0] == '\0') {
        out = 0;
        return true;
    }
    if (s[1] != '\0' || s[0] < '0' || s[0] >= '0' + COUNT) return false;
    out = (uint8_t)(s[0] - '0');
    return true;
}

}  // namespace hlcolor

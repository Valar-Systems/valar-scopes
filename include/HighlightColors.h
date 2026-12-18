#pragma once
// The colors an owner can choose for "Color these aircraft". hl-color stores an index into TABLE.
//
// PROVISIONAL, AND NOT CHOSEN BY HAND. test/host/test_highlight_colors.cpp runs a rule fixed before its first run
// (REG_HIGHLIGHT 2026-12-17T20:25:14Z) over a pool of 14 candidates and requires this table to be exactly its choice,
// in order: each entry at least delta-E 25 (CIE76, on the RGB565 the panel holds) from every color the radar already
// gives a meaning to, and from each other. The owner picks from a bench frame before merge; nothing merges on these.
//
// Changing a value here without changing the rule fails that test. Adding a color to the radar means adding it to the
// test's TAKEN list, which is a transcription and cannot see one added later.
#include <stdint.h>

namespace hlcolor {

struct Rgb {
    uint8_t r, g, b;
};

constexpr int COUNT = 4;
constexpr Rgb TABLE[COUNT] = {
    {230, 30, 110},  // C2, the red family's pick
    {90, 60, 255},   // C6, blue
    {40, 200, 140},  // C8, teal
    {190, 120, 60},  // C12, gold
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

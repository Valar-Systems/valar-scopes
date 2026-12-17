#pragma once
// STUB (red-first commit 1 of 2): four black entries, which test/host/test_highlight_colors.cpp must refuse.
#include <stdint.h>

namespace hlcolor {

struct Rgb {
    uint8_t r, g, b;
};

constexpr int COUNT = 4;
constexpr Rgb TABLE[COUNT] = {
    {0, 0, 0},
    {0, 0, 0},
    {0, 0, 0},
    {0, 0, 0},
};

}  // namespace hlcolor

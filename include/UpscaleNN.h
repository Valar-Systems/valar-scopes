#pragma once
// REG-U (U2): the 4-inch's present stage, as a pure function, so it is graded on the host
// (test/host/test_upscale_nn.cpp) before any board. Nearest neighbour, integer factor k: each source pixel becomes a
// k x k block. `swapBytes` converts LovyanGFX's 16-bit sprite order (swap565, high byte first in memory) to the DSI
// framebuffer's order (Panel_DSI::setColorDepth answers rgb565_nonswapped). No Arduino, LovyanGFX or ESP-IDF here.
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace upscale {

inline uint16_t Swap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

// src: `rows` rows of `w` pixels, row stride w. dst: the whole destination, row stride dstStride pixels. Source row
// sy lands on destination rows (y0 + sy) * k ... (y0 + sy) * k + k - 1, columns 0 ... w * k - 1.
inline void NearestRows(const uint16_t* src, int w, int y0, int rows, int k, bool swapBytes, uint16_t* dst,
                        int dstStride)
{
    for (int sy = 0; sy < rows; ++sy) {
        const uint16_t* s = src + (size_t)sy * w;
        uint16_t* first = dst + (size_t)(y0 + sy) * k * dstStride;
        uint16_t* d = first;
        for (int sx = 0; sx < w; ++sx) {
            const uint16_t v = swapBytes ? Swap16(s[sx]) : s[sx];
            for (int i = 0; i < k; ++i) *d++ = v;
        }
        for (int r = 1; r < k; ++r)
            memcpy(first + (size_t)r * dstStride, first, (size_t)w * k * sizeof(uint16_t));
    }
}

}  // namespace upscale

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

// REG-U ADDENDUM 1: the self-check's sample positions, from a fixed LCG (x, then y), over a W x H destination region.
// SamplePos(i) is the i-th position, so a host test can plant a fault exactly where the check looks.
inline void SamplePos(int i, int W, int H, uint32_t seed, int& x, int& y)
{
    uint32_t s = seed;
    for (int j = 0; j <= i; ++j) {
        s = s * 1664525u + 1013904223u;
        x = (int)((s >> 8) % (uint32_t)W);
        s = s * 1664525u + 1013904223u;
        y = (int)((s >> 8) % (uint32_t)H);
    }
}

// How many of n sampled destination pixels differ from their source pixel (x/k, y/k), swapped if asked. The source is
// rows x w; the region checked is (w*k) x (rows*k) at the destination's top. Catches systematic faults (swap, shift,
// stride, scale); an isolated wrong pixel only if a sample lands on it (about n / (w*k * rows*k)).
inline int SelfCheck(const uint16_t* src, int w, int rows, int k, bool swapBytes, const uint16_t* dst, int dstStride,
                     int n, uint32_t seed = 12345u)
{
    const int W = w * k, H = rows * k;
    uint32_t s = seed;
    int bad = 0;
    for (int i = 0; i < n; ++i) {
        s = s * 1664525u + 1013904223u;
        const int x = (int)((s >> 8) % (uint32_t)W);
        s = s * 1664525u + 1013904223u;
        const int y = (int)((s >> 8) % (uint32_t)H);
        uint16_t want = src[(size_t)(y / k) * w + (size_t)(x / k)];
        if (swapBytes) want = Swap16(want);
        if (dst[(size_t)y * dstStride + x] != want) ++bad;
    }
    return bad;
}

}  // namespace upscale

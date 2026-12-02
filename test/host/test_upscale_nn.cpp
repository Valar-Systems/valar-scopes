// REG-U P-U1: the present stage's 3x nearest-neighbour expansion (include/UpscaleNN.h), graded on the host before any
// board. Every 720-pixel (x, y) must equal the 240-pixel (x/3, y/3), byte-swapped: 518,400 of 518,400. The comparator
// is shown able to fail (a one-pixel shift), so a pass means something.
#include "UpscaleNN.h"
#include <stdio.h>
#include <vector>

static int fails = 0;
static void check(bool ok, const char* what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

// A pattern whose two bytes differ for most pixels, so a missing or doubled swap shows.
static uint16_t Pattern(int x, int y) { return (uint16_t)((unsigned)x * 2654435761u ^ (unsigned)y * 40503u ^ ((unsigned)x << 8) ^ (unsigned)y); }

// The independent rule: dst(x, y) == src(x / k, y / k), swapped if asked. Returns how many pixels break it.
static long Mismatches(const std::vector<uint16_t>& dst, const std::vector<uint16_t>& src, int w, int k, bool swap)
{
    long bad = 0;
    const int W = w * k;
    for (int y = 0; y < W; ++y)
        for (int x = 0; x < W; ++x) {
            uint16_t v = src[(size_t)(y / k) * w + (size_t)(x / k)];
            if (swap) v = (uint16_t)((v >> 8) | (v << 8));
            if (dst[(size_t)y * W + x] != v) ++bad;
        }
    return bad;
}

int main()
{
    const int w = 240, k = 3, W = w * k;
    std::vector<uint16_t> src((size_t)w * w), dst((size_t)W * W, 0xDEAD);
    for (int y = 0; y < w; ++y)
        for (int x = 0; x < w; ++x) src[(size_t)y * w + x] = Pattern(x, y);

    upscale::NearestRows(src.data(), w, 0, w, k, true, dst.data(), W);
    const long bad = Mismatches(dst, src, w, k, true);
    printf("P-U1: %ld of %d destination pixels differ from src(x/3, y/3), byte-swapped\n", bad, W * W);
    check(bad == 0, "the 240 -> 720 x3 expansion is exact (518,400 of 518,400)");

    // In bands, as main.cpp pushes them: two 120-row bands give the same frame as one 240-row pass.
    std::vector<uint16_t> dst2((size_t)W * W, 0xBEEF);
    upscale::NearestRows(src.data(), w, 0, 120, k, true, dst2.data(), W);
    upscale::NearestRows(src.data() + (size_t)120 * w, w, 120, 120, k, true, dst2.data(), W);
    check(dst2 == dst, "two 120-row bands equal one 240-row pass");

    std::vector<uint16_t> dst3((size_t)W * W, 0);
    upscale::NearestRows(src.data(), w, 0, w, k, false, dst3.data(), W);
    check(Mismatches(dst3, src, w, k, false) == 0, "unswapped mode is exact too");
    check(dst3 != dst, "CONTROL: the swap changes the bytes (the pattern's two bytes differ)");

    // CONTROL, red first: a one-pixel shift to the right must be seen by the comparator.
    std::vector<uint16_t> planted = dst;
    for (int y = 0; y < W; ++y)
        for (int x = W - 1; x > 0; --x) planted[(size_t)y * W + x] = planted[(size_t)y * W + x - 1];
    check(Mismatches(planted, src, w, k, true) > 0, "CONTROL: a one-pixel shift is caught");

    if (fails) printf("UPSCALE: %d check(s) failed\n", fails);
    else printf("UPSCALE: all checks passed\n");
    return fails ? 1 : 0;
}

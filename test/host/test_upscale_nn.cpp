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

    // REG-U ADDENDUM 1: the on-device self-check (4096 samples, seed 12345), red first.
    const int n = 4096;
    const int clean = upscale::SelfCheck(src.data(), w, w, k, true, dst.data(), W, n);
    printf("SELFCHECK: clean: bad=%d of %d\n", clean, n);
    check(clean == 0, "self-check: the clean expansion reads bad=0");
    int fx = 0, fy = 0;
    upscale::SamplePos(0, W, W, 12345u, fx, fy);
    std::vector<uint16_t> one = dst;
    one[(size_t)fy * W + fx] ^= 0x0001;   // one wrong pixel, exactly where the first sample looks
    const int b1 = upscale::SelfCheck(src.data(), w, w, k, true, one.data(), W, n);
    printf("SELFCHECK: one planted pixel at the first sample (%d, %d): bad=%d\n", fx, fy, b1);
    check(b1 >= 1, "self-check RED FIRST: a wrong pixel at a sampled position reads bad>=1");
    const int b2 = upscale::SelfCheck(src.data(), w, w, k, true, dst3.data(), W, n);   // dst3 = the unswapped copy
    printf("SELFCHECK: no swap: bad=%d of %d\n", b2, n);
    check(b2 > n / 2, "self-check RED FIRST: a missing swap reads bad>n/2");
    const int b3 = upscale::SelfCheck(src.data(), w, w, k, true, planted.data(), W, n);
    printf("SELFCHECK: one-pixel shift: bad=%d of %d\n", b3, n);
    check(b3 > 0, "self-check RED FIRST: a one-pixel shift reads bad>0");

    // REG-S3-21-2X C6: the 2.1's 2x (240 -> 480), as its board::Present calls it. Every 480-pixel (x, y) must equal
    // the 240-pixel (x/2, y/2), byte-swapped: 230,400 of 230,400.
    {
        const int k2 = 2, W2 = w * k2;
        std::vector<uint16_t> d2((size_t)W2 * W2, 0xDEAD);
#if defined(UPSCALE_SABOTAGE_K2_NOSWAP)
        upscale::NearestRows(src.data(), w, 0, w, k2, false, d2.data(), W2);   // SABOTAGE: the swap a wrong Present drops
#else
        upscale::NearestRows(src.data(), w, 0, w, k2, true, d2.data(), W2);
#endif
        const long bad2 = Mismatches(d2, src, w, k2, true);
        printf("P-K2: %ld of %d destination pixels differ from src(x/2, y/2), byte-swapped\n", bad2, W2 * W2);
        check(bad2 == 0, "the 240 -> 480 x2 expansion is exact (230,400 of 230,400)");
        const int c2 = upscale::SelfCheck(src.data(), w, w, k2, true, d2.data(), W2, n);
        printf("SELFCHECK k=2: clean: bad=%d of %d\n", c2, n);
        check(c2 == 0, "self-check at x2: the clean expansion reads bad=0");
        std::vector<uint16_t> p2 = d2;   // CONTROL, red first: a one-pixel shift of the x2 frame must be seen
        for (int y = 0; y < W2; ++y)
            for (int x = W2 - 1; x > 0; --x) p2[(size_t)y * W2 + x] = p2[(size_t)y * W2 + x - 1];
        check(Mismatches(p2, src, w, k2, true) > 0, "CONTROL: a one-pixel shift at x2 is caught");
    }

    if (fails) printf("UPSCALE: %d check(s) failed\n", fails);
    else printf("UPSCALE: all checks passed\n");
    return fails ? 1 : 0;
}

#pragma once
// The radar map's 240 picture, scaled up smoothly for a bigger screen (REG-UPSCALE). The map is composed at 240 exactly as on the
// 1.28, then scaled once when it is rebuilt, never per frame. Graded on the host against a double-precision reference
// (test/host/test_upscale_smooth.cpp). No Arduino, LovyanGFX or ESP-IDF here. include/UpscaleNN.h is the other scaler: nearest
// neighbour, the 4-inch's whole-frame present stage.
//
// THE RULE. Bilinear, pixel centres aligned: destination (X, Y) samples the source at ((X + 0.5) / S - 0.5, (Y + 0.5) / S - 0.5),
// clamped at the edges. Every RGB565 channel is interpolated at its own depth and rounded half up.
//
// THE INTEGER FORM, exact, no floats. On each axis the sample lies between two source pixels with weights
//   S = 2:  X even 1, 3    X odd 3, 1                         (quarters; sixteenths in two dimensions)
//   S = 3:  X % 3 == 0: 1, 2    == 1: 0, 3    == 2: 2, 1      (thirds; ninths in two dimensions)
// The three channels travel in one 32-bit word, spread far enough apart that no weighted sum carries into its neighbour: blue in bits
// 0-10, red in 11-20, green in 21-31. The static_asserts below hold every field to its largest sum, the rounding included.
#include <stddef.h>
#include <stdint.h>

namespace upscale {

constexpr int kSmoothMaxSource = 240;   // the composite's side; the working row below is this wide

constexpr int kBlueAt = 0, kRedAt = 11, kGreenAt = 21;   // where each channel's field starts; green's ends at bit 32
static_assert(kBlueAt == 0 && kRedAt == 11 && kGreenAt == 5 + 16, "v | v << 16 does not put each channel of RGB565 at its field");
constexpr uint32_t kChannels = (31u << kBlueAt) | (31u << kRedAt) | (63u << kGreenAt);   // 0x07E0F81F
constexpr uint32_t kHalves2 = (8u << kBlueAt) | (8u << kRedAt) | (8u << kGreenAt);       // half of 16 in every field
// A field holds its channel's largest sum: every one of the weights on the channel's top value, plus the half that rounds.
constexpr bool FieldHolds(uint32_t top, uint32_t weights, int bits) { return top * weights + weights / 2 < (1u << bits); }
static_assert(FieldHolds(31, 16, kRedAt - kBlueAt) && FieldHolds(31, 16, kGreenAt - kRedAt) && FieldHolds(63, 16, 32 - kGreenAt),
              "a channel's sum at S = 2 carries into its neighbour");
static_assert(FieldHolds(31, 9, kRedAt - kBlueAt) && FieldHolds(31, 9, kGreenAt - kRedAt) && FieldHolds(63, 9, 32 - kGreenAt),
              "a channel's sum at S = 3 carries into its neighbour");

inline uint32_t Spread565(uint16_t v) { return ((uint32_t)v | ((uint32_t)v << 16)) & kChannels; }

// The weighted sum of a pixel's spread channels, over 16 (S = 2) or 9 (S = 3), each channel rounded half up, as one RGB565 pixel.
template <int S> uint16_t Round565(uint32_t sum);
template <> inline uint16_t Round565<2>(uint32_t sum)
{
    const uint32_t m = ((sum + kHalves2) >> 4) & kChannels;   // all three channels divided at once
    return (uint16_t)(m | (m >> 16));
}
template <> inline uint16_t Round565<3>(uint32_t sum)
{
    const uint32_t b = ((sum & ((1u << kRedAt) - 1u)) + 4u) / 9u;
    const uint32_t r = (((sum >> kRedAt) & ((1u << (kGreenAt - kRedAt)) - 1u)) + 4u) / 9u;
    const uint32_t g = ((sum >> kGreenAt) + 4u) / 9u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

// Where destination coordinate X falls: the first source pixel (which may be -1; the caller clamps) and the second one's weight, of
// 2 S for S = 2 and of S for S = 3.
template <int S> void SmoothTap(int X, int& first, uint32_t& w1);
template <> inline void SmoothTap<2>(int X, int& first, uint32_t& w1) { first = (X + 1) / 2 - 1; w1 = (X & 1) ? 1u : 3u; }
template <> inline void SmoothTap<3>(int X, int& first, uint32_t& w1) { first = (X + 2) / 3 - 1; w1 = (uint32_t)((X + 2) % 3); }

template <int S>
inline void SmoothSquareS(const uint16_t* src, int n, uint16_t* dst, bool swapped)
{
    const uint32_t whole = S == 2 ? 4u : 3u;
    const int N = n * S;
    uint32_t col[kSmoothMaxSource];   // this destination row's source columns, the two rows already weighed together
    for (int Y = 0; Y < N; ++Y) {
        int y0;
        uint32_t w1;
        SmoothTap<S>(Y, y0, w1);
        const uint16_t* a = src + (size_t)(y0 < 0 ? 0 : y0) * n;
        const uint16_t* b = src + (size_t)(y0 + 1 >= n ? n - 1 : y0 + 1) * n;
        const uint32_t w0 = whole - w1;
        for (int x = 0; x < n; ++x) {
            const uint16_t p = swapped ? (uint16_t)((a[x] >> 8) | (a[x] << 8)) : a[x];
            const uint16_t q = swapped ? (uint16_t)((b[x] >> 8) | (b[x] << 8)) : b[x];
            col[x] = Spread565(p) * w0 + Spread565(q) * w1;
        }
        uint16_t* d = dst + (size_t)Y * N;
        for (int X = 0; X < N; ++X) {
            int x0;
            uint32_t v1;
            SmoothTap<S>(X, x0, v1);
            const uint32_t l = col[x0 < 0 ? 0 : x0], r = col[x0 + 1 >= n ? n - 1 : x0 + 1];
            const uint16_t v = Round565<S>(l * (whole - v1) + r * v1);
            d[X] = swapped ? (uint16_t)((v >> 8) | (v << 8)) : v;
        }
    }
}

// src: n x n pixels, n at most kSmoothMaxSource. dst: n S x n S pixels, S = 2 or 3. swapped: both are in the canvas's byte order
// (high byte first). False, and nothing written, for any other n or S.
inline bool SmoothSquare(const uint16_t* src, int n, int S, uint16_t* dst, bool swapped = true)
{
    if (src == nullptr || dst == nullptr || n < 1 || n > kSmoothMaxSource) return false;
    if (S == 2) SmoothSquareS<2>(src, n, dst, swapped);
    else if (S == 3) SmoothSquareS<3>(src, n, dst, swapped);
    else return false;
    return true;
}

}  // namespace upscale

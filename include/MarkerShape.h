#pragma once
// The aircraft marker with its 1 px black edge, KEPT as a finished shape (REG_BLACK_EDGE, map client, 2026-12-10).
//
// While the weather layer is on, every marker has a black edge: 8 black copies of the marker, one per 1 px offset, then
// the marker (src/AircraftManager.cpp, the marker block). Together the 8 copies are the marker grown by one pixel, so the
// finished picture is the same short runs every frame until the aircraft turns. This keeps those runs and paints them.
// A frame that only paints works out no angle and fills no triangle. PR #787 drew the edge once too, but worked it out
// again for every aircraft in every frame, and the board was SLOWER; that is why this one keeps it.
//
// THE PICTURE IS THE SAME, PIXEL FOR PIXEL, or the shape is not kept and the caller draws the 8 copies as before:
//   - a corner within kWholePx of a whole pixel: rounding could put it on either side, depending on where the aircraft is;
//   - a dart less than kMinPos px from the left or top: a conversion to int rounds the other way below zero;
//   - more than kMaxRuns runs, no table, or a full set whose shapes were all drawn in this frame.
// test/host/test_marker_shape.cpp holds it to the marker function's own text, cut from AircraftManager.cpp when it runs.
//
// Pure C++11: no Arduino, no LovyanGFX, no allocation. The caller owns the table and the 32 x 32 scratch picture, and
// draws the marker into that picture with the graphics library itself, so no copy of the library's code lives here.
#include <cmath>
#include <stdint.h>

namespace markershape {

// The marker's kinds, as DrawAircraftTriangle tells them apart by the emitter category, and the dot.
enum Kind : uint8_t { kLight = 0, kGlider, kHeavy, kRotor, kBalloon, kDot };

inline Kind KindOf(int category, bool triangles)
{
    if (!triangles) return kDot;
    if (category == 8) return kRotor;
    if (category == 10) return kBalloon;
    if (category == 9) return kGlider;
    return (category >= 4 && category <= 6) ? kHeavy : kLight;
}
inline bool HasHeading(Kind k) { return k <= kHeavy; }

constexpr int kSide = 32;          // the scratch picture's side; the marker is drawn at its middle
constexpr int kMid = kSide / 2;
constexpr int kMaxRuns = 40;       // the most seen is 36, over every heading
constexpr int kMinPos = 12;        // a dart reaches 9 px, its copies 10
constexpr float kWholePx = 1e-4f;  // far above a float's rounding at any place on the screen (under 2e-5)
constexpr int kSets = 64, kWays = 4;

struct Run {
    uint16_t v;   // column + kMid, row + kMid, length: 5 bits each
    static Run Of(int col, int row, int len) { Run r; r.v = (uint16_t)(col | (row << 5) | (len << 10)); return r; }
    int dx() const { return (int)(v & 31) - kMid; }
    int dy() const { return (int)((v >> 5) & 31) - kMid; }
    int len() const { return (int)(v >> 10); }
};

struct Shape {
    uint32_t frame;      // the last frame it was drawn in
    float track;         // the key: heading, rotation, kind
    int16_t up;
    uint8_t kind;
    uint8_t state;       // kEmpty, kKept or kAsBefore
    uint8_t black, all;  // the first `black` runs are the edge, the rest the marker
    uint16_t spare;
    Run run[kMaxRuns];
};
enum : uint8_t { kEmpty = 0, kKept, kAsBefore };
static_assert(sizeof(Shape) == 96, "a shape is three 32-byte cache lines");

constexpr unsigned kTableBytes = (unsigned)(kSets * kWays * sizeof(Shape));
constexpr unsigned kScratchBytes = kSide * kSide;   // one byte a pixel

/** Wraps `px` (kScratchBytes, one byte a pixel) as the scratch sprite the marker is drawn into. EVERY scratch goes through
 *  here: test/host/check_setbuffer_depth.py fails any setBuffer below 16 bits anywhere else.
 *  The order is the fix for the K stop of 2026-12-13 (REG_REAL_LGFX.txt). LovyanGFX 1.2.21's setBuffer(..., 8) sets only the
 *  colour converter's depth, and a sprite's panel starts at 16 bits. Without setColorDepth(8) first, the library writes two
 *  bytes a pixel: Make reads a scrambled picture, and every draw writes up to kScratchBytes past the end of `px`.
 *  setColorDepth must come BEFORE setBuffer, because on a sprite that holds a buffer it deletes it and allocates a new one.
 *  deleteSprite first keeps that true if this is ever called twice; the library never frees a buffer it was given.
 *  test/host/test_marker_scratch_lgfx.cpp holds this to the real library, with guard bytes around the scratch. */
template <typename Sprite>
void AttachScratch(Sprite& s, uint8_t* px)
{
    s.deleteSprite();
    s.setColorDepth(8);
    s.setBuffer(px, kSide, kSide, 8);
}

/** The dart's corners, as offsets from the aircraft: tip, left, right, and a heavy's two wing ends. Used to see how near
 *  each lies to a whole pixel, and to draw the scratch picture. Its sizes are DrawAircraftTriangle's; the host test
 *  compares the two pictures, so a size changed in one place only is red there. */
inline int Corners(Kind k, float track, int up, float (&v)[10])
{
    const float h = (float)((track - (float)up) * 0.017453292519943295769236907684886);
    const float dx = std::sin(h), dy = -std::cos(h), px = -dy, py = dx;
    const float tip = k == kGlider ? 9.0f : (k == kHeavy ? 8.0f : 6.0f);
    const float base = k == kGlider ? 2.0f : (k == kHeavy ? 4.0f : 3.0f);
    const float half = k == kGlider ? 1.0f : (k == kHeavy ? 2.5f : 1.5f);
    v[0] = dx * tip;                 v[1] = dy * tip;
    v[2] = -dx * base + px * half;   v[3] = -dy * base + py * half;
    v[4] = -dx * base - px * half;   v[5] = -dy * base - py * half;
    v[6] = px * 4.0f;                v[7] = py * 4.0f;
    v[8] = -v[6];                    v[9] = -v[7];
    return k == kHeavy ? 10 : 6;
}

/** Draws one marker at the scratch picture's middle. False: a corner is too near a whole pixel to be kept. */
template <typename Scratch>
bool DrawOnce(Scratch& s, Kind k, float track, int up)
{
    const uint32_t on = 0xFFFFFFu;
    if (k == kDot) { s.fillCircle(kMid, kMid, 3, on); return true; }
    if (k == kBalloon) { s.drawCircle(kMid, kMid, 4, on); return true; }
    if (k == kRotor) {
        s.drawLine(kMid - 5, kMid - 5, kMid + 5, kMid + 5, on);
        s.drawLine(kMid - 5, kMid + 5, kMid + 5, kMid - 5, on);
        s.fillCircle(kMid, kMid, 2, on);
        return true;
    }
    float v[10];
    int32_t q[10];
    const int n = Corners(k, track, up, v);
    for (int i = 0; i < n; ++i) {
        const float down = std::floor(v[i]), part = v[i] - down;
        if (!(part >= kWholePx && part <= 1.0f - kWholePx)) return false;   // written so that a NaN is refused too
        q[i] = (int32_t)down + kMid;
    }
    s.fillTriangle(q[0], q[1], q[2], q[3], q[4], q[5], on);
    if (k == kHeavy) s.drawLine(q[6], q[7], q[8], q[9], on);
    return true;
}

/** The runs of one row's bits, appended to the shape. False: no room. */
inline bool AddRow(Shape& s, int row, uint32_t bits)
{
    while (bits) {
        const int col = __builtin_ctz(bits);
        const uint32_t rest = ~(bits >> col);
        const int len = rest ? __builtin_ctz(rest) : 32 - col;
        if (s.all >= kMaxRuns || len > 31) return false;
        s.run[s.all++] = Run::Of(col, row, len);
        bits = (col + len >= 32) ? 0u : (bits >> (col + len)) << (col + len);
    }
    return true;
}

/** Fills a shape: the marker drawn once into `px` (kSide x kSide, one byte a pixel, through `scratch`), and its edge, the
 *  marker grown by one pixel in all 8 directions. */
template <typename Scratch>
void Make(Shape& s, Scratch& scratch, uint8_t* px, Kind k, float track, int up)
{
    s.track = track;
    s.up = (int16_t)up;
    s.kind = k;
    s.black = s.all = 0;
    s.state = kAsBefore;
    for (unsigned i = 0; i < kScratchBytes; ++i) px[i] = 0;
    if (!DrawOnce(scratch, k, track, up)) return;
    uint32_t m[kSide + 2];
    m[0] = m[kSide + 1] = 0;
    for (int y = 0; y < kSide; ++y) {
        uint32_t b = 0;
        for (int x = 0; x < kSide; ++x) if (px[y * kSide + x]) b |= 1u << x;
        m[y + 1] = b;
    }
    for (int y = 0; y < kSide; ++y) {
        const uint32_t near3 = m[y] | m[y + 1] | m[y + 2];
        if (!AddRow(s, y, near3 | (near3 << 1) | (near3 >> 1))) return;
    }
    s.black = s.all;
    for (int y = 0; y < kSide; ++y) if (!AddRow(s, y, m[y + 1])) return;
    s.state = kKept;
}

/** The shape to paint at (x, y), made if it is new, or null: draw the 8 copies as before.
 *  `full`, if given, counts the one null that means the table was too small: all four ways of the set were drawn in this
 *  frame, so no way was free for a new shape (the [health] frame line's edge=, its third number; docs/marker-shape.md). */
template <typename Scratch>
const Shape* Find(Shape* table, uint32_t frame, Scratch& scratch, uint8_t* px, int x, int y, int category, bool triangles,
                  float track, int up, uint32_t* full = nullptr)
{
    if (!table) return nullptr;
    const Kind k = KindOf(category, triangles);
    if (!HasHeading(k)) { track = 0.0f; up = 0; }   // one shape each, whatever the heading
    else if (x < kMinPos || y < kMinPos) return nullptr;
    union { float f; uint32_t u; } bits;
    bits.f = track;
    const uint32_t h = (bits.u ^ ((uint32_t)up << 7) ^ k) * 2654435769u;
    Shape* set = table + (h >> 26) * kWays;   // the top 6 bits: 64 sets
    static_assert(kSets == 64, "the hash gives 6 bits");
    Shape* oldest = nullptr;
    for (int w = 0; w < kWays; ++w) {
        Shape& s = set[w];
        if (s.state != kEmpty && s.kind == k && s.track == track && s.up == up) {
            s.frame = frame;
            return s.state == kKept ? &s : nullptr;
        }
        if (s.state == kEmpty) { if (!oldest || oldest->state != kEmpty) oldest = &s; }
        else if (s.frame != frame && (!oldest || (oldest->state != kEmpty && s.frame - oldest->frame > 0x80000000u))) oldest = &s;
    }
    if (!oldest) {   // all four were drawn in this frame
        if (full) ++*full;
        return nullptr;
    }
    Make(*oldest, scratch, px, k, track, up);
    oldest->frame = frame;
    return oldest->state == kKept ? oldest : nullptr;
}

/** The edge in black, then the marker in its colour, through the canvas's own clipped line. */
template <typename Canvas>
void Paint(Canvas& c, const Shape& s, int x, int y, uint32_t black, uint32_t colour)
{
    int i = 0;
    for (; i < s.black; ++i) c.drawFastHLine(x + s.run[i].dx(), y + s.run[i].dy(), s.run[i].len(), black);
    for (; i < s.all; ++i) c.drawFastHLine(x + s.run[i].dx(), y + s.run[i].dy(), s.run[i].len(), colour);
}

}  // namespace markershape

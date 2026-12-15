// The kept marker shapes (include/MarkerShape.h) against today's marker and its 8 black copies, pixel by pixel.
//
// "Today" is src/AircraftManager.cpp's own text: test/host/cut_marker.py cuts DrawAircraftTriangle and the marker block's
// fall-back out of it into today_marker.inc, so a later change to the marker that MarkerShape.h does not follow is red here.
// The drawing calls are LovyanGFX's algorithms, ported (lgfx_raster.h); the same comparison through the real library is in
// the PR. Every case is drawn over noise that holds no black, so a pixel missed or added shows.
//
//   test_marker_shape       exit 0 every row ok, 1 a row failed, 2 the rig
//   H1 one aircraft: 5 kinds and the dot, 5 rotations, 3,600 headings, 20 places, on and off the screen: 2,160,000 cases
//   H2 2,000 frames of 75 moving, turning aircraft, the shapes kept between frames, the rotation changed half way
//   H3 200 frames of 300 aircraft, more headings than the table holds
//   H4 no table: every aircraft drawn as before
//   H5 no shape in H1 needs more than 40 runs
//   H6 the full count (the [health] frame line's edge=, its third number): four shapes of one set drawn in one frame, then
//      a fifth of that set in the same frame: no shape, counted once
//   H7 CONTROL for H6: the fifth in the next frame takes a way, and nothing is counted
//   H8 no table: no shape, nothing counted
//   (H3 also requires Find's count to equal the full sets this test finds by reading the table.)
// Its breaks: test/host/sabotage_marker_shape.py.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "MarkerShape.h"
#include "lgfx_raster.h"

#define radians(deg) ((deg) * 0.017453292519943295769236907684886)   // Arduino's

namespace {

constexpr int W = 240, N = W * W;

// A picture W x W, clipped as LovyanGFX's sprite clips, one colour at a time. SIDE is its side, T its pixel.
template <int SIDE, typename T>
struct PictureSink {
    T* px = nullptr;
    T color = 0;
    int32_t cl = 0, ct = 0, cr = SIDE - 1, cb = SIDE - 1;
    int32_t bx0 = SIDE, by0 = SIDE, bx1 = -1, by1 = -1;   // the box of every pixel written since Clean()
    void Clean() { bx0 = by0 = SIDE; bx1 = by1 = -1; }
    void SetColor(uint32_t c) { color = (T)c; }
    void fillPre(int32_t x, int32_t y, int32_t w, int32_t h)
    {
        if (w < 1 || h < 1) return;
        bx0 = std::min(bx0, x); by0 = std::min(by0, y);
        bx1 = std::max(bx1, x + w - 1); by1 = std::max(by1, y + h - 1);
        for (int32_t j = 0; j < h; ++j) std::fill_n(px + (y + j) * SIDE + x, w, color);
    }
    void writeFastHLine(int32_t x, int32_t y, int32_t w)
    {
        if (y < ct || y > cb) return;
        if (x < cl) { w += x - cl; x = cl; }
        fillPre(x, y, std::min(w, cr + 1 - x), 1);
    }
    void writeFastVLine(int32_t x, int32_t y, int32_t h)
    {
        if (x < cl || x > cr) return;
        if (y < ct) { h += y - ct; y = ct; }
        fillPre(x, y, 1, std::min(h, cb + 1 - y));
    }
    void writeFillRect(int32_t x, int32_t y, int32_t w, int32_t h)
    {
        if (x < cl) { w += x - cl; x = cl; }
        if (y < ct) { h += y - ct; y = ct; }
        fillPre(x, y, std::min(w, cr + 1 - x), std::min(h, cb + 1 - y));
    }
};
using BandCanvas = lgfxraster::Raster<PictureSink<W, uint32_t>>;
using Scratch = lgfxraster::Raster<PictureSink<markershape::kSide, uint8_t>>;

struct State { int category; float trueTrack; };
struct TrackedAircraft { State state; };
int radarUpDeg = 0;

#include "today_marker.inc"   // TodayDraw and TodayBlock, cut from src/AircraftManager.cpp

std::vector<uint32_t> bufA(N), bufB(N), noise(N);
uint8_t scratchPx[markershape::kScratchBytes];
BandCanvas a, b;
Scratch scratch;
std::vector<markershape::Shape> table(markershape::kSets* markershape::kWays);
uint32_t frame = 0;
long asBefore = 0, painted = 0, fullSet = 0;
uint32_t findFull = 0;   // markershape::Find's own count of full sets, beside the test's (fullSet)

void Empty() { std::memset(table.data(), 0, markershape::kTableBytes); }

// The marker block as it is wired: the kept shape, or today's drawing.
bool Kept(markershape::Shape* t, int x, int y, const TrackedAircraft& tracked, bool triangles, uint32_t colour)
{
    const markershape::Shape* const s = markershape::Find(t, frame, scratch, scratchPx, x, y, tracked.state.category, triangles,
                                                          tracked.state.trueTrack, radarUpDeg, &findFull);
    if (s) markershape::Paint(b, *s, x, y, 0u, colour);
    else TodayBlock(b, x, y, tracked, triangles, colour);
    ++(s ? painted : asBefore);
    const markershape::Kind k = markershape::KindOf(tracked.state.category, triangles);
    if (t && !s && (!markershape::HasHeading(k) || (x >= markershape::kMinPos && y >= markershape::kMinPos))) {
        bool held = false;   // the table knows this shape is never kept; if it does not, every place it could go was taken
        for (const auto& e : table) held |= e.state != markershape::kEmpty && e.kind == k && e.track == tracked.state.trueTrack && e.up == radarUpDeg;
        fullSet += !held;
    }
    return s != nullptr;
}

// Compares the two pictures where either was written, and puts the noise back there.
long Differ()
{
    const int x0 = std::min(a.bx0, b.bx0), x1 = std::max(a.bx1, b.bx1), y0 = std::min(a.by0, b.by0), y1 = std::max(a.by1, b.by1);
    long d = 0;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const int i = y * W + x;
            d += bufA[i] != bufB[i];
            bufA[i] = bufB[i] = noise[i];
        }
    a.Clean();
    b.Clean();
    return d;
}

uint32_t rng = 12345;
uint32_t Rand() { rng = rng * 1664525u + 1013904223u; return rng >> 8; }

int rows = 0, failures = 0;
void Row(bool ok, const char* id, const std::string& what)
{
    ++rows;
    if (!ok) ++failures;
    std::printf("  %s  %s  %s\n", ok ? "ok  " : "FAIL", id, what.c_str());
}
std::string S(long v) { return std::to_string(v); }

struct Contact { float x, y, vx, vy; TrackedAircraft t; bool triangles; uint32_t colour; };

// `frames` frames of `count` aircraft, drawn both ways over the same noise. Returns how many frames differ.
int Frames(int frames, int count, markershape::Shape* t, int turnOneIn)
{
    const int cats[8] = {0, 2, 3, 4, 5, 9, 8, 10};
    std::vector<Contact> cs;
    for (int i = 0; i < count; ++i) {
        Contact c;
        c.x = (float)(Rand() % 250) - 5; c.y = (float)(Rand() % 250) - 5;
        c.vx = (Rand() % 200 - 100.0f) / 100; c.vy = (Rand() % 200 - 100.0f) / 100;
        c.t.state.category = cats[Rand() % 8];
        c.t.state.trueTrack = (Rand() % 36000) * 0.01f;
        c.triangles = Rand() % 16 != 0;
        c.colour = (Rand() & 0xFFFFFFu) | 1u;
        cs.push_back(c);
    }
    int bad = 0;
    radarUpDeg = 0;
    for (int f = 0; f < frames; ++f) {
        if (f == frames / 2) radarUpDeg = 123;
        ++frame;
        for (auto& c : cs) {
            c.x += c.vx; c.y += c.vy;
            if (c.x < -5 || c.x > 245) c.vx = -c.vx;
            if (c.y < -5 || c.y > 245) c.vy = -c.vy;
            if (Rand() % turnOneIn == 0) c.t.state.trueTrack = (Rand() % 36000) * 0.01f;
            TodayBlock(a, (int)c.x, (int)c.y, c.t, c.triangles, c.colour);
            Kept(t, (int)c.x, (int)c.y, c.t, c.triangles, c.colour);
        }
        bad += Differ() != 0;
    }
    return bad;
}

}  // namespace

int main()
{
    for (auto& v : noise) v = Rand() | 1u;   // never black
    bufA = noise;
    bufB = noise;
    a.px = bufA.data();
    b.px = bufB.data();
    scratch.px = scratchPx;
    {
        bufB[1234] ^= 2;
        a.bx0 = a.by0 = 0; a.bx1 = a.by1 = W - 1;
        Row(Differ() == 1, "CONTROL", "one changed pixel reads as one different pixel");
    }

    const int cats[] = {0, 9, 4, 8, 10};
    const int ups[] = {0, 37, 90, 180, 271};
    const int at[20] = {-14, -11, -9, -2, 0, 1, 2, 9, 10, 57, 118, 119, 120, 231, 237, 238, 239, 240, 248, 253};
    long cases = 0, bad = 0, px = 0, shapes = 0, refused = 0;
    int most = 0;
    Empty();
    for (int tri = 0; tri < 2; ++tri)
        for (int cat : cats) {
            if (!tri && cat != 0) continue;   // the dot has no category
            for (int up : ups)
                for (int h = 0; h < 3600; ++h) {
                    radarUpDeg = up;
                    const TrackedAircraft t = {{cat, h * 0.1f}};
                    ++frame;
                    bool kept = false;
                    for (int i = 0; i < 20; ++i) {
                        const int x = at[i], y = at[(h + i * 7) % 20];
                        TodayBlock(a, x, y, t, tri != 0, 0x00FF00u);
                        kept |= Kept(table.data(), x, y, t, tri != 0, 0x00FF00u);
                        const long d = Differ();
                        ++cases;
                        bad += d != 0;
                        px += d;
                    }
                    ++shapes;
                    refused += !kept;
                }
        }
    for (const auto& s : table) most = std::max(most, (int)s.all);
    Row(bad == 0 && cases == 2160000 && painted > cases / 2, "H1",
        S(bad) + " of " + S(cases) + " cases differ, " + S(px) + " pixels; " + S(painted) + " painted from a kept shape, " +
            S(asBefore) + " drawn as before; " + S(refused) + " of " + S(shapes) + " shapes not kept");

    Empty();
    painted = asBefore = 0;
    int f = Frames(2000, 75, table.data(), 60);
    Row(f == 0 && painted > 100000, "H2", S(2000 - f) + " of 2000 frames identical; " + S(painted) + " aircraft painted, " + S(asBefore) + " drawn as before");

    Empty();
    painted = asBefore = fullSet = 0;
    findFull = 0;
    f = Frames(200, 300, table.data(), 10);
    Row(f == 0 && fullSet > 0 && (long)findFull == fullSet, "H3",
        S(200 - f) + " of 200 frames identical; " + S(painted) + " aircraft painted, " + S(asBefore) + " drawn as before, " +
            S(fullSet) + " of them because the table was full; Find counted " + S((long)findFull));

    painted = asBefore = 0;
    f = Frames(50, 75, nullptr, 60);
    Row(f == 0 && painted == 0 && asBefore == 50 * 75, "H4", S(50 - f) + " of 50 frames identical with no table; " + S(asBefore) + " drawn as before");

    Row(most > 20 && most <= markershape::kMaxRuns, "H5", "at most " + S(most) + " runs in the shapes kept at the end of H1 (limit " + S(markershape::kMaxRuns) + ")");

    // H6-H8: five headings of one triangle whose shapes share a set, found by where Find puts each in an empty table (the
    // hash is not repeated here).
    {
        const int X = 120, Y = 120, CAT = 0;
        radarUpDeg = 0;
        std::vector<std::vector<float>> bySet(markershape::kSets);
        for (int h = 0; h < 3600; ++h) {
            Empty();
            ++frame;
            markershape::Find(table.data(), frame, scratch, scratchPx, X, Y, CAT, true, h * 0.1f, radarUpDeg);
            for (int i = 0; i < markershape::kSets * markershape::kWays; ++i)
                if (table[i].state != markershape::kEmpty) { bySet[i / markershape::kWays].push_back(h * 0.1f); break; }
        }
        int five = -1;
        for (int s = 0; s < markershape::kSets && five < 0; ++s) if (bySet[s].size() >= 5) five = s;
        uint32_t full = 0;
        if (five < 0) {
            Row(false, "H6", "no set holds five headings: the rig");
            Row(false, "H7", "no set holds five headings: the rig");
        } else {
            const std::vector<float>& hs = bySet[five];
            Empty();
            ++frame;
            int got = 0;
            for (int i = 0; i < 4; ++i)
                got += markershape::Find(table.data(), frame, scratch, scratchPx, X, Y, CAT, true, hs[i], radarUpDeg, &full) != nullptr;
            const bool fifth =
                markershape::Find(table.data(), frame, scratch, scratchPx, X, Y, CAT, true, hs[4], radarUpDeg, &full) != nullptr;
            Row(!fifth && full == 1, "H6",
                "set " + S(five) + ": 4 headings drawn in one frame (" + S(got) + " kept), the fifth " +
                    (fifth ? "got a shape" : "got none") + ", full counted " + S((long)full));
            ++frame;
            const uint32_t before = full;
            markershape::Find(table.data(), frame, scratch, scratchPx, X, Y, CAT, true, hs[4], radarUpDeg, &full);
            bool took = false;
            for (int w = 0; w < markershape::kWays; ++w) {
                const markershape::Shape& e = table[five * markershape::kWays + w];
                took |= e.state != markershape::kEmpty && e.track == hs[4] && e.frame == frame;
            }
            Row(took && full == before, "H7",
                std::string("the fifth in the next frame ") + (took ? "took a way" : "took no way") + ", full counted " +
                    S((long)(full - before)) + " more");
        }
        const uint32_t before = full;
        const bool shape = markershape::Find((markershape::Shape*)nullptr, frame, scratch, scratchPx, X, Y, CAT, true, 45.0f,
                                             radarUpDeg, &full) != nullptr;
        Row(!shape && full == before, "H8",
            std::string("no table: ") + (shape ? "a shape" : "no shape") + ", full counted " + S((long)(full - before)) + " more");
    }

    std::printf("%s\n", failures ? "MARKER SHAPES: RED" : "MARKER SHAPES: ALL OK");
    if (rows != 9) return 2;
    return failures ? 1 : 0;
}

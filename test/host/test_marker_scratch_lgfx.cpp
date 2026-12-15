// The kept marker shapes through the REAL LovyanGFX, where test_marker_shape.cpp draws through a port (lgfx_raster.h).
// The library is the copy PlatformIO installed under .pio/libdeps; test/host/run_marker_scratch_lgfx.sh checks its version
// against platformio.ini's pin and builds it as it is.
//
// Written after the K stop of 2026-12-13 (REG_REAL_LGFX.txt). LovyanGFX 1.2.21's setBuffer(..., 8) sets only the colour
// converter's depth, and a sprite's panel starts at 16 bits, so a scratch wrapped that way gets two bytes a pixel: Make reads
// a scrambled picture, and every draw writes up to kScratchBytes past the end. The port could not show this; the board's
// K-CHECK did. markershape::AttachScratch (include/MarkerShape.h) sets the depth first, and this holds it there, through
// the library itself, with guard bytes on both sides of the scratch.
//
//   test_marker_scratch_lgfx     exit 0 every row ok, 1 a row failed, 2 the rig
//   A  ATTACH   after AttachScratch the sprite wraps px, not a buffer of the library's own
//   C1 CONTROL  one planted guard byte reads as 1 changed guard byte
//   C2 CONTROL  one planted pixel in the 16-bit pair reads as 1 different pixel
//   L  LAYOUT   one pixel drawn at each (x, y) of the scratch sets byte y * 32 + x and no other: 1,024 of 1,024
//   G  GUARDS   6 kinds x 5 rotations x 3,600 headings drawn once into the scratch: 0 guard bytes changed, none drawn blank
//   K  K-CHECK  today's marker block (cut from src/AircraftManager.cpp) against the kept shape painted, on two real 240 x 240
//               16-bit sprites over the same noise: 0 different pixels over the kept contacts and over the rest, 0 guard
//               bytes changed, more than half kept
// Its red rehearsal: AttachScratch's body planted back to the one setBuffer line it replaced (REG_REAL_LGFX.txt).
// test/host/sabotage_marker_scratch_lgfx.py plants that, the reversed order and a second call site, each graded red.
#include <lgfx/v1/LGFX_Sprite.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "MarkerShape.h"

#ifndef radians
#define radians(deg) ((deg) * 0.017453292519943295769236907684886)   // Arduino's
#endif

namespace {

using BandCanvas = lgfx::LGFX_Sprite;   // the device's BandCanvas at offset 0 forwards every call unchanged (include/BandCanvas.h)
struct State { int category; float trueTrack; };
struct TrackedAircraft { State state; };
int radarUpDeg = 0;

#include "today_marker.inc"   // TodayDraw and TodayBlock, cut from src/AircraftManager.cpp

constexpr int W = 240;
constexpr uint32_t kColour = 0x00FF00u;
constexpr unsigned kPre = 256;
constexpr unsigned kPost = markershape::kScratchBytes + 256;   // the whole overrun of a 2-byte-a-pixel draw, and more
uint8_t block[kPre + markershape::kScratchBytes + kPost];
uint8_t* const px = block + kPre;

void Arm()
{
    std::memset(block, 0xA5, kPre);
    std::memset(px + markershape::kScratchBytes, 0xA5, kPost);
}

// Guard bytes changed since the last call; re-arms them.
long Tripped()
{
    long n = 0;
    for (unsigned i = 0; i < kPre; ++i) n += block[i] != 0xA5;
    for (unsigned i = 0; i < kPost; ++i) n += px[markershape::kScratchBytes + i] != 0xA5;
    Arm();
    return n;
}

long SetBytes()
{
    long n = 0;
    for (unsigned i = 0; i < markershape::kScratchBytes; ++i) n += px[i] != 0;
    return n;
}

std::vector<uint16_t> noise((size_t)W * W);
uint16_t* pa = nullptr;
uint16_t* pb = nullptr;

// Pixels that differ between the two sprites around (x, y), and the noise put back there in both.
long Differ(int x, int y)
{
    long d = 0;
    for (int yy = std::max(0, y - 20); yy < std::min(W, y + 20); ++yy)
        for (int xx = std::max(0, x - 20); xx < std::min(W, x + 20); ++xx) {
            const size_t i = (size_t)yy * W + xx;
            d += pa[i] != pb[i];
            pa[i] = pb[i] = noise[i];
        }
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
std::string Share(long part, long all)
{
    char b[16];
    std::snprintf(b, sizeof b, "%.4f", all ? (double)part / (double)all : 0.0);
    return b;
}

}  // namespace

int main()
{
    lgfx::LGFX_Sprite scratch;
    Arm();
    markershape::AttachScratch(scratch, px);
    // A row, not the RIG: setColorDepth after setBuffer deletes the given buffer and allocates the library's own, so a wrong
    // order is a red row here, and L, G and K still run and say what it costs.
    Row(scratch.getBuffer() == px, "A", "the scratch sprite wraps the guarded block (the library did not allocate its own)");

    lgfx::LGFX_Sprite a, b;
    a.setColorDepth(16);
    b.setColorDepth(16);
    if (a.createSprite(W, W) == nullptr || b.createSprite(W, W) == nullptr) { std::printf("RIG: the 16-bit pair did not allocate\n"); return 2; }
    pa = (uint16_t*)a.getBuffer();
    pb = (uint16_t*)b.getBuffer();
    a.drawPixel(0, 0, 0u);
    const uint16_t black = pa[0];       // black and the marker's colour as the library stores them, so the noise holds neither
    a.drawPixel(0, 0, kColour);
    const uint16_t colour = pa[0];
    if (black == colour) { std::printf("RIG: black and the marker colour store alike\n"); return 2; }
    for (auto& v : noise) {
        do v = (uint16_t)(Rand() >> 4); while (v == black || v == colour);
    }
    std::memcpy(pa, noise.data(), sizeof(uint16_t) * noise.size());
    std::memcpy(pb, noise.data(), sizeof(uint16_t) * noise.size());

    px[markershape::kScratchBytes + 7] ^= 0xFF;
    Row(Tripped() == 1, "C1", "one planted guard byte reads as 1 changed guard byte");
    pb[(size_t)120 * W + 120] ^= 1;
    Row(Differ(120, 120) == 1, "C2", "one planted pixel in the 16-bit pair reads as 1 different pixel");

    // L: one byte a pixel, at its own place
    long landed = 0, strays = 0, lguard = 0;
    for (int y = 0; y < markershape::kSide; ++y)
        for (int x = 0; x < markershape::kSide; ++x) {
            std::memset(px, 0, markershape::kScratchBytes);
            scratch.drawPixel(x, y, 0xFFFFFFu);
            const long set = SetBytes();
            const bool own = px[y * markershape::kSide + x] != 0;
            landed += own && set == 1;
            strays += set - (own ? 1 : 0);
            lguard += Tripped();
        }
    Row(landed == markershape::kSide * markershape::kSide && strays == 0 && lguard == 0, "L",
        S(landed) + " of 1024 pixels land on their own byte and no other; " + S(strays) + " bytes set elsewhere in the scratch; " +
            S(lguard) + " guard bytes changed");

    // G: every marker drawn once into the scratch, guards checked after each
    const markershape::Kind kinds[] = {markershape::kLight, markershape::kGlider, markershape::kHeavy,
                                       markershape::kRotor, markershape::kBalloon, markershape::kDot};
    const int ups[] = {0, 37, 90, 180, 271};
    long drawn = 0, blank = 0, refused = 0, gguard = 0;
    for (markershape::Kind k : kinds)
        for (int up : ups)
            for (int h = 0; h < 3600; ++h) {
                std::memset(px, 0, markershape::kScratchBytes);
                if (markershape::DrawOnce(scratch, k, h * 0.1f, up)) {
                    ++drawn;
                    blank += SetBytes() == 0;
                } else {
                    ++refused;
                }
                gguard += Tripped();
            }
    Row(gguard == 0 && blank == 0 && drawn > 0, "G",
        S(drawn) + " drawn, " + S(refused) + " refused (a corner on a whole pixel), " + S(blank) + " drawn blank; " + S(gguard) +
            " guard bytes changed");

    // K: the board's K-CHECK, through the real library
    std::vector<markershape::Shape> table(markershape::kSets * markershape::kWays);
    std::memset(table.data(), 0, markershape::kTableBytes);
    const int cats[] = {0, 9, 4, 8, 10};
    const int at[20] = {-14, -11, -9, -2, 0, 1, 2, 9, 10, 57, 118, 119, 120, 231, 237, 238, 239, 240, 248, 253};
    long contacts = 0, kept = 0, keptPx = 0, keptBad = 0, beforePx = 0, kguard = 0;
    uint32_t frame = 0;
    for (int tri = 0; tri < 2; ++tri)
        for (int cat : cats) {
            if (!tri && cat != 0) continue;   // the dot has no category
            for (int up : ups)
                for (int h = 0; h < 360; ++h) {
                    radarUpDeg = up;
                    const TrackedAircraft t = {{cat, (float)h}};
                    ++frame;
                    for (int i = 0; i < 20; ++i) {
                        const int x = at[i], y = at[(h + i * 7) % 20];
                        TodayBlock(a, x, y, t, tri != 0, kColour);
                        const markershape::Shape* const s = markershape::Find(table.data(), frame, scratch, px, x, y, cat, tri != 0,
                                                                              t.state.trueTrack, radarUpDeg);
                        kguard += Tripped();
                        if (s) markershape::Paint(b, *s, x, y, 0u, kColour);
                        else TodayBlock(b, x, y, t, tri != 0, kColour);
                        const long d = Differ(x, y);
                        ++contacts;
                        if (s) { ++kept; keptPx += d; keptBad += d != 0; }
                        else beforePx += d;
                    }
                }
        }
    Row(keptPx == 0 && beforePx == 0 && kguard == 0 && kept * 2 > contacts, "K",
        S(keptPx) + " different pixels over " + S(kept) + " kept contacts (" + S(keptBad) + " contacts differ); " + S(beforePx) +
            " over " + S(contacts - kept) + " drawn as before; " + S(kguard) + " guard bytes changed; share kept " + Share(kept, contacts));

    std::printf("%s\n", failures ? "MARKER SCRATCH (REAL LovyanGFX): RED" : "MARKER SCRATCH (REAL LovyanGFX): ALL OK");
    if (rows != 6) return 2;
    return failures ? 1 : 0;
}

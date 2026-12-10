// REG-UPSCALE U1, U1c, U1t, U2: include/UpscaleSmooth.h, the radar map's 240 picture scaled up for a bigger screen, held to an
// independent reference in double precision. Written before the header.
//
//   THE RULE (registered): destination (X, Y) samples the source at ((X + 0.5) / S - 0.5, (Y + 0.5) / S - 0.5), bilinear, clamped at
//   the edges. Each RGB565 channel is interpolated at its own bit depth and rounded half up, floor(v + 0.5) -- never rint or
//   nearbyint, which round halves to even. The canvas holds its 16-bit pixels byte-swapped.
//
// Nearest neighbour (UpscaleNN.h) on the same pictures must FAIL wherever there is an edge, and must pass on a flat field: that is what
// shows the comparison can see.
//
// The map pictures are drawn at each package's own centre. Nothing here prints a place.
//
//   test_upscale_smooth <test/fixtures/wx>      exit 0 pass, 1 fail, 2 the rig
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "MapCompose.h"
#include "UpscaleNN.h"
#include "UpscaleSmooth.h"

typedef std::vector<uint16_t> Pic;
static const int N = 240;
static int g_fail = 0, g_rows = 0;

static void Row(bool ok, const char* what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    ++g_rows;
    if (!ok) ++g_fail;
}

static uint16_t Sw(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

// ----------------------------------------------------------------------------------------------------- the reference

static int Channel(uint16_t v, int c) { return c == 0 ? v >> 11 : c == 1 ? (v >> 5) & 63 : v & 31; }

static int At(const Pic& p, int n, int x, int y, int c)
{
    x = x < 0 ? 0 : x >= n ? n - 1 : x;
    y = y < 0 ? 0 : y >= n ? n - 1 : y;
    return Channel(Sw(p[(size_t)y * n + x]), c);
}

static int Want(const Pic& p, int n, int S, int X, int Y, int c)
{
    const double sx = (X + 0.5) / S - 0.5, sy = (Y + 0.5) / S - 0.5;
    const int x0 = (int)std::floor(sx), y0 = (int)std::floor(sy);
    const double fx = sx - x0, fy = sy - y0;
    const double v = (1 - fy) * ((1 - fx) * At(p, n, x0, y0, c) + fx * At(p, n, x0 + 1, y0, c))
                   + fy * ((1 - fx) * At(p, n, x0, y0 + 1, c) + fx * At(p, n, x0 + 1, y0 + 1, c));
    // Exact at S = 2. At S = 3 a third has no exact double, but no sum of ninths comes nearer a half than 1/18, so no answer moves.
    return (int)std::floor(v + 0.5);
}

// Differing channel values between a scaled picture and the reference.
static long Diff(const Pic& src, int n, int S, const Pic& got)
{
    long d = 0;
    for (int Y = 0; Y < n * S; ++Y)
        for (int X = 0; X < n * S; ++X) {
            const uint16_t v = Sw(got[(size_t)Y * n * S + X]);
            for (int c = 0; c < 3; ++c) d += Channel(v, c) != Want(src, n, S, X, Y, c);
        }
    return d;
}

static Pic Smooth(const Pic& src, int n, int S)
{
    Pic out((size_t)n * S * n * S, 0xDEAD);
    upscale::SmoothSquare(src.data(), n, S, out.data());
    return out;
}

static Pic Nearest(const Pic& src, int n, int S)
{
    Pic out((size_t)n * S * n * S, 0xDEAD);
    upscale::NearestRows(src.data(), n, 0, n, S, false, out.data(), n * S);
    return out;
}

// --------------------------------------------------------------------------------------------------------- the pictures

static uint32_t g_seed;
static uint32_t Rnd() { g_seed = g_seed * 1664525u + 1013904223u; return g_seed >> 8; }

static Pic Random(uint32_t seed)
{
    Pic p((size_t)N * N);
    g_seed = seed;
    for (size_t i = 0; i < p.size(); ++i) p[i] = (uint16_t)(Rnd() ^ (Rnd() << 7));
    return p;
}

static Pic Edges()     // blocks of the extreme colours, some starting on odd and some on even columns
{
    static const uint16_t C[] = { 0x0000, 0xFFFF, 0xF800, 0x07E0, 0x001F, 0x0841 };
    Pic p((size_t)N * N);
    for (int y = 0; y < N; ++y)
        for (int x = 0; x < N; ++x) p[(size_t)y * N + x] = Sw(C[((x / 7) + (y / 5)) % 6]);
    return p;
}

static Pic Lines()     // one-pixel lines: both axes, a diagonal, the frame's own border
{
    Pic p((size_t)N * N, 0);
    for (int i = 0; i < N; ++i) {
        p[(size_t)60 * N + i] = p[(size_t)i * N + 61] = p[(size_t)i * N + i] = Sw(0x07E0);
        p[i] = p[(size_t)(N - 1) * N + i] = p[(size_t)i * N] = p[(size_t)i * N + N - 1] = Sw(0xF81F);
    }
    return p;
}

static bool Map(const std::string& path, Pic* out)
{
    std::FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return false;
    std::vector<uint8_t> b;
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) b.insert(b.end(), buf, buf + n);
    std::fclose(f);
    bmpk::Package pk;
    if (bmpk::Validate(b.data(), b.size(), &pk) != bmpk::Status::kOk) return false;
    mapcompose::Key k;
    k.view.homeLat = pk.lat0Micro / 1e6;
    k.view.homeLon = pk.lon0Micro / 1e6;
    k.view.rLat = 160.9344 / 111.0;      // the 100 mi view, north up
    k.view.rLon = k.view.rLat / std::cos(k.view.homeLat * 0.017453292519943295);
    k.view.size = mapcompose::kSize;
    k.radiusMi = 100;
    k.pkSeq = 1;
    mapcompose::Inputs in;
    in.build = maplayer::Build;
    mapcompose::Map m;
    mapcompose::Init(m, std::malloc, std::free);
    const uint16_t* frame = mapcompose::Frame(m, &pk, k, nullptr, 0, in);
    if (frame) out->assign(frame, frame + mapcompose::kPixels);
    mapcompose::Release(m);
    return frame != nullptr;
}

static long Colours(const Pic& p)
{
    std::vector<bool> seen(65536, false);
    long n = 0;
    for (size_t i = 0; i < p.size(); ++i)
        if (!seen[p[i]]) { seen[p[i]] = true; ++n; }
    return n;
}

int main(int argc, char** argv)
{
    if (argc != 2) { std::printf("usage: test_upscale_smooth <test/fixtures/wx>\n"); return 2; }
    struct Case { std::string name; Pic pic; };
    std::vector<Case> cases;
    for (uint32_t s = 1; s <= 4; ++s) cases.push_back(Case{ "random " + std::to_string(s), Random(s * 7919u) });
    cases.push_back(Case{ "hard edges", Edges() });
    cases.push_back(Case{ "one-pixel lines", Lines() });
    static const char* const FIX[] = { "bend", "kjac", "ksfo" };
    for (int i = 0; i < 3; ++i) {
        Pic p;
        if (!Map(std::string(argv[1]) + "/basemap/" + FIX[i] + ".bmpk", &p)) { std::printf("the RIG: map fixture %d was not drawn\n", i + 1); return 2; }
        if (Colours(p) < 8) { std::printf("the RIG: map fixture %d drew %ld colours: not a map\n", i + 1, Colours(p)); return 2; }
        cases.push_back(Case{ "map fixture " + std::to_string(i + 1), p });
    }
    const Pic flat((size_t)N * N, Sw(0x5ACB));
    char what[200];

    for (int S = 2; S <= 3; ++S) {
        std::printf("scale %d\n", S);
        for (size_t i = 0; i < cases.size(); ++i) {
            const long d = Diff(cases[i].pic, N, S, Smooth(cases[i].pic, N, S));
            std::snprintf(what, sizeof what, "U1 %s: %ld of %d channel values differ from the reference", cases[i].name.c_str(), d, N * S * N * S * 3);
            Row(d == 0, what);
        }
        // SATURATED: every tap at a channel's top value: white, and each channel alone, whose neighbours must stay 0. A carry of one unit does
        // NOT show here: it is a 16th (or a 9th) of a step in the neighbour, and rounding takes it. The row after these is the one that sees it.
        static const uint16_t TOP[] = { 0xFFFF, 0xF800, 0x07E0, 0x001F };
        static const char* const TOPNAME[] = { "white", "red alone", "green alone", "blue alone" };
        for (int i = 0; i < 4; ++i) {
            const Pic full((size_t)N * N, Sw(TOP[i]));
            const Pic got = Smooth(full, N, S);
            long d = 0;
            for (size_t k = 0; k < got.size(); ++k) d += got[k] != Sw(TOP[i]);
            std::snprintf(what, sizeof what, "U1 saturated, %s: %ld pixels are not that colour, %ld channel values differ from the reference",
                          TOPNAME[i], d, Diff(full, N, S, got));
            Row(d == 0 && Diff(full, N, S, got) == 0, what);
        }
        // ONE UNIT SHORT OF ROUNDING UP: the lower channel full in all four taps, the upper one's sum one unit short, so a single
        // carried unit changes the answer. Four pixels weighed 9, 3, 3, 1 at (1, 1) for S = 2, and 1, 2, 2, 4 at (3, 3) for S = 3.
        for (int up = 0; up < 2; ++up) {                       // 0: blue full, red under test. 1: red full, green under test.
            const int b = S == 2 ? 2 : 0, at = S == 2 ? 1 : 3;
            const int sum = S == 2 ? 3 * b + 1 : 4, den = S == 2 ? 16 : 9;
            Pic q(4);
            const uint16_t full = up ? 0xF800 : 0x001F;
            const int shift = up ? 5 : 11;
            q[0] = q[2] = Sw(full);
            q[1] = Sw((uint16_t)(full | (b << shift)));
            q[3] = Sw((uint16_t)(full | (1 << shift)));
            const Pic got = Smooth(q, 2, S);
            const int v = Channel(Sw(got[(size_t)at * 2 * S + at]), up ? 1 : 0);
            const bool tells = (sum + den / 2) / den == 0 && (sum + 1 + den / 2) / den == 1;   // one unit more would round up
            std::snprintf(what, sizeof what, "U1 one unit short of rounding up, %s: %d (a carried unit would give 1), %ld channel values differ from the reference",
                          up ? "green beside full red" : "red beside full blue", v, Diff(q, 2, S, got));
            Row(tells && v == 0 && Diff(q, 2, S, got) == 0, what);
        }
        const long df = Diff(flat, N, S, Smooth(flat, N, S));
        Row(df == 0, "U1 a flat field: equal");
        long least = -1;
        for (size_t i = 0; i < cases.size(); ++i) {
            const long d = Diff(cases[i].pic, N, S, Nearest(cases[i].pic, N, S));
            if (least < 0 || d < least) least = d;
        }
        std::snprintf(what, sizeof what, "U1c CONTROL: nearest neighbour differs on every edged picture (the fewest: %ld)", least);
        Row(least > 0, what);
        Row(Diff(flat, N, S, Nearest(flat, N, S)) == 0, "U1c CONTROL: and is equal on the flat field, so the comparison is not blind");

        // U2: the canvas order. Scaling swapped pixels is the swap of scaling them; taking swapped pixels for plain ones is not.
        const Pic& p = cases[0].pic;
        Pic plain(p.size());
        for (size_t i = 0; i < p.size(); ++i) plain[i] = Sw(p[i]);
        Pic viaPlain((size_t)N * S * N * S);
        upscale::SmoothSquare(plain.data(), N, S, viaPlain.data(), false);
        for (size_t i = 0; i < viaPlain.size(); ++i) viaPlain[i] = Sw(viaPlain[i]);
        Row(viaPlain == Smooth(p, N, S), "U2 the swap commutes");
        Pic noSwap((size_t)N * S * N * S);
        upscale::SmoothSquare(p.data(), N, S, noSwap.data(), false);
        Row(Diff(p, N, S, noSwap) > 0, "U2 CONTROL: canvas pixels read in plain order are wrong");
    }

    // U1t: a sum exactly on a half. At scale 2 the destination's (1, 1) weighs its four source pixels 9, 3, 3, 1 over 16. With blue 0, 0, 0
    // and 8 the sum is 8/16: half up gives 1, half to even gives 0.
    {
        Pic t(4, 0);
        t[3] = Sw(8);
        const int got = Channel(Sw(Smooth(t, 2, 2)[1 * 4 + 1]), 2), want = Want(t, 2, 2, 1, 1, 2);
        std::snprintf(what, sizeof what, "U1t a tie rounds UP: the header %d, the reference %d, rint would give %d", got, want, (int)std::rint(8 / 16.0));
        Row(got == 1 && want == 1 && (int)std::rint(8 / 16.0) == 0, what);
    }
    // C1: Compose at any size. At 240 it is the rule the 1.28 has had, transcribed here from main c42aa35e07c3; at S x 240 it is the same
    // rule over the scaled pictures.
    for (int S = 1; S <= 3; ++S) {
        const int n = N * S;
        Pic layer = cases[7].pic, wx = cases[1].pic;
        if (S > 1) { layer = Smooth(layer, N, S); wx = Smooth(wx, N, S); }
        for (size_t i = 0; i < wx.size(); ++i)
            if (i % 5 != 0) wx[i] = 0;      // weather on every fifth pixel, so both branches are taken
        Pic got((size_t)n * n, 0xDEAD);
        mapcompose::Compose(layer.data(), wx.data(), got.data(), n);
        long d = 0, dark = 0, rain = 0, plant = 0;
        for (int y = 0; y < n; ++y)
            for (int x = 0; x < n; ++x) {
                const size_t p = (size_t)y * n + x;
                const bool off = wxlayer::OffDisc(x, y, n);
                const uint16_t want = off ? 0 : (wx[p] != 0 ? wx[p] : layer[p]);
                dark += off;
                rain += !off && wx[p] != 0;
                d += got[p] != want;
                plant += got[p] != (off ? 0 : layer[p]);       // the CONTROL's rule: weather never drawn
            }
        std::snprintf(what, sizeof what, "C1 side %d: %ld pixels differ from the rule (off the disc %ld, weather %ld)", n, d, dark, rain);
        Row(d == 0 && dark > 0 && rain > 0, what);
        Row(plant > 0, "C1 CONTROL: a rule that never draws weather is told apart");
        if (S == 1) {
            Pic three((size_t)n * n, 0xDEAD);
            mapcompose::Compose(layer.data(), wx.data(), three.data());
            Row(three == got, "C1 the 1.28's call, without a size, gives the same picture");
        }
    }
    std::printf("%d rows, %d failed\n", g_rows, g_fail);
    return g_fail ? 1 : 0;
}

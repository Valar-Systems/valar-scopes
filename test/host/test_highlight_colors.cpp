// The highlight colors (include/HighlightColors.h): each one far enough from every color the radar already gives a
// meaning to that an owner can tell a colored aircraft from a watched one, a military one, a NEW one, and so on.
//
// THE CANDIDATES ARE CHOSEN BY THIS TEST, NOT BY HAND (fe's ruling, 17 Dec). A pool of candidates and a written rule are
// fixed below; the test runs the rule over RULE_N = 4 families and gets four colors. The owner then looked at those four
// on the glass (22 Dec) and kept one: "highlight colour: teal. On the glass, red reads pink like the FAST/HIGH/NEAR tags,
// gold reads orange like military, and blue is too dark to read." and "1. teal only. Take the color choice off the
// settings page for now. It can come back later with colors that pass the same test on the glass." PICK names his
// choice; the header must hold exactly PICK, each one a color the rule chose (X6), and an unset hl-color must render
// teal (X8).
//
// Distance: CIE76 delta-E in CIELAB (sRGB, D65), taken on each color's RGB565 round trip, because 565 is what the panel
// holds. D = 25.
//
// THE CONTROL (X0) is two colors the radar already shows side by side: watchlist amber 255,140,0 and military orange
// 255,120,0, 20 apart in green only. The test must REFUSE that pair. If it does not, the metric or D cannot fail, and
// every PASS below means nothing.
//
// TAKEN is a TRANSCRIPTION of the colors in src/AircraftManager.cpp and include/WxAvionics.h, read on a861c1355649 (each
// row names its line). It cannot see a color added to the radar later; whoever adds one adds it here.
//
//   g++ -std=c++11 -Wall -Wextra -Werror -I include test_highlight_colors.cpp
// Prints "  FAIL <id> ..." per failed check and ends "6 checks, <f> failures" (X0, X1 per table entry, X5, X6, X7, X8).
// Exit 0 all pass, 1 any failed.

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "HighlightColors.h"

namespace {

struct Named {
    const char* name;
    uint8_t r, g, b;
};

const Named TAKEN[] = {
    {"altitude green (:677, :5094)", 0, 255, 0},
    {"lime (:678)", 170, 255, 0},
    {"yellow (:679)", 255, 255, 0},
    {"cyan (:680, WxAvionics.h:55, :6617)", 0, 255, 255},
    {"white (:681, WxAvionics.h:56, pin :5228)", 255, 255, 255},
    {"NoData grey (:5091)", 90, 90, 90},
    {"NEW gold (:5165)", 255, 215, 0},
    {"tags magenta (:5176)", 255, 0, 255},
    {"watchlist amber (:5188, :5319)", 255, 140, 0},
    {"Follow blue (:5221)", 0, 170, 255},
    {"military orange (:4694)", 255, 120, 0},
    {"special blue (:4695)", 80, 170, 255},
    {"helicopter violet (:4696)", 190, 110, 255},
    {"list green (:4697, :5316)", 0, 200, 0},
    {"emergency red (:6595, :6603)", 255, 0, 0},
    {"the radar's black", 0, 0, 0},
};
const int TAKEN_N = (int)(sizeof(TAKEN) / sizeof(TAKEN[0]));

const Named AMBER = {"watchlist amber", 255, 140, 0};
const Named ORANGE = {"military orange", 255, 120, 0};

static const double D = 25.0;

const char* const FAMILY[] = {"red", "blue", "teal", "gold", "pink", "violet"};
const int FAMILY_N = 6;

struct Candidate {
    const char* id;
    int family;
    uint8_t r, g, b;
};

// The pool, fixed before the first run (REG_HIGHLIGHT 2026-12-17T20:25:14Z). Within a family, in C-number order.
const Candidate POOL[] = {
    {"C1", 0, 190, 0, 40},    {"C2", 0, 230, 30, 110},
    {"C5", 1, 40, 100, 255},  {"C6", 1, 90, 60, 255},   {"C11", 1, 140, 160, 255},
    {"C7", 2, 0, 170, 150},   {"C8", 2, 40, 200, 140},
    {"C9", 3, 230, 180, 40},  {"C12", 3, 190, 120, 60},
    {"C3", 4, 255, 100, 180}, {"C4", 4, 255, 110, 90},  {"C13", 4, 255, 170, 200},
    {"C10", 5, 230, 140, 255}, {"C14", 5, 160, 40, 200},
};
const int POOL_N = (int)(sizeof(POOL) / sizeof(POOL[0]));

// The rule always chooses four (one per family, in family order), whatever the header holds: the choice he looked at.
const int RULE_N = 4;

// His pick from the rule's four, in the header's order (chat20 18c94a7ae244, chat21 225ef7e97a73, 22 Dec).
const char* const PICK[] = {"C8"};
const int PICK_N = (int)(sizeof(PICK) / sizeof(PICK[0]));

struct Lab {
    double L, a, b;
};

uint8_t Up5(uint8_t v) { const int q = v >> 3; return (uint8_t)((q << 3) | (q >> 2)); }
uint8_t Up6(uint8_t v) { const int q = v >> 2; return (uint8_t)((q << 2) | (q >> 4)); }
uint16_t To565(uint8_t r, uint8_t g, uint8_t b) { return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }

double Linear(uint8_t v) {
    const double c = v / 255.0;
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

double F(double t) {
    const double e = 6.0 / 29.0;
    return t > e * e * e ? cbrt(t) : t / (3.0 * e * e) + 4.0 / 29.0;
}

Lab ToLab(uint8_t r8, uint8_t g8, uint8_t b8) {
    const double r = Linear(Up5(r8)), g = Linear(Up6(g8)), b = Linear(Up5(b8));
    const double x = (0.4124564 * r + 0.3575761 * g + 0.1804375 * b) / 0.95047;
    const double y = (0.2126729 * r + 0.7151522 * g + 0.0721750 * b) / 1.0;
    const double z = (0.0193339 * r + 0.1191920 * g + 0.9503041 * b) / 1.08883;
    Lab out;
    out.L = 116.0 * F(y) - 16.0;
    out.a = 500.0 * (F(x) - F(y));
    out.b = 200.0 * (F(y) - F(z));
    return out;
}

double DeltaE(uint8_t r1, uint8_t g1, uint8_t b1, uint8_t r2, uint8_t g2, uint8_t b2) {
    const Lab p = ToLab(r1, g1, b1), q = ToLab(r2, g2, b2);
    return sqrt((p.L - q.L) * (p.L - q.L) + (p.a - q.a) * (p.a - q.a) + (p.b - q.b) * (p.b - q.b));
}

// The nearest taken color: its delta-E, and its index into TAKEN.
double MinTaken(uint8_t r, uint8_t g, uint8_t b, int* nearest) {
    double best = 1e9;
    for (int i = 0; i < TAKEN_N; ++i) {
        const double d = DeltaE(r, g, b, TAKEN[i].r, TAKEN[i].g, TAKEN[i].b);
        if (d < best) {
            best = d;
            if (nearest) *nearest = i;
        }
    }
    return best;
}

int g_checks = 0;
int g_failures = 0;

void Check(bool ok, const char* id, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        printf("  FAIL %s %s\n", id, what);
    }
}

}  // namespace

int main() {
    // ---- the rule, run over the pool -------------------------------------------------------------------------------
    for (int i = 0; i < POOL_N; ++i) {
        const Candidate& c = POOL[i];
        int near = 0;
        const double m = MinTaken(c.r, c.g, c.b, &near);
        printf("  pool %-3s %-6s %3d,%3d,%3d: min delta-E %6.2f (to %s) %s\n", c.id, FAMILY[c.family], c.r, c.g, c.b, m,
               TAKEN[near].name, m >= D ? "PASS" : "refused");
    }
    std::vector<const Candidate*> chosen;
    for (int f = 0; f < FAMILY_N && (int)chosen.size() < RULE_N; ++f) {
        const Candidate* best = nullptr;
        double bestValue = -1.0;
        for (int i = 0; i < POOL_N; ++i) {
            const Candidate& c = POOL[i];
            if (c.family != f) continue;
            double value = MinTaken(c.r, c.g, c.b, nullptr);
            if (value < D) continue;
            bool apart = true;
            for (const Candidate* ch : chosen) {
                const double d = DeltaE(c.r, c.g, c.b, ch->r, ch->g, ch->b);
                if (d < D) apart = false;
                if (d < value) value = d;
            }
            if (!apart) continue;
            if (value > bestValue) {
                bestValue = value;
                best = &c;
            }
        }
        if (best) chosen.push_back(best);
    }
    for (size_t i = 0; i < chosen.size(); ++i)
        printf("  chosen %d: %s %s {%d, %d, %d} RGB565 0x%04X\n", (int)i, chosen[i]->id, FAMILY[chosen[i]->family],
               chosen[i]->r, chosen[i]->g, chosen[i]->b, To565(chosen[i]->r, chosen[i]->g, chosen[i]->b));

    char what[200];

    // ---- X0: the control -------------------------------------------------------------------------------------------
    const double ctl = DeltaE(AMBER.r, AMBER.g, AMBER.b, ORANGE.r, ORANGE.g, ORANGE.b);
    printf("  control: %s vs %s delta-E %.2f, D %.0f: %s\n", AMBER.name, ORANGE.name, ctl, D,
           ctl < D ? "REFUSED, as it must be" : "NOT refused");
    snprintf(what, sizeof(what), "the control pair was not refused (delta-E %.2f >= D %.0f): the test cannot fail", ctl, D);
    Check(ctl < D, "X0", what);

    // ---- X1-X4: each table entry far from every taken color --------------------------------------------------------
    for (int i = 0; i < hlcolor::COUNT; ++i) {
        const hlcolor::Rgb& t = hlcolor::TABLE[i];
        int near = 0;
        const double m = MinTaken(t.r, t.g, t.b, &near);
        char id[8];
        snprintf(id, sizeof(id), "X%d", i + 1);
        snprintf(what, sizeof(what), "TABLE[%d] %d,%d,%d is delta-E %.2f from %s (< D %.0f)", i, t.r, t.g, t.b, m,
                 TAKEN[near].name, D);
        Check(m >= D, id, what);
    }

    // ---- X5: the table entries far from each other -----------------------------------------------------------------
    {
        bool ok = true;
        for (int i = 0; i < hlcolor::COUNT; ++i)
            for (int j = i + 1; j < hlcolor::COUNT; ++j) {
                const hlcolor::Rgb &a = hlcolor::TABLE[i], &b = hlcolor::TABLE[j];
                if (DeltaE(a.r, a.g, a.b, b.r, b.g, b.b) < D) ok = false;
            }
        Check(ok, "X5", "two table entries are closer than D to each other");
    }

    // ---- X6: the table is his pick from the rule's four, in order --------------------------------------------------
    {
        bool ok = (int)chosen.size() == RULE_N && hlcolor::COUNT == PICK_N;
        for (int i = 0; ok && i < PICK_N; ++i) {
            const Candidate* p = nullptr;
            for (const Candidate* ch : chosen)
                if (strcmp(ch->id, PICK[i]) == 0) p = ch;
            const hlcolor::Rgb& t = hlcolor::TABLE[i];
            ok = p != nullptr && t.r == p->r && t.g == p->g && t.b == p->b;
        }
        snprintf(what, sizeof(what),
                 "TABLE is not his pick from the rule's four (rule chose %d, COUNT %d, PICK %d; the header must hold "
                 "exactly PICK, in order)",
                 (int)chosen.size(), hlcolor::COUNT, PICK_N);
        Check(ok, "X6", what);
    }

    // ---- X7: distinct on the panel ---------------------------------------------------------------------------------
    {
        bool ok = true;
        for (int i = 0; i < hlcolor::COUNT; ++i) {
            const hlcolor::Rgb& a = hlcolor::TABLE[i];
            const uint16_t pa = To565(a.r, a.g, a.b);
            for (int j = i + 1; j < hlcolor::COUNT; ++j) {
                const hlcolor::Rgb& b = hlcolor::TABLE[j];
                if (pa == To565(b.r, b.g, b.b)) ok = false;
            }
            for (int k = 0; k < TAKEN_N; ++k)
                if (pa == To565(TAKEN[k].r, TAKEN[k].g, TAKEN[k].b)) ok = false;
        }
        Check(ok, "X7", "two colors share an RGB565 value on the panel");
    }

    // ---- X8: an unset hl-color renders teal (his word, 22 Dec) -------------------------------------------------------
    {
        uint8_t idx = 99;
        const bool parsed = hlcolor::ColorIndexOf("", idx);
        const bool inTable = parsed && idx < hlcolor::COUNT;
        const hlcolor::Rgb t = inTable ? hlcolor::TABLE[idx] : hlcolor::Rgb{0, 0, 0};
        const bool ok = inTable && idx == 0 && t.r == 40 && t.g == 200 && t.b == 140;
        snprintf(what, sizeof(what), "an unset hl-color does not render teal 40,200,140 (C8): %s, index %d, %s %d,%d,%d",
                 parsed ? "parsed" : "refused", parsed ? (int)idx : -1, inTable ? "renders" : "no table entry", t.r,
                 t.g, t.b);
        Check(ok, "X8", what);
    }

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

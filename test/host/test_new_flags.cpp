// The gold NEW's rule (include/NewFlags.h): only the three nearest aircraft that qualify. Every case compares the WHOLE
// set of flagged aircraft with one expected set, so a flag too many fails as surely as a wrong one. The expected sets
// are written out: none is read from MAX_FLAGS. Aircraft are fed nearest first unless the case says otherwise.
#include "../../include/NewFlags.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <string>
#include <vector>
static int checks = 0, failures = 0;
static void ck(bool ok, const char* w) { ++checks; if (!ok) { ++failures; std::printf("  FAIL  %s\n", w); } }

struct Plane {
    std::string hex;      // made up: no real address
    float d2;
    bool claimable, onGround, inView;
};
typedef std::set<std::string> Set;

static Plane P(const char* hex, float d2, bool claimable = true, bool onGround = false, bool inView = true)
{
    Plane p = { hex, d2, claimable, onGround, inView };
    return p;
}

// DrawRadar's pass: every contact is asked, every one that qualifies is offered, then each is asked for its flag.
static Set Flagged(const std::vector<Plane>& sky, bool logbookOn = true)
{
    newflags::Nearest s = {};
    for (size_t i = 0; i < sky.size(); ++i) {
        const Plane& p = sky[i];
        if (newflags::Qualifies(logbookOn, p.claimable, p.onGround, [&] { return p.inView; }))
            newflags::Offer(s, p.d2, p.hex.c_str());
    }
    Set out;
    for (size_t i = 0; i < sky.size(); ++i)
        if (newflags::Has(s, sky[i].hex.c_str())) out.insert(sky[i].hex);
    return out;
}

// A shuffle of our own, so every compiler and library gives the same orders.
static void Shuffle(std::vector<Plane>& v, unsigned& seed)
{
    for (size_t i = v.size(); i > 1; --i) {
        seed = seed * 1103515245u + 12345u;
        std::swap(v[i - 1], v[(seed >> 16) % i]);
    }
}

int main()
{
    std::printf("== NEW on the three nearest ==\n");
    unsigned seed = 7;

    // Thirty aircraft over a board with an empty collection. The addresses run against the distances.
    std::vector<Plane> busy;
    for (int i = 1; i <= 30; ++i) {
        char hex[8];
        std::snprintf(hex, sizeof(hex), "t%02d", 99 - i);
        busy.push_back(P(hex, (float)i));
    }
    const Set nearest3 = { "t98", "t97", "t96" };
    ck(Flagged(busy) == nearest3, "N1 thirty qualify: exactly the three nearest are flagged");
    {
        std::vector<Plane> v(busy.rbegin(), busy.rend());   // the nearest is fed last
        bool same = Flagged(v) == nearest3;
        for (int k = 0; k < 200; ++k) { Shuffle(v, seed); same = same && Flagged(v) == nearest3; }
        ck(same, "N2 the same thirty, nearest last and in 200 other orders: the same three");
    }
    ck(Flagged({ P("a", 1), P("b", 2) }) == Set({ "a", "b" }), "N3 two qualify: exactly those two");
    ck(Flagged({ P("a", 1, false), P("b", 2, false), P("c", 3, false), P("d", 4, false), P("e", 5, false) }) == Set(),
       "N4 everything in view is claimed: no flag at all");
    ck(Flagged({ P("g", 1, true, true), P("h", 2, true, true), P("a", 3), P("b", 4), P("c", 5), P("d", 6), P("e", 7) })
           == Set({ "a", "b", "c" }),
       "N5 the two nearest are on the ground: the next three are flagged");
    ck(Flagged({ P("k", 1, false), P("l", 2, false), P("a", 3), P("b", 4), P("c", 5), P("d", 6), P("e", 7) })
           == Set({ "a", "b", "c" }),
       "N6 the two nearest are types already claimed: the next three are flagged");
    ck(Flagged({ P("u", 1, false), P("a", 2), P("b", 3), P("c", 4), P("d", 5) }) == Set({ "a", "b", "c" }),
       "N7 the nearest one's type is not known yet: the next three are flagged");
    ck(Flagged({ P("x", std::nanf("")), P("a", 1), P("b", 2), P("c", 3), P("d", 4) }) == Set({ "a", "b", "c" }),
       "N8 a distance that is not a number is never flagged and holds no place");
    {
        std::vector<Plane> v = { P("a", 5), P("b", 5), P("c", 5), P("d", 5), P("e", 5) };
        bool same = true;
        for (int k = 0; k < 50; ++k) { same = same && Flagged(v) == Set({ "a", "b", "c" }); Shuffle(v, seed); }
        ck(same, "N9 five at one distance: the same three in every order");
    }
    {
        std::vector<Plane> v = { P("a", 1), P("b", 2), P("c", 3), P("d", 4), P("e", 5), P("f", 6) };
        const bool before = Flagged(v) == Set({ "a", "b", "c" });
        v[1].claimable = false;   // the second one's type is claimed
        ck(before && Flagged(v) == Set({ "a", "c", "d" }), "N10 one of the three is claimed: the fourth nearest takes its place");
    }
    ck(Flagged({ P("a", 1), P("b", 2), P("c", 3), P("d", 4), P("e", 5) }, false) == Set(),
       "N11 the logbook is off: no flag at all");
    ck(Flagged({ P("y", 1, true, false, false), P("z", 2, true, false, false), P("a", 3), P("b", 4), P("c", 5), P("d", 6),
                 P("e", 7) }) == Set({ "a", "b", "c" }),
       "N12 the two nearest are outside the zoomed view: the next three are flagged");

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

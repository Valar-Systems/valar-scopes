// The ghosts rule's arithmetic (include/PictureAge.h). The names are the registration's (REG_GHOSTS, section B2).
// Every refusal case sits beside an allowed case, so a RefuseOlder() that refuses everything, or a FreshForAlert()
// that allows nothing, cannot pass the file. A2/A3 are written against MAX_PICTURE_AGE_S, so they follow the number
// when the owner fixes it.
#include "../../include/PictureAge.h"
#include <cstdio>
static int checks = 0, failures = 0;
static void ck(bool ok, const char* w) { ++checks; if (!ok) { ++failures; std::printf("  FAIL  %s\n", w); } }
using namespace pictureage;

int main()
{
    std::printf("== picture age (the ghosts rule) ==\n");
    const long NOW = 1796700000L;   // a December 2026 epoch: the clock is set
    const long T = NOW - 8;         // the newest picture merged, 8 s old (the trace's median lag)

    std::printf("  ---- rule 1: snapshot time only moves forward\n");
    ck(RefuseOlder(T, T - 1609), "P1 the 21Z replay: a picture 1,609 s older than the newest merged is refused");
    ck(RefuseOlder(T, T - 1), "P2 a picture one second older than the newest merged is refused");
    ck(!RefuseOlder(T, T), "P3 the same t again (the same picture) merges");
    ck(!RefuseOlder(T, T + 5), "P4 a newer picture merges");
    ck(!RefuseOlder(0, T - 1609), "P5 nothing merged yet: the first picture merges, whatever its t");
    ck(!RefuseOlder(T, 0), "P6 no snapshot time (OpenSky, a local receiver): merges as before");
    ck(Advance(T, T + 5, NOW) == T + 5, "P7 a newer t the clock vouches for moves the mark");
    ck(Advance(T, NOW + 31, NOW) == T, "P8 a t 31 s ahead of the clock does not move the mark");
    ck(Advance(T, NOW + 30, NOW) == NOW + 30, "P9 a t exactly 30 s ahead of the clock does");
    ck(Advance(T, T + 5, 0) == T, "P10 no clock: the mark does not move");
    ck(Advance(T, T - 100, NOW) == T, "P11 an older t leaves the mark where it is");
    {
        const long m = Advance(T, NOW + 29, NOW);
        ck(m == NOW + 29 && !RefuseOlder(m, NOW + 40 - 8),
           "P12 after a t 29 s ahead moves the mark, an honest picture 40 s later still merges");
    }

    std::printf("  ---- the lag a picture arrives with\n");
    ck(LagMs(NOW, NOW - 1609) == 1609000u, "L1 a picture 1,609 s old arrives with a lag of 1,609,000 ms");
    ck(LagMs(0, NOW - 1609) == 0u, "L2 no clock: the lag cannot be known and is 0, as before");
    ck(LagMs(NOW, NOW + 5) == 0u, "L3 a t in the future: 0, as before");
    ck(LagMs(NOW, 1) == 0xFFFFFFFFu, "L4 a t from 1970 saturates; it never wraps to a small, fresh-looking age");

    std::printf("  ---- rules 2 and 3: Look up! and the auto card\n");
    ck(!FreshForAlert(1609000u, false), "A1 a contact from the 21Z picture (1,609 s on arrival) cannot fire");
    ck(!FreshForAlert(MAX_PICTURE_AGE_S * 1000u + 1000u, false), "A2 a picture one second over the limit cannot fire");
    ck(FreshForAlert(MAX_PICTURE_AGE_S * 1000u, false), "A3 a picture exactly at the limit can");
    ck(FreshForAlert(8000u, false), "A4 a picture 8 s old on arrival can");
    ck(!FreshForAlert(8000u, true), "A5 a fresh arrival, but the board is past Aging (an outage): cannot fire");
    ck(FreshForAlert(0u, false), "A6 lag unknown (no clock), not aging: can, as before");

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

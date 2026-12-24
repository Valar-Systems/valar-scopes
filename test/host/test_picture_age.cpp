// The ghosts rule's arithmetic (include/PictureAge.h). The names are the registration's (REG_GHOSTS, section B2).
// Every refusal case sits beside an allowed case, so a RefuseOlder() that refuses everything, or a FreshForAlert()
// that allows nothing, cannot pass the file. M and A cases are written against their limits (MAX_PICTURE_AGE_S, 120;
// ALERT_MAX_PICTURE_AGE_S, 60), so they follow the numbers; I1/I2 hold the two limits apart (REG_GHOSTS, B6).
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

    std::printf("  ---- a mark belongs to one place (a settings save can move the radar)\n");
    {
        // The firmware's own order at each answer: the mark for its place, rule 1, then Advance if it merges.
        struct Radar {
            long mark = 0; uint32_t place = 0;
            bool Answer(uint32_t from, long t, long now)
            {
                mark = MarkFor(mark, place, from);
                place = from;
                if (RefuseOlder(mark, t)) return false;
                mark = Advance(mark, t, now);
                return true;
            }
        };
        Radar a; a.Answer(1, T, NOW);
        ck(a.Answer(2, T - 25, NOW), "N1 after a save, the new place's first picture merges though it is 25 s older");
        Radar b; b.Answer(1, T, NOW);
        b.Answer(1, T + 5, NOW);        // asked for before the save, arrived after it: still the old place's
        ck(b.Answer(2, T - 25, NOW), "N2 ...and so it does when the old place's last picture arrived after the save");
        Radar c; c.Answer(1, T, NOW);
        ck(!c.Answer(1, T - 25, NOW), "N3 CONTROL: no save: an older picture of the same place is still refused");
        Radar d; d.Answer(1, T, NOW); d.Answer(2, T - 25, NOW);
        ck(!d.Answer(2, T - 60, NOW), "N4 CONTROL: in the new place too, once it has a picture of its own");
    }

    std::printf("  ---- the lag a picture arrives with\n");
    ck(LagMs(NOW, NOW - 1609) == 1609000u, "L1 a picture 1,609 s old arrives with a lag of 1,609,000 ms");
    ck(LagMs(0, NOW - 1609) == 0u, "L2 no clock: the lag cannot be known and is 0, as before");
    ck(LagMs(NOW, NOW + 5) == 0u, "L3 a t in the future: 0, as before");
    ck(LagMs(NOW, 1) == 0xFFFFFFFFu, "L4 a t from 1970 saturates; it never wraps to a small, fresh-looking age");

    std::printf("  ---- rule 2: the merge limit (120 s on arrival)\n");
    ck(RefuseTooOld(MAX_PICTURE_AGE_S * 1000u + 1000u), "M1 a picture one second over the merge limit is refused");
    ck(!RefuseTooOld(MAX_PICTURE_AGE_S * 1000u), "M2 a picture exactly at the merge limit merges");
    ck(!RefuseTooOld(0u), "M3 lag unknown (no clock): merges, as before");

    std::printf("  ---- the two limits are independent\n");
    ck(!RefuseTooOld(90000u), "I1 a picture 90 s old on arrival is merged");
    ck(!FreshForAlert(90000u, false), "I2 ...and the same 90 s picture raises no alert");

    std::printf("  ---- rules 3 and 4: Look up! and the auto card (the alert limit, 60 s on arrival)\n");
    ck(!FreshForAlert(1609000u, false), "A1 a contact from the 21Z picture (1,609 s on arrival) cannot fire");
    ck(!FreshForAlert(ALERT_MAX_PICTURE_AGE_S * 1000u + 1000u, false), "A2 one second over the alert limit cannot fire");
    ck(FreshForAlert(ALERT_MAX_PICTURE_AGE_S * 1000u, false), "A3 a picture exactly at the alert limit can");
    ck(FreshForAlert(8000u, false), "A4 a picture 8 s old on arrival can");
    ck(!FreshForAlert(8000u, true), "A5 a fresh arrival, but the board is past Aging (an outage): cannot fire");
    ck(FreshForAlert(0u, false), "A6 lag unknown (no clock), not aging: can, as before");

    std::printf("  ---- the clock a picture is judged by: the server's, from its own reply (H74)\n");
    {
        // TRUE is the true time, a picture 10 s old unless said otherwise. The board's clock is wrong by `ahead`; the
        // reply's Date is right. This is the firmware's order: now, the lag, rule 2, then the alert's limit.
        const long TRUE = NOW;
        auto lag = [&](long ahead, long age) { return LagMs(NowFor(TRUE, 0, TRUE + ahead), TRUE - age); };
        ck(FreshForAlert(lag(51, 10), false), "D1 clock 51 s fast: a 10 s old picture may still alert");
        ck(!RefuseTooOld(lag(111, 10)), "D2 clock 111 s fast: a 10 s old picture merges");
        ck(!RefuseTooOld(lag(130, 10)) && lag(130, 10) == 10000u, "D3 clock 130 s fast: it merges, and is 10 s old");
        ck(!RefuseTooOld(lag(3600, 10)), "D4 clock an hour fast: it merges");
        ck(RefuseTooOld(lag(130, 1609)), "D5 CONTROL: clock 130 s fast: the 1,609 s old picture is still refused");
        ck(RefuseTooOld(lag(-130, 1609)), "D6 CONTROL: clock 130 s slow: the 1,609 s old picture is still refused");
        ck(RefuseTooOld(LagMs(NowFor(TRUE, 0, 0), TRUE - 1609)), "D7 no clock at all: the 1,609 s old picture is refused");
        ck(NowFor(0, 5000, TRUE + 130) == TRUE + 130, "D8 no Date: the board's own clock decides, as before");
        ck(NowFor(TRUE, 60999, TRUE + 130) == TRUE + 60, "D9 a minute after the reply, now has moved a minute");
        ck(Advance(T, TRUE + 31, NowFor(TRUE, 0, TRUE + 3600)) == T, "D10 the mark is held to the server's time too");
    }

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

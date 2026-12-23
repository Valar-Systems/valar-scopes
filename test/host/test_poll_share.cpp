// The board's own share of a slower pace (include/PollCadence.h; docs/poll-share.md) in a DEVICE build. Rows P1 to P6,
// one line each, so test/host/sabotage_poll_share.py can require exactly the sabotaged rows to go red. The web build's
// row, P7, is test_poll_share_web.cpp's.
//
//   test_poll_share.exe      exit 0 all pass, 1 a check failed
#include <cstdio>
#include <vector>

#include "../../include/PollCadence.h"

static int checks = 0, failures = 0;
static void row(bool ok, const char* id, const char* what)
{
    ++checks;
    if (!ok) ++failures;
    std::printf("  %s  %s %s\n", ok ? "ok  " : "FAIL", id, what);
}

static const unsigned long ACTIVE = 5000, IDLE = 15000, NIGHT = 60000;
static const uint32_t OWN[] = {0u, 1u, 4999u, 5000u, 14999u, 37123u, 59999u, 60000u, 123456789u, 0xFFFFFFFFu};
static const unsigned long PACE[] = {1000, ACTIVE, IDLE, NIGHT, 90000};

// A pace that has been at `interval` for a while: looked at once, nothing pending.
static pollcadence::Pace At(unsigned long interval)
{
    pollcadence::Pace p;
    pollcadence::RequestDue(p, 0, interval, 0);
    return p;
}

// The loop's own use of the rule, one look every `step` ms: the request times of one board over `untilMs`.
// `before` runs the rule as it was, transcribed: due when the whole interval has passed.
static std::vector<unsigned long> Board(unsigned long startMs, unsigned long untilMs, unsigned long step, bool before,
                                        uint32_t own)
{
    const unsigned long FAST_FOR = 600000;   // idleAfterMs: a start counts as a touch
    std::vector<unsigned long> at;
    pollcadence::Pace p;
    unsigned long last = startMs - ACTIVE;   // Initialise(): the first one is due at once
    for (unsigned long now = startMs; now < untilMs; now += step) {
        const unsigned long iv = now - startMs <= FAST_FOR ? ACTIVE : NIGHT;
        const bool due = before ? now - last >= iv : pollcadence::RequestDue(p, now - last, iv, own);
        if (due) {
            last = now;
            at.push_back(now);
        }
    }
    return at;
}

// The fullest six seconds of the minute, as a percentage of all requests.
static double FullestSix(const std::vector<int>& perSecond)
{
    long all = 0, best = 0;
    for (int s = 0; s < 60; ++s) all += perSecond[s];
    for (int s = 0; s < 60; ++s) {
        long six = 0;
        for (int k = 0; k < 6; ++k) six += perSecond[(s + k) % 60];
        if (six > best) best = six;
    }
    return all ? 100.0 * (double)best / (double)all : 0.0;
}

int main()
{
    // P1: the first look, the same pace and a faster pace are due exactly when they were before.
    bool p1 = true;
    for (uint32_t own : OWN)
        for (unsigned long from : PACE) {
            for (unsigned long since : {0UL, 1UL, from / 2, from - 1, from, from + 1}) {
                pollcadence::Pace first;
                p1 &= pollcadence::RequestDue(first, since, from, own) == (since >= from);
                pollcadence::Pace same = At(from);
                p1 &= pollcadence::RequestDue(same, since, from, own) == (since >= from);
            }
            for (unsigned long to : PACE) {
                if (to >= from) continue;
                for (unsigned long since : {0UL, to - 1, to, to + 1, from}) {
                    pollcadence::Pace p = At(from);
                    p1 &= pollcadence::RequestDue(p, since, to, own) == (since >= to);
                }
            }
        }
    row(p1, "P1", "the first look, the same pace and a faster one are due exactly as before");

    // P2: a slower pace. The change is seen `seen` ms after the last request; from then on one look a millisecond around
    // the board's own share. Due at the later of the two, and never past one whole new interval.
    bool p2 = true;
    for (uint32_t own : OWN)
        for (unsigned long from : PACE)
            for (unsigned long to : PACE) {
                if (to <= from) continue;
                const unsigned long share = own % to;
                for (unsigned long seen : {1UL, from / 2, from - 1}) {
                    pollcadence::Pace p = At(from);
                    if (seen >= share) {
                        p2 &= pollcadence::RequestDue(p, seen, to, own);
                        continue;
                    }
                    p2 &= !pollcadence::RequestDue(p, seen, to, own);
                    p2 &= !pollcadence::RequestDue(p, share - 1, to, own);
                    p2 &= pollcadence::RequestDue(p, share, to, own);
                    p2 &= share < to;
                }
            }
    row(p2, "P2", "a slower pace waits the board's own share of it, never longer than one whole interval");

    // P3: after that request, whole intervals again.
    bool p3 = true;
    for (uint32_t own : OWN) {
        pollcadence::Pace p = At(ACTIVE);
        unsigned long since = ACTIVE - 1;   // the change, and on to the request it leads to, whenever that comes
        while (since < 3 * NIGHT && !pollcadence::RequestDue(p, since, NIGHT, own)) ++since;
        for (int i = 0; i < 3; ++i) {
            p3 &= !pollcadence::RequestDue(p, NIGHT - 1, NIGHT, own);
            p3 &= pollcadence::RequestDue(p, NIGHT, NIGHT, own);
        }
    }
    row(p3, "P3", "after that request the gaps are whole intervals again");

    // P4: a second change before the request. Own number 37,123: 2,123 of 5 s, 7,123 of 15 s, 37,123 of 60 s.
    bool p4 = true;
    const uint32_t me = 37123;
    pollcadence::Pace night = At(ACTIVE);
    p4 &= !pollcadence::RequestDue(night, 3000, IDLE, me);     // idle: 7,123 to wait
    p4 &= !pollcadence::RequestDue(night, 7122, IDLE, me);
    p4 &= !pollcadence::RequestDue(night, 7200, NIGHT, me);    // night came first: 37,123 to wait
    p4 &= !pollcadence::RequestDue(night, 37122, NIGHT, me);
    p4 &= pollcadence::RequestDue(night, 37123, NIGHT, me);
    pollcadence::Pace touched = At(ACTIVE);
    p4 &= !pollcadence::RequestDue(touched, 3000, NIGHT, me);
    p4 &= !pollcadence::RequestDue(touched, 4999, ACTIVE, me);   // a touch during the share: the fast pace, whole
    p4 &= pollcadence::RequestDue(touched, 5000, ACTIVE, me);
    row(p4, "P4", "another change before the request: the newest one decides, and a touch brings back the fast pace");

    // P5: 300 made-up boards that restart together, 0 to 3 s apart. Minutes 15 to 45 after the restart.
    const unsigned long BASE = 1000000, FROM = BASE + 15 * 60000UL, TO = BASE + 45 * 60000UL, STEP = 100;
    std::vector<int> today(60, 0), shared(60, 0);
    unsigned long longest = 0;
    int fewest = 1000, most = 0;
    for (int b = 0; b < 300; ++b) {
        char id[24];
        std::snprintf(id, sizeof id, "made-up-board-%d", b);
        const unsigned long start = BASE + (unsigned long)(b * 10);
        for (unsigned long t : Board(start, TO, STEP, true, 0))
            if (t >= FROM) ++today[(t / 1000) % 60];
        const std::vector<unsigned long> at = Board(start, TO, STEP, false, pollcadence::OwnNumber(id));
        int n = 0;
        for (size_t i = 0; i < at.size(); ++i) {
            if (i && at[i] - at[i - 1] > longest) longest = at[i] - at[i - 1];
            if (at[i] >= FROM) {
                ++shared[(at[i] / 1000) % 60];
                ++n;
            }
        }
        if (n < fewest) fewest = n;
        if (n > most) most = n;
    }
    const double before = FullestSix(today), after = FullestSix(shared);
    std::printf("        the fullest six seconds of the minute: before %.0f %%, now %.0f %% (even is 10 %%); longest gap %lu ms; "
                "%d to %d requests a board in 30 minutes\n", before, after, longest, fewest, most);
    row(before > 90.0 && after < 15.0 && longest <= NIGHT + STEP && fewest >= 29 && most <= 31, "P5",
        "boards that restart together spread over the minute, with no longer gap and no extra requests");

    // P6: the number itself.
    bool p6 = pollcadence::OwnNumber("made-up-board-1") == pollcadence::OwnNumber("made-up-board-1") &&
              pollcadence::OwnNumber("made-up-board-1") != pollcadence::OwnNumber("made-up-board-2") &&
              pollcadence::OwnNumber(nullptr) == pollcadence::OwnNumber("");
    int part[6] = {0, 0, 0, 0, 0, 0};
    for (int b = 0; b < 1000; ++b) {
        char id[24];
        std::snprintf(id, sizeof id, "made-up-board-%d", b);
        ++part[pollcadence::OwnNumber(id) % NIGHT / 10000];
    }
    for (int k = 0; k < 6; ++k) p6 &= part[k] >= 120 && part[k] <= 215;
    row(p6, "P6", "a board's number is its own, safe without an id, and spread over the minute");

    std::printf("poll share (device): %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

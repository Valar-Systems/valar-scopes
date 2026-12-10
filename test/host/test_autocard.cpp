// The auto card's decision (#427): which contact's card opens by itself, and when it closes. See include/AutoCard.h
// and the registration (_handoffs/map-client/427-autocard-20261208/REGISTRATION_427_AUTOCARD.txt, section 3), whose
// test names these are. Every veto has its own case, and every "none" case is paired with an "allowed" case beside
// it, so a Pick() that always answers none cannot pass the file.
#include "../../include/AutoCard.h"
#include "../../include/PictureAge.h"
#include <cstdio>
static int checks = 0, failures = 0;
static void ck(bool ok, const char* w) { ++checks; if (!ok) { ++failures; std::printf("  FAIL  %s\n", w); } }
using namespace autocard;

static Gate Open_()   // every veto clear: an auto card may open
{
    Gate g{};
    g.enabled = true; g.clockSynced = true; g.night = false;
    g.cardOpen = false; g.menuOpen = false; g.followOnScreen = false;
    g.cloudSource = true; g.staleLine = false;
    g.nowMs = 1000000; g.lastTouchMs = 0; g.haveLastCard = false; g.lastCardEndMs = 0;
    return g;
}
static const float OH = 3.0f;   // overheadKm: Look up!'s default, 3 km
static const Candidate ONE[] = { {1.0f, false, false, false} };

int main()
{
    std::printf("== auto card (#427) ==\n");

    std::printf("  ---- Pick: which contact\n");
    { const Candidate c[] = { {2.0f, false, false, false}, {1.0f, false, false, false}, {5.0f, false, false, false} };
      ck(Pick(Open_(), c, 3, OH) == 1, "A1 the nearest qualifying contact is chosen (closest first)"); }
    { const Candidate c[] = { {0.5f, true, false, false}, {2.0f, false, false, false} };
      ck(Pick(Open_(), c, 2, OH) == 1, "A2 a contact on the ground never qualifies, even when nearest"); }
    { const Candidate c[] = { {0.5f, false, true, false}, {2.0f, false, false, false} };
      ck(Pick(Open_(), c, 2, OH) == 1, "A3 once per pass: a contact already shown is skipped for the next nearest"); }

    std::printf("  ---- Pick: each veto\n");
    { Gate g = Open_(); g.enabled = false;        ck(Pick(g, ONE, 1, OH) == -1, "A4 switch off: none"); }
    { Gate g = Open_(); g.clockSynced = false;    ck(Pick(g, ONE, 1, OH) == -1, "A5 clock unsynced: none"); }
    { Gate g = Open_(); g.night = true;           ck(Pick(g, ONE, 1, OH) == -1, "A6 night: none"); }
    { Gate g = Open_(); g.lastTouchMs = g.nowMs - (TOUCH_QUIET_MS - 1);
      ck(Pick(g, ONE, 1, OH) == -1, "A7 touched 1 ms inside TOUCH_QUIET: none");
      g.lastTouchMs = g.nowMs - TOUCH_QUIET_MS;
      ck(Pick(g, ONE, 1, OH) == 0,  "A7 at exactly TOUCH_QUIET: allowed"); }
    { Gate g = Open_(); g.cardOpen = true;        ck(Pick(g, ONE, 1, OH) == -1, "A8 a card already open: none"); }
    { Gate g = Open_(); g.menuOpen = true;        ck(Pick(g, ONE, 1, OH) == -1, "A9 the reset menu open: none"); }
    { Gate g = Open_(); g.followOnScreen = true;  ck(Pick(g, ONE, 1, OH) == -1, "A10 Follow on screen: none"); }
    { Gate g = Open_(); g.haveLastCard = true; g.lastCardEndMs = g.nowMs - (GAP_MS - 1);
      ck(Pick(g, ONE, 1, OH) == -1, "A11 1 ms inside the gap: none");
      g.lastCardEndMs = g.nowMs - GAP_MS;
      ck(Pick(g, ONE, 1, OH) == 0,  "A11 at exactly the gap: allowed");
      g.haveLastCard = false; g.lastCardEndMs = g.nowMs;
      ck(Pick(g, ONE, 1, OH) == 0,  "A11 no auto card yet: the gap does not apply"); }

    std::printf("  ---- Pick: the distance boundary and the clock wrap\n");
    { const Candidate on[]  = { {OH, false, false, false} };
      const Candidate out[] = { {OH + 0.01f, false, false, false} };
      ck(Pick(Open_(), on, 1, OH) == 0,   "A12 exactly overheadKm qualifies (IsOverhead uses <=)");
      ck(Pick(Open_(), out, 1, OH) == -1, "A12 overheadKm + 0.01 does not"); }
    { Gate g = Open_(); g.lastTouchMs = 0xFFFFF000u; g.nowMs = 0x00000800u;   // 6,144 ms across the wrap
      ck(Pick(g, ONE, 1, OH) == -1, "A13 a touch just before the millis() wrap still blocks just after it");
      g.nowMs = g.lastTouchMs + TOUCH_QUIET_MS;                             // wraps to a small value
      ck(Pick(g, ONE, 1, OH) == 0,  "A13 ... and TOUCH_QUIET after it, across the wrap, allows"); }
    { const Candidate far[] = { {4.0f, false, false, false}, {9.0f, false, false, false} };
      ck(Pick(Open_(), far, 2, OH) == -1,    "A14 nobody inside the distance: none");
      ck(Pick(Open_(), nullptr, 0, OH) == -1, "A14 no contacts: none"); }

    // THE OWNER'S RULE (2026-12-08): the card opens only when "Look up!" could fire. tooOld is that answer, per contact:
    // a picture over 60 s old when it arrived, or a board past 75 s without data (include/PictureAge.h).
    std::printf("  ---- Pick: the same age rule as Look up!\n");
    { const Candidate c[] = { {0.5f, false, false, true}, {2.0f, false, false, false} };
      ck(Pick(Open_(), c, 2, OH) == 1, "AG1 the nearest is too old: skipped for the next fresh one"); }
    { const Candidate c[] = { {1.0f, false, false, true} };
      ck(Pick(Open_(), c, 1, OH) == -1, "AG2 only a too-old contact: none"); }
    { const Candidate c[] = { {1.0f, false, false, false} };
      ck(Pick(Open_(), c, 1, OH) == 0, "AG3 CONTROL: the same contact, fresh: its card opens"); }
    { // through the rule itself: 90 s old on arrival is merged (under the 120 s limit) and still opens no card.
      const uint32_t lagMs = 90000;
      const Candidate c[] = { {1.0f, false, false, !pictureage::FreshForAlert(lagMs, false)} };
      ck(Pick(Open_(), c, 1, OH) == -1, "AG4 a picture 90 s old on arrival: none"); }

    // THE OWNER, STRICTER (2026-12-10): no card while the STALE line shows, and for v21 none on an own-receiver or OpenSky
    // board. Each beside the same contact with that one thing the other way.
    std::printf("  ---- Pick: the STALE line and the source\n");
    { Gate g = Open_(); g.staleLine = true;       ck(Pick(g, ONE, 1, OH) == -1, "AL1 the STALE line shows: none");
      g.staleLine = false;                        ck(Pick(g, ONE, 1, OH) == 0,  "AL2 CONTROL: the same contact, the line gone: opens"); }
    { Gate g = Open_(); g.cloudSource = false;    ck(Pick(g, ONE, 1, OH) == -1, "AS1 an own-receiver or OpenSky board: none");
      g.cloudSource = true;                       ck(Pick(g, ONE, 1, OH) == 0,  "AS2 CONTROL: a Blipscope Cloud board, live data: opens"); }

    std::printf("  ---- ShouldClose\n");
    const uint32_t T0 = 5000000;
    { Open o{T0, false};
      ck(!ShouldClose(o, T0 + DWELL_MS - 1, true, 1.0f, OH), "C1 untouched: still open 1 ms before DWELL");
      ck( ShouldClose(o, T0 + DWELL_MS,     true, 1.0f, OH), "C1 untouched: closes at DWELL");
      ck( ShouldClose(o, T0 + 1000, true, OH + 0.1f, OH),    "C2 untouched: closes early when the contact leaves the distance");
      ck(!ShouldClose(o, T0 + 1000, true, OH, OH),           "C2 ... but not while it is exactly at the distance");
      ck( ShouldClose(o, T0 + 1000, false, 1.0f, OH),        "C3 untouched: closes early when the contact is no longer tracked"); }
    { Open o{T0, true};
      ck(!ShouldClose(o, T0 + 10 * DWELL_MS, true, 1.0f, OH), "C4 touched: not closed by time");
      ck(!ShouldClose(o, T0 + 1000, true, OH + 5.0f, OH),     "C4 touched: not closed by distance");
      ck(!ShouldClose(o, T0 + 1000, false, 1.0f, OH),         "C4 touched: not closed by the contact leaving the feed"); }

    std::printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

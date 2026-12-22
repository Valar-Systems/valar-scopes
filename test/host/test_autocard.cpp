// The auto card's decision (#427): which contact's card opens by itself, and when it closes. See include/AutoCard.h
// and the registration (_handoffs/map-client/427-autocard-20261208/REGISTRATION_427_AUTOCARD.txt, section 3), whose
// test names these are. Every veto has its own case, and every "none" case is paired with an "allowed" case beside
// it, so a Pick() that always answers none cannot pass the file.
#include "../../include/AutoCard.h"
#include "../../include/PhotoCaption.h"
#include "../../include/PictureAge.h"
#include <cmath>
#include <cstdio>
#include <cstring>
static int checks = 0, failures = 0;
static void ck(bool ok, const char* w) { ++checks; if (!ok) { ++failures; std::printf("  FAIL  %s\n", w); } }
using namespace autocard;

static bool Says(const char* url, const char* want)   // the photo page's caption for a library photo at this address
{
    char out[photocaption::SIZE];
    photocaption::Write(out, url);
    return std::strcmp(out, want) == 0;
}
static int RowPx(int screen)   // CaptionForDisc's room in src/AircraftManager.cpp: the hint row's lowest pixels, inside the ring
{
    const int r = screen / 2 - 1, dy = (screen - 22 + 8 - 1) - (screen / 2 - 1);
    return 2 * (int)std::sqrt((float)(r * r - dy * dy)) - 4;
}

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
static const Photo R = Photo::Ready, U = Photo::Unknown, N = Photo::None;
static const int NONE = -1;      // no plane's photo is being loaded
static const Candidate ONE[] = { {1.0f, false, false, false, R} };

int main()
{
    std::printf("== auto card (#427) ==\n");

    std::printf("  ---- Pick: which contact\n");
    { const Candidate c[] = { {2.0f, false, false, false, R}, {1.0f, false, false, false, R}, {5.0f, false, false, false, R} };
      ck(Pick(Open_(), c, 3, OH, NONE).index == 1, "A1 the nearest qualifying contact is chosen (closest first)"); }
    { const Candidate c[] = { {0.5f, true, false, false, R}, {2.0f, false, false, false, R} };
      ck(Pick(Open_(), c, 2, OH, NONE).index == 1, "A2 a contact on the ground never qualifies, even when nearest"); }
    { const Candidate c[] = { {0.5f, false, true, false, R}, {2.0f, false, false, false, R} };
      ck(Pick(Open_(), c, 2, OH, NONE).index == 1, "A3 once per pass: a contact already shown is skipped for the next nearest"); }

    std::printf("  ---- Pick: each veto\n");
    { Gate g = Open_(); g.enabled = false;        ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A4 switch off: none"); }
    { Gate g = Open_(); g.clockSynced = false;    ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A5 clock unsynced: none"); }
    { Gate g = Open_(); g.night = true;           ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A6 night: none"); }
    { Gate g = Open_(); g.lastTouchMs = g.nowMs - (TOUCH_QUIET_MS - 1);
      ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A7 touched 1 ms inside TOUCH_QUIET: none");
      g.lastTouchMs = g.nowMs - TOUCH_QUIET_MS;
      ck(Pick(g, ONE, 1, OH, NONE).index == 0,  "A7 at exactly TOUCH_QUIET: allowed"); }
    { Gate g = Open_(); g.cardOpen = true;        ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A8 a card already open: none"); }
    { Gate g = Open_(); g.menuOpen = true;        ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A9 the reset menu open: none"); }
    { Gate g = Open_(); g.followOnScreen = true;  ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A10 Follow on screen: none"); }
    { Gate g = Open_(); g.haveLastCard = true; g.lastCardEndMs = g.nowMs - (GAP_MS - 1);
      ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A11 1 ms inside the gap: none");
      g.lastCardEndMs = g.nowMs - GAP_MS;
      ck(Pick(g, ONE, 1, OH, NONE).index == 0,  "A11 at exactly the gap: allowed");
      g.haveLastCard = false; g.lastCardEndMs = g.nowMs;
      ck(Pick(g, ONE, 1, OH, NONE).index == 0,  "A11 no auto card yet: the gap does not apply"); }

    std::printf("  ---- Pick: the distance boundary and the clock wrap\n");
    { const Candidate on[]  = { {OH, false, false, false, R} };
      const Candidate out[] = { {OH + 0.01f, false, false, false, R} };
      ck(Pick(Open_(), on, 1, OH, NONE).index == 0,   "A12 exactly overheadKm qualifies (IsOverhead uses <=)");
      ck(Pick(Open_(), out, 1, OH, NONE).index == -1, "A12 overheadKm + 0.01 does not"); }
    { Gate g = Open_(); g.lastTouchMs = 0xFFFFF000u; g.nowMs = 0x00000800u;   // 6,144 ms across the wrap
      ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A13 a touch just before the millis() wrap still blocks just after it");
      g.nowMs = g.lastTouchMs + TOUCH_QUIET_MS;                             // wraps to a small value
      ck(Pick(g, ONE, 1, OH, NONE).index == 0,  "A13 ... and TOUCH_QUIET after it, across the wrap, allows"); }
    { const Candidate far[] = { {4.0f, false, false, false, R}, {9.0f, false, false, false, R} };
      ck(Pick(Open_(), far, 2, OH, NONE).index == -1,    "A14 nobody inside the distance: none");
      ck(Pick(Open_(), nullptr, 0, OH, NONE).index == -1, "A14 no contacts: none"); }
    // 75 were tracked at once on a bench board (2026-12-07): more than one answer's MAX_AIRCRAFT, since a contact that has
    // left the feed is kept for a while. The nearest may be the last one listed (the order is by address).
    { Candidate c[75];
      for (int i = 0; i < 75; ++i) c[i] = {2.0f + 0.01f * (float)i, false, false, false, R};
      c[74].distKm = 1.0f;
      ck(Pick(Open_(), c, 75, OH, NONE).index == 74, "A15 75 contacts, the nearest listed last: it is chosen"); }
    // A board left untouched past 2^31 ms (24.86 days): the signed difference turns negative, which once read as a stamp
    // newer than now and vetoed every card until the next touch. A stamp a few ms newer than now is real (it is taken later
    // in the same loop) and must still block: the controls.
    { Gate g = Open_(); g.lastTouchMs = 0; g.nowMs = 0x80000000u + 1000u;
      ck(Pick(g, ONE, 1, OH, NONE).index == 0,  "A16 untouched for 2^31 ms + 1 s: allowed");
      g.lastTouchMs = g.nowMs + 5;
      ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A16 CONTROL: a touch stamped 5 ms after now still blocks"); }
    { Gate g = Open_(); g.nowMs = 0x80000000u + 1000u; g.lastTouchMs = g.nowMs - TOUCH_QUIET_MS;
      g.haveLastCard = true; g.lastCardEndMs = 0;
      ck(Pick(g, ONE, 1, OH, NONE).index == 0,  "A17 no auto card for 2^31 ms + 1 s: the gap allows");
      g.lastCardEndMs = g.nowMs + 5;
      ck(Pick(g, ONE, 1, OH, NONE).index == -1, "A17 CONTROL: a card end stamped 5 ms after now still blocks"); }

    // THE OWNER'S RULE (2026-12-08): the card opens only when "Look up!" could fire. tooOld is that answer, per contact:
    // a picture over 60 s old when it arrived, or a board past 75 s without data (include/PictureAge.h).
    std::printf("  ---- Pick: the same age rule as Look up!\n");
    { const Candidate c[] = { {0.5f, false, false, true, R}, {2.0f, false, false, false, R} };
      ck(Pick(Open_(), c, 2, OH, NONE).index == 1, "AG1 the nearest is too old: skipped for the next fresh one"); }
    { const Candidate c[] = { {1.0f, false, false, true, R} };
      ck(Pick(Open_(), c, 1, OH, NONE).index == -1, "AG2 only a too-old contact: none"); }
    { const Candidate c[] = { {1.0f, false, false, false, R} };
      ck(Pick(Open_(), c, 1, OH, NONE).index == 0, "AG3 CONTROL: the same contact, fresh: its card opens"); }
    { // through the rule itself: 90 s old on arrival is merged (under the 120 s limit) and still opens no card.
      const uint32_t lagMs = 90000;
      const Candidate c[] = { {1.0f, false, false, !pictureage::FreshForAlert(lagMs, false), R} };
      ck(Pick(Open_(), c, 1, OH, NONE).index == -1, "AG4 a picture 90 s old on arrival: none"); }

    // THE OWNER, STRICTER (2026-12-10): no card while the STALE line shows, and for v21 none on an own-receiver or OpenSky
    // board. Each beside the same contact with that one thing the other way.
    std::printf("  ---- Pick: the STALE line and the source\n");
    { Gate g = Open_(); g.staleLine = true;       ck(Pick(g, ONE, 1, OH, NONE).index == -1, "AL1 the STALE line shows: none");
      g.staleLine = false;                        ck(Pick(g, ONE, 1, OH, NONE).index == 0,  "AL2 CONTROL: the same contact, the line gone: opens"); }
    { Gate g = Open_(); g.cloudSource = false;    ck(Pick(g, ONE, 1, OH, NONE).index == -1, "AS1 an own-receiver or OpenSky board: none");
      g.cloudSource = true;                       ck(Pick(g, ONE, 1, OH, NONE).index == 0,  "AS2 CONTROL: a Blipscope Cloud board, live data: opens"); }

    // THE OWNER (2026-12-10): "No photo for that plane: no card opens." Ready = decoded and in memory, so the card opens
    // with its photo or not at all; Unknown = load it first; None = the library has none, or it failed this pass.
    std::printf("  ---- Pick: the photo\n");
    { const Candidate c[] = { {0.5f, false, false, false, N}, {2.0f, false, false, false, R} };
      const Choice k = Pick(Open_(), c, 2, OH, NONE);
      ck(k.index == 1 && k.open, "AP1 the nearest has no photo: the next nearest, ready, opens"); }
    { const Candidate c[] = { {1.0f, false, false, false, N} };
      const Choice k = Pick(Open_(), c, 1, OH, NONE);
      ck(k.index == -1 && !k.open, "AP2 only a plane with no photo: none"); }
    { const Candidate c[] = { {1.0f, false, false, false, U} };
      const Choice k = Pick(Open_(), c, 1, OH, NONE);
      ck(k.index == 0 && !k.open, "AP3 its photo is not loaded yet: chosen, and not open"); }
    { const Candidate c[] = { {1.0f, false, false, false, R} };
      const Choice k = Pick(Open_(), c, 1, OH, NONE);
      ck(k.index == 0 && k.open, "AP4 CONTROL: the same plane, its photo ready: opens"); }
    { const Candidate c[] = { {0.5f, false, false, false, U}, {2.0f, false, false, false, U} };
      const Choice k = Pick(Open_(), c, 2, OH, 1);
      ck(k.index == 1 && !k.open, "AP5 the plane whose photo is being loaded is kept, though another is nearer now"); }
    { const Candidate c[] = { {0.5f, false, false, false, U}, {OH + 1.0f, false, false, false, R} };
      ck(Pick(Open_(), c, 2, OH, 1).index == 0, "AP6 the plane being loaded has left the distance: the nearest again"); }
    { const Candidate c[] = { {2.0f, false, false, false, U}, {0.5f, false, false, false, N} };
      const Choice k = Pick(Open_(), c, 2, OH, 1);
      ck(k.index == 0 && !k.open, "AP7 the plane being loaded turned out to have no photo: the next"); }
    { Gate g = Open_(); g.lastTouchMs = g.nowMs - 1000;
      const Candidate c[] = { {1.0f, false, false, false, R} };
      const Choice k = Pick(g, c, 1, OH, 0);
      ck(k.index == -1 && !k.open, "AP8 the photo is ready but the screen was touched 1 s ago: none"); }

    std::printf("  ---- ShouldClose\n");
    const uint32_t T0 = 5000000;
    { Open o{T0, false};
      ck(!ShouldClose(o, T0 + DWELL_MS - 1, true), "C1 untouched: still open 1 ms before DWELL");
      ck( ShouldClose(o, T0 + DWELL_MS,     true), "C1 untouched: closes at DWELL");
      ck( ShouldClose(o, T0 + 1000, false),        "C3 untouched: closes early when the contact is no longer tracked"); }
    { Open o{T0, true};
      ck(!ShouldClose(o, T0 + 10 * DWELL_MS, true), "C4 touched: not closed by time");
      ck(!ShouldClose(o, T0 + 1000, false),         "C4 touched: not closed by the contact leaving the feed"); }
    // The owner, 2026-12-10: "It stays for 15 seconds". The one value, written once more here so a change is deliberate.
    ck(DWELL_MS == 15000, "CD1 an untouched auto card stays 15 s");

    // The addresses are the server's: cloudUrl + "/api/v1/blipscope/photo/" + deriveBlobKey's "photo:<target>-<8 hex>"
    // (check_autocard_open.py's S15 reads both from proxy/src, and every target in the library's own manifest).
    std::printf("  ---- the photo page's caption: the type in the picture\n");
    const char* const AT = "https://example.com/api/v1/blipscope/photo/photo:";
    char url[96];
    const char* const types[] = {"B739", "A320", "A10", "B2", "C30J"};
    for (const char* t : types) {
        char want[photocaption::SIZE];
        std::snprintf(url, sizeof url, "%s%s-0a1b2c3d", AT, t);
        std::snprintf(want, sizeof want, "stock photo: %s", t);
        ck(Says(url, want), "PC1 the caption is \"stock photo: \" and the type in the address, 2 to 4 letters");
    }
    ck(Says("https://example.com/api/v1/blipscope/photo/photo:C182-0a1b2c3d", "stock photo: C182"),
       "PC2 a borrowed photo (a C82S shows the C182's) is captioned with the photo's type");
    const char* const none[] = {
        "", "https://example.com/api/v1/blipscope/photo/photo:abc123-0a1b2c3d", "https://example.com/api/v1/blipscope/photo/photo:A1B2C3-0a1b2c3d",
        "https://example.com/api/v1/blipscope/photo/photo:B-0a1b2c3d", "https://example.com/api/v1/blipscope/photo/photo:-0a1b2c3d",
        "https://example.com/api/v1/blipscope/photo/photo:b739-0a1b2c3d", "https://example.com/api/v1/blipscope/photo/photo:B739",
        "https://example.com/api/v1/blipscope/photo/photo:B739_0a1b2c3d", "https://example.com/pictures/B739-0a1b2c3d.jpg",
    };
    for (const char* u : none)
        ck(Says(u, "stock photo"), "PC3 no type in the address: the plain caption, never a wrong type");
    ck(Says(nullptr, "stock photo"), "PC3 no address at all: the plain caption");
    const int screens[] = {240, 412, 480};
    for (int screen : screens)
        ck(6 * (int)std::strlen("stock photo: B739") <= RowPx(screen), "PC4 the longest caption fits the round glass on every panel");
    ck(6 * (int)std::strlen("representative photo") > RowPx(240), "PC4 CONTROL: the old long caption does not fit the 240 px glass");

    // (check_autocard_open.py's S16 reads pk, and that both pages ask this and nothing else.)
    std::printf("  ---- which photos are captioned\n");
    ck(photocaption::Shows(true, "B739"), "PC5 a library photo of a known type is captioned");
    ck(!photocaption::Shows(false, "B739"), "PC5 an aircraft's own photo is not");
    ck(!photocaption::Shows(false, ""), "PC6 Santa's card (no type code, his own picture) is not captioned");
    ck(!photocaption::Shows(true, ""), "PC6 ... not even if his picture were sent as a library photo");
    ck(!photocaption::Shows(true, nullptr), "PC6 ... nor with no type at all");

    std::printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

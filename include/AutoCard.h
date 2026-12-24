#pragma once
#include <stdint.h>

/**
 * THE AUTO CARD (#427): the card of a contact passing inside the Look up! distance opens by itself, silently, and
 * closes by itself. The owner's ruling (2026-12-07 04:12Z + 04:13Z) and the registration
 * (_handoffs/map-client/427-autocard-20261208/REGISTRATION_427_AUTOCARD.txt) are the spec; this header is the rule,
 * and AircraftManager only gathers its inputs and acts on its answer. Pure: no Arduino type, so the host tests
 * (test/host/test_autocard.cpp) exercise exactly the code the board runs.
 *
 * DEVICE-INITIATED, so it yields to everything the owner is doing (CLAUDE.md: "a rule that fires identically on a
 * device-initiated and a customer-initiated path is almost certainly wrong on one of them"): never while the owner is
 * touching, never over a card, the reset menu or the Follow face, never at night, never inside the gap after the last
 * auto card. A touch on an open auto card makes it the owner's card, and from then on nothing here closes it.
 *
 * STRICTER THAN "Look up!" (the owner, 2026-12-10): no card opens while the STALE line shows, and for v21 none opens on a
 * board fed by its own receiver or by OpenSky. A card already open keeps its own end. Taps are not affected.
 *
 * THE PHOTO ONLY (the owner, 2026-12-10): the card opens with its photo already on it, or not at all. So the choice has two
 * steps: the plane whose photo to load, and, once that photo is in memory, the card. Nothing shows in between. A tap on
 * the photo turns to the details, as on a tapped card.
 */
namespace autocard {

/** The firmware default for the lookup-card switch: ON for everyone, existing owners included. The key is new (no
 *  release image ever wrote it), so this default reaches every device with no ConfigMigration step; read it through
 *  configmigration::ResolveToggle and nothing else, on the device and on the config page alike. A later change of
 *  this default needs a ConfigMigration entry (a default only reaches keys that were never saved).
 *  Not in the web build, which compiles this code too: it says lookup-card "false" in writing (the owner, 2026-12-23:
 *  the website only, not the screens), and the website's page turns it on for itself.
 *  tools/web-renderer/check_autocard_off.mjs (run by build.sh) refuses a web build that does not say so. */
constexpr bool DEFAULT_ON = true;

/** How long an untouched auto card stays: 15 s from its photo being on the screen, decided by the owner 2026-12-10 (it was
 *  30 s). The card opens with its photo, so that is 15 s from opening. THE ONE VALUE: the settings page prints it from
 *  here, and check_autocard_open.py (S11) holds README.md and the release note to it. */
constexpr uint32_t DWELL_MS = 15000;
/** The minimum gap between one auto card closing and the next opening: 2 min, decided by the owner 2026-12-08 as the
 *  same count proposed it (rule P-G): the smallest gap at which cards fill at most 20% of a daylight hour next to a
 *  big airport (16.5% at 120 s, 24.3% at 60 s). */
constexpr uint32_t GAP_MS = 120000;
/** "Not while touching": no auto card until this long after the last touch sample (assumption A4, not sized). */
constexpr uint32_t TOUCH_QUIET_MS = 15000;

/** One contact, as the decision needs it. distKm is IsOverhead()'s distance, from the dead-reckoned position.
 *  tooOld is "Look up!"'s own age rule (the owner, 2026-12-08: the auto card follows the same rule): a cloud picture
 *  over 60 s old when it arrived, or a board past 75 s without data (include/PictureAge.h). */
/** What the board has of a plane's photo. Ready: decoded and in memory, so the card draws it on its first frame. None: the
 *  library has none, or it failed this pass, or the plane's lookup is waiting out a failure. Unknown: the rest; load it. */
enum class Photo : uint8_t { Unknown, Ready, None };

struct Candidate {
    float distKm;
    bool onGround;
    bool firedThisPass;   // its auto card already opened in this tracking session ("once per pass")
    bool tooOld;          // "Look up!" may not fire for it now: !AircraftManager::PictureFreshForAlert
    Photo photo;          // AircraftManager::AutoCardPhoto
};

/** Pick's answer: which contact, or -1. open: its photo is ready, so its card opens now; otherwise its photo is to be loaded. */
struct Choice {
    int index;
    bool open;
};

/** Everything that can veto an auto card right now. */
struct Gate {
    bool enabled;          // the lookup-card switch
    bool clockSynced;      // night cannot be judged without a clock: no card until it syncs (A3)
    bool night;            // isNightNow() at the radar centre
    bool cardOpen;         // any detail card already up
    bool menuOpen;         // the reset menu or a destructive confirmation
    bool followOnScreen;   // the Follow face is showing, whoever raised it (A5)
    bool cloudSource;      // the planes come from Blipscope Cloud; false on an own-receiver or OpenSky board
    bool staleLine;        // the STALE line shows, in any of its wordings (AircraftManager::StaleLineShows)
    uint32_t nowMs;
    uint32_t lastTouchMs;  // the one touch clock (lastTouchActivityMs)
    bool haveLastCard;     // an auto card has closed since boot
    uint32_t lastCardEndMs;
};

/** Signed elapsed time, so a millis() wrap between the two stamps reads as the small interval it is. */
inline int32_t Since(uint32_t now, uint32_t then) { return (int32_t)(now - then); }

/**
 * Whether a stamp is recent: less than limit ago, or a little NEWER than now (the touch and card-end stamps are millis()
 * taken later in the same loop than the caller's now, which is why Since is signed). Past 2^31 ms (24.86 days) Since turns
 * negative; read as "newer than now", that vetoed every auto card on a board left untouched that long, until the next touch
 * (5c's review of #943). So only a newer stamp under the limit counts.
 */
inline bool Recent(uint32_t now, uint32_t then, uint32_t limit)
{
    const int32_t d = Since(now, then);
    return d > -(int32_t)limit && d < (int32_t)limit;
}

/**
 * The contact to show. Closest first among the contacts that qualify: airborne, within overheadKm (<=, as IsOverhead), not
 * already shown this pass, one "Look up!" may fire for now, and not without a photo. loading is the contact whose photo was
 * being loaded at the last check, or -1: it is kept while it still qualifies, so that two planes crossing over cannot keep
 * throwing each other's photo out. Every gate is asked at every check, so also at the moment the card opens.
 */
inline Choice Pick(const Gate& g, const Candidate* c, int n, float overheadKm, int loading)
{
    const Choice none = {-1, false};
    if (!g.enabled || !g.clockSynced || g.night) return none;
    if (g.cardOpen || g.menuOpen || g.followOnScreen) return none;
    if (!g.cloudSource) return none;
    if (g.staleLine) return none;
    if (Recent(g.nowMs, g.lastTouchMs, TOUCH_QUIET_MS)) return none;
    if (g.haveLastCard && Recent(g.nowMs, g.lastCardEndMs, GAP_MS)) return none;
    int best = -1;
    for (int i = 0; i < n; ++i) {
        if (c[i].onGround || c[i].firedThisPass || c[i].tooOld) continue;
        if (c[i].photo == Photo::None) continue;
        if (!(c[i].distKm <= overheadKm)) continue;   // a NaN distance never qualifies
        if (i == loading) { best = i; break; }
        if (best < 0 || c[i].distKm < c[best].distKm) best = i;
    }
    return Choice{best, best >= 0 && c[best].photo == Photo::Ready};
}

/** An open auto card. touched turns true at the first touch sample after it opened, and stays true. */
struct Open {
    uint32_t openedMs;
    bool touched;
};

/**
 * Whether an open auto card closes now. Untouched, it closes at DWELL_MS, whether or not its contact has left the distance by
 * then ("It stays for 15 seconds", the owner, 2026-12-10), or when the contact is no longer tracked (present), since there
 * is then nothing to draw. Touched, it is the owner's card: never closed here (the ordinary card rules still apply to it).
 */
inline bool ShouldClose(const Open& o, uint32_t nowMs, bool present)
{
    if (o.touched) return false;
    if (!present) return true;
    return Since(nowMs, o.openedMs) >= (int32_t)DWELL_MS;
}

}  // namespace autocard

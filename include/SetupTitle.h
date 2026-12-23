#pragma once
// THE SETUP SCREEN'S ONE TITLE LINE (v21). Pure, so test/host/test_wifi_qr.cpp can ask it.
//
// The setup screen is a Wi-Fi QR, the hotspot name, and ONE small title line above the QR (BootScreen.h). Before v21 the
// title said "SETUP" unless someone had typed a password into the setup page and it failed, when it said why (JoinFailure.h).
// That left a unit whose SAVED network has gone (a new router, a new password, a move) on a screen saying "SETUP": setup()
// never returns while the saved network cannot be joined, so the Connect screen's Reset, which the quick-start card names,
// is never reached. The title now says what happened; the QR under it is the way out (join the hotspot, pick the new
// network). Found by the buyer-path walk of 2026-12-22 (valarscopes-screen, finding 1).
//
// THE ROOM IS MEASURED, NOT ASSUMED. On the 1.28" (240 px) the title row holds 22 characters of the 5x7 font with the
// widest-case hotspot name (the product name, a dash, six F's) still in its real font; at 23 the name drops to the 5x7 font, and a
// two-line title does not fit there at all. test_wifi_qr.cpp sweeps every string this file can return on every panel,
// so a longer wording fails the build rather than the glass.
#include <stdint.h>

#include "JoinFailure.h"

namespace setuptitle
{

/// The words for a unit that has saved Wi-Fi it cannot reach. THE OWNER'S WORDING (his 4 PM list, 2026-12-22): if he words
/// it differently, only this string changes.
constexpr const char* CANT_REACH = "CAN'T REACH WI-FI";
constexpr const char* SETUP = "SETUP";
/// While the unit tries the network just typed at the setup page. The owner's word (2026-12-23).
constexpr const char* JOINING = "JOINING...";

enum class Kind : uint8_t { Setup, CantReach, LastFailure };

/// In the order it is decided. A failure someone just caused at the setup page is the most specific thing to say; then a
/// saved network that could not be joined (the only reason the setup screen is up when credentials exist); then first setup.
inline Kind Choose(bool haveSavedCredentials, uint8_t persistedReason)
{
    if (persistedReason != 0) return Kind::LastFailure;
    if (haveSavedCredentials) return Kind::CantReach;
    return Kind::Setup;
}

/// The line itself. Every return is a string literal, so the setup watcher may keep the pointer.
inline const char* Text(Kind k, uint8_t persistedReason)
{
    switch (k) {
        case Kind::LastFailure: return joinfail::AdviceFor(joinfail::Classify(persistedReason)).l0;
        case Kind::CantReach:   return CANT_REACH;
        case Kind::Setup:
        default:                return SETUP;
    }
}

/// Amber when something went wrong, green for first setup.
inline bool Amber(Kind k) { return k != Kind::Setup; }

/// What the setup screen shows NOW, while the portal is up (the owner's fix 2, 2026-12-22).
///
/// A password typed at the setup page that fails used to change nothing on the glass: WiFiManager keeps the portal open and
/// calls nothing on a failed join. The setup watcher now asks this every poll. WHEN a failure may be named, and which, is
/// JoinFailure.h's SaveAttempt.
///
/// BETWEEN A SAVE AND ITS VERDICT the title is JOINING... Not the title from before the Save: after a restart that can be a
/// stored WRONG PASSWORD, and it would stay up while the right password joins.
struct Shown {
    const char* title;     ///< a string literal (the setup watcher keeps the pointer)
    bool amber;
    bool failedSinceSave;  ///< the title is a failure that happened after a Save at the setup page
};

inline Shown Current(bool saved, uint8_t persistedReason, bool saveSeen, joinfail::Verdict v)
{
    if (saveSeen && v.given()) return { Text(Kind::LastFailure, v.reason), true, true };
    if (saveSeen) return { JOINING, false, false };
    const Kind k = Choose(saved, persistedReason);
    return { Text(k, persistedReason), Amber(k), false };
}

/// May "Phone connected" replace the title now? NOT WHILE THE UNIT IS JOINING: a phone can come back to the hotspot by itself
/// then (shown on the bench, 2026-12-23), and that screen would cover JOINING... and what follows it. Before a Save and
/// after a verdict it may: someone is about to type.
inline bool PhoneMayCover(bool saveSeen, joinfail::Verdict v) { return !saveSeen || v.given(); }

}  // namespace setuptitle

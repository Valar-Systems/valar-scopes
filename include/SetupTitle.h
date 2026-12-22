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
/// A password typed at the setup page that fails used to change nothing on the glass: WiFiManager keeps the portal open
/// and calls nothing on a failed join (its save callback runs only after a successful one), so the buyer who mistyped saw
/// "SETUP" and no reason. The setup watcher now asks this every poll. Once a Save has been made, a join failure recorded
/// AFTER it replaces the title, and the portal stays open so they can retype at once.
///
/// "AFTER" is the whole rule. A reason recorded before the Save -- the boot join that put the unit here, a background
/// retry of a saved network -- is what the title already says, and must never repaint it.
///
/// WHICH failure: the one JoinFailure.h HOLDS for this Save -- the first classified reason since it (else the latest
/// unclassified one). Not the latest reason: our own disconnects after a rejected password record ASSOC_LEAVE (8), and
/// naming that turned WRONG PASSWORD into COULD NOT CONNECT (screen's review of bb503802).
struct Shown {
    const char* title;     ///< a string literal (the setup watcher keeps the pointer)
    bool amber;
    bool failedSinceSave;  ///< the title is a failure that happened after a Save at the setup page
};

/// The reason sequence (joinfail::ReasonSeq) moves by one per recorded reason, so "a reason since the Save" is a
/// different value from the one taken at the Save. Not "greater": the counter wraps, and any change is a new reason.
inline bool FailedSinceSave(bool saveSeen, uint32_t seqAtSave, uint32_t seqNow)
{
    return saveSeen && seqNow != seqAtSave;
}

/// heldReason is joinfail::HeldReason(). It is 0 in one narrow race -- a reason whose count lands after the Save but was
/// held under the previous one -- and then the pre-save title stays until the next reason, rather than naming reason 0.
inline Shown Current(bool saved, uint8_t persistedReason, bool saveSeen, uint32_t seqAtSave, uint32_t seqNow,
                     uint8_t heldReason)
{
    if (FailedSinceSave(saveSeen, seqAtSave, seqNow) && heldReason != 0)
        return { Text(Kind::LastFailure, heldReason), true, true };
    const Kind k = Choose(saved, persistedReason);
    return { Text(k, persistedReason), Amber(k), false };
}

}  // namespace setuptitle

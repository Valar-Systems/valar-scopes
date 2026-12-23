#pragma once

#include <stdint.h>

/* ============================================================================
 * WHY A JOIN FAILED, SAID TO THE PERSON STANDING THERE.
 *
 * THE INCIDENT. A customer entered the wrong Wi-Fi password on the setup page.
 * The page said "saving" and raised nothing. The device then failed to join and
 * showed:
 *
 *     No Wi-Fi
 *     Retrying...
 *
 * for 1.5 s, and rebooted. It did that forever. Two days of investigation
 * followed -- a suspected antenna fault, a suspected hostile mesh, a trip to
 * another house with four boards and a printed test plan -- and the answer was
 * a typo the device had diagnosed correctly within seconds of the first attempt
 * and told nobody.
 *
 * THE DIAGNOSIS ALREADY EXISTED. The WiFi event handler in main.cpp has
 * separated these causes for a long time, carefully, including the genuinely
 * hard distinction between the two timeouts that look alike:
 *
 *     AUTH_FAIL / 4WAY_HANDSHAKE_TIMEOUT               -> key mismatch
 *     HANDSHAKE_TIMEOUT (204)                          -> RF, NOT a key mismatch
 *
 * It printed all of it to a serial port that, on a customer's shelf, nobody has
 * attached. This is the repo's own "instrument firing into a void": the signal
 * was perfect, the code was right, and nothing read it.
 *
 * SO THE SURFACE IS THE GLASS, NOT THE PORTAL. The obvious fix -- an error on
 * the setup page -- is the one that cannot be relied on. When the board tests
 * new credentials it brings up STA, the phone's link to the setup hotspot
 * typically drops, and iOS in particular abandons a network with no internet.
 * The error would be delivered exactly when it cannot arrive. The device's own
 * screen is four inches from the person's face and cannot disconnect.
 *
 * PURE ON PURPOSE. No Arduino, no esp_wifi: the mapping is the part worth
 * testing on a host, and test/host/test_join_failure.cpp does. The numeric
 * reason codes are duplicated here rather than included, and main.cpp
 * static_asserts them against the SDK's own values -- so if the IDF ever
 * renumbers one, the BUILD fails instead of the message quietly becoming wrong.
 * ========================================================================== */

namespace joinfail {

// esp_wifi_types.h wifi_err_reason_t, duplicated so this header stays pure.
// main.cpp static_asserts every one of these against the real enum.
constexpr uint8_t R_AUTH_EXPIRE            = 2;
constexpr uint8_t R_4WAY_HANDSHAKE_TIMEOUT = 15;
constexpr uint8_t R_NO_AP_FOUND            = 201;
constexpr uint8_t R_AUTH_FAIL              = 202;
constexpr uint8_t R_HANDSHAKE_TIMEOUT      = 204;

enum class Cause : uint8_t {
    Unknown = 0,
    WrongPassword,    ///< the key was rejected -- a typo, almost always
    NetworkNotFound,  ///< the SSID was not on the air at all
    WeakSignal,       ///< frames lost mid-handshake: RF, NOT the password
};

/// Three short lines for DrawSplash. Kept narrow on purpose: this is a 240x240
/// ROUND disc, and a line that overruns the chord is unreadable exactly when it
/// matters most.
struct Advice {
    const char* l0;  ///< what happened, in two words
    const char* l1;  ///< what to do
    const char* l2;  ///< ...continued
};

inline Cause Classify(uint8_t reason)
{
    // THE TWO TIMEOUTS ARE DIFFERENT FAULTS AND MUST NOT BE MERGED.
    // 4WAY_HANDSHAKE_TIMEOUT (15) is what a wrong WPA2 passphrase actually
    // produces -- the key fails during the 4-way exchange, not at auth, so
    // "wrong password" rarely arrives as AUTH_FAIL. HANDSHAKE_TIMEOUT (204) is
    // frames going missing, which is an antenna or a supply, and telling that
    // owner to re-check a correct password sends them down a two-day hole.
    //
    // AUTH_EXPIRE (2) IS NOT A WRONG PASSWORD. It was called one until v21. A busy router sends it to a unit whose
    // password is right (shown on the bench, 2026-12-23: WRONG PASSWORD, then a join 2 s later with the same password).
    switch (reason) {
        case R_AUTH_FAIL:
        case R_4WAY_HANDSHAKE_TIMEOUT: return Cause::WrongPassword;
        case R_NO_AP_FOUND:            return Cause::NetworkNotFound;
        case R_HANDSHAKE_TIMEOUT:      return Cause::WeakSignal;
        default:                       return Cause::Unknown;
    }
}

/**
 * What to put on the glass.
 *
 * EVERY CASE NAMES AN ACTION, including Unknown. A screen that states a fault
 * and no next step leaves the owner exactly where the old "No Wi-Fi /
 * Retrying..." left them -- which is the failure this file exists to end.
 */
inline Advice AdviceFor(Cause c)
{
    switch (c) {
        case Cause::WrongPassword:
            return { "WRONG PASSWORD", "Rejoin the setup", "page and retype it" };
        case Cause::NetworkNotFound:
            return { "NETWORK NOT FOUND", "Check the name, or", "move nearer to it" };
        case Cause::WeakSignal:
            return { "WEAK SIGNAL", "Not the password.", "Move nearer router" };
        case Cause::Unknown:
        default:
            // Deliberately NOT "wrong password". Guessing the commonest cause
            // would be right most of the time and would send the unlucky owner
            // to re-type a password that was already correct.
            return { "COULD NOT CONNECT", "Rejoin the setup", "page and try again" };
    }
}

/* ---- when the setup screen may name a failure (v21) ------------------------
 * After a Save at the setup page the unit makes up to five tries of 15 s each. The screen used to name the FIRST failure it
 * recognised, so a busy router's one refusal put WRONG PASSWORD on the glass 2 s before the unit joined with that password.
 *
 * NOW IT SPEAKS WHEN IT KNOWS:
 *   - the router has rejected the key TWICE since the Save (15 or 202): WRONG PASSWORD, at once. A wrong password lets every
 *     try run its full 15 s, so waiting for all five would leave a typo unexplained for about 75 s. One rejection alone can
 *     happen to a right password on a poor link;
 *   - or LIMIT_MS has passed, which is longer than all the tries can take.
 *
 * A CLOCK, NOT THE STATION'S STOP. WiFiManager switches the station off after the last try, but on the bench (2026-12-23) that
 * event was not seen in every recording of a failed join. The clock is this board's own.
 *
 * Pure: the caller holds the lock and passes the clock (WiFiManagerHelpers.h). Events come from the WiFi event task, the
 * Save from the loop task, and the setup watcher asks.
 */
constexpr uint8_t R_ASSOC_LEAVE = 8;    ///< our own disconnect
constexpr uint8_t R_STA_LEAVING = 36;   ///< the same, by the core's name for it
constexpr uint8_t R_NOT_SAID    = 255;  ///< no reason worth storing: not a code the SDK has, and never 0, which reads as "no failure"

/// WiFiManager's tries after a Save, and the seconds each may take. WiFiManagerHelpers.h passes these two on, so the limit moves
/// with them.
constexpr uint32_t TRIES = 5;
constexpr uint32_t TRY_SECONDS = 15;
/// The longest the tries can take, from source, counted from the Save: 2 s before the first (WiFiManager.h _cpclosedelay); then
/// for each its seconds, up to 1 s for the station to start, up to 1 s to leave a router that gave no address (both STA.cpp) and
/// 0.1 s of polling. The page that answers the Save is sent before the first try too, and a stuck phone can hold it: 10 s for
/// that, which is an allowance and not a bound. If it is exceeded, a join after the message takes it down (GotAddress).
/// Worked out for the ESP32-S3; the tries have never been timed on a P4, whose radio is a separate chip.
constexpr uint32_t LIMIT_MS = 2000 + TRIES * (TRY_SECONDS * 1000 + 2100) + 10000;

enum class Why : uint8_t { None, RejectedTwice, TimeLimit, TriesOver };

/// Will WiFiManager try a join for this form? It calls our pre-save callback on EVERY Save (WiFiManager.cpp:1872), then skips the
/// join when it has no name (:883). A password alone is a real attempt when a network is saved: it puts that name in (:1818).
/// `networkSaved` is asked AT THE SAVE, as it does: an earlier failed Save has already put its name there (:1113).
inline bool WillTry(bool name, bool password, bool networkSaved) { return name || (password && networkSaved); }

struct Verdict {
    Why why;         ///< None: nothing to say yet
    uint8_t reason;  ///< what to store; Classify() turns it into the same words after a restart
    bool given() const { return why != Why::None; }
};

class SaveAttempt
{
public:
    /// The setup page's form has arrived. A failed earlier Save's last events (8, then STA_STOP) may still be on their way.
    /// With the station OFF, nothing counts until STA_START, which this Save causes. With it ON there will be no START --
    /// opening the setup page scans, and a scan leaves the station on -- and nothing old can be waiting either: that scan is
    /// a blocking one (test_join_failure.cpp checks that nothing here turns WiFiManager's asynchronous scan on).
    void Save(bool stationOn, uint32_t nowMs)
    {
        *this = SaveAttempt();
        saved = true;
        counting = stationOn;
        savedMs = nowMs;
    }
    void Started() { counting = counting || (saved && !over); }
    /// Let in by the router. On its own this proves nothing about the key: whether it comes before or after the key is
    /// checked is the driver's business. The NEXT reason tells, and uses it up.
    void Associated()
    {
        if (!counting) return;
        letIn = true;
        sawRouter = true;
    }
    void GotAddress()
    {
        const bool was = saved;
        *this = SaveAttempt();
        saved = was;
        over = true;
    }
    void Failed(uint8_t reason)
    {
        if (!counting) return;
        const bool wasLetIn = letIn;
        letIn = false;
        if (Classify(reason) == Cause::WrongPassword) {
            sawRouter = true;
            rejection = reason;
            if (rejections < 255) ++rejections;
            if (rejections >= 2 && !verdict.given()) verdict = Verdict{ Why::RejectedTwice, rejection };
            return;
        }
        if (wasLetIn && reason != R_HANDSHAKE_TIMEOUT) rejections = 0;   // let in, then dropped: the key was accepted
        if (reason == R_HANDSHAKE_TIMEOUT) weak = true;
        else if (reason == R_NO_AP_FOUND) missing = true;
        else if (reason != R_ASSOC_LEAVE && reason != R_STA_LEAVING) other = reason;
        sawRouter = sawRouter || weak || other != 0;
    }
    Verdict Now(uint32_t nowMs)
    {
        if (saved && !over && !verdict.given() && (int32_t)(nowMs - savedMs) >= (int32_t)LIMIT_MS)   // signed: the clock may be read just before the Save
            verdict = Verdict{ Why::TimeLimit, Strongest() };
        return verdict;
    }
    /// The screen's poll found the station switched off. During an attempt only WiFiManager does that, when all its tries are
    /// over (WiFiManager.cpp:937), so a rejection already seen is the last word: no second one can come. WPA3 needs this: the
    /// library's free retry is once per boot (STA.cpp:117), so a second wrong password brings ONE rejection and then nothing.
    /// ASKED, not taken from STA_STOP: that event did not come after every failed join.
    void StationOff()
    {
        if (rejections != 0 && !verdict.given()) verdict = Verdict{ Why::TriesOver, rejection };
    }
    bool SaveSeen() const { return saved; }

private:
    /// A network that was not found is named only if no try ever met a router: any other failure means the name is right.
    uint8_t Strongest() const
    {
        if (rejections != 0) return rejection;
        if (weak) return R_HANDSHAKE_TIMEOUT;
        if (missing && !sawRouter) return R_NO_AP_FOUND;
        return other != 0 ? other : R_NOT_SAID;
    }

    bool saved = false, counting = false, over = false;
    bool letIn = false, sawRouter = false, weak = false, missing = false;
    uint8_t rejections = 0, rejection = 0, other = 0;
    uint32_t savedMs = 0;
    Verdict verdict = { Why::None, 0 };
};

} // namespace joinfail

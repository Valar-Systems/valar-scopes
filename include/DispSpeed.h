#pragma once
// The screen-speed switch (v20), its pure part: no Arduino, so test/host/test_disp_speed.cpp grades exactly what the
// board boots at and what /save does. The owner's words (2026-11-28): "switch: in v20", "fast clock: radar only",
// "default: auto", "blind setup: neither". Registered before code: DISP_SPEED_SWITCH_REGISTRATION 1ad0fe2dd1ee and its
// amendment 1, c1df0b66eb72 (outside the repo, in map-client's handoff disp-speed-sizing-20261128).
//
// THE KEY "disp-speed" (10 characters; NVS allows 15), its values EXACTLY "auto" | "standard" | "fast":
//   auto      the image's own default. In v20's radar image that is the fast clock (BLIPSCOPE_DISP_FAST_HZ)
//   standard  the variant's clock, BLIPSCOPE_DISP_FREQ_WRITE (40 MHz on the s3-128): "if the picture looks damaged
//             after an update, choose Standard"
//   fast      BLIPSCOPE_DISP_FAST_HZ (80 MHz)
//
// The switch exists ONLY where the env sets BLIPSCOPE_DISP_FAST_HZ ([env:blipscope-s3-128], never the variant header):
// Missileer, Weatherscope and every other image keep the variant's clock, with no key and no select.
//
// EXACT, CASE-SENSITIVE MATCH ONLY, and the two directions are not symmetric:
//   - an ABSENT key reads as "auto" (the default reaches every board that never chose);
//   - any OTHER stored value ("", "Fast", "fast ", "80") is INVALID and boots STANDARD, the safe clock. It is never
//     coerced to fast: a value nobody can account for must not land on the clock that can damage the picture. The boot
//     line says "invalid", so it is visible rather than silently repaired.
// A posted value outside the three is REFUSED (nothing written), never coerced into a member.
//
// THE SAVE reboots ONCE when the value changes, because the bus clock is set before tft.init() and nowhere else. The
// comparison reads the stored value as the boot does (absent = "auto"), so a never-saved board's first save -- of
// anything; the page posts the whole form -- writes "auto" and does NOT reboot. Storing "auto" rather than nothing keeps
// the image's default reaching that board (CLAUDE.md: a default only reaches keys that were never saved): "auto" is a
// choice of the default, not a speed. No ConfigMigration is needed now or for a later change of the default.
#include <stdint.h>
#include <string.h>

namespace dispspeed {

constexpr const char* kKey = "disp-speed";

// What the key holds, as the boot reads it.
enum class Stored : uint8_t { Absent, Auto, Standard, Fast, Invalid };

// What /save does with the posted value.
//   NotPosted  the field is absent from the body (a partial POST): nothing written, no reboot
//   Refused    a value outside the three: nothing written, no reboot
//   Unchanged  the same value as the board reads now: written, no reboot
//   Changed    a different value: written, then ONE reboot after the reply
enum class Save : uint8_t { NotPosted, Refused, Unchanged, Changed };

/** The stored value. `present` false = the key is absent; `v` is its string when present. */
inline Stored Classify(bool present, const char* v)
{
    if (!present) return Stored::Absent;
    if (v == nullptr) return Stored::Invalid;
    if (strcmp(v, "auto") == 0) return Stored::Auto;
    if (strcmp(v, "standard") == 0) return Stored::Standard;
    if (strcmp(v, "fast") == 0) return Stored::Fast;
    return Stored::Invalid;
}

/** The boot line's label for a stored value: absent | auto | standard | fast | invalid. */
inline const char* Name(Stored s)
{
    switch (s) {
    case Stored::Absent: return "absent";
    case Stored::Auto: return "auto";
    case Stored::Standard: return "standard";
    case Stored::Fast: return "fast";
    case Stored::Invalid: break;
    }
    return "invalid";
}

/** The write clock to boot at: auto and absent take the image's default (fast in v20's radar image), fast takes fast,
 *  standard and INVALID take standard (never coerced to fast). */
inline uint32_t ClockHz(Stored s, uint32_t standardHz, uint32_t fastHz)
{
    switch (s) {
    case Stored::Absent:
    case Stored::Auto:
    case Stored::Fast: return fastHz;
    case Stored::Standard:
    case Stored::Invalid: break;
    }
    return standardHz;
}

/** The option the page shows selected: absent -> "auto"; a member -> itself; an unreadable value -> "standard", what
 *  the board is running (showing "auto" would move an untouched board to the fast clock on an unrelated save). */
inline const char* PageValue(bool present, const char* v)
{
    switch (Classify(present, v)) {
    case Stored::Absent:
    case Stored::Auto: return "auto";
    case Stored::Fast: return "fast";
    case Stored::Standard:
    case Stored::Invalid: break;
    }
    return "standard";
}

/** The save of `posted` (nullptr = the field is absent from the body) against the stored value. */
inline Save Decide(const char* posted, bool storedPresent, const char* stored)
{
    if (posted == nullptr) return Save::NotPosted;
    const Stored p = Classify(true, posted);
    if (p == Stored::Invalid) return Save::Refused;
    Stored s = Classify(storedPresent, stored);
    if (s == Stored::Absent) s = Stored::Auto;   // read as the boot reads it (amendment A1)
    return p == s ? Save::Unchanged : Save::Changed;
}

/** Whether the posted value is written to the key. */
inline bool Writes(Save d) { return d == Save::Unchanged || d == Save::Changed; }

/** Whether the board restarts once, after the reply, to apply it. */
inline bool Reboots(Save d) { return d == Save::Changed; }

}  // namespace dispspeed

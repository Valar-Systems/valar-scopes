#pragma once

// What the radar may say on serial about a phone alert: which KIND it was and what ntfy.sh answered. Never its words.
//
// An alert's title can be the followed flight ("N12345 is airborne"), and the follow target must never reach serial
// output (docs/follow-mode-consolidated.md section 17). The line used to print the title. LogLine() takes a kind and a
// status and nothing else, so it has no way to carry one: adding a name means changing this signature.
//
// Pure: no Arduino. Graded by test/host/test_ntfy_alert.cpp, which runs the real senders in AircraftManager.cpp.

#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace ntfypost {

enum class Kind : uint8_t {
    Flyover,
    MilitaryFlyover,
    Overhead,
    Emergency,
    FollowTakeoff,
    FollowLanding,
    FollowApproachLost,
    FollowSignalLost,
    COUNT
};

inline const char* Name(Kind k)
{
    switch (k) {
        case Kind::Flyover:            return "flyover";
        case Kind::MilitaryFlyover:    return "military flyover";
        case Kind::Overhead:           return "overhead";
        case Kind::Emergency:          return "emergency";
        case Kind::FollowTakeoff:      return "follow takeoff";
        case Kind::FollowLanding:      return "follow landing";
        case Kind::FollowApproachLost: return "follow approach lost";
        case Kind::FollowSignalLost:   return "follow signal lost";
        default:                       return "unknown kind";
    }
}

/// Only a 2xx means ntfy.sh took the alert. Any other answer is a refusal, and 0 or less is no answer at all.
inline bool Delivered(int httpStatus) { return httpStatus >= 200 && httpStatus < 300; }

/// The one serial line for an alert, without its newline.
inline void LogLine(Kind k, int httpStatus, char* out, size_t n)
{
    if (!out || n == 0) return;
    if (httpStatus > 0)
        snprintf(out, n, "[ntfy] %s: %s, HTTP %d", Name(k), Delivered(httpStatus) ? "sent" : "failed", httpStatus);
    else
        snprintf(out, n, "[ntfy] %s: failed, no answer (%d)", Name(k), httpStatus);
}

} // namespace ntfypost

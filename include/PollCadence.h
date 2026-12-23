#pragma once
// The cloud feed's poll cadence and the preventive weekly reboot, as pure rules (docs/web-kiosk-airfield.md).
//
// kWeb is true only in the web build (BLIPSCOPE_WEB_RENDERER, set by tools/web-renderer/build.sh and never by a
// PlatformIO env). So a device image can never turn the kiosk on, and the web build never reboots itself, by
// construction rather than by a setting. The night test is a function, called last and only where the code before
// these helpers called it: the solar calculation is not something every device frame should pay for.
#include <cstdint>
#include <cstring>

namespace pollcadence {

#ifdef BLIPSCOPE_WEB_RENDERER
constexpr bool kWeb = true;
#else
constexpr bool kWeb = false;
#endif

// config "kiosk": exactly "true" turns it on, and only in the web build.
inline bool KioskOn(const char* stored) { return kWeb && stored && std::strcmp(stored, "true") == 0; }

// A touch within idleAfter is active, and it outranks night: someone watching at 2 AM gets the good cadence. Otherwise
// night, by the solar clock and only with a valid clock; otherwise idle. A web kiosk polls at the active rate always.
template <class NightFn>
inline unsigned long IntervalMs(unsigned long activeMs, unsigned long idleMs, unsigned long nightMs, unsigned long idleAfterMs,
                                unsigned long msSinceTouch, bool clockValid, bool kiosk, NightFn nightNow)
{
    if ((kWeb && kiosk) || msSinceTouch <= idleAfterMs) return activeMs;
    if (clockValid && nightNow()) return nightMs;
    return idleMs;
}

// THE BOARD'S OWN SHARE (docs/poll-share.md). Boards that restart together ask together: the fast pace after a start keeps
// them within the same few seconds, and the first slow wait then carried that bunch into the night. So when the pace gets
// SLOWER, the next request comes after the board's own share of the new interval instead of after the whole of it. Every
// other wait is the whole interval, as before, and no wait is ever longer than one. The web build keeps the plain rule:
// browser tabs do not start together.
struct Pace {
    unsigned long intervalMs = 0;   // the interval at the last look; 0 = none yet
    unsigned long waitMs = 0;       // this wait, counted from the last request
};

// Whether the next request is due. One look a pass; the caller keeps the time of the last request.
inline bool RequestDue(Pace& p, unsigned long sinceLastMs, unsigned long intervalMs, uint32_t own)
{
    if (intervalMs != p.intervalMs) {
        const bool slower = p.intervalMs != 0 && intervalMs > p.intervalMs;
        p.waitMs = (!kWeb && slower) ? own % intervalMs : intervalMs;
        p.intervalMs = intervalMs;
    }
    if (sinceLastMs < p.waitMs) return false;
    p.waitMs = intervalMs;
    return true;
}

// The board's own number: FNV-1a over a domain-separated string, as MapPolicy.h's SpreadS. It is never printed.
inline uint32_t OwnNumber(const char* id)
{
    uint32_t h = 2166136261u;
    for (const char* c = "poll-share|"; *c; ++c) h = (h ^ (uint8_t)*c) * 16777619u;
    for (const char* c = id; c != nullptr && *c; ++c) h = (h ^ (uint8_t)*c) * 16777619u;
    return h;
}

// The preventive weekly reboot (2026-07-10): only when nobody is watching -- past the uptime, no card open, a valid clock,
// 10 min with no touch, and solar night. Never in the web build: a browser tab cannot restart, and on an always-on screen
// the check would log on every night-time frame.
template <class NightFn>
inline bool PreventiveRebootDue(unsigned long nowMs, unsigned long rebootAfterMs, bool inDetail, bool clockValid,
                                unsigned long msSinceTouch, NightFn nightNow)
{
    if (kWeb) return false;
    return nowMs >= rebootAfterMs && !inDetail && clockValid && msSinceTouch >= 10UL * 60UL * 1000UL && nightNow();
}

}  // namespace pollcadence

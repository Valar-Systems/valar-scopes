#pragma once
// When a transponder code becomes an emergency on this board. Pure: no Arduino, so test/host/test_emergency_code.cpp
// grades this file itself.
//
// THE RULE: two reports of that aircraft in a row that carry an emergency code, at most 5 minutes apart; a blank or a
// missing answer between them neither counts nor resets; a normal code resets. (The owner, 2026-12-22: alert only after
// two answers in a row. One wrong decode is one report; a real emergency keeps sending.)
//
// IT ENDS on a normal code, when the aircraft leaves the board, or 5 minutes after the last report that carried an
// emergency code. The 5 minutes run on the board's own clock, so they pass while no answers arrive too. After an end,
// two reports are needed again.
//
// Every place that acts on an emergency (the red marker, its flash and tone, the phone alert, the Home Assistant event,
// the aircraft of the day, and the arrival chirp that steps aside for the emergency tone) asks
// TrackedAircraft::emergency.on, and words it from the kept kind, because the newest answer may be blank. None of them
// reads the code itself: test/host/check_emergency_wired.py.
//
// The card still shows the code from the first answer. That is a reading, not an alert.
#include <stdint.h>

namespace emergencycode {

// Reports in a row that must carry an emergency code.
constexpr uint8_t ANSWERS_NEEDED = 2;
// OpenSky without an account answers minutes apart, so a second answer would come after the aircraft has gone.
constexpr uint8_t ANSWERS_NEEDED_OPENSKY_ANON = 1;
// Two reports further apart than this are not in a row, and an emergency nobody repeats for this long has ended.
constexpr uint32_t HOLD_MS = 5UL * 60UL * 1000UL;

enum Kind : uint8_t { None = 0, Hijack = 1, Radio = 2, General = 3 };   // 7500, 7600, 7700

// Exactly four octal digits. Anything else is not a code, and is dropped rather than trimmed into one.
inline bool WellFormed(const char* c)
{
    if (!c) return false;
    for (int i = 0; i < 4; ++i)
        if (c[i] < '0' || c[i] > '7') return false;
    return c[4] == '\0';
}

inline Kind KindOf(const char* c)
{
    if (!WellFormed(c) || c[0] != '7' || c[1] < '5' || c[2] != '0' || c[3] != '0') return None;
    return static_cast<Kind>(c[1] - '4');
}

// The code a kept kind stands for, for the label and the phone text.
inline const char* CodeText(uint8_t kind)
{
    return kind == Hijack ? "7500" : kind == Radio ? "7600" : kind == General ? "7700" : "";
}

// TWO REPORTS ARE TWO PICTURES. The same stored picture can be merged at several polls, and it would otherwise count
// twice. A mark is any number that changes with the picture's own time; 0 = the source gave none, and then every answer
// counts as a new one. This relies on each source's time only running forward: an old picture coming back after a newer
// one would count again. On the cloud feed pictureage::RefuseOlder keeps such a picture out before it gets here; a
// receiver or OpenSky is one source with one clock.
inline bool NewPicture(uint32_t mark, uint32_t lastMark) { return mark == 0 || mark != lastMark; }

// One per aircraft, and those sit in the board's fast memory: 8 bytes, the time and one byte.
struct Watch {
    uint32_t at = 0;      // board time of the last report that carried an emergency code
    uint8_t kind : 2;     // that report's Kind
    uint8_t on : 1;       // it is an emergency
    uint8_t answers : 5;  // reports in a row, stopping at 31
    Watch() : kind(None), on(0), answers(0) {}
};
static_assert(sizeof(Watch) == 8, "one byte beside the time, per aircraft");

// The 5 minutes. Run every frame, so an outage cannot hold an emergency up. Unsigned, so the clock's wrap is harmless.
inline void Expire(Watch& w, uint32_t now)
{
    if (w.answers && now - w.at > HOLD_MS) w = Watch();
}

// The aircraft is in this answer. An aircraft that is not in it is not told anything.
inline void Seen(Watch& w, const char* code, bool newPicture, uint8_t needed, uint32_t now)
{
    Expire(w, now);
    const Kind k = KindOf(code);
    if (k == None) {
        if (WellFormed(code)) w = Watch();   // a normal code ends it at once; a blank says nothing
        return;
    }
    if (!newPicture) return;
    w.at = now;
    w.kind = k;
    if (w.answers < 31) w.answers++;
    if (w.answers >= needed) w.on = 1;
}

} // namespace emergencycode

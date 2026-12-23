#pragma once
// When a transponder code becomes an emergency on this board. Pure: no Arduino, so test/host/test_emergency_code.cpp
// grades this file itself.
//
// THE RULE (the owner, 2026-12-22): alert only after two answers in a row carry an emergency code. One wrong decode is
// one answer; a real emergency keeps sending. It holds on every source, and every place that acts on an emergency (the
// red marker, its flash and tone, the phone alert, the Home Assistant event, the aircraft of the day, and the arrival
// chirp that steps aside for the emergency tone) asks TrackedAircraft::emergency.on. None of them reads the code itself:
// test/host/check_emergency_wired.py.
//
// The card still shows the code from the first answer. That is a reading, not an alert.
#include <stdint.h>

namespace emergencycode {

// Answers in a row that must carry an emergency code.
constexpr uint8_t ANSWERS_NEEDED = 2;
// OpenSky without an account answers minutes apart, so a second answer would come after the aircraft has gone.
constexpr uint8_t ANSWERS_NEEDED_OPENSKY_ANON = 1;

// Exactly four octal digits. Anything else is not a code, and is dropped rather than trimmed into one.
inline bool WellFormed(const char* c)
{
    if (!c) return false;
    for (int i = 0; i < 4; ++i)
        if (c[i] < '0' || c[i] > '7') return false;
    return c[4] == '\0';
}

// 7500 hijack, 7600 radio failure, 7700 general emergency.
inline bool IsEmergency(const char* c)
{
    return WellFormed(c) && c[0] == '7' && c[1] >= '5' && c[1] <= '7' && c[2] == '0' && c[3] == '0';
}

// TWO ANSWERS ARE TWO PICTURES. While the sky is live the same stored picture can be merged at several polls, and it
// would otherwise count twice. A mark is any number that changes with the picture's own time; 0 = the source gave none,
// and then every answer counts as a new one.
inline bool NewPicture(uint32_t mark, uint32_t lastMark) { return mark == 0 || mark != lastMark; }

struct Watch {
    uint8_t answers = 0; // pictures in a row that carried an emergency code
    bool on = false;     // it is an emergency
};

// The aircraft is in this answer. A normal or blank code ends it at once, whatever the picture's age.
inline void Seen(Watch& w, bool emergencyCode, bool newPicture, uint8_t needed)
{
    if (!emergencyCode) {
        w = Watch();
        return;
    }
    if (newPicture && w.answers < 255) w.answers++;
    if (w.answers >= needed) w.on = true;
}

// The aircraft is not in this answer. Before it is an emergency, that breaks the row. Once it is one, a single missed
// report does not hide it: it stays on until an answer says otherwise or the aircraft leaves the board.
inline void Missed(Watch& w, bool newPicture)
{
    if (newPicture && !w.on) w.answers = 0;
}

} // namespace emergencycode

#pragma once
// The gold NEW on the radar: the three nearest aircraft that qualify, and no others. Pure, so test/host/test_new_flags.cpp
// can hold every case; DrawRadar asks it once a frame, and test/host/check_new_flags_wired.py proves that it does.
//
// THE RULING (the owner, 2026-12-10): "NEW on every aircraft. A freshly joined board has an empty collection, so every
// type is flagged and the screen is covered. Show NEW only on the three nearest aircraft that qualify."
//
// Three AIRCRAFT, not three types: two of the three can be the same type. A tap on one claims the type, so every
// aircraft of that type loses its flag and the next nearest take the places. What a tap does is unchanged: an unclaimed
// type is claimed whether its aircraft was flagged or not.
#include <cstring>

namespace newflags {

constexpr int MAX_FLAGS = 3;

// An aircraft qualifies while the logbook is on, its type is known and not claimed yet (`claimable` is false while the
// type is unknown), it is in the air, and it is inside the view. So a NEW is never spent on a contact the radar leaves
// out. The view test is a function, asked last: only unclaimed airborne contacts pay for it.
template <class InViewFn>
inline bool Qualifies(bool logbookOn, bool claimable, bool onGround, InViewFn inView)
{
    return logbookOn && claimable && !onGround && inView();
}

// The nearest so far, nearest first. `key` is the aircraft's address: it must outlive the frame's use of this.
struct Nearest {
    float d2[MAX_FLAGS];
    const char* key[MAX_FLAGS];
    int n;
};

// Nearer goes first. The same distance goes by address, so the answer never depends on the order they are offered in.
inline bool Before(float d2, const char* key, float otherD2, const char* otherKey)
{
    if (d2 != otherD2) return d2 < otherD2;
    return std::strcmp(key, otherKey) < 0;
}

// Offer one qualifying aircraft, at any distance measure that grows with distance (the radar passes it squared). One
// pass, no sort, no allocation. A distance that is not a number is refused: it would compare false with everything and
// hold a place for ever.
inline void Offer(Nearest& s, float d2, const char* key)
{
    if (!(d2 >= 0.0f)) return;
    int at = s.n;
    while (at > 0 && Before(d2, key, s.d2[at - 1], s.key[at - 1])) --at;
    if (at >= MAX_FLAGS) return;
    const int last = s.n < MAX_FLAGS ? s.n : MAX_FLAGS - 1;
    for (int i = last; i > at; --i) {
        s.d2[i] = s.d2[i - 1];
        s.key[i] = s.key[i - 1];
    }
    s.d2[at] = d2;
    s.key[at] = key;
    if (s.n < MAX_FLAGS) ++s.n;
}

inline bool Has(const Nearest& s, const char* key)
{
    for (int i = 0; i < s.n; ++i)
        if (std::strcmp(s.key[i], key) == 0) return true;
    return false;
}

}  // namespace newflags

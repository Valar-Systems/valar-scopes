#pragma once

// Where the radar's fixed chrome sits: the clock's row and the page dots. ONE place for each rect, read by the code
// that draws it and by the badge step that keeps tags out of it (REG_BADGES (H), (H7), (H8)).
//
// A TAG UNDER THE CLOCK. The clock and the page dots are painted after the radar, over whatever is there, so a badge
// near the bottom centre was drawn and then covered (fe, 2026-12-08, the 1.28 badge fix's edge test). Keeping tags
// out needs the rects, and until now they existed only as literals inside DrawClock and DrawScreenIndicator -- and
// the clock's row was stated twice more, by DrawStats and the Follow globe, each "matching DrawClock's y". A rect
// stated in several places is a rect the keep-out can believe in only one of. So every reader takes it from here.
//
// Pure arithmetic, no hardware; screen pixels, x1/y1 exclusive like badgeplace::Box.

namespace chromebox {

struct Rect { int x0, y0, x1, y1; };

/// The clock's text row: its top, this many px above the bottom of the screen.
constexpr int CLOCK_ROW_FROM_BOTTOM = 30;
/// The clock is drawn only once the time is real (NTP synced): seconds since 1970 at or past this.
constexpr long long CLOCK_SANE_UTC = 1600000000LL;

/// The clock's row (the top of its text).
constexpr int ClockRowY(int screenSize) { return screenSize - CLOCK_ROW_FROM_BOTTOM; }

/// True when DrawClock draws: the clock has been set.
constexpr bool ClockShown(long long utc) { return utc >= CLOCK_SANE_UTC; }

/// The clock's text box: `textW` x `textH`, centred on the screen's column, on the clock's row.
constexpr Rect ClockBox(int textW, int textH, int screenSize)
{
    return Rect{ screenSize / 2 - textW / 2, ClockRowY(screenSize),
                 screenSize / 2 - textW / 2 + textW, ClockRowY(screenSize) + textH };
}

/// The page dots: one per carousel screen, on one row, this far apart, centred on the screen's column.
constexpr int DOTS_ROW_FROM_BOTTOM = 16;
constexpr int DOT_PITCH = 12;
constexpr int DOT_R_ACTIVE = 3;   // the current screen's dot
constexpr int DOT_R_IDLE = 2;

/// The dots' row (their centres).
constexpr int DotsRowY(int screenSize) { return screenSize - DOTS_ROW_FROM_BOTTOM; }

/// The centre column of dot `slot` of `shown`.
constexpr int DotX(int shown, int slot, int screenSize)
{
    return screenSize / 2 - (shown - 1) * (DOT_PITCH / 2) + slot * DOT_PITCH;
}

/// Every pixel any dot can cover, whichever one is active: from the first dot's left edge to the last one's right,
/// at the active radius. Empty when no dot is shown.
constexpr Rect DotsBox(int shown, int screenSize)
{
    return shown <= 0 ? Rect{ 0, 0, 0, 0 }
                      : Rect{ DotX(shown, 0, screenSize) - DOT_R_ACTIVE, DotsRowY(screenSize) - DOT_R_ACTIVE,
                              DotX(shown, shown - 1, screenSize) + DOT_R_ACTIVE + 1,
                              DotsRowY(screenSize) + DOT_R_ACTIVE + 1 };
}

/// The most rects KeepOuts writes.
constexpr int kMaxKeepOuts = 5;

/// The radar's fixed keep-outs, in the badge step's order, EACH ONLY WHILE IT IS DRAWN: KB1 the STALE box and, under
/// NEEDS VERIFY, the remedy row painted beneath it (fe's ruling F-a: the remedy is part of the message), KB2 the touch
/// strip (each the caller's rect, or null while not shown), KB3 the clock (while ClockShown; its box for the widest
/// clock text as the draw measures it), KB4 the page dots. Writes at most kMaxKeepOuts rects to `out`; returns the
/// count.
inline int KeepOuts(const Rect* stale, const Rect* remedy, const Rect* strip, bool clockShown, int clockTextW,
                    int clockTextH, int dotsShown, int screenSize, Rect* out)
{
    int n = 0;
    if (stale) out[n++] = *stale;
    if (remedy) out[n++] = *remedy;
    if (strip) out[n++] = *strip;
    if (clockShown) out[n++] = ClockBox(clockTextW, clockTextH, screenSize);
    if (dotsShown > 0) out[n++] = DotsBox(dotsShown, screenSize);
    return n;
}

}  // namespace chromebox

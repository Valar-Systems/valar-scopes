#pragma once
// The ghosts rule (owner 2026-12-08: "ghosts: start now"), the board half. Pure, so test/host/test_picture_age.cpp
// can hold every number in it; AircraftManager wires it in two places (ConsumeFetchResult and IsOverhead), and
// test/host/check_picture_age_wired.py proves both are wired.
//
// THE CASE IT CLOSES. A cloud picture carries t, the upstream snapshot time. On 2026-12-07 one poll on the bench board
// carried a picture about 27 minutes old (lag 1,609 s in the minute ending 21:04:42Z) between two fresh ones. It
// merged like any other: its 40 contacts joined the 40 current ones, the grace hold kept the union (75 on screen), and
// the ones only the old picture held stayed drawn for 30-45 s at positions that were not true. Nothing on the board
// asked whether a picture was older than the one already on screen.
//
// FOUR RULES, each one function below, and TWO limits (the owner, 2026-12-08 19:26Z: "ghost limit: 120 ... The alert
// gets its own, tighter limit"):
//   1. Snapshot time only moves forward (RefuseOlder, Advance). A picture older than the newest one merged is refused
//      onto the keep path -- the same path as a 503: no merge, no eviction, and the stale ladder keeps counting from
//      the picture actually on screen. No number is involved: older than what is shown is refused at any age.
//   2. A picture older than MAX_PICTURE_AGE_S (120 s) when it arrives is not merged either (RefuseTooOld), the same
//      limit the Worker serves under. It matters most for the first picture after a boot, which has no newer one to
//      lose to.
//   3. "Look up!" (and the auto card, wired once #427 is on the same tree) never fire from a picture older than
//      ALERT_MAX_PICTURE_AGE_S (60 s) WHEN IT ARRIVED (FreshForAlert's lag). So a 90 s picture is merged and shown,
//      but raises no alert. Its age at arrival, not its age now: the night poll is 60 s, so an age-now check would
//      switch Look up! off at the end of every night minute on healthy data (ruled 2026-12-08, fe).
//   4. ...and never while the board is already past its own Aging point (75 s, "STALE Nm", the sweep stopped).
//      That is what covers an outage, where no new picture arrives and the one on screen only gets older. So in an
//      outage the alert stops at 75 s of age, not 60: closing those 15 s would take the age-now check rule 3 rules out.
//
// Cloud only. OpenSky and a local receiver send no snapshot time and have no server-side cache, so they keep exactly
// the behaviour they had (t = 0 merges; the alert gate is not consulted for them).
#include <cstdint>

namespace pictureage {

// THE MERGE LIMIT, in seconds (the owner, 2026-12-08: 120). A picture older than this when it reaches the board is not
// merged, and the Worker refuses to serve one (proxy/src/pictureage.ts, the SAME name and value, answering 503
// "no_fresh_picture"). The server counts a picture up to about 100 s old on arrival as healthy, so 120 refuses none of
// those; on the 24 h bench log only one minute's slowest picture was over it, the 27-minute ghost. Change it here and
// in the Worker together.
constexpr uint32_t MAX_PICTURE_AGE_S = 120;

// THE ALERT LIMIT, in seconds (the owner, 2026-12-08: 60). "Look up!" and the auto card fire only from a picture no
// older than this when it arrived. Board-only. Its cost, measured: on the 24 h log, in 8 of 1,454 minutes one healthy
// poll arrived 61-100 s old and could not alert; the next fresh poll could.
constexpr uint32_t ALERT_MAX_PICTURE_AGE_S = 60;
static_assert(ALERT_MAX_PICTURE_AGE_S <= MAX_PICTURE_AGE_S,
              "an alert limit above the merge limit could never apply: no picture that old is ever merged");

// How far ahead of this board's clock a picture's t may be and still move the newest-merged mark. A t from the future
// is impossible on two synced clocks; if one arrived and moved the mark, every honest picture after it would be
// refused until real time caught up. With this slack the worst such stall is about 30 s, and a board whose own clock
// runs behind simply never moves the mark -- which is today's behaviour, not a refusal.
constexpr long FUTURE_SLACK_S = 30;

// The "the clock is set" test the merge and CloudFeed::ParseBlips already use.
inline bool ClockSynced(long nowEpoch) { return nowEpoch > 1600000000L; }

// WHAT TIME IT IS, for judging a picture's age (H74). A picture's t is the server's time, so its age is measured against
// the server's time too: servedEpoch is the Date header of the reply that brought it (HttpDate.h, 0 = none or
// unreadable), carried forward by the milliseconds since. The board's own clock decides only when there is no such time.
//
// THE CASE IT CLOSES. The board's clock comes from whatever answers its time request, and a router that answers with a
// wrong one is believed. Two minutes fast, and every healthy picture measured as over the merge limit: every one was
// refused, and after a restart the radar stayed empty with no STALE line. Fifty-one seconds fast silenced "Look up!",
// and at any error the aircraft were flown on by it (CloudFeed::ParseBlips): 16 nm at 450 kt and 130 s.
//
// Per reply, never a stored offset, so nothing here can go stale. Every "now" that meets a picture's t comes from here;
// check_picture_age_wired.py holds that (W8, W9).
inline long NowFor(long servedEpoch, uint32_t msSinceReply, long deviceNow)
{
    return ClockSynced(servedEpoch) ? servedEpoch + (long)(msSinceReply / 1000UL) : deviceNow;
}

// How old the picture already was when it arrived, in ms: the merge's dataLagAtMergeMs. 0 when it cannot be known
// (no clock, no t) or t is not in the past -- as before. SATURATES rather than wrapping: the old
// (unsigned long)(now - t) * 1000UL wraps on a 32-bit long past 49.7 days, and a wrapped age can read as fresh, the
// one direction a freshness check must never err in.
inline uint32_t LagMs(long nowEpoch, long t)
{
    if (t <= 0 || !ClockSynced(nowEpoch) || nowEpoch <= t)
        return 0;
    const unsigned long long ms = (unsigned long long)(nowEpoch - t) * 1000ULL;
    return ms > 0xFFFFFFFFULL ? 0xFFFFFFFFu : (uint32_t)ms;
}

// Rule 1: is this picture older than the newest one already merged? newestT 0 = nothing merged yet (the first picture
// always merges); t 0 = no snapshot time (not the cloud). The same t again is the same picture and merges.
inline bool RefuseOlder(long newestT, long t)
{
    return t > 0 && newestT > 0 && t < newestT;
}

// The newest-merged mark after merging a picture with time t. Only a t the clock can vouch for moves it: with no
// clock, or more than FUTURE_SLACK_S ahead of it, the mark stays (and the picture still merges, as it always did).
inline long Advance(long newestT, long t, long nowEpoch)
{
    if (t <= newestT)
        return newestT;
    if (!ClockSynced(nowEpoch) || t > nowEpoch + FUTURE_SLACK_S)
        return newestT;
    return t;
}

// A MARK BELONGS TO ONE PLACE. Saving the settings can move the radar, and the new place's pictures carry their own
// times: its first one may well be older than the old place's newest. So a mark is asked about only for answers from the
// place it was made in, and an answer from another place finds none (0: nothing merged yet). Asking by place, rather
// than clearing the mark when the settings are saved, also covers a picture asked for before the save that arrives
// after it: that one is the OLD place's, and it would set a cleared mark again.
inline long MarkFor(long mark, uint32_t markPlace, uint32_t answerPlace)
{
    return markPlace == answerPlace ? mark : 0;
}

// Rule 2: did this picture arrive older than the merge limit? lagMs is LagMs()'s answer, 0 when it cannot be known (no
// clock), and then the picture merges as it always did.
inline bool RefuseTooOld(uint32_t lagMs)
{
    return lagMs > MAX_PICTURE_AGE_S * 1000UL;
}

// Rules 3 and 4: may a contact whose picture arrived lagMs old raise "Look up!" or an auto card, given whether the
// board is past its Aging point? The ALERT limit, not the merge limit: the two are independent.
inline bool FreshForAlert(uint32_t lagMs, bool aging)
{
    return !aging && lagMs <= ALERT_MAX_PICTURE_AGE_S * 1000UL;
}

}  // namespace pictureage

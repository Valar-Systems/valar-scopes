#!/usr/bin/env python3
"""The board's own share is WIRED (include/PollCadence.h; docs/poll-share.md). test_poll_share.cpp proves the rule; this
proves AircraftManager asks it, read from the source by brace matching.

  W1  One way to ask the feed. Update() asks pollcadence::RequestDue once, with the pace, the time since the last
      request, the current interval and the board's own number, and only then sets lastFetch and calls RequestFetch.
      RequestFetch is called nowhere else, and nothing else compares the time since the last request.
  W2  The number is the board's: Initialise() sets pollOwn, once, from OwnNumber of the board's public id.
  W3  The number is never printed: pollOwn appears nowhere but in that line and in RequestDue's call.

CONTROLS: Update's body holds ConsumeFetchResult and Initialise's holds lastFetch, so an extractor that reads nothing
cannot pass by finding nothing.

    python -I test/host/check_poll_share_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import os
import re
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from check_picture_age_wired import body, strip_comments   # one extractor for both checks

ASK = "pollcadence::RequestDue(pollPace, now - lastFetch, CurrentPollIntervalMs(), pollOwn)"
SET = "pollOwn = pollcadence::OwnNumber(DeviceIdentity::LeaderboardId().c_str());"


def flat(s):
    return re.sub(r"\s+", " ", strip_comments(s))


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    try:
        src = open(f"{sys.argv[1]}/src/AircraftManager.cpp", encoding="utf-8").read()
    except OSError as e:
        print(f"RIG: cannot read src/AircraftManager.cpp ({type(e).__name__})")
        return 2
    update, init = body(src, "Update"), body(src, "Initialise")
    if update is None or "ConsumeFetchResult" not in flat(update) or init is None or "lastFetch" not in flat(init):
        print("RIG: CONTROL blind: Update's or Initialise's body was not found, or is not the one meant")
        return 2
    print("CONTROLS: Update holds ConsumeFetchResult, Initialise holds lastFetch: True")
    everything, update, init = flat(src), flat(update), flat(init)
    w1 = (update.count("if (" + ASK + ") { lastFetch = now; RequestFetch(); }") == 1
          and everything.count("RequestDue(") == 1
          and len(re.findall(r"\bRequestFetch\(\)", everything)) == 2   # the one call and the definition
          and re.search(r"now - lastFetch\)? ?[<>]", everything) is None)
    w2 = init.count(SET) == 1 and len(re.findall(r"\bpollOwn = ", everything)) == 1
    rest = re.sub(r"\bpollOwn = [^;]*;", "", everything).replace(ASK, "")
    w3 = re.search(r"\bpollOwn\b", rest) is None
    for name, ok in (("W1 the feed is asked through RequestDue, with the four real values, and no other way", w1),
                     ("W2 the number is set once, in Initialise, from the board's public id", w2),
                     ("W3 the number is used nowhere else, so no line prints it", w3)):
        print(f"{name}: {ok}")
    return 0 if (w1 and w2 and w3) else 1


if __name__ == "__main__":
    sys.exit(main())

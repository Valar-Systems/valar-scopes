# The board's own share of a slower pace

**What it does.** When a board's poll pace gets slower (the fast pace after a start or a touch, then idle, then night), the
next feed request comes after that board's own share of the new interval, 0 to 60 s at night, instead of after the whole of
it. From then on the gaps are whole intervals, as before.

**Why.** Every board restarts at 03:00 local time, and a power cut restarts a whole street. After a start a board counts as
"someone is here" and asks every 5 s for 10 minutes; only then does it drop to one request every 60 s. The night minute was
counted from the last fast request, so all boards that had restarted together asked in the same 5 seconds of every minute,
all night. The server saw the night's requests in a burst and almost nothing in between.

**Why not a wait at the start.** It doesn't last. Ten minutes of the 5-second pace bring every board back into the same 5
seconds, whatever it waited first. Simulated with the code's own rule and 2,000 made-up boards:

| | share of the requests in the fullest 6 seconds of the minute, minutes 15 to 60 (even is 10 %) |
|---|---|
| before | 100 % |
| one wait between the first and the second request | 92 % |
| the board's own share at each change to a slower pace | 11 % |

**The rule** is `pollcadence::RequestDue` in [include/PollCadence.h](../include/PollCadence.h); `Update()` in
[src/AircraftManager.cpp](../src/AircraftManager.cpp) asks it once a pass.

- The share is the board's own number modulo the new interval. The number is a hash of the board's public id, and no line
  prints it.
- No wait is ever longer than one whole interval, so no picture gets older than it could before.
- A change to a slower pace can cost one request more than before, never more.
- A faster pace, a first request and an unchanged pace are exactly as they were: a touch still brings the fast pace back
  after 5 s, and the first picture after a start still comes at once.
- Only the cloud feed has a pace that changes. A local receiver and the web build ask exactly as before.

**Tests.** `test/host/test_poll_share.cpp` (the rule, and 300 made-up boards that restart together),
`test_poll_share_web.cpp` (the web build), `check_poll_share_wired.py` (that `Update()` asks the rule and nothing prints the
number) and `sabotage_poll_share.py` (13 planted faults, each with the rows it must turn red).

**Not shown here:** the same thing in the real night traffic. That can be read once boards run the release that carries
this: the fullest 6 seconds of the minute, at night, among those boards.

# No picture since the start

Registered before the code. In v20 as well. The rule is rule 7 of `include/StaleLook.h`.

## The fault, from the source

A board that restarts while its feed is unreachable shows a turning sweep over empty rings, with no STALE or NO DATA line, for
as long as the outage lasts. It reads as "no planes nearby". `CurrentStaleStage()` and `IsDataStale()` answer "starting up" while
nothing has been merged, and nothing ends that. Before the restart the same outage was labelled; the restart took the label
away. A mistyped receiver address looks the same, for good.

## The rule

Starting up ends 75 s after the board first asked for a picture (`STALE_AGING_MS`, the ladder's own number). If none has been
merged by then the ladder says NO DATA: the line is red, the sweep stops, and the Stats screen's FEED row turns amber.

- The line is `NO DATA` with no age: there has been no picture to give the age of.
- Never with no location saved: that board has its own screen.
- A settings save starts the 75 s again while nothing has been merged, so a corrected address gets its full time.
- NEEDS VERIFY still outranks it, as it does every other stage.

Not changed: everything once a first picture has been merged.

## Predictions

`test/host/test_stale_look.cpp`, U rows, and `check_stale_look_wired.py`, W17. On main the test does not compile (no rule 7) and
W17 is False. After the fix every row passes: 55 checks, where there were 48.

- **U1** a picture was merged: never. **U2** nothing asked for yet: never. **U3** no location: never.
- **U4** 1 ms before 75 s: not yet. **U5** at 75 s: yes. **U6** the same across the wrap of `millis()`.
- **U7** the line is `NO DATA`, in NO DATA's box.
- **W17** the ladder and `IsDataStale()` ask the rule, the first request stamps the time once, a save with nothing merged
  clears it, and the banner takes the line with no age.

| plant | break | red |
|---|---|---|
| S-FOREVER | the rule never fires | U5, U6 |
| S-ATONCE | the 75 s are ignored | U4 |
| S-NOPLACE | the location is ignored | U3 |
| S-UNASKED | a board that has not asked counts as waiting | U2 |
| S-MERGED | a merged picture is ignored | U1 |
| S-EMPTYSKY | the ladder answers "starting up" again | W17 |
| S-RESTAMP | every request starts the time again | W17 |
| S-NOSECOND | a settings save keeps the old time | W17 |
| S-ZEROAGE | the line gives an age of 0 minutes | W17 |

**Amendment 1 (after the first run).** The stamp was first put in `Update()`, beside the call to `RequestFetch()`. That turned
`check_poll_share_wired.py` W1 red, which pins that line (docs/poll-share.md). W1 stays as it is: the stamp is now the first
thing `RequestFetch()` does, and W17 reads it there. The rule, the rows and the plants' red sets are unchanged.

**Amendment 2 (after review, before its code): a board with no key.** The review found a case the registration had missed. A new
board on Blipscope Cloud, with a location saved and Verify not yet pressed, has no key. The server refuses every request, so
no picture comes, and the line would say NO DATA in red after 75 s. That points a new customer at their network, when the cure is
the Verify button on the settings page.

**Rule 8:** the line is NEEDS VERIFY, with its address row, when all four hold: the source is Blipscope Cloud, the board has no key
at all, the last request was refused (401 or 403), and the picture is at least 75 s late (the ladder is at STALE 1m or beyond, or
rule 7 has fired). The words, the colour, the box and the address row are the ones NEEDS VERIFY already has.

| the board | the line |
|---|---|
| no key, refused | NEEDS VERIFY at 75 s, never NO DATA before it |
| a key that is refused | as today: NO DATA, and NEEDS VERIFY after 15 minutes |
| no key and no network | NO DATA: there the network is the problem. The first request that is not refused ends rule 8, the next refusal brings it back |
| own receiver or OpenSky, no key | never NEEDS VERIFY |

Verify saves a key, which ends rule 8 at once. The sweep then turns as at any start, and the first good answer brings the planes.

The settings page is not changed. It reads `NeedsReverify()` to say that a key stopped being accepted, and a board that never had
one must not be told that, so rule 8 is only in what the glass asks.

Rows: **U8** to **U11** are the table above, second by second over 14 minutes of requests every 15 s. **U12**: refused, then no
network, then refused again, then a picture: NEEDS VERIFY, NO DATA, NEEDS VERIFY, nothing. **W18**: the banner and the address row ask
the glass's own question; the last answer is recorded from every cloud picture request, refused or not; a settings save forgets
it; and `NeedsReverify()` is the 15-minute latch alone. Before the code the test does not compile and W18 is False. After it: 60
checks.

| plant | break | red |
|---|---|---|
| S-NOVERIFY | rule 8 never fires | U8, U12 |
| S-TOOSOON | the 75 s are ignored | U8, U12 |
| S-ANYKEY | the key is ignored | U9 |
| S-NONETWORK | the refusal is ignored | U10, U12 |
| S-ANYSOURCE | the source is ignored | U11 |
| S-OLDBANNER | the banner asks only for the latch | W18 |
| S-NOADDRESS | the address row asks only for the latch | W18 |
| S-STICKS | a request that was not refused does not end it | W18 |
| S-REMEMBERS | a settings save keeps the last answer | W18 |
| S-PAGE | the settings page is told too | W18 |

**First run of amendment 2, as read.** The clean code: 60 checks, 0 failures, W18 True. The ten new plants: as predicted. Three of rule
7's plants missed their old red sets, because U8 to U12 run through rule 7 as well and the prediction left that out:

| plant | predicted | read |
|---|---|---|
| S-FOREVER | U5, U6 | U5, U6, U8, U9, U10, U11, U12 |
| S-ATONCE | U4 | U4, U8, U9, U10, U11, U12 |
| S-MERGED | U1 | U1, U12 |

Each plant is still caught by its own row, and more widely than predicted. After this was recorded, the three predicted sets were
corrected to what was read, in a commit of their own that changes no firmware and no test. The whole table then ran again: 68 plants,
all as predicted. Two earlier runs did not count: the test's struct did not compile as C++11, and two new anchor names in the driver
replaced older ones.

**If the key that Verify saved is refused as well:** the save starts the 75 s again, from the next picture request, which
follows the config and airports requests. The sweep turns over an empty sky until then, and the line is NO DATA after it. NEEDS
VERIFY follows 15 minutes after the first refusal, once there are five; refusals from before the key was saved count, because a save
does not clear them. If NEEDS VERIFY was already up from those 15 minutes, it stays up through the save.

Also from the review: the `[perf]` line's `episodes=` now counts an outage at the start too.

## On a bench board (1.28)

Set My own ADS-B receiver to an address where nothing answers, then restart. Nothing else is touched.

- **V1, main:** 3 minutes after the restart the sweep still turns and no line shows.
- **V2, the fix:** NO DATA in red, and no sweep, 75 to 80 s after the first request. The FEED row on the Stats screen is amber.
- **V3, the fix:** a receiver starts answering at that same address, with an empty list, and no setting is touched. Before it starts the
  line is still up (the control). Within 10 s of its first answer the line is gone and the sweep turns. When its list then holds
  three made-up planes, they are on the radar within 10 s.
  (Amended before any run, from review: V3 first put the source back to Blipscope Cloud. That is a settings save, and a save clears the
  line by itself while nothing has been merged, so the row could not fail.)
- **V4, the fix, on a board that has no key** (Blipscope Cloud, a location saved): NEEDS VERIFY with the address row, 75 to 80 s after
  the first picture request, and never NO DATA before it. The key cannot be taken off through the settings page, so this needs a
  board that never had one.

### As read on the board, 2026-12-24

One 1.28 that never had a key, with v20, then main (6a38e584), then this change (built from a262a18b; its changed source lines are
the ones on this branch today). The line was read from the board's own screen copy.

| row | read | verdict |
|---|---|---|
| v20, 100 s and 200 s after a restart | rings and a sweep, no aircraft, no line | the fault, in v20 too |
| V1, main | no line in 40 readings, 33 to 228 s after the restart | as predicted |
| V2, the fix, after a restart | none, then NO DATA, and it stayed | as predicted |
| V2, the time, from a settings save | NO DATA 77 s after the save | as predicted |
| V3, the fix | NO DATA, the first answer, no line 1 to 2 s later; three planes in a picture taken 8 to 11 s after they were first sent | the line as predicted; the 10 s for the planes fits, but is not shown to the second |
| V4, the fix, first run | STALE 37 to 39 s after the save, NEEDS VERIFY with the address row after 67 to 69 s, never NO DATA | **not as predicted** |
| V4 again, after a restart | none, then NEEDS VERIFY with the address row 78 to 79 s after the save; never STALE, never NO DATA | as predicted |

**V4's first run tested another case.** V3 had just given the board a picture. From then on both times count from the last picture,
about 6 to 8 s before the save: STALE at 45 s, 75 s for rule 8. A save starts the 75 s again only while nothing has been merged. That
is the code as written; the order of the rows was wrong. The second run was registered before it ran, and restarted the board first.

Not read: the FEED row on the Stats screen, and whether the sweep stands still (the host rows cover the ladder that both read).

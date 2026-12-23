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

## On a bench board (1.28)

Set My own ADS-B receiver to an address where nothing answers, then restart. Nothing else is touched.

- **V1, main:** 3 minutes after the restart the sweep still turns and no line shows.
- **V2, the fix:** NO DATA in red, and no sweep, 75 to 80 s after the first request. The FEED row on the Stats screen is amber.
- **V3, the fix:** the source put back to Blipscope Cloud: the line goes and the planes come at the first picture.

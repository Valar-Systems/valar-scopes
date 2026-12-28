# A slow source is not an outage: the hold waits for a late poll

Registered before the code. New in v21, with the hold (rule 3 of `include/StaleLook.h`). In v20 the planes kept moving.

## The fault, from the source

The sweep stops when the picture is 75 s old, and from that frame the hold keeps every plane in place until fresh data comes.
OpenSky without an account is asked only every 217.6 s, so that its day's credits last. Its picture is therefore older than 75 s
for about two thirds of the time, with nothing wrong: the planes would stand still for over two minutes in every four, then jump.

## The rule

The owner, 2026-12-23: "no-account planes: keep moving, with the STALE line showing as in v20."

- A source polled every 75 s or faster is unchanged: the hold begins on the frame the sweep stops.
- For a slower source the hold begins only when the poll itself is late: the picture is one and a half polls old. That is
  326.4 s for OpenSky without an account.
- The sweep still stops at 75 s, and the STALE line and its times are unchanged, on every source.

So Blipscope Cloud (5, 15 and 60 s), an own receiver (1 s) and OpenSky with an account (about 22 s) behave exactly as before.

## Predictions

`test/host/test_stale_look.cpp`, V rows, and W9, W13 and W16 of `check_stale_look_wired.py`. On the code before this, the test does
not compile, and W9, W13 and W16 are False (W13 reads the same line as W9). After the fix every row passes: 55 checks, where
there were 48.

- **V1** the sweep turns: no hold. **V2** polls of 1, 5, 15, 22, 60 and 75 s: held as soon as the sweep stops.
- **V3** a 217.6 s poll, 217 s old: not held. **V4** 1 ms before one and a half polls: not held. **V5** at one and a half: held.
- **V6** three polls in a row that each answer 5 s after they are asked: no frame is held.
- **V7** then one poll is missed: the hold begins at 326.4 s, and the next answer releases it.

| plant | break | red |
|---|---|---|
| S-SWEEPONLY | the hold follows the sweep on every source | V3, V4, V6, V7 |
| S-ONEPOLL | late means one poll, not one and a half | V4, V6, V7 |
| S-ALLWAIT | the fast sources wait too | V2 |
| S-NOSWEEP | the hold ignores the sweep | V1 |
| S-STEPSWEEP | Update steps the hold by the sweep | W9, W13 |
| S-ENDSWEEP | the prune ends the hold by the sweep | W16 |
| S-SEEDPOLL | the rule is given the seed interval, not the current one | W9 |

### The first run, and amendment 1 (written before the test was changed)

All 55 checks passed. 54 of the 56 plants read as predicted. Two did not:

- **S-STUCK** (an older plant: fresh data does not release the hold) was red in V7 as well as H3. V7 also checks that the next
  answer releases the hold, so it should be. The prediction had left it out. Its red set becomes H3 and V7.
- **S-ONEPOLL** was red in V4 and V7, but not in V6. V6 could not see it: every simulated answer came exactly 5 s after its ask, so
  the gap between two pictures was never longer than one poll. Real answers vary, and a slower one after a faster one makes a
  longer gap, which is the case the half poll is there for.

**The change:** in V6 and V7 the answers come 5, 2, 9 and 4 s after their asks, so the longest gap over the good polls is 224.6 s.
**Predicted:** all 55 checks pass; the hold still begins at 326.4 s; S-ONEPOLL is red in V4, V6 and V7, as first registered;
S-STUCK in H3 and V7; every other plant as before.

## On a bench board (1.28), OpenSky with no account

- **V-B1, before the fix:** from 75 s after a picture, no plane moves until the next one.
- **V-B2, the fix:** the planes keep moving from one picture to the next, with the STALE line up and the sweep stopped from 75 s.
- **V-B3, the fix, Blipscope Cloud with its internet cut:** the planes stop when the sweep stops, as before.

### Read on 2026-12-23, one bench 1.28 over a busy airport

Before the fix: main 6a38e584. The fix: 251256e3, whose source files for this change are the same as this branch's.

| Row | Predicted, in numbers | Read | |
|---|---|---|---|
| V-B1 | STALE at both ends of 60 s; 0 px of the sky changed | 17:25:01Z to 17:26:06Z: STALE, STALE; 0 px in 0 patches | as predicted, the fault |
| V-B2 | STALE at both ends of 60 s; at least 24 px changed, in at least 2 separate patches | 17:31:04Z to 17:32:06Z: STALE, STALE; 2,653 px in 1 patch | the fault is gone; **the patch count is not as predicted: 1, not 2** |
| V-B3 | the planes stop when the sweep stops | - | **not run on a board** |

- **Why one patch:** at that range every plane stood close to the airport in the middle of the glass, so what moved joined into one patch.
- **What the patch count was for:** to rule out that only one thing moved. The reviewer did that instead, on two pictures of the fix (17:29:54Z
  and 17:32:07Z): three planes stand in different places. The first picture is from before STALE, so the pictures don't prove
  the fix by themselves; the pair of copies does.

### V-B3r, a new row, registered on 2026-12-23 before it ran: an own receiver that stops answering

It is **not V-B3**: Blipscope Cloud itself was not tested on a board. It tests the same rule, because `HoldsSky()` asks only how often a source is polled
(every 75 s or faster), never which source it is.

A PC served three made-up planes for 40 s, always at the same places, and then stopped. **Predicted:** two screen copies 60 s apart, begun 80 to 95 s after
the last answer: STALE at both ends, no sweep, 0 px of the sky changed. **Control:** the planes stand in different places before the stop and after the
pair, since they may move until the sweep stops.

**Read, the fix (251256e3):** 18:17:54Z to 18:18:56Z, STALE at both ends, no sweep, **0 px in 0 patches**. Control: all three planes had moved, each along its own
track. As predicted.

**V-B3r stands in for V-B3 (decided 2026-12-23).** For every source asked every 75 s or faster, Blipscope Cloud among them, `HoldsSky()` is true as soon as the sweep stops, which is
the value main uses today. Only a slower source takes the new path. Blipscope Cloud itself stays untested on a board.

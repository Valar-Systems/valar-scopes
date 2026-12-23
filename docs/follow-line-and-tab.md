# Two texts an owner should not see

Registered before the code. Both are in v20 as well.

## The timing line on the radar

With a Follow aircraft set on the settings page, the radar draws a line such as `trk 312/1024 s156  0.1/0.3ms` across the bottom
of the glass, whether or not that aircraft is in range. It is the bench's draw-cost readout (`DrawFollowHud`), and its own comment
calls it "Bench instrumentation, not product UI", but nothing kept it out of a customer's image. The same numbers go to the
serial log in the `[follow]` line, which stays.

**The rule:** the readout is compiled only under `FOLLOW_BENCH`: its declaration, its body and its one call.

## The tab that does not exist

On the Collection tab, a board that has not joined the leaderboard says: "Turn on the spotting leaderboard under Location & Radar".
There is no such tab. The switch is further down the same tab.

**The rule:** the sentence says where the switch is, "Turn on the spotting leaderboard below", and the switch is below it.

## Predictions

`test/host/check_follow_line_and_tab.py`:

- **T1** `DrawFollowHud` appears in code only inside `#ifdef FOLLOW_BENCH`, in the source and in the header.
- **T2** the sentence says "below" and names no tab, no text served to the owner names "Location & Radar", and the switch follows
  the sentence in the same section of the page.

On main: T1 False, T2 False. After the fix: both True.

Sabotages (`test/host/sabotage_follow_line_and_tab.py`), each red in its own row and nothing else:

| plant | break | red |
|---|---|---|
| S1 | the call is back outside the bench's `#ifdef` | T1 |
| S2 | the body is compiled for everyone, with the call still guarded | T1 |
| S3 | the sentence names the old tab again | T2 |
| S4 | the sentence moves to after the switch it calls "below" | T2 |

In the images: `trk OFF: no PSRAM` is in the 1.28's image from main, and in no image from this branch.

## On a bench board (1.28) and in a browser

- **V1, main:** with a Follow aircraft set, the line is on the radar's bottom edge. **V2, the fix:** it is not, and the
  `[follow]` serial line still comes.
- **V3, main, in a browser:** the Collection tab says "under Location & Radar". **V4, the fix:** it says "below", and the switch is
  below it.

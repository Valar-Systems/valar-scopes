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

### Read on 2026-12-23, one bench 1.28

Main 6a38e584. The fix: fb1799d4, whose firmware change is the same as this branch's but for one word in a comment. The line is counted as pixels of
its colour at the radar's bottom edge, in the board's own screen copy. Read **with the photo card switched off**: a card that opens by itself covers
the radar, and the line is drawn only there. A run counts only if a picture before and one after both show the radar.

| Row | Read | |
|---|---|---|
| V1, run 1 | 0 px while following; a photo card was over the radar | off, for that reason; not counted |
| V1, run 2 | the radar before, a photo card after: the bench tool had switched the cards on instead of off | no reading |
| V1, run 3 | 0 px, then 265 px while following; the two pictures failed | not counted |
| V1, run 4 | 0 px, then 265 px while following; the radar in both pictures | as predicted, the fault |
| V2 | 0 px, then 0 px while following; the radar in both pictures; a `[follow]` serial line came | as predicted, gone |
| V3, V4 | the board's own page: main has "under Location & Radar"; the fix has not, and has the new sentence | the texts as predicted. Read from the page's source by a script, not seen in a browser |

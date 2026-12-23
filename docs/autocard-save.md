# Saving the settings is not a touch on the auto card

Registered before the code. New in v21, with the auto card (#427, docs/autocard.md).

## The fault, from the source

An auto card closes by itself after 15 s. A touch makes it the owner's card: it stays, and its aircraft is claimed in the
logbook, as a tap would have done. `UpdateAutoCard` asked `lastTouchActivityMs` whether there had been a touch. `Initialise()`
stamps that same clock, to rest the lookups for a few seconds, and it runs on every settings save. So a Save, or "Use my
location", within the 15 s claimed the aircraft and kept the card up until the 3-minute idle close, with nobody at the glass.

## The rule

Only a touched sample makes an auto card the owner's. `NoteTouch()` is the one place that says so: it stamps the clock and, while
an auto card is up, marks it. `ProcessTouchSample` calls it, and so does the alert bench's key that stands for a touch.
`Initialise()` still stamps the clock alone, so the lookups still rest and no new card opens for 15 s after a Save.
`AutoOpenCard` clears the mark, so each card starts untouched.

Not changed: how long a card stays, when one opens, what a real touch does, the 3-minute idle close of the owner's card.

## Predictions

One new row in `test/host/check_autocard_open.py`:

- **S19** the card becomes the owner's from the mark alone; the mark is set only in `NoteTouch`, cleared in `AutoOpenCard`, and
  `Initialise` neither sets it nor calls `NoteTouch`.

On main: S19 False, S1 and S3 to S18 as they are now. After the fix: every row True.

Sabotages (`test/host/sabotage_autocard.py`), each red in S19 and nothing else:

| plant | break |
|---|---|
| X-SV1 | the card asks the touch clock again |
| X-SV2 | a settings save goes through `NoteTouch` |
| X-SV3 | a new card keeps the last one's mark |
| X-SV4 | a touch stamps the clock and never marks the card |

## On a bench board (1.28, cloud feed, daylight, the auto card on)

The bench waits for the serial line `[autocard] open`, then posts one harmless setting to `/save` inside 10 s. Nobody touches it.

- **V1, main:** `[autocard] touched: now the owner's card` follows the save, and the card is still up 30 s after it opened.
- **V2, the fix:** no `touched` line, and `[autocard] close: dwell` 15 to 16 s after it opened.
- **V3, the fix:** a finger on the next auto card gives the `touched` line, and the card stays past 30 s.

V1 not showing the fault stops the run: the reading above would be wrong.

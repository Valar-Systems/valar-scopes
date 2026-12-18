# Two weather tests near vitest's 5 s default: explicit timeouts (predictions first)

**The ruling (reviewer chat, pasted by Daniel, 2026-11-04 ~20:00Z), item 2, verbatim:**
> 2. The timeouts get a fix, not only a re-run. K4' also hit vitest's 5 s default in my own run earlier today, so it sits
>    near the limit. Small PR, predictions first: each of the two tests' durations, read from CI's logs on both legs,
>    and an explicit timeout with margin for each (or a faster test). Their checks and sabotages are unchanged.

**What happened.** Main's CI at `1beba4e` (#521's merge, run 41897250440) failed on its first attempt: two tests timed
out at vitest's 5,000 ms default, with no wrong answer. The re-run of the failed job passed.

## The two tests' durations, read from CI's own logs (`tools/wx/ci_durations.py`), every run that ran them

"Both legs" read as the pull-request runs and main's push runs. Times in ms, from vitest's slow-test lines in the
`test (proxy)` job's log.

| run | event | K4′'s sabotage (`wx-opera.test.ts`, "SABOTAGE: tilesY for tilesX fails cell for cell") | WS2 (`wx-crop.test.ts`, "200 / 200 crops through the worker are byte-identical to the flat reference") |
|---|---|---|---|
| `1ccc7f1` | push | 3,122 | 2,043 |
| `edfe52f` | pull request | 3,265 | 2,231 |
| `04da4bc` | pull request | 3,228 | 2,711 |
| `1beba4e` attempt 1 | push | **5,383** (timed out) | **5,627** (timed out) |
| `1beba4e` attempt 2 | push | 3,996 | 3,450 |
| `e8dfa45` | push | 3,270 | 2,518 |

- **The worst readings:** 5,383 ms (K4′) and 5,627 ms (WS2), both on the slow attempt.
- **The usual readings:** 3.1-4.0 s and 2.0-3.5 s: 41-80 % of the default. A slow runner pushes them past it.

## The fix: an explicit timeout with margin on each; nothing else changes

- **K4′'s sabotage** takes the file's own `SLOW` (180,000 ms), as its other heavy tests do: **33×** its worst reading.
- **WS2's 200-crop test** takes an explicit **60,000 ms**: **10.7×** its worst reading. `wx-crop.test.ts` has no
  timeout constant today, so the number is written at the test with a comment citing these readings.
- **No check, assertion or sabotage changes.** A faster K4′ (counting unreadable tiles instead of catching one
  exception per cell) was considered and not taken: it would rewrite the code under the check, and the ruling keeps
  the checks unchanged.

## Predictions, frozen before the code

| | check | predicted |
|---|---|---|
| **TO1** | the diff | it touches exactly the two tests' closing lines (a timeout argument added) and comments, and nothing else under `proxy/` |
| **TO2** | both test files locally | pass, with the same assertions |
| **TO3** | **the sabotage:** the K4′ test's timeout planted at 1 ms, run locally | **that test times out (red),** which shows the explicit argument governs. Restored from a byte copy, sha checked |
| **TO4** | CI on the PR head, **counted only from the finished run** | **41 check-runs: 38 success, 3 skipped** (`version`, `promote`, `ship-alert`), **0 failed.** Both tests pass, with their durations printed (not graded) |

**Outside the set:** any other reading means stop and report.

## The readings before the PR's CI (2026-11-04)

- **TO1, as predicted:** the diff is `proxy/test/wx-crop.test.ts` and `proxy/test/wx-opera.test.ts`, 6 insertions and
  2 deletions. Each test's closing line gains its timeout, plus two comment lines. Nothing else changes.
- **TO2, as predicted:** both files pass locally, 54 of 54 (WS2 2,375 ms, K4′ 3,792 ms).
- **TO3, as predicted:** with the K4′ test's timeout planted at 1 ms (applied: sha `b797b650eccb` → `f977a07b9245`),
  the test is **red, "Test timed out in 1ms"**. The file was restored from a byte copy (sha `b797b650eccb` again).
- **TO4** is read from the PR's finished CI run.

## 2026-12-17: K4′ made fast, WS2 split in four (the "not taken" above, reversed)

**Why now.** Main's push CI at `a861c135` failed on both attempts on exactly these two tests. This time it was not
vitest's timeout: the pool's connection dropped mid-run ("Network connection lost", from workerd). Read with
`tools/wx/ci_durations.py`, run 50138088983:

| attempt | K4′'s sabotage | WS2 |
|---|---|---|
| 1 | 6,292 ms, failed | 6,815 ms, failed |
| 2 | 6,046 ms, failed | 6,532 ms, failed |

A WS2 pass at 6,118 ms had been seen before, so there is **no duration threshold**. The drop hits whatever test is
running, and a long test is more exposed to it. The explicit timeouts above stay; they answer vitest's limit, which
is a different thing.

**The reversal.** The fix above considered a faster K4′ and did not take it, because that ruling kept the checks
unchanged. The reviewer's lead of 2026-12-16 and the plan's after-launch item asked for it; the orchestrator set the
timing on 2026-12-17. **Test code only: nothing under `proxy/src/` changes.** It merged as #924 (squash `a2e8f4929cfa`),
holding the two test files and nothing else, so that it could merge past a red main if that were needed. This record
and the `ci_durations.py` change followed separately.

**The changes.**

- **K4′:** `roundTripDiffs` walks the grid tile by tile. It reads each tile's first cell through the same reader
  (`tiledCellAt`). If that throws, the tile was never produced, and all its cells count as differing without being
  read. This is exact, not an estimate: the reader decides "not fetched" from the tile alone, so a tile's cells all
  throw or none do. On the 3 × 2 grid this replaces about 491,000 caught throws with 2.
- **WS2:** the 200-crop test becomes four tests, one per range (25, 80, 160, 300), each over the same 50 airports
  and each keeping the 60 s timeout. The CONTROL (50 × 4 = 200) is unchanged and is what makes the four add up.
  WS2's sabotage test keeps its loop and its "differing N / 200" reading, and gains the same explicit 60 s timeout.
  - The first version (#924) missed that timeout. It was found from a PR's CI log, where the test hit 5,972 ms and
    timed out at vitest's 5 s default.
  - Proved red first: with the timeout planted at 1 ms, that test is red, "Test timed out in 1ms".
  - Stopping the loop at the first differing crop was not taken, because it would change the reading.
- **`tools/wx/ci_durations.py`** reads the four new titles and keeps the old one for older runs. It checks each
  test's source at the run's commit before reading its log line:
  - a test whose source is absent reads **"not in this commit"**;
  - a test that is present but printed no duration reads **"no duration line (<= 300 ms if the job passed)"**,
    because vitest prints a duration only for a test over 300 ms;
  - a FAIL line with no duration reads **"FAILED, no duration line"**, which claims no cause;
  - a log that cannot be read marks the row **UNREADABLE**.

  The first version printed "no duration line" for an absent test too, which reads as "fast". The review caught it
  before merge.

**Readings.** Local runs on Windows, two before and two after; the predictions were registered before any of them.

| | before | after |
|---|---|---|
| K4′'s sabotage | 3,407 / 3,504 ms, count 1,001,498 | 63 / 60 ms, count **1,001,498 (equal)** |
| WS2 | one test, 1,291 / 1,207 ms | four parts, 133-524 ms each; sums 1,202 / 1,205 ms |
| the two files | 69 of 69 pass | 72 of 72 pass |

- **One prediction missed:** the r=300 part was predicted to take under 40 % of the old test's time, and took
  41.9 % / 41.2 %. It was recorded as a miss and not re-worded.
- **On CI** (#924's pull-request run, read with `ci_durations.py`): K4′'s sabotage printed no duration line, so it
  took under 300 ms. The WS2 parts took 890 / 1,627 / 1,702 / 2,579 ms, each under the predicted 3,000 ms.
  - That runner was slow: the four parts sum to 6,798 ms, about the old single test's worst.
  - So the split cuts each test's exposure to the drop, not the total.
  - r=300 is now the longest piece. Splitting it further is not proposed unless the drop lands on it.
- **The sabotages bite:**
  - the true meta handed to K4′'s sabotage gives a count of 0, and the test is red;
  - a broken shortcut (missing tiles counted as 0) keeps K4′ green but gives 510,498 = 1,001,498 − 491,000. So the
    equality of the count is the check that catches it, not the `> 0`;
  - ty/tx swapped in the worker's own tile reader (`src/wx/handler.ts`, planted and restored) turns WS2 parts red.
- **On Windows, when a WS2 part is already red, a later part can abort the file with EBUSY; the run stays red.**
  This was seen under the handler sabotage: the storage pop could not unlink an R2 blob file. With the unsplit test
  in place, the same plant did not abort the file, so the split is what exposes it. It never turns a red into a
  green. That Linux CI cannot show it (an open file unlinks on Linux) is reasoning, not measured. One possible cause
  is unproven: range-read bodies left open in the handler when one read fails. That would be `src/`, outside this
  change, and a candidate for its own item.
- **The next candidate, not changed here:** Stage 1c's MP3 (`wx-opera.test.ts`) took 3,116 ms locally, about K4′'s
  old size.

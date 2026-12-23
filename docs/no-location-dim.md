# No location set: the night dim must not use the sun at 0,0

Registered before the code. Base: main `c24a32b8`.

## The fault

`AircraftManager::Initialise()` parses an unset location to 0,0 and sets `hasLocation` false. `UpdateBrightness()` asks
whether it is night at `lat, lon` without reading `hasLocation`, so a unit with no location follows the sun at 0,0. Night
there runs from about 18:05Z to 05:56Z in late December: 10 AM to 10 PM Pacific. Auto-dim is on by default, so a new
unit's Connect and SET YOUR LOCATION screens drop to a fifth of their brightness in daylight as soon as the clock is set.
That level is also carried to the next boot. The auto card's night test copies the dimming's, so it has the same fault.

v20 has the same line.

## The rule

`include/DimNight.h`: it is night only when the clock is set, a location is saved, and the sun there is down. No location
means "not night", so the panel sits at the owner's own level.

- "Not night", rather than "no change" as `DayNight.h` answers: a unit that already carries the dimmed level would
  otherwise stay dim.
- 0,0 typed in as a real place still counts as a location.
- The night clock follows the same verdict (`NightClockActive` reads `nightNow`), so a unit with no location no longer
  shows it during the night at 0,0.

## Left alone on purpose

- **The 7-day preventive reboot** (`PreventiveRebootDue`) also asks for the night at `lat, lon`. With this rule a unit
  with no location would never see a night, and so would never take that reboot.
- **The poll rate** (`CurrentPollIntervalMs`): a unit with no location would poll at the idle rate instead of the night
  rate. That is a cost question, not a display fault.

## Host checks (`test/host/test_dim_night.cpp`, `test/host/check_dim_night_wired.py`)

| Row | Claim |
|---|---|
| N0 | CONTROL, by `SolarDim.h`: at 2026-12-25 20:00Z the sun is down at 0,0 and up at 40,-100 |
| N1 | No location, 20:00Z: not night |
| N2 | No clock: not night, and the sun is not asked |
| N3 | A location where the sun is down: night |
| N4 | A location where the sun is up: not night |
| N5 | 0,0 saved as a location, 20:00Z: night |
| D1 | `UpdateBrightness` takes its night from the rule, with `hasLocation` |
| D2 | The auto card takes its night from the rule, with `hasLocation` |

**Red first:** on main's source D1 and D2 are both False (exit 1), and the test does not compile, since the rule is not
there yet.

**Sabotages** (`test/host/sabotage_dim_night.py`), each with exactly these rows red:

| Plant | Red |
|---|---|
| S1 the rule ignores the location | N1 |
| S2 the rule ignores the clock | N2 |
| S3 the rule never says night | N3, N5 |
| S4 the dim asks the sun directly again | D1 |
| S5 the auto card asks the sun directly again | D2 |
| S6 the dim passes true for the location | D1 |

## On the bench: a 1.28, between 18:05Z and 05:50Z

The board's settings are kept as a byte copy of its NVS partition, read before the first write. At the end that copy is
written back and the partition is read again and compared: a save cannot remove a setting, so posting the old values back
would leave new keys behind. The copy holds the Wi-Fi password and keys: it stays on the bench PC and is never printed.
Deleting it needs the owner's word.

The location is cleared by a partial POST to `/save` holding only `latitude=` and `longitude=`; with no `cfg-form` marker
nothing else on the page changes. Two settings are read first, and corrected in that same POST if they are off:

- **auto-dim must be on.** With it off B2 cannot dim, and that says nothing about the fault. B2, B3 and B5 count only while
  it reads on.
- **the configured brightness, B, must be at least 50.** The dimmed level is B/5 but never under 10, so below 50 the number
  in B2 would be wrong while the code is right.

| Step | Image | Prediction |
|---|---|---|
| B1 | main | location saved, daytime there: `bright=B/B`, no NIGHT |
| B2 | main | location cleared, clock set: `[dim] brightness -> B/5 (night)` within 25 s, and the glass visibly dims. **The fault.** |
| B3 | main | restart, location still cleared: the first light is already at B/5 (`bright=` on the first health line) |
| B4 | the fix | app-only flash, location still cleared: `[dim] brightness -> B (day)`, then `bright=B/B`, no NIGHT. **Gone.** |
| B5 | the fix | a location where it is night now, saved: `[dim] brightness -> B/5 (night)` within 25 s. The dim still works. |
| B6 | the board's own image | the app image written first, then the NVS copy last, read back byte for byte equal with the chip still in its loader. The app does not run after the copy is written, or it could write settings of its own |

If B2 does not dim with auto-dim on, stop: the fault is not what this page says it is.

### Read on 2026-12-23, one bench 1.28

Main 6a38e584, and this branch's image d9cf5f7f. Auto-dim on, B = 255. The brightness is read from the serial line: nobody looked at the
glass, so "visibly dims" in B2 was not shown.

| Step | Read | |
|---|---|---|
| B1 | `bright=255/255`, no NIGHT | as predicted |
| B2, first run, 17:15Z | location cleared; still `bright=255/255` 30 s later | **outside this page's window** (18:05Z to 05:50Z): the sun was still 10 degrees up at 0,0. It says nothing about main or the fix |
| B2, second and last run, 18:10Z | location cleared 18:10:52Z; `brightness -> 51 (night)` 18:10:53Z; `bright=51/255 NIGHT` | as predicted, the fault |
| B3 | restarted 18:11:36Z; the first health line read: `bright=51/255 NIGHT` | as predicted |
| B4 | `brightness -> 255 (day)`, then `bright=255/255`, no NIGHT | as predicted, gone |
| B5 | London saved 18:14:04Z; `brightness -> 51 (night)` 18:14:05Z; `bright=51/255 NIGHT` | as predicted |
| B6 | app image first, then the NVS copy; all 86,016 bytes read back equal | as predicted |

# A "%" in a saved text box must not damage the settings page

Registered before the code. Base: main `c24a32b8`.

## The fault

The settings page is served through ESPAsyncWebServer's `%PLACEHOLDER%` processing. The library writes a placeholder's
value into its buffer and goes on scanning from the start of that value (`WebResponses.cpp`,
`_fillBufferAndProcessTemplates`, 3.11.1, the version `platformio.ini` pins). So a `%` inside a saved value is read as the
start of another placeholder, and everything up to the next `%` is lost.

`HtmlEscape` escapes `& < > " '` and not `%`. Saving a location named `50% cabin` stores it correctly, but the next time
the page opens, that box holds garbage and boxes after it can be missing, the Save button among them.
`scripts/check-config-form.py` already refuses a literal `%` in the source; it cannot see a stored value.

v20 has the same line.

## The rule

`HtmlEscape` also turns `%` into `&#37;`. The browser shows and posts back a plain `%`. It is applied when the page is
drawn, so a unit that already holds such a value is repaired by the update, with nothing to re-type. The function moves to
`include/HtmlEscape.h` unchanged otherwise, so a host test can run it.

## Host checks (`test/host/test_config_percent.cpp`, `test/host/check_config_percent_wired.py`)

The test runs the library's routine, transcribed from 3.11.1, over the radar page's own text from
`src/ConfigurationWebServer.cpp`. "Whole" means the served page is byte for byte the page with each placeholder replaced
once. Each value is tried in every free-text box, at 24 buffer sizes from 993 to 1016 bytes.

| Row | Claim |
|---|---|
| H0 | CONTROL: with no `%` in any value, every render is whole |
| H1 | One `%`: `50% cabin` leaves the page whole |
| H2 | Two: `100% A 50% B`, and `a%20b%20c`, leave it whole |
| H3 | A value that spells a placeholder, `%RADIUS%`, leaves it whole |
| H4 | What the browser decodes is what was saved, for `& < > " ' %` and for the text `&#37;` itself |
| E1 | The page's file uses the one `HtmlEscape`, from the header, and defines none of its own |
| E2 | Every free-text box the test fills is read through `HtmlEscape` in the page's file |
| E3 | `platformio.ini` still pins the library version the routine was transcribed from |
| E4 | Missileer's screens box is read through `HtmlEscape` too |

**Red first:** with `HtmlEscape` moved but not changed, H1, H2 and H3 are red, and H0 and H4 are green. On main's source
E1 is False.

**A miss, 2026-12-23:** the first run on main's source had E2 False as well, which was not predicted. The check read every
edition's page, not only the radar's. It now reads the radar page's block alone, the page this change is about.

**Sabotages** (`test/host/sabotage_config_percent.py`), each with exactly these rows red:

| Plant | Red |
|---|---|
| P1 `%` is not escaped | H1, H2, H3 |
| P2 `%` becomes the wrong character | H4 |
| P3 `&` is not escaped | H4 |
| P4 the page's file has its own `HtmlEscape` again | E1 |
| P5 one box is read without it | E2 |
| P6 the library moves to another version | E3 |
| P7 Missileer's screens box is read without it | E4 |

## On the bench: a 1.28

The board's settings are kept as a byte copy of its NVS partition, read before the first write. At the end that copy is
written back and the partition is read again and compared: a save cannot remove a setting, so posting the old values back
would leave new keys behind. The copy holds the Wi-Fi password and keys: it stays on the bench PC, is never printed.
Deleting it needs the owner's word.

Names are set by a partial POST to `/save` with no `cfg-form` marker, so nothing else changes. The page is fetched and read by a script that prints box names
and yes or no only, never a value.

| Step | Image | Prediction |
|---|---|---|
| C1 | main | nothing planted: every box present, the Save button present |
| C2 | main | `loc0-name` = `50% cabin`: the box does not read `50% cabin`, and at least one later box is missing. **The fault.** |
| C3 | main | `mqtt-user` = `desk%home` alone: tried for a missing Save button. The host runs put this at most sizes, not all, so either answer is recorded |
| C4 | the fix | app-only flash, C2's value still stored and not re-typed: the box reads `50% cabin`, every box and Save present. **Repaired.** |
| C5 | the fix | `loc0-name` alone posted back, with the value a browser decodes from the page: it still reads `50% cabin` |
| C6 | the board's own image | the NVS copy written back and read back byte for byte equal |

If C2's box reads correctly, stop: the fault is not what this page says it is.

## Amendment 1, 2026-12-23, after review and before any bench run

- **E4 and P7 are new.** Missileer's screens box was the one box on its page that skipped `HtmlEscape`, so the same fault
  was there. Red first: E4 is False before that line changes.
- **C5** posted the whole form. That writes a saved copy of every default the board had never saved, and the page looks the
  same before and after. It now posts the one box.
- **C6** compared settings read from the page. It now compares the NVS partition itself.

## Amendment 2, 2026-12-23, before its code: the "Also color" box

The Highlight list's own box ("Also color") holds free text too, but it is put together where the page asks for it, so E2 does not read it.
The code already passes it through `HtmlEscape`; nothing held that.

- **E5** The "Also color" box is served through `HtmlEscape`, and in no other way. **Predicted:** True on main and on this branch.
- **P8** It is served without `HtmlEscape`. **Predicted red:** E5 alone.

Tests only: no firmware line changes.

**Amendment 2, as read on 2026-12-23:** E5 is True on main and on this branch; P8 turns E5 red alone; P1 to P7 as before.

## Read on the bench, 2026-12-23, one bench 1.28

Main 6a38e584, and this branch's image 8d7e02ee. A "box" is one name among the page's input, select and textarea fields; main's page has 89.

| Step | Read | |
|---|---|---|
| C1 | 89 boxes, the Save button present | as predicted |
| C2 | the box does not hold `50% cabin`; 8 later boxes missing (81 left) | as predicted, the fault |
| C3 | `loc0-name` still set from C2: the Save button present, the same 8 boxes missing | recorded. **Not `mqtt-user` alone, as the step says,** so it adds nothing to C2 |
| C4 | `50% cabin` saved again on main first and the fault read again (it had been cleared in between); then the fix flashed: the box holds `50% cabin`, 89 boxes, Save present | as predicted, repaired |
| C5 | posted again: the box still holds `50% cabin`, 89 boxes | as predicted |
| C6 | the NVS copy written back last; all 86,016 bytes read back equal | as predicted |

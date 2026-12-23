# Save does nothing when the box at fault is on another tab

Registered before the code. In v20 as well.

The settings page is one form in tabs, and the one Save button is on seven of the eight tabs and saves them all. The browser checks
the boxes before it sends anything: a number out of its range, or no answer to "Aircraft details from the cloud" on a local
receiver. When a box fails, the browser stops the save, puts the cursor in that box and says what is wrong. It cannot do that for a
box that is not showing, so it does nothing at all: Save is pressed, nothing is saved, and nothing is said.

A box can be out of sight in two ways: its tab is not the open one, or it is in a closed fold (the MQTT port).

## The rule

When the browser refuses a save, the page shows the first refused box before the browser points at it: its tab is opened, and every
fold around it. The browser's own message does the rest. A save with nothing wrong is unchanged, and what the browser refuses is
unchanged.

Only the radar's page has tabs, so only it is changed.

## Predictions, in a browser

`test/host/save_other_tab.mjs` builds the page as the 1.28 compiles it (the page's own lines through the C++ compiler, with
`FEATURE_CLOUD_FEED`), fills it with good values, opens it in headless Chrome or Edge, and presses Save as an owner would.
"Pointed at" means: nothing was sent, the box is showing, and the cursor is in it.

| Row | What | main | the fix |
|---|---|---|---|
| **P1** | each box with a limit, given a bad value, Save pressed from another tab with every fold closed: pointed at | False | True |
| **P2** | local receiver, no answer about aircraft details, Save pressed from another tab: pointed at | False | True |
| **P3** | control: all boxes good, Save pressed on each of the seven tabs: sent once each time, and the tab stays | True | True |
| **P4** | control: a bad box on the open tab: pointed at, and the tab stays | True | True |
| **P5** | bad boxes on two other tabs: the first one on the page is pointed at | False | True |

The boxes in P1 are found on the page, not listed here: every `input` in the form that has a `min`, a `max` or `required`, except
sliders, which cannot hold a bad value. The check is blind if it finds fewer than five.

The check needs a browser, so it is run by hand and is not part of `run.sh`. In CI the fix is held by **T3** of
`check_follow_line_and_tab.py`: the page listens for the form's refused boxes (in the capture phase, since that event does not
bubble), acts on the first only, opens its tab and its folds, and does not cancel the browser's message. On main: False.

## Sabotages

In `sabotage_follow_line_and_tab.py` (T3 red, nothing else) and in the browser (`save_other_tab.mjs --sabotage`, exactly these rows red):

| plant | break | in the browser |
|---|---|---|
| S5 | not in the capture phase, so it is never called | P1, P2, P5 |
| S6 | the folds stay closed | P1 |
| S7 | the tab is not opened | P1, P2, P5 |
| S8 | the browser's message is cancelled | P1, P2, P4, P5 |
| S9 | every refused box is acted on, so the last one wins | P5 |

## Not covered

- Safari and Firefox. The behaviour used is in the HTML standard, but it is run here only in Chrome or Edge.
- A coordinate the page cannot read is refused by the page's own script, not by the browser. It says so beside Save, on any tab,
  and is unchanged.

## Results, on the PC (2026-12-23)

- **Main 2597432a, in Chrome:** P1, P2 and P5 False, P3 and P4 True. T3 False. As predicted.
- **The fix, in Chrome:** P1 to P5 True. T3 True. The boxes found: radius, time zone offset, radar up, lookup distance, MQTT port.
- **Sabotages:** S5 to S9 as predicted, both in the browser and in T3.
- **One rig fault, found and put right.** The first browser run on the fix read P1, P2 and P5 False. The probe asked each box
  `checkValidity()` to make sure it was bad, and that call sends the same event a refused Save does, so the page had acted before
  Save was pressed. It now reads `validity.valid`, which sends nothing. Main was run again with the corrected probe: the same rows
  as before. The page and the predictions were not changed.

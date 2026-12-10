# Weather under the planes: the device side

The radar edition's half of the weather layer, under the 2026-10-20 ruling:
- build it and test it on the host now;
- bench it as soon as a board is free;
- **device-side weather does not merge until the starved-seconds counter has landed and #245 has been
  ruled on from the soak.**

The server half is [docs/wx-server.md](wx-server.md) (#443). The device talks to it only through
`GET /api/v1/blipscope/wx/<product>?lat=&lon=&r=` and the WXC1 v1 bytes it returns, which
`include/WxCrop.h` decodes.

The colour scheme, the switch's name and its default are **provisional until Daniel picks from bench
screens**. Until then the scheme is **S2**: standard colours at 40 %, planes keep their colours with a
black outline. The switch was **off by default**; from v19 it is **on** (see "The layer on by default", the last section).

This document freezes the design and the predictions **before any device code exists**.

## The pieces

| | what | where | graded by |
|---|---|---|---|
| **WD1** | the radar's projection, extracted once, and its inverse | `include/RadarProjection.h`; `AircraftManager::ProjectAt` becomes a call to it | host |
| **WD2** | which crop cell each screen pixel shows | `include/WxLayer.h` (pure) | host |
| **WD3** | when to fetch, what to keep, when to hide | `include/WxPolicy.h` (pure) | host |
| **WD4** | S2: code to colour | `include/WxS2.h` (pure), from the pinned NWS table once #439 has merged | host + glass |
| **WD5** | the wiring: `FetchKind::Weather`, the PSRAM crop and layer buffers, the draw order, the config switch, the black plane outline | `AircraftManager`, `ConfigurationWebServer` | bench (Part B) |

**WD1 first, and as an extraction rather than a copy.** The layer has to invert exactly the projection
the planes are drawn with. A second transcription of `ProjectAt` would agree with it until one of them
changed: the `ChordWidthPx` row in CLAUDE.md. So the rule moves into one pure header, the radar calls
it, and the layer inverts it. That is a change to a shipping draw path, so WD1's first test pins the
extracted function to the current one bit for bit.

## Predictions (frozen before any device code)

Every check has a sabotage that must turn it red, and a check whose sabotage stays green is reported as
untrustworthy, not passed. The host checks run in `test/host/run.sh`, so in `host-tests`.

**WD1. The extraction is bit-identical.**
- **Reference:** the current `ProjectAt` body is copied verbatim into the test as the reference, and
  the copy is checked against the source text it came from, so a later edit to the original cannot
  leave a stale reference.
- **Sweep:**
  - homes at lat 20-55 by 2.5° × lon −125 to −65 by 5°;
  - view radii from 0.009° to 2.0° (5 steps);
  - rotations 0, 37, 90, 180 and 253°;
  - screen sizes 240, 412, 466 and 480;
  - targets on a 21 × 21 grid across ±1.2 view radii.
- **Predicted:** `radarproj::Project` returns the identical `(x, y)` for **every** case: 0 differences.
- *Sabotage:* `rotSin` sign flipped in the extraction, which must give differences > 0.

**WD2. The layer registers with the planes.** The layer computes in single precision: the ESP32-S3 has
no double-precision FPU, and a 480 px rebuild in software doubles would take about half a second.

**Setup:**
- the 8 server-made crops of WS7 (`test/fixtures/wx/server/`), with real server geometry;
- homes at each crop's centre ± 0.005°;
- view radii from each crop's own `r` (ProjectAt's clamp), at zoom × 1, × 0.6 and × 0.3;
- rotations 0, 37, 90, 180 and 253°;
- sizes 240, 412, 466 and 480.

**Predicted:**
- **(a) Every pixel against an independent reference.** The test inverts the projection itself, in
  double precision, from the forward formula, and shares no code with `WxLayer`. That gives each pixel
  centre's cell. **0 mismatches** except where the reference's position is within **1e-4 cells** of a
  cell boundary, where single and double precision may legitimately round differently. The count inside
  that band is printed.
- **(b) Round trip with the planes' projection.** For every crop cell whose centre projects onto the
  disc, `radarproj::Project` (truncating, as the planes do) gives a pixel. The cell `WxLayer` shows there
  is within **|Δrow|, |Δcol| ≤ 1** of the original cell. The bound: the pixel centre is at most 0.707 px
  from the projected point along either lat/lon axis (rotation turns the pixel), which is at most 1.18
  cells at the 2.0° clamp on 240 px, under 1.5. The share of exact hits is printed, not graded.
- **(c)** Every pixel off the round screen is `kOffDisc`: **0 exceptions**. The disc test is WxRender's
  integer test, generalised to size S.
- **(d)** Every on-disc pixel whose cell falls outside the crop is **14**, never dry: **0 exceptions**.

**Sabotages:**
- the layer ignores rotation: (a) must report mismatches > 0;
- the layer swaps rLat and rLon: (a) must report mismatches > 0;
- the layer flips y: (b) must report violations > 0.

**WD3. The fetch policy, as a table and as properties.** The table covers the transitions on: enabled /
disabled; 200 valid / 200 oversize / 200 invalid / 304 / 503 / 4xx / network error; clock set / not
set; location or range changed. Its asserted properties:
- **(a)** Disabled means **0 requests**, ever.
- **(b)** A 200 replaces the held crop **only** if it is ≤ 32,768 bytes, `wxcrop::Validate` is Ok, its
  frame epoch is ≥ the held one, and it answers the current query. Otherwise the held crop is kept.
- **(c)** **Never shown older than 600 s** by the NTP clock. **Never shown without a set clock.**
- **(d)** `If-None-Match` is sent only with an ETag earned **by the current query**. A location or range
  change drops the held crop and its ETag.
- **(e)** Polling every 60 s while enabled. On errors (503, 4xx, network) the interval backs off
  60 → 120 → 240 → 480 → 600 s cap, and resets on any 200 or 304.
- **(f)** A crop made entirely of 14 is held, but marked "outside coverage", so the note is shown instead
  of an empty overlay. The decision comes from the data, not a map.
- *Sabotages, one per property:*
  - (a) no enabled check;
  - (b) no size cap; and accepting an older epoch;
  - (c) no age check; and treating an unset clock as epoch 0;
  - (d) the ETag kept across a query change;
  - (e) no backoff;
  - (f) all-14 treated as dry.

  Each must turn exactly its own property red.

**WD4. S2 (provisional) as properties, not a picture.** The picture is Daniel's, from bench screens.
- Code 0 is **exactly** the background: nothing is drawn.
- Codes 1-13 are the pinned NWS table's colours **× 0.40** over black, rounded the same way on host and
  device.
- 14 and 15 are a dim dither, **never all-background in any 2 × 2 block**, and different from each other.
- No S2 colour equals a plane colour: the existing type palette is read from source, not transcribed.
- *Sabotages:*
  - 14 drawn as 0, which must fail "never dry";
  - × 0.4 dropped, which must fail the value check.
- **Not before #439 merges:** the pinned table lives there, and a second copy is how two palettes drift.

**Part B: the bench, weather on vs off** (ruled: these three are required). These need a free board,
and the starved-seconds counter for B3. Each runs as one capture per arm of equal length, the arms in
the same hour bands on consecutive days, on the same board and firmware image, with only the switch
changed.
- **B1. p95 frame time:** on − off **≤ 3 ms**. The layer is cached and replaces the `fillScreen` black,
  so steady-state frames copy instead of fill. A rebuild (a new crop, a zoom or rotation step, a home
  change) is a one-frame spike, reported separately with a bar of **≤ 40 ms** on the s3-128.
- **B2. Heap floor during weather fetches:**
  - the minimum free **internal** heap across all `/wx` fetches is within **2 KB** of the minimum across
    `/blips` fetches in the same arm;
  - `heaphealth::CanHandshake()` is never false during one.

  The crop and layer buffers are PSRAM, so the internal heap should not see weather at all.
- **B3. Starvation no worse:** starved seconds per hour, from the counter, with weather on ≤ off + the
  off arm's own hour-to-hour spread (its max − min). Weather adds a request per minute, so a real
  increase would show as a step, not noise.
- **Outside the set, in any arm:** stop and report. The arms are never re-run to get a better number.

**Outside the set (all of the above):** stop. The code, tests and bars are not edited to make a reading
come true. The raw reading goes to the reviewer, and the next step is decided then.

## Results (2026-10-20, host, Windows MinGW)

**WD1: AS PREDICTED.**
- **8,599,500** projections over the frozen sweep, **0** different from `ProjectAt`'s body at `788ad44`.
  The reference `test/host/ref_project_at.h` was cut by script; its body sha256 is `018192a40cf5…`, and
  it was checked byte-identical to the cut.
- *Sabotage* (rotSin sign flipped): 2,653,432 of 4,299,750 differ.

**WD2: (a), (c) and (d) AS PREDICTED; (b) OFF-PREDICTION.** 960 views (8 crops × 2 home offsets × 3
zooms × 5 rotations × 4 sizes).
- **(a)** 127,230,720 on-disc pixels; **0** mismatches outside the 1e-4 band, and 211,347 inside it.
  A read-only diagnostic split the band:
  - **211,232** lie within **1e-9** of a cell boundary. These are exact alignments: the test's home is a
    half-cell from each crop's centre;
  - the other **115** lie within **3.4 × 10⁻⁸** cells, the fixed point's precision.

  So every disagreement with the double reference is within 3.4e-8 cells of an edge.
- **(c)** 0 off-disc disagreements. **(d)** 0 outside-the-crop pixels that are not 14.
- **Sabotages:** rotation ignored, 16,845,039 mismatches; rLat/rLon swapped, 13,186,188; y flipped,
  8,600,352 round-trip violations. All red.
- **(b) OFF-PREDICTION: 1,740 of 25,098,437** crop cells land more than one cell away, against a frozen 0.
  - **Cause, from a read-only diagnostic:** **all 1,740** are points whose float x or y is in (−1, 0),
    and **0** are elsewhere. `Project` ends in `static_cast<int>`, which truncates toward zero, so a
    point at x = −0.4 lands on pixel 0, up to 1.5 px from that pixel's centre. The frozen bound
    assumed flooring: "the pixel centre is at most 0.707 px from the projected point". That holds only
    for non-negative coordinates.
  - **Alternative named:** a layer bug at the screen's edge pixels. **Excluded:** (a) grades every pixel,
    x = 0 and y = 0 included, against the independent reference, with 0 mismatches. And no violation
    has a non-negative float coordinate.
  - **This is a property of the planes' projection, unchanged and pre-existing:** a plane at x = −0.4 is
    drawn on column 0 too, and WD1 holds `Project` bit-identical to it. The test still asserts the
    frozen 0 and fails. **Nothing changes until there is a ruling.**

**WD3: AS PREDICTED.**
- The table: 12 / 12 rows.
- Random sequences: **200,000 steps, 0 violations** of each of (a)-(f). The sequences cover enable
  toggles, query changes (including a response landing after its query moved), clock set and unset,
  and 200 valid / oversize / invalid / older-frame / all-14, 304, 503, 404 and network failures.
- **Sabotages** (`test/host/sabotage_wx_policy.py`): **8 / 8 turn exactly their own property red, and no
  other.** Each plants into a copy of the header, and the real header's sha256 is unchanged before and
  after.
  - S-a: no enabled check.
  - S-b1: no size cap. S-b2: an older epoch accepted.
  - S-c1: no age check. S-c2: an unset clock read as epoch 0.
  - S-d: the ETag kept **and** sent across a query change. (d) has two guards, so removing one is
    correctly masked by the other.
  - S-e: no backoff.
  - S-f: all-14 shown as dry.
- **Rig note:** five plants first failed to compile under `-Werror`. Deleting a check removed a
  parameter's only use (`enabled`, `bytes`, `nowEpoch`, `clockSet`, `q`). Each was re-planted as a
  `(void)` reference. Those were compile refusals, not results; no measured value was involved.

## WD2 (b′), re-registered by ruling (2026-10-20), frozen before any run

**(b)'s frozen 0 stays a miss in the record.** 1,740 of 25,098,437 round trips were more than one cell
off. The ruling accepted the cause: `Project` truncates toward zero, so a point in (−1, 0) lands on
pixel 0, up to 1.5 px from that pixel's centre, and the frozen bound assumed flooring. **`Project` does
not change.** It is the planes' existing behaviour, WD1 pins it bit for bit, and the visible effect is at
most about 1.5 px on the left and top edge pixels.

**(b′): the same round trip, split by where the float projection fell.** It covers the same 960 views
and every crop cell whose centre `Project` puts on an on-disc pixel. The test recomputes `Project`'s
float x and y to classify each point. **Control:** for every point, `(int)x` and `(int)y` must equal
what `Project` returned, or the classification is BLIND.

**The bound, derived per view the same way as the frozen one.** `kRow` and `kCol` are the view's cells
per pixel along the lat and lon axes: `(2 rLat / size) / cellLat` and `(2 rLon / size) / cellLon`.
- **(b′1): x ≥ 0 and y ≥ 0.** The pixel centre is within 0.5 px of the point on each screen axis, so
  within **0.7071 px** along any rotated axis. The bound is `|Δrow| ≤ ⌊0.7071 · kRow + 0.5⌋` and
  `|Δcol| ≤ ⌊0.7071 · kCol + 0.5⌋`. That is ≤ 1 everywhere, since k ≤ 1.667, so it is the frozen ≤ 1.
  **Predicted: 0 violations.**
- **(b′2): x or y in (−1, 0).** The truncated axis is up to 1.5 px from the pixel centre and the other up
  to 0.5 px, so along any rotated axis up to **√(1.5² + 0.5²) = 1.5811 px**. The bound is
  `|Δrow| ≤ ⌊1.5811 · kRow + 0.5⌋` and `|Δcol| ≤ ⌊1.5811 · kCol + 0.5⌋`: at most 3 at the 2.0° clamp
  on 240 px. **Predicted: 0 violations.** The count of b′2 points is printed: **1,740 or more**, since it
  includes the 1,740 that failed (b).
- **Both x and y in (−1, 0)** would land on pixel (0, 0), which is off the disc for every size.
  **Predicted count: 0.**

**Sabotages:** all three existing WD2 sabotages (rotation ignored, rLat/rLon swapped, y flipped) now also
run through the round trip, and **each must give (b′1) violations > 0**.

**Outside the set:** stop and report.

### WD2 (b′) results (2026-10-20): AS PREDICTED

| | result |
|---|---|
| control: the classification's float x, y truncate to `Project`'s own pixel | **0** disagreements |
| **(b′1)** x, y ≥ 0 | **25,086,717** round trips, **0** beyond ⌊0.7071 k + 0.5⌋ |
| **(b′2)** x or y in (−1, 0) | **11,720** round trips (predicted ≥ 1,740), **0** beyond ⌊1.5811 k + 0.5⌋ |
| both x and y in (−1, 0) | **0** |
| sabotage: rotation ignored | (a) 16,845,039 mismatches; **(b′1) 6,920,035** violations |
| sabotage: rLat/rLon swapped | (a) 13,186,188; **(b′1) 2,987,897** |
| sabotage: y flipped | **(b′1) 8,606,650** |
| record: the frozen (b) | 1,740 of 25,098,437 more than one cell off; printed, not asserted |

(b′1) and (b′2) together are the full 25,098,437. The b′2 points number 11,720, more than the 1,740 that
failed (b): most points that truncate onto pixel 0 still land within one cell, because the view's cells
per pixel are often well under 1.67.


## WD4 addendum, 2026-10-22 (before any WD4 code): what #439's table and the planes' colours turned out to be

#439 has merged (main `44caba9`), so WD4 can be written. Reading the pinned table and the radar's drawing code
against WD4's frozen text turned up **two places where the frozen text cannot be met as written**, and some
details it left open. The open details are frozen here. The two contradictions are **for a ruling**, and
**no WD4 code is written until they are ruled**.

**Facts, read from source** (main `b7d7233`):
- `src/weatherscope/WxPalette.h` is pure C++11 (`stdint.h` only). Its `kRainTable[12]` holds the pinned MetPy
  table's 15-70 dBZ entries (codes 1-12, sha256 `f73f0d6264d4…`), and `Dim(v, pct) = (v·pct + 50) / 100`.
  The table's own 75 dBZ entry is **black**: Weatherscope's ruling replaced it with white (`kRain75`).
- **The planes have no type palette.** `AircraftManager.cpp:3618-3623`: the base colour is live green
  `(0, 255, 0)`, or `altitudeColor()` (green, lime `(170, 255, 0)`, yellow, cyan, white by altitude band), or
  the NoData grey `(90, 90, 90)`. With the sweep on, it is then **faded**, `scaleColor(base, f)`, truncating,
  for any f from **0.30** (`PaintBrightness`'s floor) to 1.0.

### Frozen now (consistent with the frozen text)

- **One table, not two.** `include/WxS2.h` includes `src/weatherscope/WxPalette.h` and reads `kRainTable`; it
  holds no colour values of its own except the two dither patterns. The rounding is `wxpalette::Dim`, the same
  function on host and device.
- **Codes 1-12** are `Dim(kRainTable[code − 1], 40)`. That is the frozen "× 0.40", and it does **not** take
  Weatherscope's 55 % dimming of code 1, which is a Weatherscope look, not the table.
- **14 and 15 are S2's own dithers**, because Weatherscope's hatch `(x + y) % 4 == 0` fails the frozen
  property: **16 of the 64** 2 × 2 windows over an 8 × 8 patch have no lit pixel (measured).
  - **14 (no coverage):** a checkerboard, lit where `(x + y) % 2 == 0`, in `kNoCoverage` `(40, 40, 40)`.
  - **15 (no data):** a grid, lit where x and y are both even, in `kMissingHatch` `(72, 72, 72)`.
  - Both measured: **0 of 64** windows empty. The two lit sets differ, and their colours differ.
- **Code 0** is exactly the background, `(0, 0, 0)`: the layer writes the background there.

| | check (host) | predicted |
|---|---|---|
| **WD4a** | code 0 | equals the background exactly, at every pixel |
| **WD4b** | codes 1-12 | each equals `Dim(kRainTable[code − 1], 40)`, read from `WxPalette.h`, not transcribed. *Sabotage:* × 0.4 dropped: red |
| **WD4c** | 14 and 15, every 2 × 2 window over a 16 × 16 patch at every offset | no window all background, for both; the two patterns differ at some pixel. *Sabotage:* 14 drawn as 0: red |
| **WD4d** | every code 1-15 against the **unfaded** plane colours (the five altitude colours, live green, the NoData grey), compared in RGB565 as the panel draws them | **0 equal** |

### For a ruling (the frozen text cannot be met as written)

**R1. Code 13.** The frozen text says codes 1-13 are "the pinned NWS table's colours × 0.40". The table's 13th
entry (75 dBZ) is black, so code 13 would equal the background: **the strongest echoes would draw as nothing.**
- **Proposed:** code 13 = `Dim(kRain75, 40)` = `(102, 102, 102)`, Weatherscope's ruled white at 40 %, read
  from the same header. Rain 75+ then reads as a light grey.
- **The alternative:** keep the table literally, and accept that 75+ dBZ is invisible.

**R2. "No S2 colour equals a plane colour" is false whenever the sweep fades the planes.** Measured over
f = 0.30 to 1.0 in 10⁻⁵ steps, with the device's float truncation, in both RGB888 and RGB565:

| S2 at 40 % | equals |
|---|---|
| code 2 `(0, 102, 0)` | live green faded to f = 0.40 |
| code 3 `(0, 80, 0)` | live green faded to about f = 0.31-0.32 |
| code 5 `(102, 102, 0)` | the yellow altitude colour faded to 0.40 |
| code 13 `(102, 102, 102)` (if R1's proposal) | the white altitude colour faded to 0.40 |

This is structural, not bad luck: S2 is "the standard colours at 40 %", the planes' colours are standard
colours too, and the fade covers 40 %. **No 40 % scheme can meet the frozen property against faded planes.**
Unfaded, 0 of 15 collide (WD4d above). The options:
- **(a) Grade it against the unfaded colours (WD4d), and rely on WD5's black plane outline** to separate a
  faded plane from weather. WD5 then carries a check that the outline is drawn whenever the layer is on.
  *(Recommended: the factor is provisional and is Daniel's look at the bench, and the outline is already in
  the design for exactly this.)*
- **(b) Put S2 below the fade floor.** At 25 %, every rain code is darker than any faded plane of the same
  hue. One collision remains: code 13 `(64, 64, 64)` equals the NoData grey faded to about 0.71, and only in
  the NoData state.
- **(c) Change the fade floor.** That is a change to the radar's own look, outside this work.

**What happens until the ruling:** WD5's predictions are written next. WD4's code is not.

## WD5, 2026-10-22: the wiring's design and predictions (frozen before any WD5 code)

**The design**, at the places it touches (main `b7d7233` + this branch):
- **The switch:** NVS key `wx-layer` (the name is provisional), `"true"` / `"false"`, read the way `triangle` is
  (`AircraftManager.cpp:869`). **Absent means off.** The radar config form gets one checkbox, saved with
  `SaveToggle("wx-layer")`. It is a new key with an off default, so it needs no `ConfigMigration` entry. A later
  ruling to make it default **on** would need one (CLAUDE.md, "a default only reaches keys that were never saved").
- **The fetch:** `FetchKind::Weather` joins `{ Feed, CloudConfig, Airports }` (`AircraftManager.cpp:372`) on the
  existing fetch task, so there is still one request in flight across every kind. **Weather is queued behind the
  feed and never preempts it.** The loop task asks `WxPolicy` (WD3) whether a request is due, and builds
  `GET <cloud-url>/api/v1/blipscope/wx/cref?lat=<2 dp>&lon=<2 dp>&r=<lround km>` with the feed's device headers,
  and `If-None-Match` as WD3(d) allows. The result is handed back to the loop task, as the other kinds are.
- **The buffers, all PSRAM** (`heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`), allocated the first time the layer is
  enabled and **never freed to make room for anything** (CLAUDE.md: a PSRAM buffer costs the internal heap
  nothing):
  - the crop bytes, 32,768 B (WD3(b)'s cap);
  - the layer, one RGB565 S × S sprite (115,200 B on the s3-128), rebuilt only on a new crop, a zoom or range
    step, a rotation change or a home change (WD2's inputs).
- **The draw order.** In `main.cpp`'s band loop (`main.cpp:846`), **on the radar screen with a crop that WD3(c)
  allows to be shown**, the layer's band is pushed **instead of** `fillScreen(black)`; otherwise the fill runs as
  today. Then the sweep, then `appManager.Draw` (rings, planes, labels) as today. So the order is
  **weather → sweep → rings → planes → labels**, and every other screen is untouched.
- **The black outline:** while the layer is shown, each plane marker (triangle or dot) is drawn over a black
  copy 1 px larger. While it isn't shown, nothing changes.

| | check | predicted |
|---|---|---|
| **WD5a** (CI, the artifact) | the string `/api/v1/blipscope/wx/` in each built ELF | **present** in every radar SKU's ELF (the anchor: the grep can see it); **absent** from every non-radar edition's ELF |
| **WD5b** (host, read from source) | the switch's default in both of its readers: `AircraftManager`'s read, and the config page's `prefs.getString("wx-layer", …)` | **off in both**. *Sabotage:* a `"true"` default in either one turns it red |
| **WD5c** (bench, the server's record of what the device sent: Analytics Engine, E2:08's id) | three 30-minute arms: factory default (off), then on, then off again (the first 2 min after each change left out) | **off: 0 `/wx` requests. On: 27-33, every one 200 or 304. Off again: 0.** The on arm is the control that shows the instrument can see a `/wx` request |
| **WD5d** (bench, the `[health]` line) | across the first layer build | `psram_free` falls by **the buffers' total ± 1,024 B** (the firmware prints each allocation's size). The internal heap's `largest` stays **within 2 KB** of its value before enabling |
| **WD5e** (bench, `/diag/fb`, layer on, echo on the screen; each capture fetched 3× because mid-draw frames happen) | rings over weather, outlines | (1) every ring pixel has the ring's colour: **0 exceptions**; (2) every plane marker has a fully black 1 px border: **0 markers without one**. The analysis script is committed before the captures |
| **WD5f** (bench, the off state is today's radar) | `/diag/fb` with the layer off, against the same scene drawn by the image without WD5 | **0 markers with a black border**, and frame p95 within **±1 ms** of the old image (same board, same hour band) |

**Outside the set, for any row:** stop and report, and don't re-run for a better number. WD5c-f need the server
live (#443's deploy) and the colours (WD4, after R1 and R2 are ruled).

### WD5 addendum: the transport (frozen before any WD5 code)

**The finding.** WD5's design says the crop is fetched "on the existing fetch task". But `HttpRequestManager`
has no binary-safe GET:
- `Get()` returns the body as a `String`, and a WXC1 crop holds zero bytes;
- the response headers it collects are `X-Cache`, `X-Upstream` and `Cache-Control`, with no `ETag`.

So WD5 needs one new method on the shared client.

**The design:** `HttpRequestManager::GetBytes(url, params, headers, uint8_t* buf, size_t cap, size_t& len, String& etag)`.
- **Same client:** the same `http` object and keep-alive connection as the other kinds, on the fetch task only.
- **The cap is enforced:**
  - A `Content-Length` over `cap` is refused **before anything is read**, and the connection is closed, since
    a half-read body would poison the keep-alive socket.
  - A chunked body is read through the existing `ChunkedSocketStream` (`HttpRequestManager.cpp:83`), which
    yields, so it can't starve the Task-WDT (the EAM boot loop). Reading stops at `cap + 1` bytes, and that
    means refused.
- **Reported:** `statusCode`, `len`, and `etag` (from a collected `ETag` header). A 304 carries no body and
  `len = 0`. No `String` holds the body at any point.

| | check | predicted |
|---|---|---|
| **WD5t1** (bench) | binary safety | for one query, the device's received crop and the server's are byte-identical. The device logs `len` and the first 6 bytes of sha256 for each 200; smoke's `/wx` fetch of the same query at the same frame gives the same pair |
| **WD5t2** (bench) | 304 | a revalidation after an unchanged frame gives status 304, `len` 0, and WD3's held crop is kept (`Outcome::NotModified`) |
| **WD5t3** (bench, the `[health]` line) | the shared client survives | over the 30 min on-arm of WD5c, the feed's own polls keep their success rate: `fetchHardFailures` grows by **no more** than in the off-arm |
| **WD5t4** (CI, the artifact) | no `String` body on this path | `GetBytes` contains no `getString(` and no `String` assigned from the stream (a source check in `run.sh`). *Sabotage:* a `getString()` call added to it turns the check red |

**Not checkable on the bench, and so not claimed:** a real over-cap body. The proxy caps every crop at
32,768 B (WD3(b) and the server's `CAP_BYTES`), so the device never sees one. The refusal is exercised only
by WD3's host table (`200 oversize`), which tests the policy's reaction, not this transport's.

### WD5 addendum 2: the buffers the pipeline actually needs (frozen before any WD5 code)

**The finding.** WD5's design lists two PSRAM buffers, the crop bytes and the layer sprite. The pipeline
WD1-WD3 built needs five:
- **WD3** keeps the held crop when a new 200 is refused, so the bytes that land can't overwrite it;
- `wxcrop::DecodeInto` expands a crop into a cells grid;
- `wxlayer::Build`, the function WD2 graded, writes **one code per screen pixel** into its own buffer.

Mapping colours straight out of `ForEachPixel` would skip that buffer, but it would make a second, ungraded path
through the same logic (CLAUDE.md, "when you add a second path"). So the layer goes through `Build`, unchanged.

| buffer | owner | bytes (s3-128 / 1.46" / 2.1") |
|---|---|---|
| landing (the response body) | the fetch task, while a weather request is in flight. **One in flight at most**, so the loop never reads it during a write | 32,768 |
| held crop (WD3's) | the loop task; replaced only on `Outcome::Replaced` | 32,768 |
| cells (`DecodeInto`'s output) | the loop task, at rebuild. **406 × 406**, P1's largest box with its float-rounding cell (#451 §5.1.1); `DecodeInto` refuses a crop that wouldn't fit (`BufferTooSmall`) rather than overrun | 164,836 |
| pixel codes (`Build`'s output) | the loop task, at rebuild | S² = 57,600 / 169,744 / 230,400 |
| the layer, RGB565 | the loop task; read by the band loop | 2 S² = 115,200 / 339,488 / 460,800 |
| **total** | | **403,172 / 709,580 / 919,004** |

All of them are allocated once, at the first enable, with `MALLOC_CAP_SPIRAM`. **A failed allocation leaves the
layer off** and logs which buffer failed. It never falls back to the internal heap. WD5d's check is unchanged:
`psram_free` falls by the printed total ± 1,024 B.

## WD4 addendum 2, 2026-10-22: R1 and R2 ruled (frozen before any WD4 code)

**The rulings, as received (reviewer rulings of 2026-10-22, pasted by Daniel):**
- **R1, Daniel's decision:** draw code 13 (75+ dBZ) as white at 40 %, matching Weatherscope's "75+ white". Not black:
  the strongest cores mustn't vanish.
- **R2:** don't decide it blind. Put both versions on the bench, 40 % with the black outline and 25 %, and Daniel
  picks on the real screen during his look.

**The two looks**, both from one table (`WxPalette.h`) through one rounding (`wxpalette::Dim`):

| | look **A** | look **B** |
|---|---|---|
| codes 1-12 | `Dim(kRainTable[code − 1], 40)` | `Dim(kRainTable[code − 1], 25)` |
| code 13 | `Dim(kRain75, 40)` = `(102, 102, 102)` (R1) | `Dim(kRain75, 25)` = `(64, 64, 64)` |
| 14 and 15 | the addendum's dithers, unchanged | the same |
| the plane outline (WD5) | **on** | **off**: B separates by brightness, below the 0.30 fade floor |

R2 names the outline only for A. If Daniel wants B with the outline too, that is a one-line change after his look.

**Until he picks, the shipping image draws look A**, the frozen S2. The switch exists **only in a bench env**,
`blipscope-s3-128-wxlook`, which restates the shipping env's flags and adds `-DWX_LOOK_AB`. There:
- the radar config form gains a select, "Weather look (bench): A 40 % + outline / B 25 %", NVS key `wx-look`;
- absent means A.

| | check | predicted |
|---|---|---|
| **WD4a-c** | as frozen, for **both** looks | as frozen. WD4b reads A's codes 1-12 at 40 % and B's at 25 %, and code 13 is `Dim(kRain75, pct)` in both |
| **WD4d** | every code 1-15 against the unfaded plane colours, RGB565, **both** looks | **0 equal in both** (measured beforehand: 0 at 40 %, 0 at 25 %) |
| **WD4f** (reported, not graded) | each look against the sweep-faded planes, f = 0.30-1.0 | **A:** codes 2, 3, 5 and 13. **B:** code 13 against the NoData grey only |
| **WD4e** (CI, the artifact) | the select's label `Weather look (bench)` | **absent** from the shipping `blipscope-s3-128` ELF; **present** in `blipscope-s3-128-wxlook`'s ELF (the positive control) |
| *sabotages* | B drawn at A's factor; code 13 drawn as the table's black; 14 drawn as 0 | WD4b(B) red; WD4b red at code 13; WD4c red |

### WD5 addendum 3, 2026-10-23: the dot outline has gaps, found on the host before any bench run (frozen before the fix)

**What was found.** WD5's design says each plane marker "is drawn over a black copy 1 px larger". The triangle does
that by construction: 8 copies of itself, one per 1 px offset. The **dot** does it with one black disc of radius 4
under the radius-3 dot. LovyanGFX's `fillCircle` (`LGFXBase.cpp:302-339`, the copy in this env's `.pio/libdeps`),
ported line for line, shows that disc misses **8 of the dot's 32** 8-neighbours: (±4, ±2) and (±2, ±4). So every
dot marker over weather would have 8 gaps in its outline, with the cell showing through beside the plane.

**Why the bench would not have caught it.** WD5e grades the outline on glass, but markers are triangles by default
(`prefs.getString("triangle", "true")`). A bench at defaults never draws a dot.

**The fix.** The dot is outlined the same way as the triangle: 8 copies of the dot, one per 1 px offset, in black,
then the dot. One loop serves both marker kinds. Nothing changes while the layer is not shown.

| | check | predicted |
|---|---|---|
| **WD5o** (host, `test/host/test_wx_outline.cpp`, reading the marker block from `src/AircraftManager.cpp`) | the dot's outline, under the ported `fillCircle` | the outline is drawn as offset copies of the dot at the dot's own radius, and it covers **every** 8-neighbour of the dot: **0 gaps**. *Control, in the same test:* the old construction (one disc 1 px larger) gives **8 gaps**, so the test can see a gap. *Sabotage:* putting back `fillCircle(x, y, 4, 0u)` turns WD5o red |
| **WD5e** | unchanged | it grades the triangles on glass. The dot path is graded only by WD5o |
| **WD5f** | unchanged | the outline is drawn only while the layer is shown, so the off state does not move |

**Reported, not graded: the rings and the green rain codes.** The range rings are (0,200,0), (0,64,0) and
(0,32,0) (`AircraftManager.cpp:4901-4903`). WD4 compared the weather colours with the planes' colours, never the
rings'. In RGB565:
- **Look B:** code 2 is (0,64,0), **exactly** the middle ring, so the ring vanishes where light rain sits under it.
  Code 4 is (0,36,0), 4 levels off the inner ring.
- **Look A:** code 4 is (0,58,0), 6 levels off the middle ring. No code equals a ring.

The rings are drawn over the weather, so WD5e(1) passes either way: it cannot see this. It is an input to
Daniel's A/B choice on the bench, not a defect, and nothing is changed for it here.

### Results for WD5 addendum 3 (host, Windows MinGW, before CI)

| | read | verdict |
|---|---|---|
| **WD5o**, on the code before the fix | "one centred disc at radius 4": **8 gaps**, WD5o red; the control 8; the order check passes | the test sees the defect it was written for |
| **WD5o**, on the fix | "8 offset copies at radius 3": **0 gaps**; the control 8; the order check passes | **as predicted** |
| **sabotages** | the old disc put back: **WD5o** red, and only it. The outline drawn after the dot: **WD5o order** red, and only it | **as predicted** |
| **the host suite** | `run.sh`: **ALL HOST TESTS PASSED** | |

WD5e and WD5f are bench rows and are not read yet.

### WD5 addendum 4, 2026-10-23: WD5e's analysis, committed before any capture, and three wordings for a ruling

**The script:** `scripts/wx-fb-check.py`. It grades `/diag/fb` frames: the raw body, RGB565 big-endian, 240 × 240.
Every colour and the ring geometry are **read from the source**: the rain table and `Dim` from `WxPalette.h`, the
looks' percentages from `WxS2.h`, the planes' colours and the three rings from `AircraftManager.cpp`. The rings are
rasterised with LovyanGFX's own `drawCircle`, ported line for line. Its verdicts are PASS, FAIL, UNTRUSTWORTHY,
BLIND and rig, with distinct exit codes.

- **UNTRUSTWORTHY** when fewer than 80 % of a ring's pixels have the ring's colour. That means the frame is torn,
  mid-draw, or the geometry is wrong, so nothing in it is graded.
- **BLIND** when no frame puts a ring or a marker over weather.

Its selftest runs in `run.sh`, with eight synthetic frames drawn in the device's order, one verdict each:
- PASS: as drawn; a 1 px trail in the marker's colour; look B with no outline.
- FAIL: weather drawn over the rings; no outline; the old r=4 disc.
- UNTRUSTWORTHY: no rings.
- BLIND: no weather.

All eight are as predicted.

**For a ruling: three frozen wordings that cannot be met as written.** The proposal is what the script grades.

| | frozen | why it cannot hold | proposed |
|---|---|---|---|
| **R3, WD5e(1)** | "every ring pixel has the ring's colour: **0 exceptions**" | planes, trails, labels and airports are drawn **after** the rings and sit on them legitimately | an exception is a ring pixel whose colour is a **weather** colour of the look, not the ring's, inside a 3 × 3 block of that colour: weather drawn over the ring. A 1 px trail or text stroke never fills 3 × 3. **0 exceptions**, and BLIND unless some ring pixel has weather 2 px either side |
| **R4, WD5e(2)** | "every plane marker has a **fully black** 1 px border" | labels and reticles are drawn after the markers and may cover a border pixel legitimately | a marker fails when **any** 8-neighbour has a **weather** colour of the look, which is what the outline is for. **0 failures** in look A, and BLIND unless some marker sits over weather. Plane colours that are also weather colours of the look (WD4f) are left out and counted as ambiguous |
| **R5, WD5f** | "**0 markers with a black border**" with the layer off | with the layer off the background is black, so every marker's border is black **with or without** an outline. Glass cannot see it | drop the marker clause from the bench. The off state's outline holds by construction: `WxOutlineNow()` requires `wxShowing == Crop`, which only `DrawWeatherUnder` sets, after it pushes the layer. **WD5f keeps its frame-p95 clause** |

Until these are ruled, no WD5e or WD5f capture is graded.

### WD5 addendum 4, ruled 2026-10-26 (reviewer chat, pasted by Daniel)

The rulings were re-issued on 2026-10-26 because this branch still showed R3-R5 unruled. **No earlier ruling on them
was held**: the #445 comments of 2026-10-23 are the questions, and nothing in this session's record answers them. The
rulings, verbatim:

> **R3, WD5e(1):** your wording, accepted. An exception is a ring pixel with a weather colour of the look inside a
> 3 x 3 block of it; 0 exceptions; BLIND unless some ring pixel has weather within 2 px. If a ring's colour is also a
> weather colour of the look, name that pair as ungradable in the predictions.
>
> **R4, WD5e(2):** your wording, accepted. A marker fails when any 8-neighbour has a weather colour of the look; 0
> failures in look A; BLIND unless some marker sits over weather. Plane colours that are also weather colours are
> counted as ambiguous and reported.
>
> **R5, WD5f:** not dropped. With the layer off, a wrongly drawn outline still shows wherever a marker touches
> something drawn before it (at least the rings), as black cut into the ring line. Restate the clause on that: with the
> layer off, no 8-neighbour of a marker that lies on a ring (by your ported geometry) is black, leaving out pixels
> covered by anything drawn after the marker; 0 failures; BLIND unless some marker touches a ring. If the draw order
> makes that ungradable, show why in the predictions, and then the construction argument stands. WD5f keeps its
> frame-p95 clause.
>
> **The instrument:** /diag/fb can copy a frame mid-redraw (about 1 in 3 fetches on Weatherscope), and its Torn header
> misses it. #480 fixes the route for every edition: it waits for a finished frame and says when a copy isn't one. So
> capture WD5e/WD5f after #480 merges and feat/wx-device has main in it. If #480 is delayed, you may capture before it,
> with your UNTRUSTWORTHY rule stated as the filter in the predictions first.

**What follows, before any capture.** Each item is frozen in its own commit, ahead of the frames it grades.
- **R3: the BLIND condition changes.** It becomes "some ring pixel has weather **within 2 px**", in place of the
  proposed "2 px either side", and `wx-fb-check.py` changes to match.
- **R3: ungradable pairs.** A ring and a weather colour of a look that are equal in RGB565 are named in the predictions
  as ungradable. **They are computed from the source**, not typed. Addendum 3 already found one: look B's code 2 is
  exactly the middle ring.
- **R4:** graded as proposed. Ambiguous markers are counted and reported.
- **R5: the clause is restated** on the ring-contact test, and the script grades it.
  - **First, a reading of the draw order:** what is drawn after a marker, and whether any of it is black where it
    would touch a ring. That decides whether the clause can be graded or the construction argument stands.
  - **That reading is written into the predictions before the clause is.**
- **Capture timing:** after #480 merges, with main merged into this branch. If #480 is delayed, the UNTRUSTWORTHY
  rule is stated first as the filter.

### WD5 addendum 5, 2026-10-26: R3-R5 as ruled, frozen before the script changes and before any capture

**The ring/weather colour pairs R3 asks for, computed from the source** by `wx-fb-check.py`'s own loader, not typed:
- **Look A:** **none**. All three rings are gradable.
- **Look B:** **the middle ring**, r = 78, colour (0, 64, 0) = RGB565 `0x0200`. It is a look-B weather colour (addendum
  3's code 2), so it is **ungradable in look B**. The outer ring (0, 200, 0) and the inner ring (0, 32, 0) are gradable.
- **Plane colours that are also weather colours** (R4's ambiguous set): **6** RGB565 values in look A and **3** in
  look B.

**R5's draw-order reading: the clause is gradable.** Every frame is drawn in this order:
1. the layer, or the black clear (`main.cpp:854-856`);
2. the sweep (`:860`), drawn **before** the rings;
3. `appManager.Draw` (`:863`).

Inside `DrawRadar`, the order is rings, stale and weather notes, airports, the follow track, then per aircraft:
- its trail and its label, **before** its marker;
- then the marker, preceded by its outline when `WxOutlineNow()` holds;
- then its reticles and rings.

After the loop come the zoom overlay, the hold ring, the screen indicator, the visual alert and the toasts.

**What can put black on a ring pixel next to a marker after that marker is drawn:**
- **The two black boxes on this screen:**
  - `DrawZoomOverlay`'s (`AircraftManager.cpp:5219`, `:5232`), for 1.5 s after a zoom step;
  - `DrawTouchUnavailable`'s (`:5077`), only while touch is unavailable.

  The others (`:7511`, `:8954`, and `DrawClock`'s at `:4693`) belong to the Follow and route faces.
- **Fades can't reach black.** `PaintBrightness` floors at 0.30 (`TrackedAircraft.h:283`).
  - The dimmest trail green is 40 × 0.30 = 12, which is G6 = 3 in RGB565.
  - The dimmest marker is 0.30 of its colour. The no-data grey, 90, becomes 27.
  - The visual alert's edge band is at least 0.35 of its colour. Its full-screen flash leaves no rings, so the frame
    is UNTRUSTWORTHY.
- **No text is drawn on a black background.** A search for a two-argument `setTextColor` with a black background
  finds **0**. Its control, a planted line of that shape, is found.

**So R5 is graded under two capture conditions**, which also hold the WD5e captures:
- **no touch** in the 2 s before each fetch;
- **touch reported available** in the `[health]` line.

**The script changes** (`scripts/wx-fb-check.py`, committed after this addendum):
- **(1) R3:**
  - A ring is **ungradable** in a look when its colour is a weather colour of that look. It is left out and printed
    by name.
  - A gradable ring pixel is **exercised** when some pixel within 2 px of it (its 5 × 5 block) has a weather colour of
    the look. This replaces "2 px inside and 2 px outside".
  - **The exception rule is unchanged.** BLIND when no gradable ring pixel is exercised.
- **(2) R4:** unchanged. The ambiguous count is printed per frame and in total, as it is now.
- **(3) R5, a new mode** `--off`, for frames with the layer off. A marker is defined as in (2), from every plane colour,
  since no weather is shown.
  - **A marker is exercised** when a ring pixel, by the ported `drawCircle`, is among its 8-neighbours.
  - **A marker FAILS** when any such ring pixel is black, RGB565 `0x0000`.
  - **The verdicts:** 0 failures to PASS. BLIND when no marker is exercised. UNTRUSTWORTHY by the same 80 % ring
    rule.

**The selftest, predicted case by case** (each synthetic frame is drawn in the device's order):

| case | verdict |
|---|---|
| the eight existing cases | unchanged, **except** "look B, no outline": **PASS -> BLIND**. Its weather touches only the middle ring, which is ungradable in look B |
| look B, the weather blob across the **outer** ring | **PASS** |
| look A, weather 2 px on **one** side of a ring only | **PASS**. Exercised under R3, where the old rule needed both sides |
| `--off`: a marker on the middle ring, no outline | **PASS** |
| `--off`: the same marker drawn with the outline (the defect R5 catches) | **FAIL** |
| `--off`: no marker touches a ring | **BLIND** |
| `--off`: a non-black label drawn after the marker, over one of its ring neighbours | **PASS** |
| `--off`: no rings | **UNTRUSTWORTHY** |

**The captures, frozen.** The numbers are unchanged from WD5:
- **WD5e(1):** 0 exceptions.
- **WD5e(2):** 0 failures in look A.
- **WD5f:** 0 R5 failures, and frame p95 within ±1 ms.

How they are taken:
- **When:** after #480 merges and main is merged into this branch. Each capture is 3 fetches, as WD5 says.
- **If #480 is delayed** (the ruling allows capturing before it), the filter is this rule, stated first:
  - each frame is graded alone;
  - an UNTRUSTWORTHY frame is **dropped, counted and reported**;
  - the remaining frames are graded together.
- **A known blind spot of that filter, stated before any frame.** A copy torn between the layer's push and the rings'
  draw can show weather on a few ring pixels while 80 % of the ring is still there. That reads as a WD5e(1) exception.
  - **So before #480, a WD5e(1) FAIL cannot be told from a torn copy.** It is reported as "**FAIL, not separable from
    a torn copy**", and work stops there. No defect is claimed until a capture after #480 repeats it.
  - **#480 removes that case.**
- **The conditions:** WD5e needs rain in range of the board's home; with none, it is BLIND. Both of the R5 conditions
  above hold for every fetch.

**Outside the set, for any row:**
- an ungradable pair other than the one named above;
- a selftest case not as predicted;
- a BLIND, or any verdict not in the table.

Each of these means stop and report, without re-running for a better number.

**Amended before any run, found while implementing (2026-10-26).** The outer ring's colour (0, 200, 0), RGB565
`0x0640`, **is also a plane colour**: green at about 0.78, inside the fade range. Computed from the source; the middle
and inner rings are not plane colours.
- **The danger:** a ring alone never passes the marker filter (0 blocks of 2 × 2 in any of the three rings). A marker of
  exactly `0x0640` sitting on the outer ring, though, joins the whole ring into one component.
  - In (2), any weather next to the outer ring would then count against that "marker": a false FAIL. This was already
    in addendum 4's committed script.
  - In (3), ring pixels covered anywhere on the ring would count it exercised: a false PASS where the truth is BLIND.
- **The amended definition, for both (2) and (3):** a ring pixel, by the ported `drawCircle`, that shows its ring's
  colour is **never part of a marker**. A marker on the ring then keeps its own pixels and borders the ring line, which
  is neither weather nor black.
- **One more selftest case, predicted:** a marker of the outer ring's colour on the outer ring, over weather, with its
  outline. With the amended definition it is **PASS** in look A. **Control:** addendum 4's committed `grade` (from
  `2d89084`), run on the same synthetic frame, gives **FAIL**.

**Corrected before any run, the same day: two more findings while implementing.**
- **The paragraph above is wrong about (2).** A correctly drawn outline covers every 8-neighbour of its marker (WD5o
  proves it), so in look A the black outline cuts the marker off from the ring, and they cannot merge.
  - The merge can happen only with no outline. In (2) that is already a FAIL. In (3) it is the normal case.
  - **So the definition change stands for both, and has its effect in (3).**
  - **The case predicted above is withdrawn, together with its control** (addendum 4's `grade` would also give PASS
    there, for the reason just given).
  - **It is replaced by:** "`--off`: a marker of the outer ring's colour on the outer ring, and one black pixel on the
    outer ring about 40 px away from it". **Predicted PASS**, because that pixel is not next to this marker.
    **Control:** with ring pixels allowed into markers, the marker joins the whole ring and the far pixel counts
    against it: **FAIL**.
- **Plane labels can pass as markers.** `DrawAircraftInfo` draws in `scaleColor((0, 128, 0), brightness)`, read from
  the source, with brightness 0.30-1.0. That is 24 RGB565 values, **14 of them also plane colours**.
  - **In the glcd font the labels use** (the radar sets no font), the glyphs `*`, `@`, `g`, `p` and `q` each pass the
    marker filter alone, at 19, 20, 16, 14 and 14 px with a 2 × 2 block. Parsed from LovyanGFX's `glcdfont.h` in this
    env's libdeps.
  - **The harm:** such a glyph, in one of those 14 colours, over weather in look A, has no outline: a **false (2)
    FAIL**. Touching a ring in (3), it is a **false "exercised"**. Addendum 4's committed script has the same hole.
  - **The fix:** those 14 colours are **ambiguous**, as plane colours that are also weather colours already are
    (R4). They are counted and reported, not graded. **Gradable plane colours: 220 in look A, 221 in look B.**
    Full-bright green, `0x07E0`, stays gradable.
  - **One more selftest case, predicted:** "look A, a `p` drawn in a label colour that is also a plane colour, over
    weather". With the fix it is **PASS**, with 1 ambiguous. **Control:** addendum 4's committed `grade` gives **FAIL**
    on the same frame.

### Results for WD5 addendum 5: the script (local, before CI; no capture yet)

| | read | verdict |
|---|---|---|
| **The selftest** | **18 of 18 as predicted**, `WX FB CHECK SELFTEST PASSED`. The eight original cases: as before, except "look B, no outline" is now **BLIND** (exercised 0: its weather touches only the middle ring, ungradable in B). The new cases: look B outer-ring PASS (exercised 65); one-sided weather PASS (exercised 15); the label `p` PASS with **ambiguous 1**; `--off` PASS / FAIL / BLIND / PASS / UNTRUSTWORTHY; the outer-ring-coloured marker PASS; and **its CONTROL FAIL** | **as predicted** |
| **The label control** | addendum 4's committed `grade` (`2d89084`) on the same label-`p` frame: **`WD5e(2) FAIL`**. The new grade: PASS, ambiguous 1 | **as predicted** |
| **The ungradable pairs** | the script prints `ungradable rings ... none` for look A, and names r=78 `0x0200` for look B | **as predicted** |

The WD5e and WD5f captures are **not taken yet**. They follow #480, or the pre-#480 filter, as frozen above.

### The capture rule after #480, ruled 2026-10-26 (reviewer chat, pasted by Daniel), frozen before any capture

> "The weather layer's push must land after the Clearing store and before Drawn, so /diag/fb never copies it
> half-done; show that in the diff when you push. In the captures, grade only fetches with Finished: true; a
> Finished: false fetch is the instrument's, counted and not graded. The rest as ruled: capture when there's rain on
> the bench."

- **The placement, from the merge `da5e7f7`.** Against main, the only `src/main.cpp` change is the layer push, at lines
  866-870. It sits after `SetPhase(kPhaseClearing)` (865), and before `kPhaseCleared` (872), the sweep (876),
  `appManager.Draw` (879) and `SetPhase(kPhaseDrawn)` (880). `/diag/fb` counts a copy as finished only when the phase
  reads finished at both ends with an unchanged clear count, so it cannot copy a half-pushed layer.
- **Every fetch's `X-Blipscope-Frame-Finished` header is recorded.**
  - **Graded:** only fetches with `true`.
  - **A `false` fetch** is the instrument's: counted and reported, never graded.
  - **The filter is not used:** #480 merged without stalling, so `--drop-untrustworthy` stays unused. A frame graded
    UNTRUSTWORTHY despite `Finished: true` is outside the set, and is a finding about the instrument.

### WD5e/WD5f capture protocol, frozen 2026-10-26 before E2:08 is flashed

**The trigger.** `rain_probe` (production `/wx/cref` at the Bend point, as a device asks it) reported echo within 50 km
at 22:15Z: 3 cells within 50 km, 1,519 within 100 km, and rising across three polls.

**The images**, both written app-only (`bench-flash.ps1 -AppOnly`, so NVS, Wi-Fi and location are kept):
- **WD5:** this branch's `blipscope-s3-128-wxlook`, code as at `da5e7f7`.
- **Old:** main `962ccb7`'s `blipscope-s3-128`, which has no WD5. It fetches production `/blips`, so it is also the
  build E2:08 is left on afterwards, as the Bend feed's source (the ruling's step 3).

**The serial record.** One `bench-trace.ps1` per image, a single open held for the whole image. Its `[health]` lines
give frame p95, and its `[touch-wd]` lines give the touch state. Known: closing a trace leaves this board in ROM
download mode. That is recovered afterwards, by the documented `read_mac` path.

**The settings.** They are changed only through the config page:
1. GET the form;
2. change `wx-layer` or `wx-look`, and nothing else;
3. POST every other field exactly as read (it is a whole-form save).

**The arms, in order, on the WD5 image:**
1. **Layer on, look A:** 6 moments 2 min apart, 3 `/diag/fb` fetches each.
2. **Layer on, look B:** the same.
3. **Layer off:** the same, plus 10 min of `[health]` lines.

Then the **old image:** 10 min of `[health]` lines, starting within 60 min of arm 3's (the same hour band).

**What each fetch records:** its status, its `X-Blipscope-Frame-Finished` header, and its body.
- **Only `Finished: true` fetches are graded.** `false` ones are counted.
- **Nobody touches the board** during the session.
- **Touch must be available:** no `[touch-wd]` "touch unavailable" line, and the `[health] touch-wd wedges=` count
  unchanged across each arm.

**Grading:**
- **Arm 1:** `wx-fb-check.py --look A` (WD5e(1) and (2)).
- **Arm 2:** `--look B` (WD5e(1)).
- **Arm 3:** `--off` (WD5f's marker clause, R5).
- **WD5f p95:** the median of the arm's per-30 s `p95=` values. The WD5 image with the layer off against the old image:
  `|Δ| ≤ 1 ms`.

**Outside the set, for any arm:** stop and report, without re-running for a better number:
- a BLIND;
- an UNTRUSTWORTHY frame with `Finished: true`;
- a touch-unavailable line;
- a failed flash;
- any verdict not as predicted.

**Afterwards:** E2:08 stays on the old image. The Bend feed's `written` count is read in the 10 min after it boots, to
show that a Bend device feeds production again.

### The capture session of 2026-10-26: STOPPED before any capture, on a request storm (no fix until a ruling)

**What ran:**
- **The flash:** E2:08 got this branch's `blipscope-s3-128-wxlook`, app-only. The `[build]` banner read
  `env=blipscope-s3-128-wxlook`.
- **The trace:** one `bench-trace.ps1` was opened and held.
- **The setting:** at 22:21:41Z, `wx-layer` was turned on through the config page. `cfg_post.py` checked that only
  that field changed.

**What happened:**
- **The trace:** from 22:21:42 to 22:21:47Z, the board's `[wx]` lines show two `200` replies and then a run of `304`s,
  several a second, each printing `next=60s`.
- **The server's record** (Analytics Engine, E2:08's own points, `/wx` recorded as `/other`): **23 requests in 5
  seconds**, three `200`s and the rest `304`s, then none until the layer was turned off at 22:22:14Z.
- **The prediction it breaks:** WD5c predicts **27-33 in 30 minutes**. This is outside the set, so **the session
  stopped**. No `/diag/fb` frame was captured, and nothing was graded.

**The cause, read from the code** (not yet confirmed by a test):
- **The feed path sets its timer when it sends:** `lastFetch = now; RequestFetch();`
  (`AircraftManager.cpp`, the fetch block).
- **The weather path does not.** `wxpolicy::ShouldFetch` (`include/WxPolicy.h`) stays true until `OnResponse` sets
  `attempted` and `lastAttemptMs`, which happens only when the **reply** arrives.
- **So** every loop pass between the send and the reply queues another request, and the fetch task then drains them.
- **It should recur at every interval:** the same burst should come back each time the 60 s interval lapses. The layer
  was on for 33 s, so a second burst was not observed.
- **A further consequence:** the feed's own requests share that queue.
- **Why no test caught it.** This is CLAUDE.md's "second path" shape. WD3's host tests grade the policy's answers;
  nothing grades when the wiring records an attempt.

**What was put back:**
- **The layer:** off at 22:22:14Z, verified as the only changed field.
- **The board:** E2:08 has main `962ccb7`'s `blipscope-s3-128` again (app-only, verified write), which fetches
  production `/blips`, so Bend has its feed source.

**Nothing else is changed.** The fix, the predictions for it, and when to resume the captures wait for a ruling.

**CORRECTION, before any fix (2026-10-26): the mechanism stated above is wrong; the code shows another.**
- **What was wrong:** "every loop pass between the send and the reply queues another request" cannot happen.
  - The loop schedules a fetch only behind `if (!fetchInFlight)` (`AircraftManager.cpp:1717`).
  - The fetch queue is depth 1, one outstanding at most (`:2662`).
  - So the 23 requests were **sequential**, one round trip each: about 200 ms apart, which matches the server's
    record.
- **What happens, all read from the source:**
  1. `Update()` captures `now = millis()` at the start of the pass (`:1438`).
  2. Later in that pass, `ConsumeFetchResult()` (`:1708`) hands the weather reply to `ConsumeWeather`, which calls
     `wxpolicy::OnResponse(..., millis())`. That sets `lastAttemptMs` a few ms **after** `now`.
  3. The same pass then asks `wxpolicy::ShouldFetch(wxState, enabled, now)`. `(uint32_t)(now - lastAttemptMs)` is
     negative, so it **underflows** to about 2^32, which is ≥ the 60 s interval, and the answer is "due" at once.
  4. The request goes out, the reply returns about 200 ms later, and the cycle repeats.
- **Why it ended at 22:21:47Z:** a pass where the **feed** was due took the turn (the server's record shows a `/blips`
  at 22:21:47Z). The following pass consumed a feed result, not a weather reply, so `lastAttemptMs` was older than
  `now`, the difference came out small and positive, and the answer was "not due".
- **The alternative, excluded:** concurrent queued requests. The `!fetchInFlight` gate and the depth-1 queue rule them
  out, and so does the requests' ~200 ms spacing.
- **What this means for the ruled fix:** recording the attempt at the **send**, with the pass's own `now`, means a
  reply never touches the interval's start, so this underflow cannot arise.
  - **But a host test can reproduce the old wiring's burst only if it drives the loop in the device's order:** `now`
    taken at the start of the pass, the reply consumed afterwards at a later clock.
  - **So the simulation is built that way,** and the predictions below say so.

### WD5 addendum 6, 2026-10-26: the storm's fix, as ruled. Frozen before its code

**The ruling (reviewer chat, pasted by Daniel), in short:**
- record the attempt at the send;
- `ShouldFetch` false until the interval lapses, reply or not;
- a reply never triggers a refetch;
- a reply that never comes ends after a bounded timeout, as a failed attempt with the backoff;
- all of it in `WxPolicy.h`, host-tested;
- a loop-driven 30 min host test within WD5c's 27-33, whose sabotage (today's wiring) bursts;
- on the board, 10 min with the layer on, before any capture;
- then the captures as frozen.

**The policy (`include/WxPolicy.h`), with a new property (g):**
- **`OnSend(State&, nowMs)`:** records `attempted`, `lastAttemptMs = nowMs` (**the send**, with the loop pass's own
  `now`), `inFlight = true` and `sentMs`. It returns a sequence number for the request.
- **`ShouldFetch(State&, enabled, nowMs)`:**
  - (a) first, as now.
  - **(g) While a request is in flight, the answer is false.** When `nowMs − sentMs ≥ kReplyTimeoutMs` (**30 s**),
    the request is ended as a failed attempt: the existing `Backoff`.
  - Then (e), as now, measured from the send.
- **`OnResponse(State&, seq, asked, status, ..., etag, nowMs)`:**
  - **A reply whose `seq` is not the one in flight** (late, after the timeout, or stray) **changes nothing:** `Kept`.
  - **Otherwise it ends the in-flight state and updates the crop, ETag and interval as before.** It **never moves
    `lastAttemptMs`**. `nowMs` is kept only as `lastReplyMs`, for diagnostics.

**The wiring:**
- **`RequestWeather(now)`** calls `OnSend` with the pass's `now`, and the request carries the `seq`.
- **A failed enqueue** is answered at once as a network failure (`OnResponse` with status −1), so it backs off.
- **`ConsumeWeather`** passes the reply's `seq`.

| | check | predicted |
|---|---|---|
| **G1** | host, the table: a send makes `ShouldFetch` false at once and until +60 s; a 304 at +0.4 s leaves it false until +60 s **from the send**, then true; a lost reply: false until +30 s, then the attempt fails, the interval is 120 s, and the next is due at +120 s from the send; a reply after the timeout, and a stray `seq`: `Kept`, state unchanged | all pass, as property **(g)** |
| **G2** | host, the existing table and 200,000 random steps, with `OnSend` before each `OnResponse` (the device's order) | **(a)-(f): 0 violations** |
| **G3** | host, **the loop row**: 30 min of 50 ms passes in the device's order (`now` at the start of the pass, a reply consumed afterwards at `now` + 2 ms), with one fetch slot shared with a feed (every 5 s, 300 ms each). Weather replies take 400 ms; every 4th takes 2,500 ms; every 12th is **lost** (the policy never hears; the slot frees at +10 s). The 1st and every 6th are `200`, the rest `304` | **weather requests 27-33, point prediction 28** (two losses each skip one slot); **at most 1 weather request in any 5 s window**; feed requests **≥ 355** (360 nominal) |
| **S-g** | sabotage, planted into a copy of the header: **today's wiring**. `OnSend` records nothing, `OnResponse` records the attempt at the reply's clock, and the in-flight guard is gone | **G3 red with a burst**: > 33 requests and ≥ 3 in some 5 s window. Red in **(g) only**. The eight existing sabotages stay as predicted, each red in its own property only |
| **G4** | `run.sh`: WSL `Ubuntu-24.04` g++ 13.3, and MinGW 5.1 | MinGW: **ALL HOST TESTS PASSED**. WSL: the same, apart from the board block's known toolchain gap, which main shares |
| **G5** | builds: `blipscope-s3-128` and `blipscope-s3-128-wxlook` | both build |
| **G6** | CI on #445 | 0 failures |
| **G7** | **the board, before any capture.** E2:08 gets the new `wxlook` image (app-only, banner checked) and one trace, held. **Start ≥ 12 min after boot, untouched**, so the feed is idle at 15 s by day. Then **B:** 10 min with the layer off; **A:** 10 min with it on (`cfg_post.py`). Both are read from the server's record (E2:08's points; `/wx` is `/other`) | in A: **9-11 `/wx` requests**; **at most 2 in any 5 s window**; `/blips` A/B **0.8-1.25**. Then the layer off, verified as before. **A and B must not straddle sunset** (solar elevation at the Bend point, same sign at both ends); if they would, the arm is re-timed **before** it starts |

**Outside the set:** stop and report, without re-running for a better number.

**After G7:**
- **The captures,** as frozen, when there's rain in range.
- **Then** E2:08 goes back on main's shipping build.

**Not fixed here, noted:** if the fetch task's `xQueueSend(fetchResultQueue)` fails, it deletes the result. Then
`fetchInFlight` never clears, and every fetch stops. That is a pre-existing path outside WD5, recorded for a later
look.

### Results for WD5 addendum 6 (local, before CI; the board's G7 follows)

| | read | verdict |
|---|---|---|
| **G1** | the four (g) table rows pass: not due until +60 s from the send, with the 304 at +0.4 s triggering nothing; the lost reply ends at +30 s, then 120 s and due at +120 s; the late reply and the stray `seq` are `Kept` | **as predicted** |
| **G2** | the existing table, and (a)-(f) over 200,000 random steps in the device's order: **0 violations** | **as predicted** |
| **G3** | the loop row: **28 weather requests** in 30 min (point prediction 28), **at most 1** in any 5 s, **358 feed requests** (≥ 355) | **as predicted** |
| **S-g** | today's wiring planted: **168 weather requests, 7 in one 5 s window**, feed 335. Red in (g) only. The eight existing sabotages: each red in its own property only. The header was unchanged afterwards (`eec8b5120c60`) | **as predicted** |
| **G4** | MinGW 5.1: **ALL HOST TESTS PASSED**. WSL `g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`: its one FAIL is the board block's "no xtensa toolchain found", the gap main shares, and the loop row reads 28 / 1 / 358 there too | **as predicted** |
| **G5** | `blipscope-s3-128` 1,939,744 B and `blipscope-s3-128-wxlook` 1,940,272 B, both built | **as predicted** |

### WD5 addendum 7, 2026-10-26: the policy's elapsed time made safe (ruled), frozen before its code

**The ruling (reviewer chat, pasted by Daniel):** "make the policy's elapsed time safe when a recorded time is later
than now (it reads as not due), with a host row for exactly today's order. The simulation must still give 28. If that
is the only change after G7, G7 carries; show the diff."

**The change, `include/WxPolicy.h` only.** Both of `ShouldFetch`'s elapsed times become a wrap-safe **signed**
difference, `(int32_t)(nowMs − t)`:
- **the in-flight timeout:** a negative elapsed time is **still in flight**, never "timed out";
- **the interval:** a negative elapsed time is **not due**.

This holds within ±24.8 days of `millis()`. `AircraftManager` and the tests' calls are unchanged.

| | check | predicted |
|---|---|---|
| **H1** | a new (g) table row, **today's order**: the attempt recorded 2 ms **after** the `now` the pass asks with. `OnSend` at 1002 then `ShouldFetch` at 1000: **false** (in flight, not timed out). The reply consumed, then `ShouldFetch` at 1000: **false** (not due). At 61,002: **true** | pass, as (g) |
| **H2** | the loop row, unchanged | **28** weather requests, at most 1 in any 5 s, 358 feed requests |
| **H3** | **S-g, redefined** to stay "today's wiring": it also reverts the hardening to the unsigned difference, as the code was. **New S-h:** only the hardening reverted, with the attempt still recorded at the send | **S-g:** the loop bursts as before (168 requests, 7 in 5 s), red in (g) only. **S-h:** red in (g) only, on H1's row, while the loop row stays at 28, because the send-time attempt alone already prevents the burst. The eight earlier sabotages: unchanged |
| **H4** | the suites: MinGW and WSL g++ 13.3 | MinGW: ALL HOST TESTS PASSED. WSL: the board block's known gap only |
| **H5** | the diff after G7's image (`4caa662`) | **`include/WxPolicy.h` (the two comparisons and a comment), `test/host/test_wx_policy.cpp` (H1) and `test/host/sabotage_wx_policy.py` (S-g, S-h), and nothing else**. So G7 carries, by the ruling |

**Outside the set:** stop and report.

### Results for WD5 addendum 7 (local, before CI)

| | read | verdict |
|---|---|---|
| **H1** | today's order: `OnSend` at 1002, `ShouldFetch` at 1000 is false (in flight); after the reply, false at 1000 and at 61,001, true at 61,002 | **as predicted** |
| **H2** | the loop row: **28** weather requests, at most 1 in 5 s, 358 feed requests, under MinGW and under WSL g++ 13.3 | **as predicted** |
| **H3** | **S-g** (today's wiring, the unsigned compare included): 168 requests, 7 in 5 s, red in (g) only. **S-h** (only the hardening reverted): red in (g) only, on H1's row, with the loop at 28 / 1 / 358. The eight earlier sabotages are unchanged, each in its own property. The header was unchanged after the run (`ec214a6a1200`) | **as predicted** |
| **H4** | MinGW: **ALL HOST TESTS PASSED**. WSL `g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`: the board block's known gap only | **as predicted** |
| **H5** | the change after G7's image (`4caa662`): `include/WxPolicy.h`, `test/host/test_wx_policy.cpp`, `test/host/sabotage_wx_policy.py`, and this doc | **as predicted**, so G7 carries |

### G7, the board (2026-10-26). The `/wx` rows pass; the `/blips` row is OFF-PREDICTION, and its instrument cannot resolve the band

**The arm, all on E2:08:**
- **The image:** `blipscope-s3-128-wxlook` from `4caa662` (app-only, banner checked, one trace held). Addendum 7's
  hardening changed only the policy and its tests, so G7 carries for it.
- **B:** `[23:12:00, 23:22:00)`, the layer off, untouched since the 23:00Z boot. *(Wrong, corrected under WD6's board
  results: the trace has presses at 23:01:44-46Z and 23:11:20-21Z.)*
- **A:** `[23:22:00, 23:32:00)`, the layer on.
- **The switches:** `cfg_post.py` verified both, each time with only `wx-layer` changed.
- **The sun at the Bend point:** +17.2°, +15.8° and +14.3° at the three ends, the same sign, so no sunset was
  straddled.
- **Touch:** available throughout. `wedges=0` in all 64 `[health] touch-wd` lines, and no "touch unavailable" line.

**The server's reads**, at 23:37:02 and 23:42:02Z, were **identical**:

| row | read | verdict |
|---|---|---|
| `/wx` in A | **10**: five `200` and five `304`, one a minute (the trace shows 23:22:01 to 23:31:01Z) | **PASS** (9-11) |
| the most `/wx` in any 5 s | **1** | **PASS** (≤ 2) |
| `/wx` in B | 0 | as expected, with the layer off |
| `/blips` A/B | **0.667** (12 / 18 points) | **OUTSIDE 0.8-1.25** |
| the layer off afterwards | verified | PASS |

**The `/blips` row, read for its cause, without re-running anything:**
- **First, my reader was wrong.** `g7_read.py` summed `_sample_interval` alone. This dataset's points are sample-weighted
  (`double4`; the proxy README says to use `SUM(_sample_interval × double4)`).
  - Weighted, `/blips` reads **B 162, A 120: 0.741, still outside.**
  - `/wx` points have weight 1, so its rows are unaffected.
- **Then, the instrument cannot see this row.** For E2:08, `/blips` is written **1 in 10, at weight 10**. About 120
  requests in a 10 min window therefore give about 12 sampled points, ±3.5 (binomial): **about ±30 %**, which is wider
  than the 0.8-1.25 band.
- **The board's own count:** its `[perf]` line reports feed polls per minute, and it reads **12 a minute in both
  windows** (one minute of 8 in B, one of 11 in A). That is about 116 in B and 119 in A, **a ratio of about 1.0**.
- **The named alternative, that the layer slowed the feed:** the board's poll counter excludes it, because the cadence
  did not move when the layer went on.

**Verdict, frozen-text first:** the row is **outside the set**, so this stops for a ruling. The pre-registered way to
read it is "the instrument is unreliable at this scale", since the server samples this route too coarsely for one
device in 10 minutes.

**Put back:** E2:08 has main `962ccb7`'s shipping build again (23:44Z, app-only, verified).

## WD6, 2026-10-26: the sweep over the weather, looks 3 and 4 (ruled). Frozen before its code

**The ruling (reviewer chat, pasted by Daniel), recorded with its source.** Daniel saw a mockup of four looks (1 today,
2 behind, 3 see-through, 4 lit) and said **"i like 3 or 4"**. Both are built as a bench setting on E2:08, as `wx-look`
is, so he picks on the glass. **Until he picks, the image draws 4.**
- **3, see-through:** in the wedge, the wedge's green level is added to each pixel's green channel, clamped at full;
  red and blue are left as they are.
- **4, lit:** in the wedge, an echo pixel takes its own rain colour at the look's percent raised toward 100 % with the
  wedge level. A dry pixel takes the wedge's green, as today.
- **Both:** the beam and its head as today; rings, airports, trails and planes on top. With the layer off, nothing
  changes.

The reviewer confirmed that this block is the whole ruling.

**The design:**
- **`include/WxSweep.h`, pure C++11 and host-tested:**
  - **The wedge:** the same 18 slices as `DrawRadarSweep` (tail 1.0 rad, level `(1 − i/18)² × 120`), rasterised
    with **LovyanGFX's `fillTriangle`, ported line for line** (with its collinear `drawLine` case).
  - **One level per pixel:** each pixel gets the level of the **last** slice that covers it, which is what today's
    opaque wedge shows. So a pixel on a shared edge is blended once, never twice.
  - **Look 3:** `SeeThrough565(c, lvl)`. Green becomes `min(255, (G6 × 4) + lvl) >> 2`; the R and B bits are
    unchanged.
  - **Look 4:** `Lit565(code, pct, lvl)`. An echo code (1-13) is `To565(Dim(its base colour, p))`, with
    `p = pct + ((100 − pct) × lvl + 60) / 120` (integer). So `p` is the look's percent at the tail (lvl 0) and 100
    at the beam (lvl 120). Any other code (0 dry, 14 no coverage, 15 no data) takes the wedge green `(0, lvl, 0)`,
    as today.
- **The device:**
  - **`DrawSweepOverWeather`** runs only when the layer was pushed this frame (`wxShowing == Crop`). It blends the
    wedge in place in the canvas buffer, with the sprite's byte order handled, then draws the beam and its head with
    today's code.
  - **Otherwise** today's `DrawRadarSweep`, unchanged.
  - **The setting:** the bench env gets `wx-sweep` ("3" or "4"; absent is 4), a select beside `wx-look`. The shipping
    image is fixed at 4.

| | check | predicted |
|---|---|---|
| **W1** | host, exhaustive: `SeeThrough565` over all 65,536 colours × lvl 0-120 | R and B bits **identical**; green exactly as above; lvl 0 changes nothing |
| **W2** | host, exhaustive: `Lit565` over codes 0-15 × looks A/B × lvl 0-120 | echo codes equal `To565(Dim(base, p))`. **lvl 0 is exactly the layer's own colour.** At lvl 120 the code's colour at 100 %. The hue is kept, because it is the same `Dim` of the same base. Codes 0, 14 and 15: the wedge green |
| **W3** | host, the buffer render: a synthetic 240 × 240 layer holding every code; the wedge at 16 beam angles; looks 3 and 4 | **every pixel outside the wedge exactly equals the layer** (0 mismatches). Inside, look 3 keeps the R and B bits (0 mismatches), and look 4 equals `Lit565` (0 mismatches). No pixel is blended twice. The wedge's pixel count is printed |
| **S-w** | sabotage: the opaque wedge restored (every wedge pixel set to the green) | **W3's inside rows red** for both looks; the outside row stays green |
| **W4** | **the frame time, predicted from G7's measurement** | **The measurement:** the layer added 12.7 ms to the frame avg (41.7 → 54.4) for 57,600 pixel copies, **about 0.22 µs per pixel**. The wedge is about 7,200 px (a 57° sector at r = 120; W3 prints the exact count). **Look 3** adds a read-modify-write per wedge pixel: **+1.5 ms**. **Look 4** adds a code read and a `Dim`: **+2.2 ms**. **Graded on `resid`** (p95 minus the firmware's own model for that contact count), so that traffic cancels. G7's layer-on `resid` median was −2.2 ms, so look 3's predicted median is **−0.7 ms** and look 4's **0.0 ms**, each **within −1/+3 ms** of its point |
| **W5** | WD5f, with the layer off, on the sweep build | frame p95 median within **±1 ms** of the old image's (main `962ccb7` shipping), on the same board in the same hour band. `resid` is reported beside it |
| **G7′** | the cadence row, **re-registered by ruling**: the layer off 10 min, then on (look 4) 10 min, on the sweep build. Polls per window from the board's own `[perf] polls=` counter | **on/off ratio 0.9-1.1.** The server's sampled ratio (weighted) is reported beside it, **ungraded** |
| **W6** | the suites, the builds and CI | MinGW: ALL PASS. WSL: only the board block's known gap. Both builds succeed. CI: 0 failures |

**The run, in order, with one trace held per image:**
1. **The old image** (E2:08 is on it now): 10 min of `[health]`, for W5's baseline.
2. **Flash the sweep build,** then **≥ 12 min untouched.**
3. **B′:** the layer off, 10 min (W5, and G7′'s off window).
4. **A′:** the layer on, look 4, 10 min (G7′'s on window, and W4 for look 4).
5. **Look 3:** 10 min (W4 for look 3).
6. **Look 4 back.** The trace closes, and the board is recovered with `esptool read_mac` if it is silent. It is left on
   the sweep build with the layer on, for Daniel's comparison on the glass.

No window may straddle sunset (01:00Z at the Bend point). Each window's sign is checked first.

**Outside the set:** stop and report, without re-running for a better number.

**Then:** Daniel picks, the captures follow in rain on his pick, and then E2:08 goes back on the shipping build.

### Results for WD6's host rows (local, before CI; the board run follows)

| | read | verdict |
|---|---|---|
| **W1** | `SeeThrough565` over all 65,536 colours × lvl 0-120: **0 mismatches** (R and B kept; green as defined; lvl 0 changes nothing) | **as predicted** |
| **W2** | `Lit565` over codes 0-15 × looks A/B × lvl 0-120: **0 mismatches** (lvl 0 is the layer's own colour, 120 the code at 100 %, non-echo codes the wedge green) | **as predicted** |
| **W3** | the render, 64 runs (16 angles × 2 looks × looks A/B): **outside 0 mismatches, inside 0 mismatches**, every marked pixel blended exactly once and its mark cleared. The wedge is **7,283 px** on average (W4 assumed about 7,200) | **as predicted** |
| **S-w** | the opaque wedge restored: red rows **[W3-in]** only. The header was unchanged afterwards (`4232849bcde9`) | **as predicted** |
| **W6 (local half)** | MinGW: **ALL HOST TESTS PASSED**, WxS2's rows unchanged after `Echo` moved onto the shared `EchoAt`. WSL `g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`: the board block's known gap only. Builds: `blipscope-s3-128` 1,942,000 B and `wxlook` 1,943,024 B. The bench label `Sweep over weather (bench)` is **absent from the shipping image (0)** and present in `wxlook` (1), read from the binaries | **as predicted** |

**Stated, not graded by a host row:** that the ported rasteriser covers exactly LovyanGFX's pixels. It is a line-for-line
port of `fillTriangle` and `drawLine`; the host cannot run LovyanGFX to compare them.

### WD6, the board (2026-10-27). W4, W5 and G7′ are all OFF-PREDICTION; stopped for a ruling

**The arm, all on E2:08:**
- **The old image:** main `962ccb7` shipping, traced 00:05:30-00:16:02Z, untouched, at the idle cadence (4 polls a minute).
- **The sweep build:** `blipscope-s3-128-wxlook` from `53ba354`, app-only, banner checked, one trace held. It booted at
  00:17:39Z. **There is no `[touch]` line anywhere in its trace.**
- **The windows:**
  - B′: `[00:29:31, 00:39:31)`, the layer off.
  - A′: `[00:39:31, 00:49:31)`, the layer on, look 4.
  - Look 3: `[00:49:32, 00:59:32)`.
  - Look 4 back at 00:59:33Z, with the layer left on.
- **The switches:** made with `cfg_post.py`; each was verified with only its one field changed.
- **The sun at the Bend point:** +5.2°, +3.5° and +1.8° at the window starts, so no window straddled sunset.

| row | read | predicted | verdict |
|---|---|---|---|
| **W4, look 4** | resid median **+3.8 ms** (19 lines; p95 62.2, n 29) | 0.0, band −1..+3 | **OFF** |
| **W4, look 3** | resid median **+3.8 ms** (19 lines; p95 60.9, n 26) | −0.7, band −1.7..+2.3 | **OFF** |
| **W5** | p95 median: B′ **50.0** against the old image's **47.5**, so \|Δ\| is **2.5 ms**. Resid beside it: −9.7 and −9.8 | ≤ 1 ms | **OFF** |
| **G7′** | polls: A′ **120** / B′ **39** = **3.08** (10 `[perf]` lines each) | 0.9-1.1 | **OFF** |
| the server, ungraded | weighted `/blips`: A′ 152 / B′ 39 = 3.90 | reported only | — |

**G7′, read for its cause: the cadence followed the idle clock, not the layer.**
- **The counter:**
  - 12 polls a minute until 00:27:31Z.
  - 6 at 00:28:31Z, then 4 a minute (the 15 s idle cadence) from 00:29:31Z. That is 600 s after boot's `Initialise()`
    (its `[cloud] config` line is at 00:17:47Z), with the layer off and nothing changed. So **B′ ran wholly idle.**
  - Back to 12 a minute the minute after the 00:39:31Z POST, and through both layer-on windows.
- **The mechanism, read from the code:**
  - A saved config runs `ConsumeConfigChanged()` → `appManager.Initialise()` (`src/main.cpp`).
  - `Initialise()` seeds `lastTouchActivityMs = millis()` (`src/AircraftManager.cpp`).
  - `CurrentPollIntervalMs()` then returns the active 5 s for 600 s.
  - **So every `cfg_post.py` switch puts the board at the active cadence for 10 min.** This protocol switched the
    layer on with a POST, and B′ had none.
- **The named alternative, that the layer itself raises the cadence, is excluded by the code:**
  - `CurrentPollIntervalMs()` reads only the touch clock, the night test and the fleet config.
  - `lastTouchActivityMs` is written in three places: `Initialise()`, a touch, and the bench `k` key. None is weather
    code.
  - The data cannot exclude it on its own, because both layer-on windows began with a POST and lasted ≤ 600 s. The
    exclusion is the code's.
- **The server's 3.90 (ungraded)** points the same way, as it would under either reading.

**G7's record is wrong in one line.** It says B was "untouched since the 23:00Z boot", but G7's trace has presses:
- **23:01:44-46Z:** a tap and two zoom swipes.
- **23:11:20-21Z:** a hold and a tap.

The 23:11:21Z tap kept the board active until 23:21:21Z, which is why the counter read 12 a minute in B. The `[perf]`
line at 23:21:52Z reads 8, as the idle clock ran out, and the 23:22:01Z POST re-armed it.

**Without that tap, G7's B would have gone idle at about 23:11:46Z** (600 s after the 23:01:46Z swipe) and read about
40. So G7 had the same confound, hidden by a touch. G7's `/wx` rows do not depend on the poll cadence, and they stand.

**W4, read for its cause.** Its point was G7's absolute layer-on resid (−2.2), and resid does not hold still between
runs:

| | layer off: resid (n) | layer on: resid (n) | p95 step, off → on |
|---|---|---|---|
| G7 (`4caa662`: today's opaque wedge over the layer) | −24.7 (39) | −2.2 (31) | +13.4 |
| WD6 (`53ba354`), look 4 | −9.7 (30) | +3.8 (29) | +12.2 |
| WD6, look 3 | | +3.8 (26) | +10.9 |

- **G7's own resid step was +22.5 ms against a p95 step of +13.4,** because n fell from 39 to 31. So the firmware's
  per-contact model does not cancel traffic at this scale. Two layer-off baselines on the same board sit 15 ms apart.
- **The named alternative, that the sweep costs about 4-6 ms more than predicted, is not excluded:**
  - Against it: today's whole off → on step (layer plus sweep, +12.2) is smaller than G7's layer-only step (+13.4).
    Under it, the step would be about +17.
  - But that compares two runs, and the table shows how far apart two runs can sit. So it argues against the
    alternative and does not exclude it.
- **My prediction also had a modelling error, stated now:**
  - **The opaque wedge:** it added the blend's cost on top of G7's layer-on frame, which already included today's opaque
    wedge. The blend path replaces that wedge, so the net cost is the blend minus the opaque fill.
  - **The row scan:** the blend scans every byte of its rows in the PSRAM slice buffer, not only the wedge's pixels.
  - Neither is in the +1.5 / +2.2.

**W5, read for its cause.** Both windows were at the idle cadence and untouched, so the cadence does not separate them.
- **n differed:** the median was 27 (old) and 30 (B′), and p95 rises with n inside each window.
- **At matched n,** in the only two bins both windows share: n = 27, B′ is +0.95 ms; n = 28, +1.5 ms. So traffic
  explains part of the 2.5 ms, not all of it.
- **Two readings, both open:**
  - (a) The branch costs about 1-1.5 ms of frame time with the layer off. The sweep build carries all of #445's weather
    code, not only WD6's early return.
  - (b) The hour drifted. The old window was 00:06-00:16Z and B′ 00:30-00:39Z, and a drift of that size is what the W4
    table shows between runs.
- **The frozen reader also included five stale lines.** They arrived in one burst when the trace opened (00:05:30-31Z,
  USJ output from before the open). Without them the old median is 47.6 and \|Δ\| is 2.4, so the verdict does not move.

**Proposed re-registration.** It is frozen here and committed locally, not pushed, and it waits for the ruling.
- **G7″, the cadence:**
  - Fresh, on the same build. Each window is opened by its own verified POST: B″ with `wx-layer off` (the layer is on
    now) and A″ with `wx-layer on`.
  - Each window is 10 min long, so both sit inside the 600 s active clock.
  - A `[touch]` line in either window voids the run.
  - **Predicted:** 115-125 polls in each window, and a ratio of 0.9-1.1. Outside the set: stop and report.
- **W4′, the sweep's cost, measured directly:**
  - A `micros()` timer goes around the sweep call in `main.cpp`, whichever path runs. The bench env's `[health]` line
    prints it as `sweep=<avg>/<p95>us`.
  - So the cost is read inside each frame, not as the difference of two windows.
  - **Predicted, as averages:**
    - layer off (today's opaque wedge) ≤ 1.0 ms;
    - look 3 1.5-4.0 ms;
    - look 4 2.5-6.0 ms;
    - look 4 − look 3 ≥ 0.5 ms.
  - Outside the set: stop and report.
- **W5′, the layer off against the old image, bracketed:**
  - Old image → sweep build → old image, 10 min each in one hour band. Each window starts ≥ 12 min after its flash, and
    all are untouched (so all idle).
  - **The control:** the two old windows' p95 medians are within 1 ms of each other. If not, the hour drifted, and the
    run reads "instrument", not a grade.
  - **Predicted:** the sweep build's p95 median is within ±1 ms of the mean of the two old windows.

## Rulings, 2026-10-28 (reviewer chat, pasted by Daniel), recorded with their sources

**1. WD6.**
- **The record:**
  - "The stop was right, and the record is accepted as written": W4, W5 and G7′ off; nothing re-run and nothing
    fixed; G7's wrong line corrected in place, with its `/wx` rows standing.
  - The causes are accepted as readings: G7′ followed the idle timer (a config POST re-seeds `lastTouchActivityMs`).
    W4's anchor and W5's two explanations stay open, for the runs below to settle.
- **The re-registrations frozen in `0e5a94e` are accepted, with these changes:**
  - **G7″:** as proposed.
  - **W4′:** as proposed, but the timer sits **under the bench env's flag**, so the shipping image's code is unchanged.
    The predicted bands stand.
  - **W5′:** as proposed, but the middle image is **#445's shipping env** (`blipscope-s3-128` at the branch head, the
    layer off by default), not `wxlook`. "The row asks whether what ships costs anything with weather off, so the
    bench code doesn't belong in it."
- **When:** all three in one session on E2:08, with the predictions pushed first.

**2. Light rain becomes teal, on the Blipscope too.**
- **Daniel's choice:** teal for light rain (code 1, 15-20 dBZ) on both scopes. In the mockup, today's dark blue at
  look A's 40 % was nearly invisible on black.
- **Weatherscope Code** changes `WxPalette.h`: code 1 becomes a ruled exception, teal `(0, 150, 135)`, not taken from
  the pinned table.
- **On the Blipscope:**
  - WxS2 dims code 1 to the look's percent × 55/40 (look A 55 %, look B 34 %, rounded as `Dim` rounds). So light rain
    stays visible but below code 2 in luminance in both looks, with host rows for both.
  - `wx-fb-check.py` reads the teal from the source, like every other colour. The ambiguous and ungradable sets are
    recomputed ("teal's G != B, so no faded cyan plane equals it").
- **How it reaches #445:** by merging main once Weatherscope's palette PR is in, before any capture.

**3. Weather gets its own section.**
- **Daniel's request:** "weather should have its own section in the display section for the blipscope".
- **What changes:** the radar build's Display tab gets a "Weather" section, with a heading, holding every weather
  setting: "Weather radar (beta)" now, and on the bench image "Weather look (bench)" and "Sweep over weather (bench)".
- **What doesn't:** it is a layout change only; no field name, value, default or saved key changes.
- **When:** in #445, before it goes for approval.
- **Predictions first:**
  - every form field's name, value and default is unchanged (a check comparing the field set before and after);
  - a whole-form save round trip (GET, then POST everything back unchanged) leaves every stored setting byte-identical;
  - `cfg_post.py` still finds and changes only its one field;
  - the config-form CI check stays green.
- **Sabotage:** a renamed field in the new section turns the field-set check red.

**4. A legend in the Weather section.**
- **Daniel's question:** "should the color legend be in this section?" Ruled: yes.
- **Where and what:** under the weather switch, a compact legend of what the layer draws today:
  - light rain (the teal, once it lands), moderate, heavy, hail possible and 75+ white;
  - no radar coverage and no data, both drawn as their dithers.
- **The swatches** are drawn as the Blipscope draws them in the look in use, so the page matches the glass.
- **The colours** come from the firmware's own tables at serve time (WxS2.h over WxPalette.h), never typed into the
  HTML. Weatherscope's legend labels are reused if they fit.
- **No snow row** until the layer can draw snow (WXC1 v2 brings the type).
- **Scope:** in #445 with the Weather section, as a layout addition; every form field, value and saved setting
  unchanged, as ruling 3 says.
- **Predictions first:** each swatch's colour equals wxs2's for its code in the current look, by a check that reads the
  served page.
- **Sabotage:** a swatch typed in by hand, off by one level, turns that check red.

**5. The order for E2:08.**
- **Daniel's condition:** he picks between sweep looks 3 and 4 only once light rain is teal on the glass: "I'll pick it
  once the color changes to teal. right now it's hard to see".
- **The order:**
  1. Weatherscope Code's teal palette PR goes next.
  2. Once it's on main: merge main into #445, apply the Blipscope's teal rule, and put the sweep build on E2:08 with
     the "Sweep over weather (bench)" select still there.
  3. Daniel compares 3 and 4 in rain and picks.
  4. Then the captures, on his pick.
- **WD6's re-registered runs (G7″, W4′, W5′)** can go before or after that, as suits the board.
- **Until then,** Daniel may change "Sweep over weather (bench)" on E2:08, and nothing else.

## WD6′, 2026-10-28: G7″, W4′ and W5′ as ruled. Frozen before the timer's code and before the run

**They run now, before the teal.** The board is free and it is night at the Bend point. None of these rows needs rain.

**The images.** All are built from one tree and flashed app-only to E2:08.
- **`wxlook`:** at #445's head with the W4′ timer. It carries G7″ and W4′.
- **The shipping env `blipscope-s3-128`:** at the same head. It is W5′'s middle image.
- **The old image:** main `962ccb7`, the shipping env. It is the branch's merge base with main and W5's baseline.

**The W4′ timer, bench flag only.**
- **Where:** in `main.cpp`, under `#if defined(WX_LOOK_AB)`. The bench branch times the sweep call, whichever path runs,
  with `micros()`, and records the path it took. The shipping branch is the code that is there today, token for token.
- **What it prints:** every 30 s, right after the `[health] frame` line, its own line:
  `[health] sweep=<avg>/<p95>us n=<k> blend=<b>`.
  - The avg and p95 are over the last 128 sweep calls, the same ring and the same p95 index as the frame figure.
  - `blend` counts how many of those calls took the blend path.
- **Predicted, shipping code unchanged:** the shipping env's `firmware.bin` built before and after the timer is
  **byte-identical** (`cmp`). No stamp is injected (no extra script does), and none of the edited files uses
  `__LINE__`. Two other outcomes are named in advance:
  - differences only inside the documented rebuild regions (app ELF sha, image sha, checksum, WiFiManager's two
    timestamps) still mean "unchanged code", reported as such;
  - **anything else: stop.**
- **Predicted, the string:** `sweep=%` is in the `wxlook` ELF (1) and absent from the shipping ELF (0). As a control,
  the existing bench label "Sweep over weather (bench)" reads 1 and 0 the same way.

**Part 1: G7″ and W4′, on `wxlook`, one trace held.**
- **The windows.** Each opens with its own verified `cfg_post.py` POST, which re-arms the active cadence, and each is
  10 min, so all of it sits inside the 600 s active timer. Before the run the board is on look 4 with the layer on.
  - **B″:** POST `wx-layer off`, 10 min. G7″'s off window, and W4′'s opaque path.
  - **A″:** POST `wx-layer on`, 10 min (look 4). G7″'s on window, and W4′'s look 4.
  - **L3″:** POST `wx-sweep 3`, 10 min. W4′'s look 3.
  - **Then** POST `wx-sweep 4`, and POST `wx-layer off`, so W5′'s shipping image reads the layer off from NVS.
- **A `[touch]` line in any window voids the run.**
- **G7″:**
  - polls per window = the sum of the 10 `[perf] polls=` lines whose minute lies inside it;
  - **predicted 115-125 in B″ and in A″**, and A″/B″ within 0.9-1.1.
- **W4′:**
  - the median, per window, of the `sweep=` lines whose 30 s lies wholly inside it;
  - **predicted `blend=0` on every B″ line and `blend=n` on every A″ and L3″ line;**
  - **predicted averages:** B″ (opaque) ≤ 1.0 ms, L3″ 1.5-4.0 ms, A″ (look 4) 2.5-6.0 ms, and A″ − L3″ ≥ 0.5 ms.

**Part 2: W5′, old → new → old, all untouched.**
- **Per image:** flash it (app-only), hold one trace, check the `[build]` banner, and wait ≥ 12 min. Then a 10 min
  window **O1** (old), **N** (`blipscope-s3-128` at the head) or **O2** (old again).
- **Every window at the night cadence.** No window may straddle sunrise; each window's sign is checked first. One read
  of N's config page, made right after its boot and before its window, shows "Weather radar (beta)" unchecked.
- **The control:** \|median p95 O1 − median p95 O2\| ≤ 1 ms. If not, the run reads "instrument", not a grade.
- **Predicted:** \|median p95 N − mean(O1, O2)\| ≤ 1 ms. The resid and n are reported beside it.

**Afterwards:** E2:08 goes back on `wxlook` at the head, with the layer on and look 4, for Daniel. He changes "Sweep
over weather (bench)" and only that.

**Outside the set:** stop and report, without re-running for a better number.

### WD6′ before the run: the timer, and the shipping image (2026-10-28)

| | read | verdict |
|---|---|---|
| **the shipping image** | `blipscope-s3-128`'s `firmware.bin`, built before the timer and after it, both 1,942,000 B, **differ in 65 bytes**: 32 of `app_elf_sha256` @0xB0, 32 of the trailing image SHA-256, and 1 checksum byte. **No timestamp differs, and 0 bytes are unplaced** (`bin_regions.py`). So every loaded byte is identical | **the named second outcome:** unchanged code, reported as such. Not byte-identical, because the ELF's own hash moved. The cause is probably debug info, since the edited files' line numbers changed; I didn't keep the before-ELF, so that is not verified |
| **the string** | `sweep=%lu`: `wxlook` 1, shipping 0. The control, "Sweep over weather (bench)": 1 and 0 | **as predicted** |
| **the builds** | both envs build. `wxlook` is 1,943,328 B | — |

### WD6′, the board (2026-10-28). Part 1 is VOID (touch) and W5′ reads INSTRUMENT. Stopped for a ruling

**The session ran as frozen, 03:37-05:29Z on E2:08, all at night** (sun −28.9° to −45.0°).
- **Images:**
  - Part 1 on `wxlook` at `f9184ef`.
  - W5′ on the old image (`962ccb7`, from its own tree) → the shipping env at `f9184ef` → the old image again.
- **Every check verified:**
  - every flash exited 0;
  - every `[build]` banner read the expected env;
  - every POST verified with only its own field changed.
- **The page told the W5′ images apart:** the old image's config page has no `wx-layer` field, and the new image's
  has it unchecked. The banner cannot tell them apart.
- **Afterwards:** `wxlook` is back, with the layer on and look 4.

**Part 1 is VOID by its frozen rule.** Its trace has `[touch]` lines in two windows; a person was at the glass:
- **B″, 03:44:37Z:** one swipe, at the zoom limit, so nothing changed.
- **A″, 03:52:05-16Z:** five zoom swipes (50 → 5 → 25 mi), then a tap that opened a card for about 2 s, a flip, and a
  close.
- **L3″:** no touch.

The readings below are therefore observations, not grades.

| row | read (void) | predicted |
|---|---|---|
| G7″ B″ | 108 polls in **9** lines | 115-125 |
| G7″ A″ | 107 polls in **9** lines | 115-125 |
| G7″ A″/B″ | 0.991 | 0.9-1.1 |
| W4′ B″ (today's opaque wedge) | avg median **1.98 ms** (p95 2.55); `blend=0` on every line | ≤ 1.0 ms |
| W4′ L3″ (look 3) | **7.82 ms** (p95 8.02); `blend=n` on every line | 1.5-4.0 ms |
| W4′ A″ (look 4) | **7.89 ms** (p95 8.10); `blend=n` on every line | 2.5-6.0 ms |
| W4′ A″ − L3″ | **0.08 ms** | ≥ 0.5 ms |

**G7″, read for its cause:**
- **The cadence:** the counter reads 12 polls a minute in every whole minute of both windows (one 11). So the layer
  does not move the cadence. Both windows were already active because of their POSTs, so the touches could not have
  changed it either; the rule voids the run all the same.
- **And the frozen text was wrong in a way that could not have passed.**
  - The `[perf]` lines land at :09 past the minute, and each POST landed 1 s after one.
  - So a 600 s window holds only **9** whole counter minutes, not the "10" the text assumed.
  - At 12 a minute that gives about 108, which is outside 115-125 whatever the cadence did. My error, before the run.

**W4′, read for its cause. My bands were wrong, not the run:**
- **The named alternative, that the touches inflated the readings, is excluded:**
  - Look 4 reads 7.9-8.2 ms on every line from 03:39 to 03:41Z, before any touch.
  - L3″ had no touch and reads 7.80-7.83 ms.
  - The opaque wedge reads 1.97-2.06 ms on both sides of B″'s swipe and again after the run (04:11-04:15Z).
- **Every line is flat:** the avg and the p95 sit within about 0.3 ms of each other throughout. So this is a steady
  cost, not sporadic preemption.
- **What it settles:**
  - W4's open alternative ("the sweep costs about 4-6 ms more than predicted") is what happened. The blend path costs
    about **5.9 ms per frame more than today's opaque wedge**.
  - Looks 3 and 4 cost the same to within 0.1 ms. The cost is common to both, not in the colour arithmetic I priced
    per pixel: the rasterise, the full-row scan of the PSRAM slice buffer, and the canvas read-modify-write.
  - Today's opaque wedge itself costs 2.0 ms, twice my ≤ 1.0.

**W5′ reads INSTRUMENT, a pre-registered outcome.** There were no touches in any of its three windows.

| | p95 median | resid | n |
|---|---|---|---|
| O1 (old), 04:29-04:39Z | 44.2 | −3.6 | 15 |
| N (shipping, `f9184ef`), 04:53-05:03Z | 42.7 | −2.4 | 12 |
| O2 (old), 05:17-05:27Z | 41.4 | −0.4 | 7 |

- **The control failed:** \|O1 − O2\| = **2.80 ms > 1**. So by the frozen text there is no grade.
- **Why:** the night's traffic fell steadily (n 15 → 12 → 7), and p95 fell with it.
- N sits 0.1 ms from the old windows' mean. That is what a drift linear in time would also give, so it is not evidence
  either way.

## Rulings on WD6′, 2026-10-28 (reviewer chat, pasted by Daniel), recorded with their source

**The record (`d5ea11c`):** "Accepted as written."
- Part 1 is VOID by its rule (touches in B″ and A″), W5′ reads INSTRUMENT, and stopping was right.
- The two errors made before the run stay on record: G7″'s "10 lines" (only 9 whole minutes fit) and W4′'s bands.
- **As observations only:** the cadence held at 12 a minute with the layer on and off, and looks 3 and 4 cost the same
  (7.82 and 7.89 ms). "So Daniel's pick between them is about looks alone."

**Before any re-run:** one table from the records already held. It shows what weather costs per frame, against B1's
frozen bar (p95 frame time, on minus off, ≤ 3 ms), and says whether B1 can pass as built. If it can't, propose a fix
with predictions, or a re-registration of B1, for a ruling. **The bar stands until then.**

**G7, re-registered:** **11-13 polls in every whole minute of each window, and A″/B″ within 0.9-1.1.** The whole
minutes are counted from the `[perf]` stamps, not assumed to be 10.

**W5′:** propose an instrument that traffic drift can't swamp, for a ruling. Either more alternations in a
steady-traffic hour, or one recorded traffic load replayed to every arm; my choice, with predictions.

**Hands off:** the report before the next run gives Daniel the window in Pacific time.

**The order for E2:08 stands:**
1. Teal (#488).
2. Main merged into #445.
3. Daniel's pick, in rain.
4. The captures.

The re-runs go wherever they suit the board.

### The weather's frame cost against B1, from the records (2026-10-28)

**Only untouched windows at the default 100 mi zoom are used.** Two records are set aside, because a touch changed the
zoom inside them:
- **G7's B window:** its own trace has the zoom stepping 100 → 50 → 25 mi at 23:01:45-46Z, and the 23:22:01Z POST
  reset it to 100 mi for A. So G7's +13.4 ms p95 (+12.7 on the average) compares 25 mi with the layer off against
  100 mi with it on.
  - The "0.22 µs per pixel copy" taken from it is therefore **not a clean measurement of the layer**. W4 and this
    ruling both used it.
  - The records cannot size the zoom effect, since `ap=` counts airports loaded, not drawn. So G7 is set aside rather
    than corrected.
- **WD6′ A″:** zoomed to 25 mi by the touches at 03:52Z, and it reads 5.6 ms cheaper than L3″ at nearly the same n,
  although the timer shows the two sweeps cost the same.

| record (image) | off: p95 (n) | on: p95 (n) | on − off | adjusted for n |
|---|---|---|---|---|
| WD6, look 4 (`53ba354`) | 50.0 (30) | 62.2 (29) | **+12.2** | +13.0 |
| WD6, look 3 (`53ba354`) | 50.0 (30) | 60.9 (26) | **+10.9** | +14.1 |
| WD6′ L3″, look 3 (`f9184ef`) | 43.7 (17) | 57.8 (19) | **+14.1** | +12.5 |

The adjustment uses the firmware's own fit, 0.802 ms of p95 per contact. It is shown beside the raw figure, not
instead of it.

**Where the cost sits:**
- **The sweep:** the blend costs **+5.9 ms** over today's opaque wedge. This is W4′'s timer, which measures directly
  (look 3 7.82, look 4 7.89, opaque 1.98, every line flat), and the touches are excluded as its cause.
- **The layer:** pushing it in place of the `fillScreen` costs **about +6.5 to +8 ms**. This is by subtraction from
  the table, **not measured directly**.

**Verdict: B1 cannot pass as built.**
- With weather on, the frame's p95 rises **about 12.5-14 ms**, roughly four times the 3 ms bar.
- Each half fails on its own: the blend (+5.9) and the layer (about +7 by subtraction).
- **B1's own premise was never measured.** It says "the layer is cached and replaces the `fillScreen` black, so
  steady-state frames copy instead of fill". But a copy reads and writes where a fill only writes, and the copy here is
  LovyanGFX's sprite-to-sprite `pushSprite`, whose cost against the fill nobody timed.

The proposal is in the next record.

### G7‴, frozen as ruled (before its run)

- **The board:** `wxlook` on E2:08.
- **The windows:** B‴ opens with a verified POST of `wx-layer off`, A‴ with one of `wx-layer on`. Each is 10 min.
- **Whole minutes:** a `[perf]` line at stamp *t* is a whole minute of a window when *t* − 60 s ≥ the window's start
  and *t* ≤ its end. They are counted from the stamps, and their number per window is reported (9 or 10, depending on
  where the POST lands).
- **Predicted:**
  - **every whole minute of each window reads 11-13 polls;**
  - **A‴/B‴, the windows' totals, within 0.9-1.1.**
- **A `[touch]` line in either window voids the run.**
- **Outside the set:** stop and report.

## WD7, 2026-10-28: light rain is teal on the Blipscope too (ruled). Frozen before its code

**The ruling,** recorded above with its source.
- WxS2 dims code 1 to the look's percent × 55/40 (look A 55 %, look B 34 %, rounded as `Dim` rounds). Light rain stays
  visible but below code 2 in luminance in both looks, with host rows for both.
- `wx-fb-check.py` reads the teal from the source, and its ambiguous and ungradable sets are recomputed.
- #488 is on main (`b9b1a05`), merged into this branch at `6bd9b9a`.
  - It made code 1 a ruled exception, `wxpalette::kRain1 = (0, 150, 135)`, which `wxpalette::Rain(1)` returns.
  - Until this change, WxS2's `EchoAt` still drew code 1 from `kRainTable[0]`, the old blue.

**The design:**
- **`include/WxS2.h`:**
  - `EchoAt(code, pct)` dims `wxpalette::Rain(code)`, so the base colour is read from the palette, teal included, and
    never copied.
  - A new `CodePercent(code, pct)` gives code 1 `(pct × 55 + 20) / 40` (half up, as `Dim` rounds) and every other code
    `pct`.
  - `Echo(code, look)` is `EchoAt(code, CodePercent(code, Percent(look)))`.
- **`include/WxSweep.h`:** look 4 raises each echo code from **its own** percent toward 100 % at the beam
  (`LitPercent(CodePercent(code, pct), lvl)`). So the tail is still exactly the layer's colour, and the beam is the
  code at 100 % (the teal itself for code 1).

| | check | predicted (computed from the tree's sources before the code) |
|---|---|---|
| **TL1** | host, `test_wx_s2.cpp` WD4b re-registered: code 1 = `Dim(kRain1, CodePercent)`, plus the hand anchors | **look A (0, 83, 74)** at 55 %, **look B (0, 51, 46)** at 34 %. Codes 2-13 are unchanged (table and white × the look's percent), and none is the background |
| **TL2** | host, a new row **WD4e**: light rain below code 2, by CIELAB L* (the measure of `test_wx_palette`'s C3l) | **A: 31.1 < 36.9; B: 18.2 < 22.5.** The old blue's L* is printed beside it, not graded: 8.0 and 3.1 |
| **TL3** | host, `test_wx_sweep.cpp` W2 re-registered | look 4's expected percent starts from `CodePercent`. Level 0 is still exactly the layer's own colour, and level 120 the code at 100 %. W1 and W3 are unchanged; 0 mismatches |
| **TL4** | sabotages, in `test/host/sabotage_wx_s2.py` | **S-t1** (code 1 at the look's plain percent): **WD4b red in both looks**, WD4e green. **S-t2** (code 1 from `kRainTable[0]` again): **WD4b red in both looks**, WD4e green. Every other row stays green |
| **TL5** | `scripts/wx-fb-check.py` reads `kRain1` from `WxPalette.h` and the 55/40 rule from `WxS2.h`, and fails if either is missing | the sets are **unchanged**, because neither the old blue nor the teal is a marker, label or ring colour in either look. **Look A:** 15 weather colours; 18 ambiguous (6 marker colours that are weather colours: `0x0280 0x0320 0x2945 0x4a49 0x6320 0x632c`); **no ungradable ring**. **Look B:** 14; 17 (3: `0x2945 0x4208 0x4a49`); **r=78 `0x0200` ungradable**. The selftest's 18 cases pass |
| **TL6** | the suites, the builds and CI | MinGW: ALL PASS. WSL: only the board block's known gap. Both builds succeed. CI: 0 failures |

**Then, not graded:** the sweep build (`wxlook`) goes on E2:08, with the layer on, look 4, and "Sweep over weather
(bench)" still there, for Daniel's pick of 3 or 4 the next time it rains.

**Outside the set:** stop and report.

### Results for WD7 (local, before CI)

| | read | verdict |
|---|---|---|
| **TL1** | WD4b: **look A, code 1 = teal × 55 % = (0, 83, 74)**; **look B, teal × 34 % = (0, 51, 46)**; codes 2-13 unchanged, none the background, every anchor matches | **as predicted** |
| **TL2** | WD4e: **A: L\* 31.1 < 36.9; B: 18.2 < 22.5.** The old blue was L\* 8.0 and 3.1 | **as predicted** |
| **TL3** | W2 from each code's own percent: 0 mismatches. W1, W3-out and W3-in: 0. S-w still turns only W3-in red | **as predicted** |
| **TL4** | **S-t1 and S-t2 each turn exactly WD4b red, in both looks**, and WD4e stays green. The four existing plants were re-anchored to the new `EchoAt` and keep their red sets. **A rig fault, mine, before any result:** the re-anchored "the dim dropped" plant and S-t1 first failed to compile under `-Werror` (an unused `pct` and an unused `code`). Fixed with `(void)` in the planted text; the plants' meaning is unchanged | **as predicted** |
| **TL5** | `wx-fb-check.py` reads `kRain1` and the 55/40 rule, and asserts both shapes. **Look A:** 15 weather colours, the teal `0x0289` among them; 18 ambiguous (the same 6 marker colours); no ungradable ring. **Look B:** 14, teal `0x0185`; 17 (the same 3); r=78 `0x0200` ungradable. The selftest's 18 cases pass | **as predicted** |
| **TL6 (local half)** | MinGW: **ALL HOST TESTS PASSED**. WSL `g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`: the board block's known gap only. Builds: `blipscope-s3-128` 1,941,984 B and `wxlook` 1,943,296 B | **as predicted** |

## Daniel's pick of the sweep look, 2026-10-28 (reviewer chat, pasted by Daniel), recorded with its source

- **Daniel's pick,** after comparing looks 3 and 4 on E2:08 in rain: **"i like 4: lit"**. So look 4 ships, as the
  shipping image already draws it.
- **Next, while it rains (if it holds):** the captures, on the build that is on E2:08 now (`wxlook` at `fb2e787`),
  under the frozen capture protocol. "Anything that protocol doesn't cover for look 4 or teal: stop and ask." Daniel
  gets the hands-off window in Pacific time before the start.
- **Look 3 retires after the captures, not before.** `SeeThrough565`, its rows and the "Sweep over weather (bench)"
  select are removed, with predictions first: look 4's rows unchanged, and the shipping image's draw path unchanged.
- **The cost table against B1** still comes before any re-run. With look 4 chosen, any fix to the blend path targets
  look 4's path. If a fix changes what the layer draws, the capture rows it touches are re-run on the fixed code.

### Stopped before the captures: the frozen protocol does not cover the sweep wedge (2026-10-28, a question for a ruling)

**What the protocol was frozen for.** The WD5 image (`da5e7f7`), whose sweep was today's opaque wedge.
`scripts/wx-fb-check.py` has no model of the wedge at all: no mention of the sweep, the wedge or the beam.

**What look 4 puts in the wedge** (about 7,283 px, a 57° sector, about 16 % of the disc):
- echo pixels at their colour raised toward 100 %;
- dry pixels in the wedge green, `(0, lvl, 0)`.

**None of those colours is in the checker's weather set,** with three consequences:
- **WD5e(1), inside the wedge:** a ring pixel left undrawn shows a lit colour, which the checker does not count as
  weather. So it cannot be an exception: blind, in the reassuring direction.
- **WD5e(2), inside the wedge:** a marker missing its outline is bordered by lit colours, which are not weather. So it
  cannot fail: the same.
- **Also:** a lit colour or a wedge green that equals a faded plane colour can be read as a marker.

**The obvious fix is computed, and it fails.** Adding everything the wedge can draw (each echo code at every wedge
level, and the 121 wedge greens) to the weather set:
- **all three rings become ungradable.** r=78 `0x0200` and r=39 `0x0100` equal wedge greens, and r=119 `0x0640`
  equals a lit colour;
- the ambiguous marker colours rise from **18 to 125 of 238** in look A, and from **17 to 139** in look B.

So it would blind WD5e(1) completely, and most of WD5e(2).

**The same gap existed under the opaque wedge** the protocol was frozen with. Its greens were not weather colours
either. It was not analysed then.

**The WD5f p95 clause** (the layer off against the old image, `|Δ| ≤ 1 ms`) is the same question as W5′/W5″, which
reads INSTRUMENT and whose new instrument awaits a ruling.

**Nothing has been captured.** E2:08 is unchanged: `wxlook` at `fb2e787`, the layer on, look 4.

## Rulings on the wedge, 2026-10-28 (reviewer chat, pasted by Daniel), and the mask, frozen before its code

**The rulings:**
1. **The wedge: option 1.** Mask look 4's wedge in the checker, from each frame itself.
   - The beam is located by its head colour (170, 255, 170) and its line (80, 255, 80). There must be exactly one head
     blob at the disc's edge, and the beam line must agree on the angle; anything else makes the frame UNTRUSTWORTHY
     for this purpose, never a pass.
   - The 1.0 rad tail behind the beam is masked, plus a stated margin, and the masked share is printed per frame and
     predicted before the run.
   - Rings and outlines are graded, as frozen, on the rest of the disc. **The wedge's interior is covered by W3 on the
     host, not by the captures** (recorded here as ruled).
   - Predictions and sabotages come before any capture. A wedge-coloured pixel planted as a missing ring pixel outside
     the mask must turn the row red, and a frame with its head erased must read UNTRUSTWORTHY.
   - **The earlier gap, recorded as found:** the protocol never modelled the opaque wedge either. It was frozen on 10-26
     for an image whose opaque green wedge covered about 16 % of the disc, and nothing in the checker knew it was there.
2. **WD5f's p95 clause is dropped from this session.** It is W5's question, and it waits for W5's new instrument.
   WD5f's R5 marker clause stays.
3. **After the captures,** E2:08 stays on `wxlook` until look 3's retirement build, which fetches production `/blips`.
4. **Rain:** capture only when the rain is close enough for R3 to grade. Rain 50-100 km out risks a BLIND run, so wait
   for a better day rather than spend the window. Daniel gets the hands-off window before any run.

**The mask, exactly** (in `scripts/wx-fb-check.py`, for the layer-on arms, `--look A` and `--look B`):
1. **The head:** the 8-connected components of pixels equal to `s565(170, 255, 170)`. There must be exactly one, with
   its centroid 117-123 px from the centre (119, 119), the disc's edge. θ is the centroid's angle, in screen
   coordinates as the device draws it (`xLead = cx + cos θ · r`, `yLead = cy + sin θ · r`).
2. **The beam:** the ray at θ is sampled at radii 10, 11, …, 110 (101 samples, each rounded to the nearest pixel). A
   sample hits if that pixel or one of its 8 neighbours equals `s565(80, 255, 80)`. **At least 70 % must hit.**
   Planes and labels drawn after the beam can hide some, and a beam at another angle hits almost none.
3. **Otherwise the frame is UNTRUSTWORTHY** (with `--drop-untrustworthy`, dropped and counted), never graded.
4. **The masked region:** every disc pixel within 12 px of the centre (angles are meaningless there), and every pixel
   whose angle lies in **[θ − 1.0 − 0.06, θ + 0.06]**. The margin is **0.06 rad each side**, which covers the triangles'
   truncated vertices and the head's 2 px radius at the inner ring's 39 px.
5. **Inside the mask:**
   - ring pixels are not graded (neither exercised nor exceptions);
   - a marker is not graded if any of its pixels, or any pixel within 3 px of it, is in the mask. It is counted as
     **masked**.
6. **Outside the mask: the frozen rules, plus one.** A ring pixel showing a **wedge-only colour** is an exception: a
   wedge colour outside the wedge.
   - **Wedge-only colours:** look 4's lit colours (each echo code from its own percent, at every wedge level 1-120)
     plus the wedge greens `(0, lvl, 0)`, lvl 1-120.
   - **Minus:** the look's weather colours, the marker, label and ring colours, the beam and head colours, and black.
   - They are read from the source: `WxSweep.h`'s `kPeak` and `LitPercent`, and `WxS2.h`'s rule, with their shapes
     asserted.
7. **Printed per frame:** θ, the head's distance from the centre, the beam hits, the masked share, and the masked
   markers.
8. **The `--off` arm is unchanged, with no mask.** With the layer off the wedge is today's opaque green, and R5 counts
   black ring neighbours. A wrongly drawn black outline shows against the wedge's green as it does against black, so
   the wedge hides nothing from R5 there.

| | check | predicted |
|---|---|---|
| **M1** | the masked share, for every beam angle, from the mask's own definition (computed over 360 angles before any code) | **18.58-18.69 %** of the 45,223 disc pixels. **Per capture frame: 18.4-18.9 %** |
| **M2** | selftest: a synthetic look-A frame with the look-4 wedge, its beam and its head drawn as the device draws them | the mask is found; the share is within M1's band; (1) and (2) PASS, exercised outside the mask |
| **M3** | **sabotage S-m1** (ruled): one ring pixel outside the mask set to a wedge-only colour | **(1) FAIL** |
| **M4** | **sabotage S-m2** (ruled): the same frame with its head erased | **UNTRUSTWORTHY** |
| **M5** | the same frame with two heads; with its head at 80 px; with its beam line drawn 0.3 rad from its head | **UNTRUSTWORTHY**, each |
| **M6** | the control: a wedge-coloured missing ring pixel **inside** the mask | not graded: (1) PASS, with the ring pixels there counted as masked |
| **M7** | the 18 existing selftest cases, their layer-on frames now drawn with a beam and head placed away from each case's subject | **every verdict unchanged** |
| **M8** | `wx-fb-check.py --selftest` as a whole, and CI | SELFTEST PASSED, CI 0 failures |

**Outside the set:** stop and report.

### Results for the wedge mask (local, before any capture)

| | read | verdict |
|---|---|---|
| **M1** | computed before the code over 360 beam angles: 18.58-18.69 % of 45,223 disc pixels | (the band for the captures: 18.4-18.9 %) |
| **M2** | the synthetic look-A frame with look 4's wedge, beam and head: the beam at +3.142 rad, the head 118.0 px out, beam hits 101/101, **masked share 18.62 %**; (1) and (2) PASS | **as predicted** |
| **M3** | S-m1, a wedge-only colour on a ring pixel outside the mask: **(1) FAIL**, "ring exceptions 1 (a wedge colour outside the wedge 1)" | **as predicted** |
| **M4** | S-m2, the head erased: **UNTRUSTWORTHY**, "the beam's head: 0 blobs, not exactly one" | **as predicted** |
| **M5** | two heads: UNTRUSTWORTHY ("2 blobs"). The head 80 px out: UNTRUSTWORTHY ("80.3 px from the centre"). The beam 0.3 rad off: UNTRUSTWORTHY ("0/101 samples") | **as predicted** |
| **M6** | the control, the same pixel inside the mask: not graded, (1) PASS, 231 ring pixels masked | **as predicted** |
| **M7** | the 18 existing cases, now with the wedge drawn (the beam west, the subjects east): every verdict unchanged | **as predicted** |
| **M8 (local half)** | WX FB CHECK SELFTEST PASSED: 25 cases | **as predicted** |

- **Read from the source:** the wedge-only sets are 172 colours (look A) and 218 (look B). The head and beam colours
  are not marker colours, so neither can be read as a plane.
- **The captures wait for rain close enough for R3 to grade,** and Daniel gets the hands-off window in Pacific time
  before the start.

**CI, for WD7's TL6 and the mask's M8:**
- **On `29ea144`,** which carries WD7's code and the mask: 36 check runs, **33 success, 3 skipped** (the release-only
  `promote`, `version` and `ship-alert`), **0 failed**. `host-tests` succeeded.
- **Both rows are as predicted.**
- The runs on `fb2e787` and `787627e` were cancelled when later record pushes moved the branch, so they are not
  results.

### Stopped before the captures again (2026-10-28, 19:18Z): the bench page cannot select look B

**The trigger came:** `rain_wait` saw echo within 50 km of Bend at 19:16:37Z (15 cells; 165 within 100 km).

**Before any setting was changed, the start-state read of E2:08's page found the defect.** The "Weather look (bench)"
select is served as:

    <select name="wx-look"><option value="A" selected>A: 40 </option></select>

- **The source** (`src/ConfigurationWebServer.cpp:3224-3226`, from `b56d883`, WD5 part 2) writes
  `>A: 40 % + outline</option><option value="B" … >B: 25 %</option>`.
- **What happens to it:** the page's `%PLACEHOLDER%` template processing takes everything between the two literal `%`
  signs as one unknown placeholder and serves it as nothing. So the rest of option A's label and **all of option B are
  gone**.
- **These are the only two lines in the page source with a literal `%`.** The select is bench-only (`WX_LOOK_AB`), so
  the shipping page is not affected.
- **So since `b56d883` the bench page has never offered look B on the glass.**
- **For the captures:** the protocol's arm 2 (layer on, look B, set "only through the config page") cannot be set.

**Nothing was captured, and no setting changed.** The trace and the session were never started. E2:08 is unchanged:
`wxlook` at `fb2e787`, the layer on, look A, sweep look 4.

## Rulings on the bench look select, 2026-10-28 (reviewer chat, pasted by Daniel), and its fix, frozen before the code

**The rulings:**
1. **Option 1.**
   - Fix the two labels without a literal `%` ("A: 40 percent + outline", "B: 25 percent").
   - Add the config-form CI check: it refuses a literal `%` outside a `%PLACEHOLDER%` in any page template, and its
     sabotage puts one `%` back and must turn red.
   - Predictions first: the served bench page offers A and B with their full labels; the shipping image's loaded bytes
     are unchanged; CI green.
   - Then reflash `wxlook` on E2:08 with the fix. **The captures run on that fixed build**, not on "the build on E2:08
     now", and that ruling is amended accordingly.
2. **The next good rain:**
   - First the captures, all three arms in the protocol's order, under a hands-off window given to Daniel in Pacific
     time.
   - Then, if the rain holds, **Daniel's R2 look at layer looks A and B.** He changes "Weather look (bench)" and
     nothing else. If the rain does not hold, his look waits for the next one.
   - Until he picks, the shipping image keeps drawing look A, as R2 says.
3. **Recorded as found:** the bench select has been broken since `b56d883`, and **R2's comparison has never been
   possible on the glass.**

**What the check reads.** Every `CONFIG_HTML` raw literal, and every string literal inside a template processor (the
`(const String& var)` lambdas, nine of them, which return HTML such as the look select).
- **Measured before the fix:** the nine static pages hold 0 literal `%`. The processors hold exactly two, the broken
  labels at `:3225-3226`. No processor uses a printf format.
- **The rule:** a `%` that is not part of a `%[A-Z0-9_]+%` placeholder is refused, `%%` included.

| | check | predicted |
|---|---|---|
| **L1** | the new check on the source **before** the fix (the control that it sees this bug) | **exactly 2 violations**, the two labels, and a nonzero exit |
| **L2** | the same check after the fix | 0 violations; the config-form job passes |
| **L3** | its selftest. **Sabotage:** one `%` put back into a fixed label. Plus a static page with a CSS `100%`, a processor returning `50 %`, and a `%%`; allowed: a `%NAME%` placeholder | each refused case detected, the placeholder allowed; the selftest passes |
| **L4** | the served bench page on E2:08 after the reflash | `wx-look` offers **A ("A: 40 percent + outline") and B ("B: 25 percent")**, both labels whole |
| **L5** | the shipping image, `blipscope-s3-128`'s `firmware.bin` before and after (the change is under `WX_LOOK_AB`) | **byte-identical, or different only in the documented regions** (app ELF sha, image sha, checksum, WiFiManager's timestamps). Anything else: stop |
| **L6** | the ELFs | `wxlook`: "A: 40 percent + outline" 1 and "A: 40 % + outline" 0. Shipping: both 0. The control, "Weather radar (beta)": 1 in both |
| **L7** | CI | 0 failures |

**Outside the set:** stop and report.

### Results for the look-select fix (local; CI follows)

| | read | verdict |
|---|---|---|
| **L1** | the new rule on the source before the fix: **exactly 2 violations**, the two labels in the processor at `:3184`; exit 1 | **as predicted** |
| **L2** | after the fix: "no literal '%' outside a %PLACEHOLDER%", and all 9 pages hold; exit 0 | **as predicted** |
| **L3** | selftest: S-pct (one `%` put back into a fixed label), a CSS `100%`, a processor's `50 %` and a `%%` are each detected; the fixed label and a `%NAME%` placeholder are allowed; self-test PASSED | **as predicted** |
| **L4** | E2:08 after the app-only reflash: `wx-look` offers **("A", "A: 40 percent + outline")** and **("B", "B: 25 percent")**. The layer is still on, and the sweep still look 4 | **as predicted** |
| **L5** | the shipping `firmware.bin`, before and after: **65 bytes differ**, 32 in `app_elf_sha256`, 32 in the image SHA-256 and 1 checksum byte. **0 unplaced**, so every loaded byte is identical | **as predicted** (the named second outcome) |
| **L6** | `wxlook`: "A: 40 percent + outline" 1, "A: 40 % + outline" 0, "B: 25 percent" 1. Shipping: 0, 0, 0. "Weather radar (beta)": 1 in both | **as predicted** |
| **L7** | CI on `cfc3576`: 36 check runs, **33 success, 3 skipped** (the release-only `promote`, `version` and `ship-alert`), **0 failed**. `config-form` (which runs the new rule and its selftest) and `host-tests` succeeded | **as predicted** |

## WD8, 2026-10-29: the Weather section and its legend (ruled 2026-10-28). Frozen before its code

**The rulings are recorded above** (rulings 3 and 4 of 2026-10-28). Since 2026-10-29 the work no longer waits for rain
(Daniel: "let's try to keep moving when possible").

**The design:**
- **The section.** On the radar page's Display tab, the weather switch leaves the checkbox grid. A new fieldset follows
  the Display fieldset, `<legend>Weather</legend>`, holding:
  - "Weather radar (beta)";
  - on the bench image only, "Weather look (bench)" and "Sweep over weather (bench)";
  - under the switch, the legend.

  It is served for `%WXSECTION%` by the template processor, **in cloud builds only**: a build without the feed shows no
  Weather section. **Layout only:** no field name, value, default or saved key changes.
- **The legend.** Weatherscope's labels are reused (`WxLegend.h`), without the snow row:

  | row | codes |
  |---|---|
  | Light rain | 1-4 |
  | Moderate | 5-7 |
  | Heavy | 8-10 |
  | Hail possible | 11-13 (13 is the 75+ white) |
  | No radar coverage | 14 |
  | No data | 15 |

  - **Each swatch** is a 12 × 12 inline SVG.
  - **An echo code's fill** is `rgb(r,g,b)` = `wxs2::Echo(code, look)`, computed at serve time.
  - **14 and 15** are drawn as their dithers: black, with the lit colour (`kNoCoverage`, `kMissingHatch`) on the device's
    pattern (14 where (x + y) is even; 15 where x and y are both even).
  - **The look in use:** A on the shipping image; on the bench image, the stored `wx-look`.
  - **The builder:** a pure C++11 header, `include/WxLegendHtml.h`, so the host can test exactly what is served. Its
    HTML holds no literal `%`, which the config-form check now enforces.

| | check | predicted |
|---|---|---|
| **WD8a** | host, `test_wx_legend_html.cpp`, both looks | **15 swatches** in the six rows above, with exactly those labels and no snow. Every echo swatch's fill equals `Echo(code, look)` (**0 mismatches**). The two dithers carry their lit colour on their own pattern. **No literal `%`** in the HTML |
| **WD8b** | **sabotage S-leg** (ruled): one swatch typed in by hand, one level off (code 5 at 41 % instead of 40 %) | the host row turns **red**, and `check-wx-legend.py` on a served page with that swatch altered turns **red** |
| **WD8c** | `scripts/check-wx-legend.py --url`, reading E2:08's **served** page, in look A and then look B (set through the page) | every swatch equals wxs2's value for its code in that look, computed from the source: **0 mismatches**, each look. Its selftest passes |
| **WD8d** | **the field set** (`scripts/compare-form-fields.py`): E2:08's served bench page before the WD8 build and after it. Each control is compared by name, type, value, checked state, selected option and option values | **identical**. **Sabotage S-ws** (ruled): the after page with one field in the new section renamed (`wx-sweep` → `wx-swep`) turns the comparison **red** |
| **WD8e** | **the round trip** on E2:08: read NVS (`0x9000`, 0x15000), GET the page, POST every field back unchanged, read NVS again | in the `config` namespace, **the same set of keys, and every value byte-identical**. They are compared in memory: no value or hash is printed, and both dumps are deleted at once |
| **WD8f** | `cfg_post.py --select wx-look B`, then `A` | each **verified**, only its one field changed |
| **WD8g** | the builds, the suites and CI | both builds succeed. MinGW: ALL PASS; WSL: only the known board-block gap. The config-form check (single form, vocabulary, no literal `%`) is green. CI: 0 failures |

**On the board,** each run gets a hands-off window, announced to Daniel in Pacific time. Between runs E2:08 is a working
Blipscope, back on `wxlook` with the layer on, look A and sweep look 4.

**Outside the set:** stop and report.

### G7‴, the board (2026-10-29, 03:10-03:30Z): AS PREDICTED

- **The run:** on `wxlook` at `cfc3576` (the look-select fix), one trace held. The window was announced to Daniel as
  8:05-8:40 PM PDT.
  - **B‴:** opened at 03:10:16Z by a verified POST of `wx-layer off`.
  - **A‴:** opened at 03:20:17Z by `wx-layer on`.
  - Each POST was verified with only its own field changed. The layer ended on, as it began.
- **The trace's close** was recovered with `read_mac`, and E2:08's page answered afterwards.

| | read | predicted | verdict |
|---|---|---|---|
| B‴ | **9 whole minutes, each 12 polls** (total 108) | every whole minute 11-13 | **as predicted** |
| A‴ | **9 whole minutes, each 12 polls** (total 108) | every whole minute 11-13 | **as predicted** |
| A‴/B‴ | **1.000** | 0.9-1.1 | **as predicted** |
| touch | no `[touch]` line in either window | a touch voids the run | — |

**So the cadence row is settled:** with the layer on and off, the board polls `/blips` at the same 12 a minute.

### Results for WD8 (local, before the board and CI)

| | read | verdict |
|---|---|---|
| **WD8a** | `test_wx_legend_html.cpp`, both looks: [L1] six rows, Weatherscope's labels without snow; [L2] 13 echo swatches, 0 not wxs2's colour (with the hand anchor: look A code 1 = `rgb(0,83,74)`); [L3] the two dithers, 0 cells off the device's pattern; [L4] no literal `%`, 15 swatches | **as predicted** |
| **WD8b (host)** | S-leg planted into a copy of the header (code 5 typed in as `rgb(105,105,0)`, its colour at 41 %): red rows **[L2] only**. The real header was unchanged (`1b81e94ab42c`) | **as predicted** |
| **WD8b (served-page check)** | `check-wx-legend.py --selftest`: S-leg detected, as are a wrong dither cell, a missing swatch, a snow row, and a legend drawn in A on a page selecting B; looks A and B as drawn are allowed | **as predicted** |
| **cross-check** | `check-wx-legend.py`'s grade run on the **C++ builder's actual output** (`legend_dump`). Its colours come from its own reading of the source, so this tests two independent implementations against each other: look A 15 swatches, 0 off; look B 15, 0 off | (not a frozen row; both agree) |
| **WD8d (selftest)** | `compare-form-fields.py --selftest`: the same fields moved into a new section are allowed; S-ws (a renamed field), a flipped default, a removed option, a changed value and a field moved outside the form are each detected | (the instrument; the board read follows) |
| **WD8g (local half)** | both builds succeed; `check-config-form.py`: all 9 pages hold, no literal `%`. MinGW: **ALL HOST TESTS PASSED**. WSL `g++ (Ubuntu 13.3.0-6ubuntu2~24.04.1) 13.3.0`: only the board block's known gap | **as predicted** |

## Rulings, 2026-10-29 (reviewer chat, pasted by Daniel; written earlier in the day, delivered late), with their source

**1. B1: (c).**
- **B1′, for v19:** with weather on, frame p95 stays under the firmware's own budget gate, the model plus 10 ms. That
  gate is `FRAME_P95_MARGIN_MS` in `AircraftManager.cpp`; a breach prints `[health] BUDGET BROKEN`.
- **The miss stays on record:** the frozen ≤ 3 ms and the table at `10b60c8`. **Its cause:** the premise that a
  full-screen copy costs what the fill it replaces costs was wrong. "+12.7 ms" is corrected as stated (G7's off
  window was zoomed to 25 mi by a touch).
- **Step C is approved,** on `db8f693`'s plan: the bench-only timers on the clear-or-push call and on the sweep's three
  parts, plus the one-off `memcpy`/`memset` timing at boot. It runs at the first free window after WD8, announced to
  Daniel in Pacific time.
- **Then the fix,** with its predictions frozen from step C's numbers, aimed at v19: one `memcpy` for the layer, and the
  blend over each row's span only.
- **When the fix is on the glass,** Daniel compares weather on and off by eye. His look is the last check on smoothness.

**2. W5″: accepted as proposed on `db8f693`** (its text is copied below). It runs when the board is free, after step
C, with its window announced.

**3.** G7‴ passed as predicted and is recorded. WD8 is graded when its board run and CI report. The real-rain captures
stand: whenever echo comes within 50 km, a hands-off window is announced first.

**4. The replay route:** written up with predictions. It must cover:
- **privacy:** the proxy may hold the request's location in memory only, if it needs it to re-centre; it never logs,
  prints or stores coordinates or query strings; it stores nothing per device;
- **production unchanged,** with every route except `/wx/cref` forwarded untouched;
- **the re-stamped crop** exists only on the bench PC, and is labelled as a replay wherever it is recorded;
- **the override:** how `cloud-url` is set and undone; what E2:08 does if the PC sleeps or the proxy stops mid-run
  (Daniel needs it working as a Blipscope); a check at the end that it is back on production;
- **a sabotage:** the same crop with its real (old) stamp must be refused by the age limit, which shows the replay is
  what makes the rain appear.

### Step C, frozen as ruled (`db8f693`'s plan, its meanings unchanged), before its code

**The code, bench flag only (`WX_LOOK_AB`).** Every timer uses W4′'s method: the last 128 calls, avg and p95.
- **The clear-or-push call:** `fillScreen` with the layer off, `DrawWeatherUnder`'s push with it on. Printed every 30 s
  as `[health] clear=<avg>/<p95>us n=<k> push=<p>`, where p counts the pushes.
- **The sweep's three parts** on the blend path: `Rasterise`, `Blend` and the beam. Printed as
  `[health] sweepparts=<r>/<b>/<beam>us`, each an average over the same 128 calls.
- **Once at boot:** 115,200 B copied PSRAM to PSRAM (`memcpy`) and filled (`memset`), each the median of 10, printed
  as `[bench] memcpy=<us> memset=<us>`.

**The run, on E2:08.** Two 10 min windows, each opened by a verified POST: layer off, then layer on with look 4. It
ends with the layer on. A `[touch]` line voids the run.

**What each result will mean (`db8f693`, as frozen):**
- **The instrument check:** rasterise + blend + beam lies within 0.3 ms of W4′'s whole-sweep timer (the `sweep=` line,
  still printed). If not, the split is broken: stop.
- **push − fill** (the layer-on window's clear average minus the layer-off window's): 5-9.5 ms. Outside it, the
  subtraction was wrong: stop and report.
- **`memcpy` − `memset`:**
  - ≤ 1.0 ms: a straight copy can make the layer nearly free;
  - 1-3 ms: it helps, and the sweep has to be cut too;
  - > 3 ms: no full-screen copy per frame gets near the old 3 ms. That bar is retired; B1′ is the bar now.
- **The blend's share of the sweep, and bytes scanned per wedge pixel:** these show whether span-only blending attacks
  the real cost.
- **B1′, an observation here:** the `BUDGET BROKEN` lines in the layer-on window are reported. They are graded on the
  fix's run.

**Then** the fix's predictions are frozen from these numbers, before its code.

### W5″, accepted as proposed (the text of `db8f693`, verbatim)

**W5″, the instrument: alternations, graded at matched contact count.**
- **Why n:** the firmware's own fit has frame p95 rising 0.802 ms per contact (R² 0.985, 5,392 samples), and n is
  what drifted under W5 and W5′. Matching on it removes the drift, and alternating spreads what is left across the
  hour.
- **The arms:** O1, N1, O2, N2, O3, by day, with the sun up throughout.
  - O is main `962ccb7`'s shipping env; N is #445's shipping env at its head.
  - Each is flashed app-only, waits ≥ 12 min untouched, then runs a 10 min window.
  - It takes about 2 h. Daniel gets the window in Pacific time beforehand.
- **The statistic:**
  - pool each image's `[health]` lines by n;
  - keep the n bins with ≥ 3 lines from each image;
  - take the median over those bins of (median p95 N − median p95 O).
- **The control:** the same statistic for (O1 + O3) against O2, **within ±1 ms**.
- **The floor:** ≥ 4 shared bins for both the grade and the control. Fewer, or a failed control, reads
  **"instrument"**.
- **Predicted:** the statistic within **±1 ms**. Per-arm medians, resid and n are printed beside it.
- **The fallback** if it reads "instrument": one recorded traffic load replayed to every arm in local mode. It is
  stronger, but it changes the source path and needs new tooling, so it is not first.

(The line above was cut off in this copy until `3f7a026`; it is restored from `db8f693`.)

## The replay route, for a ruling (2026-10-29): captures from a recorded rain crop, so rain stops gating v19

**What it is.** E2:08's existing runtime override, the config page's `cloud-url` field (blank means the built-in
production URL; read at `AircraftManager.cpp:1298`), is pointed at a small proxy on the bench PC for one session.
- **`/api/v1/blipscope/wx/cref`:** the proxy answers with a **recorded real rain crop**, re-centred on the request and
  re-stamped as fresh.
- **Every other route:** forwarded **untouched** to `https://scopes.valarsystems.com`, so the radar keeps working.
- **Production is not changed or deployed.**

**The crop** (changed as ruled on 2026-10-29, change 1: it is **not** recorded from production).
- **Why not production:** `/wx/cref` sits behind `authenticate()` (`proxy/src/index.ts`). A recording would need a
  device key, and no request may carry E2:08's key except E2:08's own, forwarded unchanged.
- **Made from the public archive instead, the way #496 made the Bend crops.** The tool is
  `tools/wx-replay/make_replay_crop.mts` (committed; it runs under Node's own type stripping).
  - **The encoder:** it loads main's own decode and crop path from the checkout, never copied or changed:
    `proxy/src/wx/mrms.ts` (`decodeMrms`, `codeOf`) and `proxy/src/wx/crop.ts` (`quantise`, `cropCellBox`,
    `encodeBox`).
  - **The commit check:** it refuses unless `proxy/src/wx/` equals origin/main's and the commit that last touched it is
    on origin/main. Today that commit is `d1ced73`, the encoder #496 used.
- **The input:** one of #496's 15 SeamlessHSR frames (2024-06-02, 19:10-20:06Z).
  - It is fetched from the public NOAA MRMS archive (`noaa-mrms-pds`) by its key in #496's committed
    `test/fixtures/wx/bend-loop/MANIFEST.json`.
  - It is refused unless it hashes to that manifest's `gribSha256`.
- **The point:** Bend, the site feed's public point at 2 dp, read from the header of the committed
  `test/fixtures/wx/basemap/bend.bmpk`, as #496 did.
  - It is at Bend's latitude, so the re-centring stretch stays small.
  - It is **named only.** The tool prints no coordinate, and the sidecar holds none. The point exists only inside the
    crop's header, as every WXC1 crop stores its north-west cell.
- **The range:** `r` = 161 km, E2:08's request at 100 mi.
- **Which frame, a rule fixed before any frame is decoded:** of the 15, the one with the most echo cells (codes 1-13)
  within 50 km of the point, ties going to the earliest. If even that frame has no echo within 50 km, stop: a crop
  with no rain near its centre cannot give R3 weather on the rings.
- **Re-centring and re-stamping:** WXC1 has no checksum (`include/WxCrop.h`: frame time at byte 8, the north-west cell's
  centre at 12/16). So both rewrite 12 header bytes, and the rain body is not touched.
  - **Re-centring** moves the north-west centre so the crop's own centre (from its header's rows, columns and cell
    size) sits on the request's quantised point. Its cells keep their microdegree size, so the shape stretches
    east-west by the cosine ratio of the two latitudes; that is stated.
  - **Re-stamping** sets the frame time to the current minute.
- **Labelled as a replay wherever it exists, and it exists only on the bench PC:**
  - the files are `REPLAY-<utc>-cref.wxc1`, with a sidecar `REPLAY-<utc>.json`. The sidecar holds:
    - `"replay": true`;
    - the source (the public NOAA MRMS archive, SeamlessHSR, the frame's key) and its date;
    - the encoder commit;
    - the GRIB's sha256 and the crop's sha256;
    - the echo counts;
    - the point's name;
  - the proxy's ETag reads `"replay-<epoch>"`;
  - every record of the captures says REPLAY;
  - the tool is committed; nothing it makes is committed or uploaded.

**The proxy** (`tools/wx-replay/proxy.py`, committed, Python standard library only).
- **Privacy:**
  - It holds a request's `lat`/`lon` **in memory, for that one request**, only to re-centre.
  - It **never logs, prints or stores** coordinates, query strings, headers or bodies; its log line is the route, the
    status and the byte count.
  - It **stores nothing per device.**
  - **Forwarded requests carry the device's own headers through unchanged,** including its credential. The proxy
    passes them on and never writes them anywhere.
- **Stated plainly:** the device-to-proxy leg is **plain HTTP on the bench LAN**. While the override is set, E2:08's
  credential header crosses the LAN in the clear, because the proxy cannot offer TLS that the device would trust. It is
  E2:08's bench credential, for a session of about 45 min.
- **Daniel's decision** (reviewer chat, 2026-10-29): **"Allow at home"**, with five safeguards. Each is a row below
  (RS1-RS5):
  1. the proxy runs only inside an announced hands-off window, and is stopped at its end;
  2. it answers only E2:08 on the bench LAN and refuses everything else, and E2:08's LAN IP stays redacted in docs and
     output;
  3. it never logs, prints or stores `X-Blip-Key`, any other header, query strings or coordinates, and its own log is a
     fixed set of fields;
  4. it forwards to production over HTTPS with the request unchanged apart from the base URL;
  5. after each run the `cloud-url` override is cleared, and a check shows E2:08 back on the production HTTPS base, with
     no key in any output.

  **If the key is ever printed or written anywhere: stop and report. Revoking it is then Daniel's decision.**
- **The proxy's log, its only fields:** the time (UTC, to the second); the route, one of a fixed list (`wx/cref`,
  `blips`, `enrich`, `config`, `airports`, `photo`, `other`); `replay` or `forwarded`; the status code; the response's
  byte count. Nothing else: no address, no header, no query, no body.
- **Who it answers:** only E2:08's bench-LAN address, read from the local file the bench tools already use and never
  printed. Any other client gets a refusal (403) and an `other`/`refused` log line, with no address in it. It listens on
  the bench PC's LAN address only.
- **What changes on the way through:** forwarding replaces the base URL alone, and so the `Host` that names it.
  Method, path, query, headers and body pass to `https://scopes.valarsystems.com` byte for byte, and the response
  returns unchanged.
- **The forward adds no header** (changed as ruled, change 4).
  - **None added:** no `X-Forwarded-For`, `Via` or `Forwarded`. It sends through `http.client` with `skip_host` and
    `skip_accept_encoding`, so Python adds no header of its own either.
  - **Only hop-by-hop ones dropped:** `Connection`, `Keep-Alive`, `Proxy-Authenticate`, `Proxy-Authorization`, `TE`,
    `Trailer`, `Transfer-Encoding`, `Upgrade`, and any header that `Connection` names.
  - **The response, the same way:** production's status, headers and body go back to E2:08, re-framed for its own hop
    only, with no `Server` or `Date` of the proxy's.
  - **A request with a chunked body** is not forwarded (501), because forwarding it would need a framing header the
    device did not send. None is expected: the device's HTTPClient sends `Content-Length`.
  - **RS4's server-side read covers it.** In addition, the proxy's selftest forwards a request carrying a fake key to a
    local echo server. The header names that arrive must equal those sent, less the hop-by-hop ones; it prints the
    names only.
- **The PC stays awake:** while the proxy runs it asks Windows not to sleep (`SetThreadExecutionState`, released when
  it exits). No setting is changed.
- **The firewall, read and not changed (2026-10-29):** the bench PC's network is Private, and an existing inbound
  Allow rule for its Python 3.14 (`python` on the PATH) covers Private. So the proxy runs under that interpreter and
  needs no new rule. Which client it answers is the proxy's own allow-list (RS2), not the firewall's.

**Setting and undoing the override** (through the config page, as `cfg_post.py` does, one field verified):
1. Set `cloud-url` = `http://<bench PC's LAN address>:<port>`. The save runs `Initialise()`, which reads the new base.
2. Run the session.
3. Set `cloud-url` back to blank. This is in the driver's `finally`, so an error or a stop still restores production.

**If the PC sleeps or the proxy stops mid-run,** E2:08 cannot reach any cloud route.
- It keeps its last aircraft and shows `DATA STALE` until the override is undone. **For that time it is not a working
  Blipscope.**
- The guards are the keep-awake request, the driver's `finally`, and a session of about 45 min.
- **Daniel's manual undo,** if the PC is gone: E2:08's config page, clear "Cloud URL", Save. Rebooting does not undo it,
  because the override lives in NVS.
- **Told at the start of each replay window** (as ruled, change 5). The announcement to Daniel, in Pacific time,
  carries this sentence: *"If the PC sleeps or the proxy stops, E2:08 shows DATA STALE until Cloud URL is cleared on
  its page."*
- (A bench-only firmware fallback to the default URL after repeated failures would make it automatic. That is a
  firmware change, and it is not proposed here.)

**The end check, all three:**
- E2:08's page shows `cloud-url` blank;
- the proxy's port is closed;
- production records E2:08's `/blips` again within 5 min. This is read server-side as `e208_routes.py` does, with a
  control window that is known to hold its traffic.

**The sabotage, S-old (ruled).** First, the same crop with its **real, old** frame time.
- **S-old's crop is RP2's crop with only the frame time different** (as ruled, change 2). Both are re-centred the same
  way, so the two differ in bytes 8-11 alone.
- **Its age:** its real stamp is the archive frame's own time, about two years past the 600 s limit. Its age at the run
  (the board's clock minus the frame time) is recorded in seconds and in days.
- **The order matters,** because a held crop is replaced only by a newer one (`OnQuery`/`OnResponse`: never
  backwards). With production's current crop held, an old crop would be kept out by that rule, not by the age limit.
- **So S-old runs right after a reboot**, with the override set, when nothing is held.

| | check | predicted |
|---|---|---|
| **RC1** | the crop's making (change 1) | the tool refuses unless `proxy/src/wx/` equals origin/main's and its commit is on origin/main; the GRIB hashes to #496's committed `gribSha256`; the chosen frame has echo within 50 km. A scan of the tool's output and the sidecar finds no coordinate-shaped number. The device's own parser (`wxcrop::Validate`, compiled on the host) accepts the crop, the re-stamped crop and S-old's. Each differs from the source only in bytes 8-19 (S-old's only in 12-19), and S-old's differs from the re-stamped one only in bytes 8-11 |
| **RP1** | S-old: the crop with its real (old) stamp, the first crop after the reboot | the `[wx]` line accepts it as the held crop (an outcome other than `Kept`, with `frame=` its old time), and then **the age limit refuses to show it**. **No `layer rebuilt` line, and 0 weather-colour pixels** in the `/diag/fb` frames over 2 min. **Its age is recorded** (change 2). This was read against the code before the run: with nothing held, `OnResponse` replaces (`WxPolicy.h:127` guards only a held crop), `WhatToShow` returns `Nothing` past 600 s (`:141`), and the rebuild runs only on `Show::Crop` (`AircraftManager.cpp:3348`) |
| **RP2** | then the re-stamped crop | a newer frame replaces it, **`layer rebuilt` appears**, and the `/diag/fb` frames hold weather colours. So the replay is what makes the rain appear |
| **RP3** | every other route during the run | forwarded untouched. The radar keeps updating (`[perf] polls=` 11-13 a minute in the active cadence), and production records E2:08's `/blips` throughout |
| **RP4** | privacy | the proxy's log holds routes, statuses and byte counts only. A scan of the log and of the bench files after the run finds **no** `lat=`, `lon=`, coordinate-shaped number or header value |
| **RP5** | the end check | all three as above |
| **RP6** | the captures | the frozen protocol's three arms on the replay (the mask, R3-R5, Finished-only, a hands-off window), each record labelled REPLAY |
| **RS1** | the proxy's lifetime | it starts after the hands-off window opens and is stopped before the window closes. Its port is closed at the end: a connection attempt is refused |
| **RS2** | only E2:08 | a request from any other bench-LAN client (one test request from the bench PC itself) gets **403** and an `other`/`refused` line. E2:08's address appears in **no** doc, in the proxy's log, in the driver's outputs or in any replay file. **The trace is the exception, and it was before this route existed:** the board prints its own address when it joins Wi-Fi (`src/main.cpp:479`), and the last six traces all hold it. So the trace is scanned for the key and the id (RS3) but is not graded on the address. It stays in the gitignored `bench-logs/` and is never quoted. (`3f7a026`'s wording, "no doc, log or output", was wrong about the trace; this was found reading the code before any run) |
| **RS3** | the fixed log, and the key scan (change 3) | every line of the proxy's log has exactly the listed fields. **The scan:** <br>- **where its key comes from:** only the proxy's own memory, as seen in E2:08's requests: the `X-Blip-Key` value, and E2:08's id from `X-Blip-Device` the same way. Nothing reads a key file. <br>- **when and where it runs:** inside the proxy, after the driver's outputs are closed and before the proxy exits. <br>- **what it covers:** the proxy's log, the driver's log, the harness's copy of the driver's output, the trace and every replay file (crops, sidecars, capture records and frames). <br>- **what it prints:** only booleans: key seen, key found, id found, address found (the address outside the trace, per RS2). It also finds no `lat=`, `lon=` or header name in the log. <br>- **predicted:** key seen **yes**; key found **no**, id found **no**, address found **no**. **If no key was seen, it reads "instrument", not "clean"** |
| **RS4** | the forward (change 4) | production answers the forwarded `/blips` with 200, recorded server-side for E2:08's id, as it is with no proxy. The forward adds no header and drops only hop-by-hop ones: RS4's server-side read covers it. The proxy's selftest (a fake key to a local echo server) shows the header names received equal those sent, less the hop-by-hop ones. 501s for chunked bodies: **0**. **No `smoke-prod.sh` run inside the window** (ruled 2026-10-29: its `/blips` would count as E2:08's here and in RS5) |
| **RS5** | back on production | the page's `cloud-url` is blank (the built-in `https://scopes.valarsystems.com`); the proxy logs no request after the clear; production records E2:08's `/blips` within 5 min. **Then RS3's scan runs, once, over every output of the run**, since a scan inside the proxy has to come after the clear and before the proxy exits. After it, the driver prints only fixed text: the port check and the scan's booleans |
| **RS6** | the announcement (change 5) | each replay window's announcement to Daniel, in Pacific time, carries: *"If the PC sleeps or the proxy stops, E2:08 shows DATA STALE until Cloud URL is cleared on its page."* |

**What the replay can and cannot show:**
- **It can:** the draw path on the glass (rings and outlines over a real rain pattern), on demand.
- **It cannot:** the live fetch from production. That is covered by G7, WD5's `/wx` rows and the server's own checks.
  Every real-rain day remains a stronger check of the same rows.

**Outside the set:** stop, undo the override, and report. **The key found in any output is outside the set by itself:**
stop and report; revoking it is Daniel's decision.

**The replay does not run before the reviewer has reviewed this write-up on GitHub.**

### The replay: approved with five changes (reviewer chat, 2026-10-29, pasted by Daniel), written in above

**The ruling:** the write-up at `3f7a026` is approved, with five changes, written in as rows before the run. No second
review is needed unless a reading falls outside the set. Then it runs where the queue has it, in an announced window.

| change | as ruled | written in as |
|---|---|---|
| 1 | the crop is not recorded from production (`/wx/cref` is behind `authenticate()`, and no request may carry E2:08's key but E2:08's own). It is encoded at `r` = 161 km around a public point near Bend's latitude, on a past rain day, from public MRMS archive data with the production encoder, the way #496 made the Bend crops: the encoder commit checked against origin/main, the inputs sha-checked. The sidecar records the source, the date, the encoder commit and the shas. The tool prints no coordinates; the point is named only | "The crop" above; **RC1** |
| 2 | S-old's crop is RP2's crop with only the frame time different, both re-centred the same way. Its real stamp is long past the 600 s limit: record its age | "The sabotage, S-old" above; **RP1**, **RC1** |
| 3 | RS3's scan gets the key only from the proxy's own memory, as seen in E2:08's requests. It runs inside the proxy after the driver's outputs are closed and before the proxy exits, and prints only booleans. If no key was seen, it reads "instrument", not "clean" | **RS3**, **RS5** |
| 4 | the forward adds no header (no `X-Forwarded-For`, `Via` or `Forwarded`) and drops only hop-by-hop ones. RS4's server-side read covers it | "The forward adds no header" above; **RS4** |
| 5 | at the start of each replay window, Daniel is told in Pacific time that if the PC sleeps or the proxy stops, E2:08 shows DATA STALE until Cloud URL is cleared on its page | "Told at the start of each replay window" above; **RS6** |

**Two choices made in writing these in, stated so they can be overruled:**
- **The point and the day are #496's own:** Bend's public point (`bend.bmpk`'s origin) and its 2024-06-02 storm. Its
  inputs then hash-check against a manifest already on main, so the sha check takes its answer from a record this
  work did not write.
- **RS2 is narrowed for the trace,** as stated in its row: the board's own serial log has always held its address.
- **The crop's product is #496's, not production's** (found 2026-10-29, after the crop was made). #496's frames are
  `SeamlessHSR_00.00`. Production's `/wx/cref` serves `MergedReflectivityQCComposite_00.50` (`proxy/src/wx/products.ts`).
  - **Their code mappings are identical:** `mrms.ts`'s `codeOf` with no missing value is `codeOfComposite`, so the crop
    holds the same code set the device draws.
  - **The rain pattern differs:** SeamlessHSR is a single hybrid scan, the composite the column's maximum.
  - **Why it stays:** #496's record is what makes the input sha-checkable against a manifest this work did not write.
    A composite frame of the same storm would hash-check only against a record this tool wrote at its first download.
  - Either is a real rain pattern for the draw path on the glass, which is all the replay claims (RP6). Overrule to use
    the composite if the product matters.

**Where it runs:** after the B1 fix and W5″, as the captures' route if no real rain has come by then.

**The crop tool's development runs (2026-10-29, 04:38-04:39Z, before RC1 was pushed). They do not grade RC1,** which
is graded in the replay session on the committed tool.
- **The first run's scan fired:** "a coordinate-shaped number: YES".
  - A count that printed no values found 18 tokens of 8-9 digits, **all date-shaped**: the archive files' `yyyymmdd`.
    It found 0 decimal-shaped numbers.
  - The scan was changed to count dates and set them aside. The point's own values are still checked in every form,
    microdegrees included.
- **The second run:**
  - the scan read clean, with 18 dates set aside;
  - the crop was **byte-identical** to the first run's (sha256 `58903e952374`);
  - the rule chose the 20:02Z frame, which has 157 echo cells within 50 km (the 15 frames range from 12 to 157);
  - the crop is 8,786 B, 296 × 405 cells, coarsen 1.
- **The device's parser** (`validate_crop`, g++ 13.3.0 in WSL Ubuntu 24.04) accepts it, and counts 34,359 echo cells.
  That is the encoder's own count of echo in the crop.
- **The cache:** a new, empty folder that the archive downloads went into. Every input hashed to #496's committed
  `gribSha256`.

**The proxy, local (2026-10-29): `tools/wx-replay/proxy.py --selftest` passes all 36 checks.** It runs against a
plain-HTTP stand-in for production on the bench PC itself, with a fake key and the example id. The checks:
- the header names that arrive upstream equal those sent, less the hop-by-hop ones and any field `Connection` names;
  `Host` is renamed; method, path and query are unchanged; a POST body arrives byte for byte;
- the response carries production's names, less the hop-by-hop ones, framed for the device's hop (`Content-Length`
  kept, or chunked re-chunked), with no `Server`, `Date` or `Via` of the proxy's;
- a chunked request body gets 501 and is not forwarded;
- another client gets 403 and an `other`/`refused` line, its headers unread;
- S-old differs from the crop only in bytes 12-19, the fresh crop from S-old only in 8-11, and the re-centred crop's
  centre lies on the request's quantised point within 1 µdeg; the ETag gives a 304; another range gets 503;
- every log line has the fixed fields, with no coordinate, query, header or address;
- the scan finds a planted key and a planted address, does not grade the address in the trace, prints only counts and
  booleans, and reads "instrument" when no key was seen.

**`tools/wx-replay/sabotage_proxy.py`:** each of 8 plants goes into a copy and turns the selftest red. The plants:
- S-xff, an added `X-Forwarded-For`;
- S-host, `Host` not renamed;
- S-conn, the fields `Connection` names kept;
- S-server, `Server`/`Date` added;
- S-logq, a query field logged with the guard removed;
- S-allow, every client answered;
- S-scan, the key never found;
- S-instr, "clean" with no key seen.

The unplanted copy passes, and the real file's sha256 is unchanged. **CI on `8743715`** (these tools): 36 check runs,
33 success, 3 release-only skips, 0 failed.

### How the session reads each row (fixed 2026-10-29, before any replay run)

These say **how** each row above is read. None of them changes a prediction. The session's driver and reader are
bench tools beside the others (`replay_run.py`, `replay_read.py`). The reader was written before any run, and was
smoke-tested on a fabricated session only.

**The order**, all inside one announced window of at least 75 min:
1. RC1;
2. the proxy starts (RS1);
3. the bench PC's own request (RS2);
4. `cloud-url` is set;
5. **the reboot** for RP1. It is `esptool read_mac`, the documented recovery, which resets the board into its app. It
   runs while the port is free, and the trace opens at once and is held for 52 min. After a reboot the first `[wx]`
   line has been seen about 18 s after the trace opened (step C's trace);
6. RP1, RP2, then RP6's three arms;
7. look A and the layer on are restored;
8. `cloud-url` is cleared, then 5 min pass;
9. production's server-side reads;
10. the trace closes, and the board is recovered by `read_mac`;
11. the driver's log closes; then the proxy's scan, `STOP`, and the port check.

**`cloud-url` is set and cleared** by `cfg_post.py --text-file` / `--clear`.
- The value is read from a scratch file, so it is never on a command line or in any output.
- Tried against a local stand-in page: set, cleared, only that field changed, the value never printed.
- The clear also runs in the driver's `finally`.
- **If the driver itself is killed,** the proxy sees its input end and stops, but `cloud-url` stays set. E2:08 then
  shows DATA STALE until it is cleared: by me, or by Daniel on its page (RS6's sentence).

| row | read as |
|---|---|
| **RC1** | the committed tool run afresh into the session folder: exit 0, its own scan clean. The variants are made by the proxy's own `Crop.variant` at a **fixed fake point in the open Atlantic** (never a real request), so no file holds a real position. The device's parser (`validate_crop`, WSL g++ 13.3) runs on the crop and both variants |
| **RP1 / RP2, "weather-colour pixels"** | in each `Finished: true` `/diag/fb` frame, the pixels whose colour is a weather colour of look A **and no colour anything else on the radar draws**. Planes, labels, rings, the wedge's greens, the beam, the head and black are excluded, all read from the source by `wx-fb-check.py`'s own reader. Look A has 15 weather colours, and 8 of them are unshared. On `wx-fb-check`'s synthetic frames this reads 2,781 with weather and 0 with the layer off. RP1: every finished frame 0 (none finished: BLIND). RP2: every finished frame above 0 |
| **RP1's `[wx]` line** | the first after the reboot: an outcome other than `kept`, and `frame=` equal to the crop's own. `layer rebuilt` lines from the reboot to `MODE fresh`: 0 |
| **RP1's age** | the trace line's time minus the crop's frame time, recorded with separators. Bare 8-digit numbers have a microdegree's shape, which RP4 scans for |
| **RP2's `[wx]` line** | the first `replaced` after `MODE fresh`, with `frame=` within 120 s of its line; at least one `layer rebuilt` after it |
| **RP3, "in the active cadence"** | the `[perf] polls=` lines from 60 s to 600 s after the reboot or after any verified config POST. Their median is 11-13; min and max are printed. Production's record: E2:08's `/blips` points over the override's span > 0 |
| **RP4** | RS3's scan as predicted, **and** the session's text records (`proxy.log`, `driver.log`/`.out`/`.err`, `index.json`, the crop tool's output, `end.txt`) hold no `lat=`/`lon=` and no coordinate-shaped number. Dates are set aside, as RC1's tool does |
| **RS5, "no request after the clear"** | no proxy log line later than the clear + 10 s, a margin for a request already in flight when the save lands. Production's `/blips` points in the 5 min after the clear > 0 |
| **RP6** | each arm's `Finished: true` frames through `wx-fb-check.py` (`--look A`, `--look B`, `--off`), each predicted PASS, under the frozen protocol's outside-the-set list: a BLIND, an UNTRUSTWORTHY frame with `Finished: true`, a touch-unavailable line, or a `touch-wd wedges=` count that moves within an arm |

### Results for WD8 on the board (2026-10-29, 03:56-03:59Z; window announced as 8:55-9:20 PM PDT)

The flash was `wxlook` at `c5a4293`, app-only, and it exited 0. The page then showed the Weather section and its
legend.

| | read | verdict |
|---|---|---|
| **WD8d** | `compare-form-fields`: **83 named controls, 0 differences** between E2:08's served page before (`cfc3576`) and after the WD8 build. **S-ws**, `wx-sweep` renamed in the new section of the after page: 2 differences ("only in the first page" / "only in the second page"), **red** | **as predicted** |
| **WD8c** | `check-wx-legend`'s grade on the served page: **look A, 6 rows, 15 swatches, 0 off**. After `wx-look B` was set through the page: **look B, 15 swatches, 0 off** | **as predicted** |
| **WD8f** | `cfg_post --select wx-look B`, then `A`: each **VERIFIED**, "only the asked field changed" | **as predicted** |
| **WD8e** | **the control**, NVS read twice across a plain reboot: `config` 82 keys → 82, none added, removed or changed. **The round trip**, a whole-form POST of all 56 fields exactly as read (200), then NVS read again: **82 → 82, none added, removed or changed**. Key names only were compared in memory; both dumps were deleted at once | **as predicted** |
| **end state** | the layer on, look A, sweep look 4 | — |

The control is not among the frozen rows. It was added so that a boot's own NVS writes could not be mistaken for the
round trip's, and it showed that a boot writes nothing to `config`.

**WD8g, CI:** on `c5a4293`, 36 check runs, **33 success, 3 skipped** (the release-only `promote`, `version` and
`ship-alert`), **0 failed**. `config-form` and `host-tests` (which runs `test_wx_legend_html`) succeeded. **As
predicted. WD8 is complete.**

**CI on `3f7a026`** (the replay's safeguards, docs only): 36 check runs, 33 success, 3 release-only skips, 0 failed.

### Step C, the board (2026-10-29, 04:14-04:41Z; window announced as 9:12-9:45 PM PDT). `push − fill` is OFF-PREDICTION: stopped for a ruling

**The run, as frozen.**
- **The image:** `wxlook` at `f5a8145` (the step C timers; the head was `3f7a026`, docs only since), flashed app-only
  at 04:14:20Z (exit 0).
- **The trace:** one trace held for the whole run (`trace-stepc-2026-10-28-2114.log`). It closed at 04:39:59Z;
  `read_mac` recovered the board, and its page answered at 04:40:39Z.
- **The windows:** after 2 min settling, B (a verified POST of `wx-layer` off) from 04:17:16Z, then A (`wx-layer` on,
  look A, sweep look 4) from 04:27:17Z, each 10 min. The layer ended on, as it began.
- **No `[touch]` line in the run**, so it is not void.
- **The reading:** `stepc_read.py` (sha256 `c351b035f977`), unchanged since it was written before the run, on the
  trace after two reads 5 s apart showed it static (51,483 B both times).

| frozen reading | read | its frozen meaning |
|---|---|---|
| **lines** | 19 lines in each window for each of `clear=`, `sweepparts=` and `sweep=`; push counts 0 in B and 128 of 128 in A; every A `sweep=` line blended all 128; 49 `[bench]` reprints | — |
| **the instrument** | rasterise 2.24 + blend 5.49 + beam 0.11 = **7.84 ms**, against `sweep=` **7.85 ms** | **holds** (within 0.3 ms) |
| **push − fill** | the push 6.82 ms (p95 6.91), the fill 3.01 ms (p95 3.12): **+3.82 ms** | **OUTSIDE 5-9.5: "the subtraction was wrong, stop and report"** |
| **`memcpy` − `memset`** | 5.15 − 3.30 = **1.86 ms** (115,200 B PSRAM to PSRAM, median of 49 reprints of the boot measurement) | **1-3 ms: "it helps, and the sweep has to be cut too"** |
| **the blend's share** | **70 percent** of the sweep (rasterise 29, beam 1) | span-only blending attacks the main part |
| **B1′, observed** | **0** `BUDGET BROKEN` lines in the A window | graded on the fix's run |

**So the stop is the frozen one.**
- The subtraction in "The weather's frame cost against B1" put the layer at about 6.5-8 ms. Measured directly it is
  **3.82 ms**: the subtraction overstated it by about 2.7-4.2 ms.
- **The B1 fix's predictions are not frozen,** and no fix is written, until this is ruled.

**Observations from the same run, NOT among the frozen readings** (computed after the frozen reading, from the same
lines by the same "wholly inside the window" rule, and offered for the ruling only).

| | B (off) | A (on) | A − B |
|---|---|---|---|
| frame p95, median of the `[health]` lines | 43.4 ms | 55.6 ms | **+12.2 ms** |
| frame average | 42.7 ms | 54.7 ms | **+12.0 ms** |
| contacts n, median (range) | 16 (14-18) | 16 (15-17) | 0 |
| `ap=` | 60 | 60 | — |
| `sweep=` (the opaque wedge in B, the blend path in A) | 1.99 ms | 7.85 ms | **+5.86 ms** |
| `clear=` (the fill in B, the push in A) | 3.01 ms | 6.82 ms | **+3.82 ms** |
| **the rest of the frame** (average − clear − sweep) | 37.7 ms | 40.0 ms | **+2.3 ms** |

**What these say:**
- **The cost is the records' cost.** In one run, at matched n and the same `ap=`, weather adds +12.2 ms to frame p95,
  inside the 12.5-14 the records showed (adjusted for n). So the records' total was not drift. It was the split by
  subtraction that was wrong.
- **About 2.3 ms sits outside both timers,** in the rest of the frame.

**What that 2.3 ms can be:**
- **Rebuilds:** excluded. The A window holds 6 `layer rebuilt` lines of 26-28 ms. That is about 0.015 ms per frame,
  not 2.3.
- **Drift between the windows:** excluded as the whole of it, because n and `ap=` match. A few tenths are not excluded.
- **Look A's outline:** the leading candidate, and not yet excluded or confirmed.
  - With the layer shown in look A, every contact is drawn 8 more times in black, 1 px out (`WxOutlineNow()`,
    `AircraftManager.cpp:4001`). At n = 16 that is 128 extra marker draws a frame, and no step C timer covers them.
  - If it is the cause, the remainder grows with n, and it is absent in look B.
- **Contention:** not excluded. The push and the blend stream PSRAM, and that may slow the rest of the frame's drawing.
  No part-timer can see that.

**Proposed for the ruling, frozen once ruled and before any code:**
1. **Accept step C's direct numbers as the split:**
   - the layer +3.82 ms, of which a straight `memcpy` would save about 1.7 (6.82 → about 5.15);
   - the sweep +5.86 ms, 70 percent of it the blend;
   - a remainder of +2.3 ms outside both.
2. **Separate the outline from contention** with one bench timer around the outline loop (`WX_LOOK_AB` only, printed
   every 30 s like the others), run in look A. Its frozen meanings:
   - the outline's average is within 0.5 ms of the remainder: it is the outline;
   - the outline is under 1 ms and the remainder is still about 2.3: it is contention;
   - anything else, or a remainder outside 1.3-3.3 ms on that run: "instrument", stop.
   This can ride the B1 fix's first board run, since the timer does not change the drawing.
3. **Then freeze the fix's predictions:** the push's new cost, the blend's new cost, and the frame p95 on − off at
   matched n. They are derived from these numbers, with the remainder carried as its own term.

**E2:08 now:** `wxlook` at `f5a8145`, the layer on, look A, sweep look 4.

### The rain watcher sent E2:08's key from the bench PC; stopped for a ruling (2026-10-29, 06:36Z)

**The finding.** `rain_probe.py` asks production's `/wx/cref` the way a device does. It uses E2:08's credential pair
(`BLIP_KEY`/`BLIP_DEVICE`, read from the Windows user environment and never printed), over HTTPS, from the bench PC.
- `rain_wait.py` ran it 66 times, every 10 min, from 2026-10-28 19:54Z to 06:35Z. I ran it once more at 06:36Z before
  reading its own description.
- Today's ruling on the replay says **no request may carry E2:08's key except E2:08's own.** On its face that covers
  these probes.
- **`proxy/scripts/smoke-prod.sh`** (the standing production check) uses the same pair. Whether the ruling reaches it
  is for the reviewer; nothing about smoke-prod is changed here.
- The key was never printed or written. Its only destination was production, over HTTPS.

**Stopped:** `rain_probe.py` is not run again until ruled.

**A keyless replacement, for the ruling:** `rain_mrms.mts`, a bench tool.
- It reads production's own product (`MergedReflectivityQCComposite_00.50`) straight from the public NOAA archive,
  decodes the newest frame with main's `mrms.ts`, and counts echo around Bend's public point (`bend.bmpk`'s origin,
  never printed). No credential goes anywhere.
- **Its first reading agrees with the old probe's instrument:** the same 186 × 256 grid and the same 35,364 covered
  cells within 100 km.

**The rain itself:**
- 06:35Z: 4 echo cells within 50 km (the old probe);
- 06:36Z: 0 (the old probe, a newer frame);
- shortly after: 5 within 50 km and 6 within 100 km (the keyless probe, a newer frame again).

It is light and intermittent. **No capture was started.** The queue has the captures after the B1 fix, which waits on
step C's ruling, and a few cells near the centre risks a BLIND.

## Rulings, 2026-10-29 (reviewer chat, pasted by Daniel; read from GitHub ahead of the reports), with their source

**1. Step C: the proposal, as written.**
- The frozen `push − fill` band (5-9.5) is missed, and stays on record with its cause: the subtraction overstated the
  layer by about 2.7-4.2 ms.
- The split is step C's direct numbers:
  - the layer +3.82 ms (a straight `memcpy` saves about 1.7);
  - the sweep +5.86 ms (70 percent of it the blend);
  - a remainder of +2.3 ms outside both timers.
- The outline timer (`WX_LOOK_AB` only, every 30 s) runs in look A, riding the B1 fix's first board run. It carries
  the three frozen meanings, including "instrument" for a remainder outside 1.3-3.3 ms.
- Then the fix's predictions, from these numbers, with the remainder as its own term.
- **If the outline turns out to be the 2.3 ms, say so plainly for Daniel:** it is a cost of look A only, and it bears
  on his A/B choice.

**2. The rain watcher.**
- `rain_probe.py` is retired. `rain_mrms.mts` (keyless; production's own product from the public archive) is the
  watcher from now on, printing counts only.
- The 67 keyed probes are recorded. The key went only to production over HTTPS and was never printed or written, so
  there is nothing to revoke.
- **`smoke-prod.sh`:** the replay's ruling does not reach it. It is the standing production check and stays as is.
  Two follow-ups, not urgent:
  - no smoke-prod run inside a replay window, since its `/blips` would count as E2:08's in RS4 and RS5;
  - `BLIP_KEY`/`BLIP_DEVICE` leave the Windows user environment for the token file, read per shell like the other
    tokens. Daniel moves the values himself; smoke-prod's reader is changed by me, and reviewed.

**3.** The replay's three stated choices are accepted: #496's point and day, RS2 narrowed for the trace, and
SeamlessHSR rather than the composite.

**4.** Once #499 merges, main's wx-ingest carries the UK ingest (R3). **wx-ingest is not deployed from main until R3
is ruled.**

**Written in as a consequence:** RS4 and RS5 gain a condition, **no `smoke-prod.sh` run inside a replay window.** A
smoke-prod run in the window would be E2:08's `/blips` by the server's record, and is outside the set.

## The B1 fix, 2026-10-29: frozen before its code, from step C's numbers (as ruled)

**The code.**
- **The layer, in the shipping path:** `DrawWeatherUnder` copies the layer into the canvas with **one `memcpy` of
  115,200 B**. It does so under the guard `DrawSweepOverWeather` already uses (one band of the whole frame, both
  240 × 240 at 16 bits, both buffers present); otherwise it calls `pushSprite`, as today.
- **The blend, in the shipping path:** `wxsweep::Rasterise` records each row's first and last marked column, and
  `Blend` visits only that span of each marked row.
  - Measured on the host over 3,600 angles at the sweep's own centre and radius (`sweep_geom.cpp`, g++ 13.3.0 in
    WSL): the wedge's rows are each one run. So **the span bytes equal the blended pixels: 7,279 on average** (7,182
    to 7,389), against **27,542 B scanned today** (114.8 rows of 240). The fix skips 20,263 B of zeros per frame and
    nothing else.
  - The old whole-row loop stays, as `BlendRows`: the host test's reference, and the bench's scan measurement.
- **Bench only (`WX_LOOK_AB`):**
  - the **outline timer**: the look A outline loop, summed per frame, printed every 30 s as
    `[health] outline=<avg>/<p95>us n=`;
  - `[health] sweepscan=<bytes>/<px>`: the bytes the blend visited and the pixels it blended, averaged over the same
    calls;
  - `[bench] scan0=<us>`: `BlendRows` over an all-zero 240-row slice (57,600 B), the median of 10 at boot. It gives the
    cost of scanning one byte, **a**, on this board in this run;
  - a one-off check at the first frame with a layer, that the `memcpy` leaves the canvas byte-identical to
    `pushSprite`: `[bench] layer copy: memcpy equals pushSprite: yes|no`.

**Host rows, before the board:**

| | check | predicted |
|---|---|---|
| **W5a** | span-only `Blend` against `BlendRows`, at all 3,600 angles, both looks, over a frame of varied pixels and codes | the same frame and the same cleared slice, **byte for byte**, at every angle |
| **W5b** | the spans' bytes and the blended pixels, over the same angles | equal at every angle; average 7,279 |
| **S-span** | a span that stops one pixel short | W5a **red** |
| **S-noclr** | marks left uncleared | W5a **red** |
| **W1-W4** | the existing sweep rows | unchanged, all pass |
| **F0** | the built images | the bench strings (`outline=`, `sweepscan=`, `scan0=`, `layer copy:`) are **in** the `wxlook` ELF and **absent** from the shipping `blipscope-s3-128` ELF |

**The board run.** The protocol is step C's:
- flash `wxlook` app-only, hold one trace, settle 2 min;
- B, the layer off, 10 min; then A, the layer on (look A, sweep look 4), 10 min;
- a `[touch]` line voids the run;
- graded by a reader written before the run.

| | reading | predicted, and what each outcome means |
|---|---|---|
| **F1** | `[bench] layer copy:` | **`yes`**. `no`: the copy is not the push: stop |
| **F2** | the push, A's `clear=` average | **0.85 to 1.05 × the boot `memcpy`** of the same run. Step C's in-frame fill ran at 0.91 of its boot `memset`; with step C's 5.15 ms that is 4.38-5.41 ms. Outside: stop |
| **F3** | the blend, A's `sweepparts` middle figure | **5.49 − 20,263 × a ± 0.3 ms**, with a = `scan0` / 57,600 from the same run. **My estimate of a is 10-35 ns a byte** (PSRAM through the cache), a cut of 0.2-0.7 ms. So **span-only removes the scan, and the blend's real cost is its per-pixel work, about 0.7 µs a pixel**. Lower by more than 0.3: the scan costs more inside the frame than empty, contention: stop. Higher by more than 0.3: the cut is smaller than the scan alone: stop |
| **F4** | the device's geometry, `sweepscan` | bytes visited = pixels blended = **7,279 ± 2 %**. Outside: the device's wedge is not the host's: "instrument", stop |
| **F5** | the control, the layer-off path unchanged | B's fill **3.01 ± 0.3 ms**, B's opaque sweep **1.99 ± 0.3 ms** (step C's). Outside: "instrument", stop |
| **F6** | the instrument check, carried | rasterise + blend + beam within 0.3 ms of `sweep=` |
| **F7** | the outline, frozen as ruled. The remainder = (frame average − clear − sweep) in A minus the same in B | the outline's average **within 0.5 ms of the remainder: it is the outline**. The outline **under 1 ms, with the remainder still about 2.3: contention**. Anything else, or a remainder **outside 1.3-3.3 ms: "instrument", stop** |
| **F8** | frame p95, A − B at matched n | **12.2 − (6.82 − F2's push) − (5.49 − F3's blend) ± 1.0 ms**, from the run's own parts. Outside: the parts do not explain the frame: stop |
| **F9** | **B1′, graded here** | **0** `[health] BUDGET BROKEN` lines in A |

**After the frozen readings:**
- if F7 reads "the outline", it is said plainly for Daniel: **a cost of look A only, bearing on his A/B choice**;
- Daniel compares weather on and off by eye; his look is the last check on smoothness.

**Stated before the run, so it cannot be read as a surprise:** F3 predicts that span-only blending cuts the blend by
only 0.2-0.7 ms. The scan was never most of it: 20,263 B of zeros, against 7,279 pixels each read, recoloured and
written.
- The lever that would cut the blend is the per-pixel work: for example a colour table per (code, level), built once
  per look. That is **not** built or proposed for this run.
- B1′ already held before the fix: 0 `BUDGET BROKEN` lines in step C's A window.

**Outside the set, for any row:** stop and report, without re-running for a better number.

### Results for the B1 fix, local (2026-10-29, the code at `32592f9`; CI and the board follow)

| | read | verdict |
|---|---|---|
| **W5a** | span-only `Blend` against `BlendRows` at 3,600 angles, both looks: **0 mismatches** in frame, count and cleared slice | **as predicted** |
| **W5b** | span bytes = marked at every angle; **7,278.5 on average** (rounds to 7,279) | **as predicted** |
| **S-span** | red rows `W3-in`, `W5a` | **as predicted** (see below) |
| **S-noclr** | red rows `W3-in`, `W5a` | **as predicted** (see below) |
| **S-w**, re-anchored | red row `W3-in` only | as before |
| **W1-W4** | all pass | **as predicted** |
| **F0** | `sweepscan=`, `scan0=` and `layer copy:` are in `wxlook` and absent from the shipping ELF. **`outline=` is in both**: five times in the shipping ELF | **OFF as written**: see below |

**About the sabotages.**
- W3 runs the device's path, which is now the span `Blend`. So S-span and S-noclr, planted in that loop, redden
  `W3-in` as well as `W5a`. That was stated in `sabotage_wx_sweep.py` before either ran.
- S-w is planted in the shared `BlendOne`. It reddens `W3-in` only, because `W5a`'s two sides change alike.
- The real header's sha256 is unchanged.

**About F0.** The frozen needle `outline=` is too short.
- All five shipping matches are the config page's own JavaScript, `i.style.outline=` (`ConfigurationWebServer.cpp:168-383`).
  This change does not touch that file. The bench line itself, `[health] outline=`, is in `wxlook` only.
- The other three needles read as predicted.
- So the shipping image carries no bench string. But the row as frozen reads off, and **the needle is not changed
  here: that is for the reviewer.** The proposed reading uses the full line prefixes (`[health] outline=`,
  `[health] sweepscan=`, `[bench] scan0=`, `[bench] layer copy:`).
- No board reading depends on F0, so the board run goes ahead.

**The rest of the host suite** (`run.sh`, g++ 13.3.0 in WSL Ubuntu 24.04): every block passes except **"the same TU,
for the board"**. That block needs the xtensa cross-compiler, which WSL does not have, and it fails rather than skip
by design. CI has the compiler. `wx-fb-check.py --selftest` passes against the changed header.

**Both images build:** `blipscope-s3-128` and `blipscope-s3-128-wxlook`.

### The B1 fix, the board (2026-10-29, 14:33-15:00Z; window announced as 7:32-8:05 AM PDT). F7 reads INSTRUMENT: stopped for a ruling

**The run, as frozen.**
- **The image:** `wxlook` at `229e3c6` (the code of `32592f9`), flashed app-only at 14:33Z (exit 0).
- **The trace:** one trace held (`trace-b1fix-2026-10-29-0733.log`). `read_mac` recovered the board after it closed.
- **The windows:** B (layer off) from 14:36:17Z and A (layer on, look A, sweep look 4) from 14:46:18Z, each opened by
  a verified POST. The layer ended on.
- **No `[touch]` line in the run.**
- **The reading:** `b1fix_read.py` (sha256 `30e777acd4ad`), unchanged since it was written before the run, on the trace
  after two reads showed it static.
- **19 lines in every window and kind.**

| | read | verdict |
|---|---|---|
| **F1** | `[bench] layer copy: memcpy equals pushSprite: yes` | **as predicted** |
| **F2** | the push **5.08 ms**, the same run's boot `memcpy` 5.15 ms: ratio 0.985 (0.85-1.05) | **as predicted** |
| **F3** | the blend **4.32 ms**; `scan0` 2,545 µs, so a = 44.2 ns a byte; predicted 5.49 − 20,263 × a = 4.59 ± 0.3 | **as predicted** |
| **F4** | visited 7,278 B, blended 7,278 px (7,279 ± 2 %) | **as predicted** |
| **F5** | B's fill 3.01 ms, B's opaque sweep 2.04 ms (3.01 and 1.99, ± 0.3) | **as predicted** |
| **F6** | 3.23 + 4.32 + 0.11 = 7.66 ms, against `sweep=` 7.68 | **as predicted** |
| **F7** | the remainder **4.79 ms**, the outline **5.49 ms** | **OFF: a remainder outside 1.3-3.3 ms reads "instrument", stop** |
| **F8** | frame p95 A − B +12.50 ms at n 34 / 31, adjusted for n +10.09; predicted +9.28 ± 1.0 | **as predicted** |
| **F9** | **0** `BUDGET BROKEN` lines in A | **as predicted: B1′ holds** |

**So the fix does what it was built to do:**
- the layer costs a `memcpy` (−1.74 ms on the push);
- the span-only blend cuts the blend by 1.17 ms;
- the parts explain the frame;
- B1′ holds.

**My estimate of a was wrong:** 44 ns a byte against my 10-35. So the cut is larger than the 0.2-0.7 ms I stated.
F3's own frozen form, which used the run's measured a, holds.

**Why F7 reads "instrument": the band was mine, and it was not scaled by n.**
- The 1.3-3.3 ms band was set around step C's remainder at **n = 16**. This run's traffic was **n = 29-38** in A
  (median 34).
- The frozen meaning is the stop, and it stands. The run is not repeated for a better number.

**Observations from the same lines, NOT among the frozen readings:**
- **The outline's own timer** reads **157-169 µs per contact per frame on every one of A's 19 lines** (median 162.5).
  It rises with n line by line, 4.71 ms at n = 30 and 6.24 ms at n = 38.
  - At step C's n = 16 that is about 2.6 ms, against step C's unexplained 2.3.
  - The named alternative, contention, would have to scale with the contact count at a steady 0.16 ms each. The data
    do not exclude that, but the outline loop's own direct timer is not an inference: **look A's outline costs about
    0.16 ms per contact per frame, measured.**
- **For Daniel, plainly, as an observation and not a grade:** this is a cost of look A only, and it bears on the A/B
  choice. At this morning's traffic it is about 5.5 ms a frame. Look B draws no outline.
- **Rasterise rose from 2.24 ms (step C) to 3.23 ms**, about +1.0 ms. That is the span bookkeeping: a comparison and a
  store on every marked pixel, inside a lambda whose captures live in memory. It offsets most of the blend's cut: the
  sweep as a whole went from 7.85 to 7.68 ms.
  - F6 and F8 hold with it included, but **no frozen row covered Rasterise's own cost.** That omission was mine.
  - Recording each span at the `Span` call, rather than per pixel, would remove it. That is a change, and it is not
    made here.
- The push (−1.74 ms) is now the larger saving.

**For the ruling:**
1. F7: re-read by a band scaled by n, or ruled on the direct timer as it stands.
2. Rasterise's +1.0 ms: whether to record spans per `Span` call, with its own predictions.
3. Daniel's on/off look: it can happen now. The fix is on the glass, and nothing graded depends on it.

**Not stopped by this:** W5″. It grades the layer-off path, which F5 shows unchanged. It runs next, by day, with its
window announced.

**E2:08 now:** `wxlook` at `229e3c6`, the layer on, look A, sweep look 4.

## Rulings on the fix's board run, 2026-10-29 (reviewer chat, pasted by Daniel), with their source

1. **F7 reads "instrument".** Its band was set at step C's 16 contacts, and the run had 34. The miss stays on record as
   the band's error, and the run is not repeated. W5″ is the instrument for on − off at matched n.
2. **The span tracking's +1 ms in rasterise: the change is approved.** Spans are recorded once per span call instead
   of per pixel.
   - **Predictions first:** rasterise loses the time the per-pixel recording added; the blend keeps its saving; the copy
     check's picture stays identical.
   - It rides the next board run, aimed at v19.
3. **Look A's outline**, 0.16 ms per contact per frame (about 5.5 ms at 34 contacts), is recorded as **a cost of look A
   only**. It goes to Daniel with the A/B choice.
4. **Daniel's two looks go in the replay session,** after RP6's arms, with the replay's rain on the glass:
   - first weather on against off, for smoothness (the fix's last check);
   - then look A against look B. This is R2's look: he changes "Weather look (bench)" only, and it goes back to A until
     he picks.

   Both go in the window's announcement, in Pacific time.
5. **W5″ and the replay run as queued.**

## The span change (ruled 2026-10-29): frozen before its code

**The code.** `detail::Span` already clips each span to the screen. After calling `put` for every pixel, in the same
order as now, it calls `put.Spanned(x0, x1, y)` once with the clipped range.
- `Rasterise`'s marker becomes a small struct. Its per-pixel call does what step C's did (mark, count, rows), and its
  `Spanned` records the row's first and last column.
- Every marked pixel passes through `Span`, the degenerate-line case included, so nothing is recorded anywhere else.
- `Blend`, `BlendRows` and the shipping guard are unchanged.

| | check | predicted |
|---|---|---|
| **S1** | the host rows W1-W5b | all pass. The marks are unchanged pixel for pixel, the span blend equals `BlendRows` at all 3,600 angles, and span bytes = marked |
| **S-spanrec** | a sabotage: `Spanned` records one column short | red rows exactly **`W3-in`, `W5a`, `W5b`**. S-w, S-span and S-noclr as before |
| **S2** | the board: rasterise, `sweepparts`' first figure | **2.24 ± 0.3 ms**: step C's, before any span recording (the fix run read 3.23) |
| **S3** | the board: the blend, `sweepparts`' middle figure | **4.32 ± 0.3 ms**, the fix run's. **Graded only on a dry layer**: the keyless probe must read 0 echo cells within 100 km at the arm's start and its end. Otherwise "not graded: rain on the layer", because the blend's per-pixel work depends on the codes under the wedge |
| **S4** | the board: the copy check, and the geometry | `[bench] layer copy: memcpy equals pushSprite: yes`; `sweepscan` bytes = pixels = 7,279 ± 2 % |
| **S5** | the instrument | rasterise + blend + beam within 0.3 ms of `sweep=` |

**Where it rides:** the replay session's first arm, before the replay proper.
- `wxlook` with the span change is flashed app-only, and one trace is held for 16 min.
- After 2 min of settling, 10 min of lines are read on production's own crop, with the layer on, look A and sweep
  look 4.
- The trace's close is recovered with `read_mac`, and then RC1 begins.
- **No `[touch]` line in the arm.**
- **Outside the set:** stop and report, and the replay does not start.

**The replay session, as it now runs** (the order of "How the session reads each row", with two additions):
1. the span arm above;
2. RC1 through RP6, as fixed;
3. **after RP6's arms:** the layer back on (look A, verified), then **20 min for Daniel's looks**, the replay's rain on
   the glass. First weather on against off; then look A against look B, changing "Weather look (bench)" only;
4. look A and the layer on are restored and verified;
5. RS5 and the rest, as fixed.

The touches and saves in Daniel's 20 minutes come after every graded arm.

**The timings:**
- the trace from RP1's reboot is held for **72 min**, so it outlasts Daniel's looks and RS5's 5 minutes;
- the window is **at least 105 min**;
- the proxy's hard limit is the window's length.

### Results for the span change, local (2026-10-29, `4a2fd33`; the board reads it in the replay session's first arm)

| | read | verdict |
|---|---|---|
| **S1** | W1-W5b all pass: span bytes 7,278.5 = marked 7,278.5 on average; the span blend equals `BlendRows` at all 3,600 angles, both looks | **as predicted** |
| **S-spanrec** | red rows `W3-in`, `W5a`, `W5b` | **as predicted** |
| S-w, S-span, S-noclr | red rows as before | as before |
| the real header | sha256 unchanged after the sabotages | — |

- **The rest:** `run.sh` (g++ 13.3.0, WSL) fails only "the same TU, for the board", which needs the xtensa compiler, as
  before. `wx-fb-check.py --selftest` passes.
- **Both images build.** The four bench line prefixes (`[health] outline=`, `[health] sweepscan=`, `[bench] scan0=`,
  `[bench] layer copy:`) are in `wxlook` and absent from the shipping ELF. That is F0's proposed reading, recorded
  alongside F0 as frozen, not in place of it.

### W5″, the board (2026-10-29, 15:03-17:06Z; window announced as about 8:05-10:20 AM PDT). VOID by its rule: a touch in O3

**The session ran as accepted.**
- **The images and their checks:**
  - six flashes, every one exit 0;
  - the old tree `wt-bendon` clean at `962ccb7`;
  - every `[build]` banner `blipscope-s3-128`;
  - the old image's page had no `wx-layer` field, and N's (`229e3c6`) had it unchecked;
  - the layer-off POST beforehand verified.
- **The windows, every one with the sun up** (elevation +5.9° to +20.2°): O1 15:17Z, N1 15:41Z, O2 16:05Z, N2 16:29Z,
  O3 16:54Z, each 10 min.
- **Afterwards:** `wxlook` back, with the layer on, look A, sweep look 4, verified.
- **The reading:** `w5pp_read.py` (sha256 `05f93155e5db`), written before the run, on traces read twice and static.

**VOID.** O3's trace holds 37 `[touch]` lines, all between **16:55:36 and 16:55:55Z (9:55 AM PDT)**:
- presses and releases;
- then `tap-in-detail` flips and closes: a detail card opened, flipped and closed.

A person was at the glass for about 20 s. The other four windows hold **no `[touch]` line at all**. The rule voids the
run, and it is not repeated for a better number.

| arm | lines | p95 median | resid | n median (range) |
|---|---|---|---|---|
| O1 | 18 | 53.4 | −10.5 | 35 (33-36) |
| N1 | 19 | 54.4 | −14.3 | 41 (40-43) |
| O2 | 19 | 55.0 | −13.9 | 41 (40-43) |
| N2 | 19 | 54.3 | −14.1 | 41 (40-43) |
| O3 (touched) | 19 | 51.9 | −10.5 | 33 (30-35) |

**An observation past the void, not a grade:** the same reader's own statistic, run with its void gate bypassed, reads
**"instrument" anyway**.
- **The grade** has only **3** shared n bins (40-42), below the floor of 4. N − O = −0.5 ms over them.
- **The control** has **0**. O1 and O3 ran at n 30-36 and O2 at n 40-43, so their bins never overlap.
- **The traffic rose and fell across the morning,** so the design's matched-n control needs O2's traffic to overlap
  O1's and O3's, and today it did not. That is a property of the instrument, recorded for the ruling. No redesign is
  made here.

**The rain probe and the replay's crop tool, after #499.** Main's `proxy/src/wx/` moved (#499, the UK ingest). Both
tools refuse any encoder that differs from origin/main's, and they did: the keyless watcher read "no measurement" from
16:41Z on.
- **Both now load main's encoder from a clean checkout of origin/main** (`wt-mainenc`). That is what "main's own crop
  path, loaded from a checkout" means; nothing is merged into #445 for it.
- `crop.ts` and `mrms.ts` are unchanged by #499. A dry run of the crop tool against that checkout made the crop
  **byte-identical** (`58903e952374`), now at encoder commit `1ccc7f1`.
- The probe agrees with the old instrument again (186 × 256, 35,364 covered cells).

**The span change** (`4a2fd33`, `395074b`) is now on #445 by fast-forward, after W5″'s last flash. It rides the replay
session's first arm.

### The replay session, first attempt (2026-10-29, 17:22Z): STOPPED in setup by a driver bug, before anything ran

**The window was announced** as 10:22 AM-12:12 PM PDT, with RS6's sentence and Daniel's two looks.
- **What happened:** the start state read correctly, and the span arm's flash exited 0 at 17:23:14Z. Eight seconds
  later the driver's page check raised `URLError` and the driver stopped, because the board was still booting after the
  flash.
  - The replay driver's `page()` had **no retry**, unlike every other driver's, so this was my bug in the rig.
  - **Nothing was replayed or graded.** `cloud-url` was **never set** (the proxy had not started), and no row was read.
- **Left behind:** the span arm's trace process, still holding the port. Its close would have left the board in ROM
  download mode. It was stopped, and `read_mac` recovered the board (exit 0). The page answered with the layer on.
- **The rig fixed, and nothing else changed:**
  - `page()` now retries for up to 120 s, as the other drivers' do;
  - a span-arm trace left running by any failure is now stopped and the board recovered.

  No prediction, reading or row changed.
- **Restarted under a newly announced window.** Nothing graded had been produced, so this is a re-run of the setup
  after a rig failure, not a re-run for a better number.

### The replay session (2026-10-29, 17:38-19:10Z; window announced as 10:38 AM-12:28 PM PDT, with RS6's sentence). RP6 is OUTSIDE THE SET: stopped for a ruling

**The run.**
- **The drivers:** `replay_run.py` (`a070d21ce59a`) and `replay_read.py` (`1f64ead44c1a`), the reader unchanged since it
  was written before any run.
- **The image:** `wxlook` at `aa38f2a`, which carries the span change.
- **Every record was read twice and static before grading.**

| | read | verdict |
|---|---|---|
| **S2** | the span arm (17:41-17:51Z, its own trace, no touch): rasterise **2.03 ms** | **as predicted** (2.24 ± 0.3; the fix run read 3.23) |
| **S3** | the keyless probe read **1** echo cell within 100 km at the arm's start (0 at its end) | **not graded, by its rule**. The blend read 4.45 ms, an observation only |
| **S4** | `layer copy: yes`; `sweepscan` 7,278 B / 7,278 px | **as predicted** |
| **S5** | 2.03 + 4.45 + 0.11 against `sweep=` 6.62 ms | **as predicted** |
| **RC1** | the tool afresh, on main's encoder (`wt-mainenc`): exit 0, its scan clean. The parser accepts all three. Bytes differing: S-old/source 12-19, fresh/source 8-19, S-old/fresh 8-11 | **as predicted** |
| **RP1** | after the reboot (17:57:12Z) the first `[wx]` line is `replaced`, `frame=` the crop's own; **0** `layer rebuilt`; **9/9** finished frames, **0** weather pixels each. S-old's age **75,938,129 s (878.9 days)** | **as predicted** |
| **RP2** | `replaced`, the frame within 120 s of its line; 1 `layer rebuilt`; 5 finished frames with **3,433-4,877** weather pixels | **as predicted** |
| **RP3** | 45 `[perf]` lines in the active cadence, median **12** (9-13); production recorded **79** E2:08 `/blips` points over the override's span | **as predicted** |
| **RS3 / RP4** | the scan: 82 files read, 0 missing; **key seen yes, key found no, id found no, address found no**; 1,021 log lines, all the fixed fields; no lat/lon/header/query. The text records hold no coordinate-shaped number | **as predicted** |
| **RS1** | the proxy stopped; its port refuses a connection afterwards | **as predicted** |
| **RS2** | the bench PC's own request **403**, counted | **as predicted** |
| **RS4** | 79 points server-side; 0 chunked bodies; no `smoke-prod.sh` run in the window | **as predicted** |
| **RS5** | `cloud-url` blank, the layer on, look A; **0** proxy requests after the clear + 10 s; production's `/blips` **9** points in the 5 min after | **as predicted** |
| **RP6 A / B / off** | `wx-fb-check.py` (Finished-only, as frozen): **UNTRUSTWORTHY in every arm** | **OUTSIDE THE SET** |

**The key was never found in any output.** Nothing needs revoking.

**RP6, read for its cause.** The frozen protocol puts "an UNTRUSTWORTHY frame with Finished: true" outside the set, so
the stop is the frozen one.
- **The check stops at the first untrustworthy frame, so it is not every frame.** Run with `--drop-untrustworthy`, as
  an observation only:
  - **9 of 18** frames trip in arm A, **5 of 18** in B and **4 of 18** in off;
  - every one but one trips on **"ring r=…: only …/… pixels have the ring's colour"**. For example, off frame 4: ring
    r=39, 170 of 220;
  - the other is "the beam's head: 2 blobs" in A.

  This morning's traffic was 35-43 contacts, so a ring partly covered by planes and labels near the centre is the first
  named alternative. A mid-draw frame is the second. Neither is excluded.
- **Arm A also holds 2 touches: upward swipes at 18:09:11-13Z (11:09 AM PDT),** inside the window and before Daniel's
  looks. The protocol says nobody touches the board. **`replay_read.py` did not check for touches inside the arms,**
  only for "touch unavailable" lines. That omission is mine. It does not change the verdict, which is already outside
  the set.
- **Past the verdict, an observation and not a grade:** on the trustworthy frames alone, arm A reads FAIL, B reads FAIL
  and off reads PASS.
  - **(1) ring exceptions:** 16 in A and 10 in B, all of the kind "a wedge colour outside the wedge". The named
    alternatives are a mask narrower than the drawn wedge, and wedge-only colours that something else also draws.
  - **(2) look A's outlines:** 4 of 168 markers are without one. The named alternatives are markers drawn without the
    outline loop (the special-contact reticle), and partial markers.
  - Neither is excluded, and nothing is changed for them here.

**Daniel's looks, 18:34:38-18:54:38Z (11:34-11:54 AM PDT), with the replay's rain on the glass,** in his words:
- weather on against off: **"it's a tiny bit choppier, but almot not noticable"**;
- look A against look B: **"Look B is a bit smoother, but Look A is nicer"**;
- the sweep's look 3 against look 4 (he changed "Sweep over weather (bench)"): **"Lit versues see-through doesn't seem
  to make any difference. They both look lit"**.
  - The setting took: 3 was stored, and `Initialise()` reads `wx-sweep` on every save. Over clear sky the two looks are
    identical by design; over rain only the cells under the wedge differ.
  - He had set it back to 4 by the end (RS5's page read sweep look 4).

**Daniel's decisions in this chat:**
- "we can leave the look option for the user on the config page", with **"A default"**;
- the labels: **A "Brighter rain, outlined planes", B "Fainter rain, no outlines"**.

The reviewer's ruling and its two additions follow in the next section.

**E2:08 now:** `wxlook` at `aa38f2a`, the layer on, look A, sweep look 4, `cloud-url` blank, back on production.

**For the ruling:**
1. RP6: the captures read outside the set at this traffic. Re-capture at night (low traffic), or a protocol that holds
   at 35-45 contacts. Either needs a ruling first.
2. The two observations past the verdict, each with its named alternatives, and nothing done about them.
3. `replay_read.py`'s missing touch check, inside the arms.
4. Look 3's retirement. It was queued after the captures; Daniel's look found no difference, which supports it, but its
   order was "after the captures".

## The look as a shipping setting, look A by default (Daniel's decision; reviewer chat, 2026-10-29): frozen before its code

**The ruling,** with its source:
- Daniel decided: "we can leave the look option for the user on the config page", with "A default".
- The reviewer's reply: yes, written up after the replay window with frozen predictions, with two additions.
  1. The shipping select names each look by what it does. The stored values stay "A" and "B", so nothing migrates.
     Daniel's wording: **A "Brighter rain, outlined planes"**, **B "Fainter rain, no outlines"**.
  2. A row for look A at the device's maximum contact count: the outline's measured 0.16 ms per contact per frame,
     times that maximum, held against B1′'s bar. Look A is now every shipping device's default.
- Everything else stands as listed:
  - the legend follows the setting;
  - "Sweep over weather (bench)" stays bench-only;
  - look 3 retires after the captures;
  - the bench strings stay out of the shipping image.

**The code.**
- **`include/WxLookSelectHtml.h`** (new, pure C++11, like `WxLegendHtml.h`): the select's HTML for a stored value, the
  two options in the order A, B, with Daniel's labels.
- **`wxs2::LookFromStored(s)`:** the one rule for the stored value. `"B"` is look B, and anything else, absence included,
  is look A.
- **The Weather section** in shipping cloud builds carries the select beside the layer checkbox, as "Weather look".
- **The save handler** saves `wx-look` in shipping builds.
- **`Initialise()`** reads it through `LookFromStored` in shipping builds.
- **The bench flag keeps** only "Sweep over weather (bench)", its save and its read.

**Why no migration is needed, from the source:** at `aa38f2a` the save handler stores `wx-look` only under
`WX_LOOK_AB`. So no shipping image has ever written the key, and look A, the default, reaches every shipping device.

| | check | predicted |
|---|---|---|
| **K1** | host, `test_wx_look_select.cpp`: the select's HTML for "", "A", "B" and "x" | exactly two options, values `A` and `B`, labels **exactly** "Brighter rain, outlined planes" and "Fainter rain, no outlines". `A` is selected for "", "A" and "x"; `B` for "B" only. No `%` |
| **K2** | host: `LookFromStored` | "" → A, "A" → A, "B" → B, "b" → A, "x" → A |
| **K3** | `check_wx_wiring.py` (extended) | the page's default and `Initialise()`'s rule agree: absent means look A. The control: the existing `wx-layer` row still passes |
| **K4** | the ELFs | the shipping `blipscope-s3-128` holds both labels and **none** of `Sweep over weather (bench)`, `Weather look (bench)`, `[health] sweepscan=`, `[health] outline=`, `[bench] scan0=`, `[bench] layer copy:`. `wxlook` holds the labels **and** the bench strings, the positive control |
| **K5** | the board, E2:08 on the shipping env, app-only | the page's Weather section shows the select with A selected. `cfg_post --select wx-look B`: VERIFIED. The legend then serves look B (`check-wx-legend`, 0 off), and a `[wx] layer rebuilt … (look B)` line follows. Back to A likewise |
| **K6** | **look A at the contact cap** (the reviewer's addition) | see below |
| **S-label** | a label one character off | K1 **red** |
| **S-default** | absence read as B | K2 **red**, and K3 **red** |

**K6, look A at the contact cap, worked from the records before any code.**
- **The cap:** `MAX_AIRCRAFT = 60`. The cloud feed asks for at most 40 (`BLIPS_LIMIT`), but retained contacts carry the
  tracked count past it: W5″'s windows read n = 40-43 this morning.
- **The model:** B1′'s model, read off the fix run's own lines, is **35.9 + 0.800 n ms**, fitted over n = 0-40 only.
- **Look A's margin:** in the fix run's A window, look A sat at **−0.6 ms** from the model, at a median of 34 contacts.
  Look A's outline adds **0.1625 ms per contact**, measured; the layer and the sweep do not grow with n.

| n | the model | look A's residual | B1′'s bar (model + 10) | look A's p95 | the absolute ceiling, 85 ms |
|---|---|---|---|---|---|
| 40 | 67.9 | +0.4 | **holds** | 68.3 | holds |
| 60 | 83.9 | **+3.6** | **holds** | **87.5** | **broken, by about 2.5 ms** |

- **B1′'s model + 10 bar holds at the cap.** But the firmware has a second, model-independent gate, `FRAME_P95_CEILING_MS
  = 85`, and **look A at 60 contacts crosses it by this arithmetic.** It would print `[health] BUDGET BROKEN: frame p95 …
  > absolute ceiling 85ms`, and F9 counted every `BUDGET BROKEN` line.
- **Look B at 60:** about 77.8 ms, which holds. **The layer off at 60:** about 72.6 ms.
- **The limits of this, stated:**
  - it is an extrapolation past the model's fitted range (40) and past any measured n (43);
  - it assumes nothing else in look A grows with n.
- **A measured check needs a sky that fills the cap.** That is a live dense area, or a recorded local feed replayed in
  local mode. It is proposed here, not run.
- **For the ruling, not decided here:** whether look A stays the default with this known breach at the cap, or the
  outline is capped by n, or the ceiling stands as the bar.

**The order, once ruled:** the code, then K1-K4 locally, CI, and K5 on E2:08 in an announced window.

### CI had not run since `44504af`; main merged in (2026-10-29)

**What I found:** #445 had conflicted with main since main moved, in `test/host/run.sh`, and GitHub runs no
`pull_request` workflow on a PR that cannot merge. So **none of the commits after `44504af` had been through CI**: the B1
fix, the span change and every record since. My watcher had read a dead CI as "not settled" until it timed out. The
tell was **0 check runs** on the head.

**The merge, `7c5c559`:**
- **The one conflict:** main inserted the opuk crops block (K12) and #445 the RadarProjection and WxLayer blocks at the
  same place. Both are kept, each block whole, in this order: server crops, opuk (K12), RadarProjection, WxLayer.
- The earlier insertion-only resolver refused this merge, since #445 has two insertions against the base. So it was
  resolved by a script that asserts the exact shape it read.
- **Before the push:**
  - both s3-128 images build;
  - `run.sh` (g++ 13.3.0, WSL) passes every block it can run;
  - two rig gaps only: the xtensa block, and Weatherscope's R0/R0b, which needs Pillow and this WSL has none. R0/R0b
    is `run.sh`'s last block, so nothing after it went unrun.
- **CI on `7c5c559`:** **36 check runs, 33 success, 3 release-only skips, 0 failed.** That is the first CI over today's
  code.

**Rain at 00:10Z (5:10 PM PDT):** the keyless probe read 5 echo cells within 50 km and 18 within 100 km. **No capture
was started.** The frozen capture protocol read outside the set this morning at busy traffic, and its next form waits on
the ruling. The probe keeps logging every 10 min.

**The overnight log** (48 polls, 00:11-08:02Z): echo within 50 km in 6 polls, at most 8 cells. No capture was started.

## Rulings, 2026-10-30 (reviewer chat, pasted by Daniel; read from GitHub, replacing anything earlier that day), with their source

1. **The captures (RP6)** are redone on the replay's recorded rain, not on live rain.
   - **When:** at night, when traffic is low and nobody is at the glass, provided the night's dimming does not change
     the framebuffer (say which, from the code). If it does, the quietest daylight hour instead.
   - **Which nights:** any from 06:00Z (11 PM PDT), not during a map-server production deploy.
   - **Announced** to Daniel in Pacific time, with RS6's sentence.
   - `replay_read.py` gains the touch check inside every arm, and any touch voids that arm.
   - The keyless probe keeps logging live rain, and a real-rain capture can still run if a good one comes.
2. **RP6's two observations get their causes named** in that run's analysis, by reading the frames and the code:
   - (1) the wedge-colour ring exceptions: the mask, or a wedge colour drawn elsewhere;
   - (2) the 4 of 168 markers without an outline: the special-contact reticle, or partial markers. If it is the
     reticle, drawn outside the outline loop, **it is a look A defect to fix**, since A is the default.
3. **Look A stays the default** (Daniel's choice), and **its outline must never push the frame past the 85 ms
   ceiling.**
   - K1-K5 go ahead now, as frozen.
   - Look A is measured at the cap instead of extrapolated: a recorded local feed replayed in local mode at 60
     contacts, with predictions first.
   - If the measured p95 at 60 crosses 85 ms, look A drops the outline above a contact count set from that measurement,
     with a 2 ms margin, as its own change. Daniel is told in plain words.
4. **Look 3 (see-through) retires now,** unless the capture protocol's arms use it. Daniel's look found no difference,
   and its cost was the same within 0.1 ms.
5. **W5″: VOID**, as its rule says: a person at the glass in O3, at 9:55 AM PDT.
   - Its limit goes on record too: the morning's traffic rose and fell, O2 never overlapped O1 and O3, and the matched-n
     control could not run.
   - **Design W5‴ for drifting traffic,** for example more and shorter alternations, so each image sees the same n
     range.
     - Its control must be shown able to fail, on a planted drift in recorded lines.
     - It carries the same touch gate, and the sun-up condition if the protocol needs it.
   - Freeze it and run it; the readings go to the reviewer.
   - The −0.5 ms over 3 bins is noted, not graded.
6. **Daniel's looks, in his words, are the B1 fix's eye check:** "a tiny bit choppier, but almost not noticeable". That
   closes the smoothness look.
7. **#500:** the plan reads right; carry on to its code.
   - The variables keep precedence until Daniel's move, and the file after it.
   - No tool prints a value.
   - T7 waits on Daniel.
8. **The CI gap is recorded.** From now on, a watcher that sees 0 check runs on a head stops and says so. "Not settled"
   is not a reading.

### What the code says, for rulings 1, 3 and 4 (read before acting on them)

**1. Night dimming does not change the framebuffer.**
- Auto-dim sets only the panel's backlight: `tft.setBrightness(target)` in the brightness update
  (`AircraftManager.cpp`, the `autoDim && night` rule).
- Nothing in the draw path reads `currentBrightness` or `configuredBrightness`. The `brightness` argument of
  `DrawAircraftInfo` is each plane's own fade, `blip`, not the panel's level.
- **The night clock,** which would replace the radar at night when nothing is airborne, is **off** on E2:08: its page
  shows "night-clock" unchecked.
- **Night's other effects** are on the poll cadence (night 60 s when idle; the arms' POSTs re-arm the active cadence)
  and the preventive reboot after 7 days of uptime (the session reboots first, by `read_mac`). Neither touches pixels.

So **the redo runs at night,** from 06:00Z.

**3. "In local mode" cannot measure look A's outline.**
- The layer, and with it the outline, needs the cloud source:
  `WxEnabled()` = `wxLayerEnabled && wxBuffersOk && useCloudSource && !cloudUrl.isEmpty()` (`AircraftManager.cpp:3248`).
- In local mode no layer is shown, so `WxOutlineNow()` is false and the outline is never drawn.

**The alternative, for a ruling** (not built):
- The replay proxy also answers `/api/v1/blipscope/blips` from a recorded 60-contact response, re-centred on the
  request like the crop. Then the outline runs in look A at the cap, over the replay's rain.
- **This widens the approved route.** RS4 has every route but `/wx/cref` forwarded unchanged. So it needs the ruling:
  - which routes are answered locally;
  - where the recording comes from: production's own `/blips` at a busy public point, recorded **without** E2:08's
    key, needs a key of its own, which is the problem change 1 of the replay ruling ruled out.

  A synthetic 60-contact response, from public positions with no key, is the other route.
- **Its predictions are frozen once the route is ruled.**

**4. Look 3 is not used by the capture protocol's arms:** every arm and every session start state is sweep look 4.
So it retires now, with its predictions frozen first (below).

## Look 3's retirement (ruled 2026-10-30): frozen before its code

**The code.**
- **`WxSweep.h`:** `SeeThrough565` and `Look::SeeThrough` go.
  - The sweep has one look, lit, so the `Look` parameter and the `get` reader, which only look 3 used, leave `Blend`,
    `BlendRows` and `BlendOne`.
  - `Lit565`, `Rasterise`, the spans and the B1 fix are unchanged.
- **`AircraftManager`:** `wxSweepLook` and its read of `wx-sweep` go, and `DrawSweepOverWeather` calls the one look.
- **The config page:** "Sweep over weather (bench)", the `wx-sweep` select and its save go. A stored `wx-sweep` key
  stays in NVS unread, which is harmless.
- **The bench drivers' start-state checks** stop requiring "sweep look 4"; there is no other look to be in.

| | check | predicted |
|---|---|---|
| **R1** | host, `test_wx_sweep.cpp`, with W1 (look 3 alone) removed and look 3 dropped from W3 and W5a | **W2, W3-out, W3-in, W5a, W5b all pass**, with W3's and W5a's look-4 halves unchanged: the same pixels, the same averages (W3's 7,283; W5's 7,278.5) |
| **R2** | sabotages: S-w re-anchored to the new `BlendOne` (the lit line), plus S-span, S-spanrec and S-noclr | each turns exactly its rows red, as before: S-w `W3-in`; S-span and S-noclr `W3-in`, `W5a`; S-spanrec `W3-in`, `W5a`, `W5b` |
| **R3** | the repo: `git grep` for `SeeThrough`, `wxSweepLook`, `"wx-sweep"` and `Sweep over weather` in `src`, `include`, `test` and `scripts` | **0** matches, except `compare-form-fields.py`'s own synthetic selftest page |
| **R4** | the ELFs | `Sweep over weather (bench)` is absent from both `wxlook` and the shipping ELF. The bench strings are still in `wxlook` and absent from shipping (F0's prefixes) |
| **R5** | the bench page on E2:08 (the next board run) | `compare-form-fields` against the page before: **exactly one** difference, `wx-sweep` only in the first page |
| **R6** | the shipping draw path | unchanged in behaviour. R1's look-4 rows are byte-identical, and the shipping image only ever drew look 4. The shipping binary is **not** predicted byte-identical, because look 3's branch was compiled into it |

**Then K1-K5** (the look as a shipping setting) follow, on top of this, as frozen.

### Results for look 3's retirement, local (2026-10-30)

| | read | verdict |
|---|---|---|
| **R1** | W2, W3-out, W3-in, W5a, W5b all pass. W3's wedge is still **7,283** px on average (now 32 runs, one sweep look); W5's span bytes and marked pixels are still **7,278.5** | **as predicted** |
| **R2** | S-w (re-anchored to the lit line) `W3-in`; S-span and S-noclr `W3-in`, `W5a`; S-spanrec `W3-in`, `W5a`, `W5b`. The real header's sha256 is unchanged | **as predicted**, after one rig fix (below) |
| **R3** | `git grep` in `src`, `include`, `test`, `scripts`: only `compare-form-fields.py`'s own synthetic selftest page | **as predicted** |
| **R4** | `Sweep over weather (bench)` absent from both ELFs. The bench strings are in `wxlook` and absent from shipping | **as predicted** |
| **R5** | the bench page's field set, read at K5's run (below) | **as predicted** |
| **R6** | the shipping draw path | by R1, as predicted (no byte-identity was predicted) |

- **The rig fix inside R2:** S-noclr's anchor still spelled `BlendOne`'s old signature, so its first run could not
  plant, and it stopped as a rig failure, not a result. It was re-anchored to the new signature with the same plant,
  and all four sabotages were re-run.
- **The rest:** `run.sh` (g++ 13.3.0, WSL) fails only on the two rig gaps (the xtensa block; R0/R0b without Pillow).
  Both images build.
- **Not in the source any more, and not predicted:** `check-no-bench-hooks.sh`'s marker is "Weather look (bench)", the
  look select's label. K renames that label, so K must give the check a new bench-only marker in the same change. That
  is K's work, and it is noted there.

**The redo's tools, ready** (scratchpad; not graded until the run):
- `replay_redo.py` is derived from `replay_run.py` by `make_redo.py`, with every cut asserted: no span arm, no
  Daniel's looks, the trace 52 min, the window at least 80 min, and no sweep look in the start state.
- `replay_read.py` gains the touch check inside every arm, as ruled. **Shown able to fire:** on yesterday's session it
  reads arm A **VOID** (4 `[touch]` lines).

### Results for the look as a shipping setting, local (2026-10-30; K1-K4)

| | read | verdict |
|---|---|---|
| **K1** | `test_wx_look_select.cpp`: two options, A then B, Daniel's labels exactly, A selected for "", "A" and "x", B for "B", no `%` | **as predicted** |
| **K2** | `LookFromStored`: "B" is B; "", "A", "b", "x", "BB" and null are A | **as predicted** |
| **K3** | `check_wx_wiring.py`, three new rows: **the rule** (exactly "B" is B), **`Initialise()`** (one read, through the rule, in shipping code, not inside `WX_LOOK_AB`), **the page** (default "", the select and the legend through the rule). The control: WD5b and WD5t4 still pass | **as predicted** |
| **K4** | the shipping ELF holds both labels and none of `Sweep over weather (bench)`, `Weather look (bench)`, `[health] sweepscan=`, `[health] outline=`, `[bench] scan0=`, `[bench] layer copy:`, `[wx-bench]`. `wxlook` holds the labels and every bench string | **as predicted** |
| **S-label** | red rows `K1` | **as predicted** |
| **S-default** | red rows `K1`, `K2`; and in `check_wx_wiring.py`'s selftest the inverted rule turns exactly "K3 (the rule)" red | as predicted for K2 and K3. **K1 also goes red.** That was stated before the first run (in the sabotage's own text), because K1's "A selected for an empty value" reads through the same rule |
| **K5** | the board, 2026-10-30 (below) | the select, the legend and both sets **as predicted**; the two "rebuilt" rows **off as graded**, a reader defect |

**What the first path established, kept on the second:**
- **The bench-hook marker:** `check-no-bench-hooks.sh`'s marker was the bench select's label. That label is now
  "Weather look", a shipping string. So the bench image prints **`[wx-bench]`** at boot instead, under `WX_LOOK_AB`.
  - The marker list and the firmware workflow's `--expect` for the `wxlook` env both change to it, in this change.
  - **Read on the built images:** the selftest passes, the shipping image is clean, and `wxlook` carries `[wx-bench]`
    and no other marker.
- **The legend checker** finds the look by the select's name, `wx-look`, which is unchanged. Only its docstring named
  the old label.

**The rest:**
- `check-config-form.py` passes all 9 pages;
- `run.sh` (g++ 13.3.0, WSL) runs the new block and K3, and fails only on the two rig gaps;
- both images build.

## W5‴, designed for drifting traffic (ruled 2026-10-30): frozen before its run

**Why W5″ could not grade:** its five arms were 24 min apart, so the morning's traffic moved between them. O2 sat at n
40-43 while O1 and O3 sat at 30-36, and the matched-n control had no shared bin at all.

**The design: many short alternations, each inside the after-boot active cadence.**
- **The arms:** O and N alternate, **O1 N1 O2 N2 … O5 N5**, ten arms.
  - O = main `962ccb7`'s `blipscope-s3-128` (its own tree, `wt-bendon`); N = #445's `blipscope-s3-128` at its head.
  - Neither image draws weather here: N's page reads the layer off.
- **Each arm:** flash app-only, hold one trace, check the banner and the page, then **wait 3 min and read 6 min**.
  - Both images seed the active cadence at boot (`Initialise()` sets `lastTouchActivityMs`), and it lasts 600 s. So
    every window (boot + 3 to boot + 9 min) is in the active cadence on both images. This is checked from the trace:
    the `[perf]` lines inside it read 11-13 polls a minute.
  - An arm is about 10 min, so the session is about 100 min. **Arms only 10 min apart see the same traffic.**
- **The sun:** not needed. The cadence is the active one by construction, and dimming leaves the framebuffer alone.
  But by day keeps n in the range the model was fitted on (0-40), so **every window is by day**, checked per arm.
- **The touch gate:** a `[touch]` line in an arm's window voids **that arm**. The run grades on the arms left, under
  the same floors.

**The statistic, unchanged from W5″:** each image's `[health]` frame lines pooled by n; the n bins with ≥ 3 lines from
each image; the median over those bins of (median p95 N − median p95 O).

**The control: O against O, interleaved.** The same statistic for (O1 + O3 + O5) against (O2 + O4), within **±1 ms**.
Interleaving puts both groups across the whole session, so drift reaches both alike.

**The floor:** ≥ 4 shared bins for both the grade and the control. Fewer, or a failed control, reads **"instrument"**.

**The control shown able to fail, before the run, on recorded lines** (the ruling's condition), with
`w5ppp_read.py`'s own code:
- **The recorded lines:** W5″'s O2 window (19 lines, n 40-43), split alternately into two interleaved groups, as the
  control splits O.
- **Unplanted:** the control reads within ±1 ms.
- **Planted:** +2.0 ms added to one group's p95, a drift. The control must read **outside ±1 ms** ("instrument").
- **And the grade is checked to see a planted difference:** the same lines as "O" against themselves +2.0 ms as "N"
  read N − O = +2.0 ± 0.3 ms.

**Predicted:** the statistic within **±1 ms**, beside the per-arm medians, resid and n. The control within ±1 ms.
≥ 4 shared bins each.

**Outside the set:** stop and report, without re-running for a better number. A failed flash, banner or page check
stops the session; a voided arm is recorded and the rest graded.

**The readings go to the reviewer.**

## K5 and R5 on E2:08 (2026-10-30, 14:36:51-14:50:51Z; announced 7:37-8:00 AM PDT)

The shipping env `blipscope-s3-128`, flashed app-only. One trace for the whole window, which was static when read (164
lines, read twice). Then the board went back to `wxlook` for R5.

| | read | verdict |
|---|---|---|
| **K5, the select** | banner `env=blipscope-s3-128`. The select reads A (selected) "Brighter rain, outlined planes", then B "Fainter rain, no outlines". No bench string on the page | **as predicted** |
| **K5, the legend with A** | `check-wx-legend` PASS (look A: 6 rows, 15 swatches, 0 not the layer's colour) | **as predicted** |
| **K5, set to B** | `cfg_post --select wx-look B`: VERIFIED, only `wx-look` changed. The select reads B, and the legend PASSes as look B | **as predicted** |
| **K5, "rebuilt" after B** | the script read **False**. The trace holds `14:38:07Z [wx] layer rebuilt in 32 ms (look B)` | **off as graded: a reader defect** (below) |
| **K5, back to A** | VERIFIED. The select reads A, and the legend PASSes as look A | **as predicted** |
| **K5, "rebuilt" after A** | the script read **False**. The trace holds `14:38:34Z [wx] layer rebuilt in 33 ms (look A)` | **off as graded: the same defect** |
| **R5** | `compare-form-fields`, the bench page before against after: exactly one difference, `wx-sweep` only in the first page | **as predicted** |

**The two "rebuilt" rows: the reader's start time, not the board.**
- `k5_run.py`'s `cfg()` returns `now()` **after** the POST has completed, and the rows compare against that time.
- The device rebuilds the layer while it answers the POST, within the same second. The trace stamps whole seconds, so
  the line sorts before the start time: `14:38:07Z` against 14:38:07 and a fraction.
- **The alternative, and why the trace excludes it:** these could have been the layer's ordinary rebuilds on a new
  frame rather than the setting's. Those land every 2 minutes at :45 (14:37:45, 14:39:45, 14:41:45, all look A).
  `14:38:07Z` is the trace's only look B line, and `14:38:34Z` is off that cadence.
- **Not re-run.** The rows stay off as graded. Any later use of this reader takes its start time before the POST.

After R5 the board runs `wxlook` again, with the layer on and look A.

## RP6's two observations: their causes, read on 10-29's frames (2026-10-30)

Ruled: the causes are named in the redo's analysis, by reading frames and code. These readings use the 10-29 session's
frames, so the redo starts from named causes. The redo's analysis re-runs the same scripts on its own frames.
- `rp6_cause1.py`: the classes and their control.
- `rp6_cause2.py`: the maps and colours.
- `rp6_crops.py`: crops, to look at.

### (1) The wedge-colour ring exceptions: a wedge colour drawn elsewhere, the NEAR/HIGH/FAST highlight

**All 26 exceptions (16 in A, 10 in B) are one colour, 0xF81F.**
- **Where the code draws it:** `DrawAircraftInfo`'s highlight. `HL = color888(255, 0, 255)` is a radius-7 circle about
  the contact plus a NEAR/HIGH/FAST tag, drawn at `x - textWidth - 9`, stacked upward from `y - 4`.
- **Why the checker counts it as a wedge colour:** `WxPalette.h`'s magenta rain level {255, 0, 255}, lit to full by the
  sweep, is exactly 0xF81F. The look's weather set holds that level only dimmed. And no other set of the checker's
  holds the highlight colour.

**In the frames, every exception is part of a highlight.**
- **8 lie on a highlight circle.** A circle here is a centre with ≥ 20 magenta pixels at radius 7 ± 0.75, and a plane
  colour on or beside the centre.
- **18 lie inside a highlight tag's box,** to the left of such a circle, where the code draws the tag.
- **0 lie on neither.**
- **The control, so "neither" can fire:** one 0xF81F pixel was planted on a ring, 0.84 rad outside the mask and more
  than 40 px from every highlight. It reads **neither**, and the 26 still read 8 and 18.

**The mask is excluded.** The nearest exception lies **0.59 rad** outside the mask's edge, and most lie more than
1 rad outside it. Spill past an edge would sit at the edge.

**So (1) is the checker's colour set, not the firmware.** The highlight is a deliberate overlay. The fix belongs in the
checker and is not made here. It waits on a ruling, because it has a cost either way:
- dropping 0xF81F from the wedge set would also blind the checker to a real lit magenta cell outside the wedge;
- excluding highlight pixels by their geometry, the way this script finds them, keeps that sight.

### (2) The 4 of 168 markers without an outline: outside the named set

**The four are two contacts, each seen in two frames.**
- A white dart (0xFFFF), in frames 3 and 5, at r 97-99.
- A yellow dart (0xFFE0), in frames 6 and 8, at r 70-71.

**The special-contact reticle is excluded.** `SpecialColor` is orange, blue or violet, drawn at full brightness. None
of these is white or yellow.

**Partial markers are excluded as the cause.**
- **The checker:** a marker fails when any 8-neighbour has a weather colour of the look.
- **The crops:** each dart is drawn whole, with its black outline. The outline is broken only where something drawn
  **after** it touches the dart.
- **Why it must have been drawn after:** the outline is eight 1 px offset copies, which blacken every 8-neighbour of
  the dart. So nothing drawn earlier can touch it.

**What touches them, read in the frames and found in the code:**

| contact | the touching pixels | the element | drawn after the outline because |
|---|---|---|---|
| white, frames 3 and 5 | 0x0280, a filled r=2 disc at (126, 224) | `DrawScreenIndicator`'s inactive screen dot, `fillCircle(…, 2, color888(0, 80, 0))`. In the frame, the active dot is 0x07E0, r=3, at x 102, and the inactive dots are 0x0280 at x 114, 126 and 138, y 224, as the code places them | the screen indicator is drawn after the whole radar scene |
| yellow, frames 6 and 8 | 0x0280 and 0x0320, the 1 px stroke of a glyph ("V" of a label reading "VS22") | a contact label, `scaleColor(color888(0, 128, 0), brightness)`, which fades to exactly those two | each contact draws trail, label, outline and marker in turn. So a label that touches this dart belongs to a contact drawn later in the loop |

**Both colours are also weather colours of look A,** and plane and label colours too. So the checker reads a screen dot
and a label's stroke as weather. Its `amb` rule exempts a marker whose **own** colour is ambiguous, but not a
**neighbour** whose colour is.

**Is it a look A defect? Not by the ruling's test.** It is not the reticle, and each of the four darts has its outline.
- A later overlay (a label, a screen dot) lying across an outlined dart happens the same way with the layer off.
- On glass, the dart still never meets a cell of its own colour, which is what the outline is for (WD4f).

**The checker's gap, proposed and not made:** a neighbour whose colour is also a plane or label colour reads as
ambiguous, and a marker touched only by such neighbours is counted apart, not failed. This needs predictions and a
ruling. Like (1), it trades sight: a real weather pixel in one of those greens next to a dart would then go unseen.

## CI's anchors pass: the six wx sabotage drivers gain `--anchors` (2026-10-30), frozen before the code

**What happened.** `host-tests` has been red on every head of this branch since `81a4e4c`:
`81a4e4c`, `f1606c3`, `b150310`, `5d5dfcc` and `f3872f2`. It was first read here at `f3872f2`, so it stayed red
across five pushes before anyone looked.
- **The cause is main, not this branch.** Main's #506 (`5850956`) made `run.sh` require every
  `test/host/sabotage_*.py` to answer `--anchors`, and to refuse without running any driver that cannot.
- **CI tests this PR merged into main,** so the six drivers this branch added were refused:
  - `sabotage_wx_legend_html.py`;
  - `sabotage_wx_look_select.py` (since `b150310`);
  - `sabotage_wx_outline.py`;
  - `sabotage_wx_policy.py`;
  - `sabotage_wx_s2.py`;
  - `sabotage_wx_sweep.py`.
- **Nothing else failed.** The `5d5dfcc` log's only FAIL lines are those six, then `HOST TESTS FAILED`.
- **The watcher read the run count, not the verdict.** A green count of runs said nothing about whether one of them
  was red.

**The change: test-only, no firmware, so no image changes** (W5‴ is flashing this branch's image as this is written).
- **`test/host/sabotage_common.py`, byte-identical to main's.** The same blob, so a later merge of main adds nothing
  and conflicts with nothing.
- **Each of the six drivers:**
  - puts its own directory on `sys.path` and imports `sabotage_common as sc`, as main's drivers do;
  - gains an `anchor_entries()` that lists every plant's anchors in the file it plants;
  - gains the dispatch `if sc.wants_anchors(): sys.exit(sc.anchors_mode(...))`.
- **`outline` and `s2` read `<root> <cxx>` from argv.** Under `--anchors` they take the root from their own path
  instead, since `run.sh` passes `--anchors` alone.

| | check | predicted |
|---|---|---|
| **A1** | each driver's `--anchors` on this tree | exit 0, "all present exactly once", at these counts (plants / anchors): `legend_html` 1/1, `look_select` 2/2, `outline` 2/4, `policy` 10/15, `s2` 6/6, `sweep` 4/4 |
| **A2** | the control: each driver's entries, with its first anchor removed from the text in memory | `anchors_mode` returns 1 and names that plant, for all six |
| **A3** | the drivers' own runs, unchanged (`run.sh` in WSL, g++ 13.3) | every one as predicted, as before. `run.sh` fails only on the two rig gaps, as before |
| **A4** | `sabotage_common.py` | its blob sha equals `origin/main`'s |
| **A5** | CI on the pushed head | `host-tests` green; the anchors pass lists the six at A1's counts |

**Outside the set:** stop and report.

### Results for the anchors pass, local (2026-10-30; A1-A4)

| | read | verdict |
|---|---|---|
| **A1** | each driver's `--anchors`: `legend_html` 1/1, `look_select` 2/2, `outline` 2/4, `policy` 10/15, `s2` 6/6, `sweep` 4/4, every one "all present exactly once", exit 0 | **as predicted** |
| **A2** | each driver's entries with its first anchor removed in memory: `anchors_mode` returns 1 and names the first plant, for all six; unmangled, 0 | **as predicted** |
| **A3** | `run.sh` (g++ 13.3.0, WSL) runs `s2` and `outline`: both AS PREDICTED. It does not run the other four, so they were run directly (`CXX=g++`): `policy` 10, `sweep` 4, `legend_html` 1 and `look_select` 2 sabotages, all AS PREDICTED, each real header unchanged. `run.sh` fails only on the two rig gaps (the xtensa block; R0/R0b without Pillow) | **as predicted** |
| **A4** | `sabotage_common.py`'s blob is `09f8af21f6aa`, the same as `origin/main`'s | **as predicted** |
| **A5** | CI on `da08471`: 36 runs, 33 success, 3 skipped, none failed. `host-tests` passes, and its anchors pass lists the six at A1's counts, each "all present exactly once" | **as predicted** |

- **A rig gap in the new worktree, not a result:** the first `run.sh` stopped at the Wi-Fi QR block (exit 2, later
  blocks unrun), because the worktree had no `.pio/libdeps`. ArduinoJson and LovyanGFX were copied in from the board
  worktree's `.pio` (gitignored), and the second run is the one above.
- **The work was done in a separate worktree,** so W5‴'s builds from the board worktree saw no change.

### W5‴'s run (2026-10-30, 15:04-16:57Z; announced 8:04-10:05 AM PDT)

Ten arms, O1 N1 … O5 N5. Every flash, banner and page check passed. The board then went back to `wxlook`, with the
layer on and look A. Graded by `w5ppp_read.py` as frozen (sha256 `40b5b987f5dd`, unchanged since the design).

| arm | lines | p95 median (ms) | resid median (ms) | n median (range) | touches | polls/min |
|---|---|---|---|---|---|---|
| O1 | 11 | 48.4 | -7.9 | 26 (25-30) | 0 | 12 |
| N1 | 10 | 49.9 | -7.65 | 27 (26-28) | 0 | 12 |
| O2 | 11 | 49.6 | -8.7 | 28 (26-30) | 0 | 12 |
| N2 | 11 | 52.4 | -8.7 | 31 (29-33) | 0 | 12 |
| O3 | 10 | 49.9 | -8.35 | 28 (27-30) | 0 | 12 |
| N3 | 11 | 50.4 | -8.0 | 29 (27-30) | 0 | 12 |
| O4 | 11 | 53.3 | -11.8 | 36 (34-37) | 0 | 12 |
| N4 | 11 | 52.2 | -9.2 | 32 (29-35) | 0 | 12 |
| O5 | 11 | 48.7 | -7.9 | 26 (24-28) | 0 | 12 |
| N5 | 10 | 46.85 | -5.9 | 21.5 (18-23) | 0 | 12 |

**The verdict, as the design defines it: INSTRUMENT.**
- **The control** ((O1 + O3 + O5) against (O2 + O4)) found **1** shared bin (n 28: +0.05 ms). The floor is 4.
- **The grade** found 4 shared bins (n 27-30: +0.9, +0.4, +1.6, +1.4), median **+1.15 ms**. It is recorded and not
  graded, because the control failed its floor.
- **No arm was voided:** 0 touches in every window. Every arm polled 12 times a minute, so every window was in the
  active cadence as designed.

**Why the control starved:** the traffic still moved arm to arm, even 10 minutes apart. O4 sat at 34-37 contacts and
N5 at 18-23. With 10-11 lines an arm, a bin rarely holds 3 lines from each side.

**Outside the set, recorded and not graded: an upstream feed gap at the end of N4's window.**
- From about 16:31 to 16:32:30Z the Worker served E2:08 stale Bend tiles: the data's age reached 67-72 s, and one
  `DATA STALE` line came at 16:32:18Z, one second after N4's window closed. The device's polls kept answering.
- **None of N4's window lines carries the flag,** but the last minute's data was ageing.
- **It coincided with T7's `smoke-prod.sh` run** (docs/blip-creds-token-file.md), which sends E2:08's own pair from
  the PC. Its `/v1/blips` for Bend at r=160 returned `503 upstream_unavailable`.
  - The data cannot exclude that the smoke's large tile, through a bandwidth-throttled relay, contributed to E2:08's
    gap.
  - It equally fits an upstream blip.
  - A smoke run inside a board window was a mistake: none will run in one again.
- N4 is graded as frozen, with this beside it. Whether it stands is for the reviewer.

**Not re-run.** The readings go to the reviewer, and the next design waits on that ruling.

## The checker's two gaps, closed as ruled (2026-10-30): frozen before the code

Ruled: "(1) exclude highlight pixels by their geometry, as rp6_cause1.py finds them, not by dropping 0xF81F from the
wedge set ... (2) exclude the screen-indicator dots by their fixed positions, exactly. For label strokes, a neighbour
whose colour is also a label colour reads as ambiguous, and such markers are listed and counted apart, never silently
passed. ... predictions first and sabotages, and re-graded on 10-29's frames before tonight."

**Read from the source before writing this** (through `wx-fb-check.py`'s own colour sets):
- `HL = color888(255, 0, 255)` is 0xF81F. It is wedge-only in both looks, and it is no weather, label or plane colour.
- The screen dots (`DrawScreenIndicator`):
  - one per screen a swipe reaches. `Screen` is { Radar, List, Stats, Connect, Follow } with `SCREEN_COUNT` 5,
    and Follow gets no dot, so there are 4;
  - at x = 120 - (4 - 1) x 6 + 12 x slot (102, 114, 126, 138), y = 224;
  - Radar, slot 0, is active: r 3, `color888(0, 255, 0)` = 0x07E0. The others are r 2, `color888(0, 80, 0)` = 0x0280.
- 0x0280 and 0x0320 are each a weather colour of look A, a label colour (`scaleColor(color888(0, 128, 0))`) **and** a
  plane colour. 0x07E0 is a plane colour only, so the checker today grades the active dot itself as a marker.
- **In every finished RP6 frame of 10-29 (216 dots), each dot's `fill_circle` raster is complete in its colour.**
  - Ten dots have pixels of the same colour just **outside** the raster (weather or label pixels in that green).
  - So "exactly" means: a pixel inside a dot's raster, while the whole raster shows the dot's colour. A pixel of that
    colour outside the raster is never excluded.

**The rules, as they will be written:**
- **(1)** A ring pixel showing 0xF81F outside the mask is excluded from the exceptions, and counted as "highlight",
  when it lies on a highlight or inside a highlight's tag box. Both are found as `rp6_cause1.py` finds them:
  - **on a highlight:** within 7 ± 0.75 px of a centre that has at least 20 of the frame's 0xF81F pixels at that
    distance, with a plane colour on or beside the centre;
  - **inside a tag box:** x from cx - 33 to cx - 9, y from cy - 22 to cy + 3. That box is three 4-letter tags of
    6 px glyphs at `x - textWidth - 9`, stacked up from `y - 4` by 9 px.
  - The circle's radius, the tag offset, the 9 px step, the tag strings and `HL` are asserted from the source.
  - Every other 0xF81F outside the mask stays an exception, so a real lit magenta cell outside the wedge still shows.
- **(2a)** A pixel of a complete screen dot is excluded from every weather test, and a marker that **is** a complete
  screen dot is not a marker. The positions, radii and colours are asserted from the source.
- **(2b)** A marker whose weather-coloured neighbours, after (2a), are **all** label colours too is counted apart and
  listed: frame, position, size, and how many neighbours are label-and-weather. It does not fail and is not passed
  silently. **The cost is accepted and named in the docstring:** a real weather pixel in one of those label greens
  beside a dart goes unseen.

| | check | predicted |
|---|---|---|
| **X1** | the selftest's existing 25 cases | unchanged, all as before |
| **X2** | new cases, each as wanted: **H1** a NEAR highlight (circle and tag) across the middle ring outside the mask, look A: PASS. **H2** CONTROL, a lone 0xF81F on that ring: FAIL. **D1** an outlined dart whose border the slot-2 screen dot covers, drawn after it: PASS. **D2** CONTROL, the same with one 0x0280 pixel at the dot's position and no dot: FAIL. **L1** a 0x0320 label stroke drawn across an outlined dart's border: PASS, with "counted apart 1". **L2** CONTROL, the same stroke in a weather colour that is no label colour: FAIL | all six as wanted |
| **X3** | sabotages in `test/host/sabotage_wx_fb_check.py`, each planted in memory and run through the selftest: **S-hl-colour** (every 0xF81F excluded by colour) | exactly `H2` red |
| | **S-hl-off** (the geometry exclusion gone) | exactly `H1` red |
| | **S-dot-anywhere** (no completeness check) | exactly `D2` red |
| | **S-dot-slot** (the dots placed for `SCREEN_COUNT`, not `SCREEN_COUNT - 1`) | exactly `D1` red |
| | **S-label-pass** (a label-touched marker passed, not counted apart) | exactly `L1` red |
| | **S-label-all** (every weather neighbour read as ambiguous) | exactly `L2`, "no outline, look A" and "the old r=4 disc outline" red |
| **X4** | 10-29's RP6 frames, trustworthy frames only (`--drop-untrustworthy`), the old checker's baseline: A 16 exceptions and 4 of 168 without an outline (FAIL); B 10 exceptions (FAIL); off PASS | **A:** (1) 0 exceptions, 16 counted as highlight. (2) 0 without an outline, 2 counted apart (the yellow dart, frames `m2-f0` and `m2-f2`). The white dart (`m1-f0`, `m1-f2`) neither fails nor is counted apart: its only weather-coloured neighbours are inside the complete slot-2 dot. Verdict **PASS**. **B:** 0 exceptions, 10 counted as highlight, **PASS**. **off:** its TOTAL line unchanged, **PASS** |
| **X5** | the same frames as `replay_read.py` runs them (finished, no drop) | all three still **UNTRUSTWORTHY**: the fixes do not touch how a frame is trusted |
| **X6** | `--anchors` for the new driver | every anchor present exactly once |

- **Reported and not predicted** in X4: the marker, ambiguous and over-weather totals. Removing the active dot from the
  markers and the dot pixels from the weather tests moves them, by amounts not worked out here.
- **Where this differs from the ruling's expected numbers:**
  - the ruling expected "(2)'s 4 failed markers fall to 0 failed, 4 counted apart";
  - the rules as ruled give **2** counted apart. Two of the four are one white dart whose only weather-coloured
    neighbours lie inside a complete screen dot. (2a) excludes them as not weather at all, so nothing ambiguous is
    left to count;
  - counting those two apart as well would treat a known screen dot as a possible label. Said here so the reviewer
    can rule the other way before the result.
- **Outside the set:** stop and report.

**Amended before any code (2026-10-30), D2 alone:**
- **The error:** D2 as frozen above ("one 0x0280 pixel at the dot's position and no dot: FAIL") cannot fail.
  0x0280 is a label colour too, so under (2b) the dart it touches is **counted apart**, not failed. That is the cost
  the ruling accepted.
- **D2 now:** the same frame. Wanted: PASS with "counted apart 1".
- **D1 is sharpened:** PASS with "counted apart **0**". The complete dot is excluded, so nothing is left to count.
- **S-dot-anywhere** (the completeness check dropped) still turns exactly D2 red: the lone pixel is excluded, and the
  count falls to 0.
- **S-dot-slot** turns exactly D1 red: the dot is not found where the plant looks, so its pixels count apart (1).
- Nothing else changes. Caught by working the case through before writing it, not by running anything.

**A second amendment, still before any sabotage has run (2026-10-30):**
- **The miss:** the first amendment's "nothing else changes" was wrong.
- **Why:** D2's "counted apart 1" now comes from the label rule (2b). So **S-label-pass** (a label-touched marker passed
  silently) turns **D2** red as well as L1.
- **S-label-pass:** exactly `L1` and `D2` red.
- **When it was caught:** working through each plant while writing the driver, before the driver had run.
- The other five sabotages are worked the same way and stand as frozen.
- The selftest itself (X1, X2) has run: the 25 cases are unchanged, and the six new ones are each as wanted.

### Results for the checker's two gaps (2026-10-30)

| | read | verdict |
|---|---|---|
| **X1** | the selftest's 25 earlier cases, each as before | **as predicted** |
| **X2** | H1 PASS, H2 FAIL, D1 PASS with counted apart 0, D2 PASS with counted apart 1, L1 PASS with counted apart 1, L2 FAIL | **as predicted** (D2 and D1 as amended before any code) |
| **X3** | `sabotage_wx_fb_check.py`: the unplanted control passes. S-hl-colour exactly `H2`. S-hl-off exactly `H1`. S-dot-anywhere exactly `D2`. S-label-pass exactly `L1`, `D2` (as amended before any run). S-label-all exactly `L2`, "no outline, look A", "the old r=4 disc outline". **S-dot-slot: nothing red**, selftest exit 0. The real checker is unchanged | **five as predicted; S-dot-slot OFF** (below) |
| **X4** | 10-29's RP6 frames, trustworthy only. **A:** (1) 0 exceptions, highlight 16; (2) 0 without an outline, **counted apart 2** (the yellow dart, x 94-100, y 47-57, in `m2-f0` and `m2-f2`), and the white dart neither fails nor is counted apart: **PASS**. **B:** 0 exceptions, highlight 10: **PASS**. **off:** TOTAL line identical: **PASS** | **as predicted** |
| **X5** | the same frames, finished and not dropped (as `replay_read.py` runs them) | all three **UNTRUSTWORTHY**, **as predicted** |
| **X6** | `--anchors`: 6 plants, 6 anchors, all present exactly once | **as predicted** |

**S-dot-slot, off as graded: the selftest cannot see a wrong dot position.**
- **The cause:** the selftest draws its synthetic screen dots from the same `src["dots"]` the checker grades against. A
  plant that moves the positions moves the drawing too, so the synthetic frame always agrees with the checker.
- **The alternative, and why the code excludes it:** that the plant did not apply. The driver asserts every anchor
  once and the copy differs. And the same plant mechanism turned the other five red exactly as predicted.
- **So the only evidence the positions are right is the real frames.** In every finished RP6 frame of 10-29, all 216
  dots were complete at x 102, 114, 126, 138, y 224, the positions the source gives. X4's 33 screen dots and two
  clean white-dart frames come from those positions.
- **The remedy, not made until ruled:** D1 draws its dot at a position transcribed from the frames, independent of
  `src`, so the selftest and the checker can disagree. The driver keeps S-dot-slot's prediction and stays red until
  then.

**Reported, not predicted** (they moved as said they would):
- **A:** markers 168 → 160; ambiguous 295 → 273; over weather 75 → 73; screen dots 33.
- **B**, where (2) is not graded: without an outline 125 → 95, counted apart 30.

**What CI runs:**
- `run.sh` runs the checker's selftest (X1, X2), and the anchors pass covers the new driver (X6).
- The driver's own run, like the other wx drivers', is run by hand.
- Python here is the bench's Windows Python. CI's is Linux, so CI is the authority on X1 and X2 there.

## One synthetic feed, for W5⁗ and K6 (ruled 2026-10-30): frozen before the generator

Ruled:
- **W5⁗:** "one generator on the bench PC, serving the same contacts, tracks and labels to both images in local mode
  ... n is identical by construction, and the control (O against O) must read within ±1 ms. Generated, not recorded:
  no key, no real positions, a public centre."
- **K6:** "the replay proxy answers /blips from a synthetic 60-contact response (from the same generator, re-centred
  like the crop), together with /wx/cref; every other route stays forwarded unchanged ... First say from the code how
  the device reaches 60 contacts (one response, or retention past BLIPS_LIMIT), and make the generator do that."

### How the device reaches 60, from the code

- **On the cloud path it is retention, never one response.**
  - The device asks `/blips` for `limit=40` (`BLIPS_LIMIT`, `AircraftManager.cpp` in the cloud fetch). The comment
    there explains why: a 60-contact request starved TLS handshakes.
  - The Worker clamps `limit` to 1-60 (`proxy/src/blips.ts`), so production answers at most 40.
  - The tracked set grows past one response only by the merge's grace window. A contact missing from a poll stays
    until `now - lastSeen > graceMs`, with `graceMs = clamp(2 x poll interval, 5 s, 30 s)`: 10 s at the active
    5 s cadence.
- **`MAX_AIRCRAFT` (60) cuts each response to its nearest 60.** On the cloud path no response reaches it. A single
  response fills it only on the local feed, which sends no limit.
- **So the K6 generator does what the cloud path does:** it honours the request's `limit=40` and alternates two
  overlapping sets each poll (contacts 1-40, then 21-60). Every contact is absent for at most one 5 s poll, inside the
  10 s grace, so retention holds 60. No response exceeds what production could send.

### The generator: `tools/wx-replay/synth_feed.py`

- **Deterministic from a seed, and from the arm's own start time.** Every arm sees the same contacts, tracks and
  labels at the same offset from its boot.
- **Contacts:**
  - straight constant-speed tracks across the disc, in km offsets from a centre;
  - altitudes spread across every altitude-colour band;
  - dart categories (no rotorcraft or balloon); no emergency squawk.
- **Hex codes in `0x230000-0x2FFFFF`, the non-ICAO range,** so the device settles every enrichment offline
  (`IsNonIcaoAddress`). Not one enrichment, route or photo request leaves for them, so production sees no fake
  airframe.
  - Callsigns are `SYN` and three digits, which `LooksLikeRegistration` does not take for a tail.
  - No hex is in a military range.
- **The centre:**
  - **K6** re-centres on the `/blips` query's own lat/lon, as the crop does. The proxy already sees that query and
    never logs it, and positions exist only in memory.
  - **W5⁗**'s local feed has no query, so it uses a **public centre**: Bend, 44.06, -121.32, the reference tile
    `smoke-prod.sh` uses. E2:08's location is set to it for the session through the config page (`--text-file`, no
    value on argv), held in memory, and restored at the end and in `finally`.
- **No key, no recorded positions, nothing of E2:08's written anywhere.** The PC's and E2:08's LAN addresses stay out
  of every log and record, as in RS1-RS6.

### W5⁗

- **The arms:** as W5‴. Ten alternating arms O1 N1 ... O5 N5 (O = `962ccb7`, N = #445's head), each flashed app-only
  under one trace, with a 3 min wait and a 6 min read. Both images run in **local mode**, the local URL set to the
  generator. N's layer stays off.
- **The schedule n follows:** four plateaus inside each window, 24, 28, 32 and 36 contacts, 90 s each. With about 12
  `[health]` lines a window, each plateau gets about 3 lines per arm and about 15 per image. The floors can then be met
  where live traffic could not meet them.
- **No sun needed.** The feed is the same at any hour, and dimming leaves the framebuffer alone. Not inside an RP6 or
  replay window.

| | check | predicted |
|---|---|---|
| **G1** | n in the windows' `[health]` lines | each line within 1 of a plateau, except lines within 10 s of a step (retention), which are counted and reported |
| **G2** | the control, (O1 + O3 + O5) against (O2 + O4), W5‴'s statistic | within **±1 ms**, over ≥ 4 shared bins |
| **G3** | the grade, N - O | within **±1 ms**, over ≥ 4 shared bins |
| **G4** | touches, cadence | 0 touches. 12 polls a minute in every window (the local feed polls on the same cadence machine) |

### K6

- **One declared arm in a replay-proxy session, its own announced window.**
  - The `wxlook` image, look A, the layer on, the cloud URL set to the proxy.
  - The proxy answers **`/blips`** from the generator (two alternating 40-sets, re-centred on the query) and
    **`/wx/cref`** from the crop, both locally. Every other route is forwarded unchanged.
  - After 2 min for retention to fill, 10 min are read.
- **RS rows extended (RS-K):** in this arm the proxy names both local routes. Its log carries the route name and status
  only: no header, no query, no coordinate. Its scan proves that, as RS3 does.

| | check | predicted |
|---|---|---|
| **K6a** | n in the `[health]` lines | **60** in ≥ 90 % of them |
| **K6b** | heap and feed | `allocFail=0`, `hardFail=0`, no `DATA STALE` in the window |
| **K6c** | frame p95 at n = 60, look A, layer on | between **76 and 86 ms**. The frozen model gives 83.9 (35.9 + 0.800 x 60); W5‴'s layer-off residual of about -8 ms and the outline's 0.1625 ms per contact pull it either side. **What it decides, as ruled:** ≤ 85 ms, look A keeps its outline at every count. Above 85, look A drops the outline above a count set from this measurement with a 2 ms margin, as its own change, and Daniel is told |

**Outside the set, for both:** stop and report. That includes a heap failure at n = 60. The fetch comment records 60
contacts once starving TLS handshakes. If K6b fails, K6c is not read as a frame cost.

## Rulings of 2026-10-30 ~18:10Z, and what they need answered first

Recorded as received (Daniel pasted them):
- **The D0 slot:** no E2:08 window from 19:45Z to 21:45Z, every day, until lifted.
- **The test identity:** production checks leave E2:08's identity. No `smoke-prod.sh` or `watch-upstream.sh` runs under
  E2:08's pair. T7 re-runs under the test identity once its PR lands.
- **Tonight's overnight touch watch** runs to 13:00Z.
- **The checker:** S-dot-slot's remedy (a fixture) and "counted apart by cause".
- **K6 and W5⁗:** amended (real labels for K6; W5⁗ centred on E2:08's own location).

**Tonight, as built (scratchpad, not graded until the run):**
- `night_launch.sh` runs the redo at 06:00:30Z, then `watch_overnight.py`.
- **The watch:**
  - it holds one trace from the redo's exit until 13:00:00Z;
  - it lists every `[touch]` line after RP6's end, verbatim with its UTC time;
  - it names every gap over 2 min in the `[health]`/`[perf]` lines as BLIND, the gap between the two traces included;
  - at 13:00Z it runs `read_mac`, then RS5's checks (the page, and production's server-side record).
- **The touch detector** is the one that fired on W5″, and on 10-29's arm A it finds the 4 lines of the two swipes at
  18:09:11-13Z.
- **A second path, found and fixed before tonight:** the server-side reader (`ae_watch.py`, used by RP3/RS4/RS5) read
  E2:08's id from the Windows variable Daniel removed today. It now falls back to the token file's `blip-device` line,
  never printed. On a past window it reads E2:08's routes again: `/blips` 80 weighted.

### K6 and W5⁗: answers from the code and E2:08's page

**E2:08's page** (names and states only): `infotext` on.
- **Of the label fields only `info-type` is on.** Callsign, operator, speed and the rest are off.
- **`logbook` off, `lb-enabled` off.**

**What K6's enriched synthetic contacts would write, and what clears it:**
- **The logbook.** `NoteContact`, `NoteCountry`, `NoteType`, `NoteOperator`, `NoteAirport` and `ConsiderAircraftOfDay`
  are all gated on `logbookEnabled`, which `lb-enabled` forces on.
  - With both off, as on E2:08 now, nothing is written.
  - Were either on, the writes would reach NVS (namespace `logbook`, a 10-min debounce): no reboot clears them, and the
    hourly leaderboard submit would carry them to production.
  - **So K6 and W5⁗ refuse to start unless both read off.** Only those two booleans are read.
- **RAM only, cleared by the reboot each run ends with (`read_mac`):** the enrichment LRU, each tracked contact's
  enrichment, `todayContacts` and `todayPeak` (no NVS writer), and the photo sprite. The local enrich answer offers no
  photo, so none is fetched.

**Label rows.**
- `LabelLayout` draws a field only when it is enabled and non-empty, at most 3 lines (`labellines::Select`).
- **On E2:08 today:** an enriched real contact draws **1** line (type). An unenriched or non-ICAO one draws **0**.
- **On the factory default** (callsign, type, operator and speed on), a real contact draws **3**.
- **Not decided here.** K6 at E2:08's own settings measures 1 line. The 85 ms decision is for every customer, and the
  default is the worst case. Two routes:
  - **(a)** run K6's arm with E2:08's label fields set to the factory default, and restored after. The original
    booleans are written into the run record before any change, so a crash loses nothing private;
  - **(b)** measure at E2:08's 1 line and add the other two lines' cost from a host measurement.
  - **I recommend (a). It needs a ruling.**

**K6's hexes and the local `/v1/enrich`:**
- **The hexes:** 60 hexes outside `NON_ICAO_RANGES` and the military ranges, in one allocated block.
- **The local answer:** the proxy answers `/v1/enrich` for exactly those 60 hexes. It fills type and operator from
  common real values (B738, A320, A21N, B739, E75L, CRJ9, ...; Southwest, Alaska, United, Delta, American, SkyWest,
  Horizon, ...). Registration and route stay empty (both default off). Callsigns come from the feed, airline-style.
- **Every other route is forwarded unchanged.** The proxy's log counts each route as local or forwarded, by name only.
- **The prediction:** `/v1/enrich` forwarded **0**, and `/v1/photo` forwarded **0**.

**The NEAR/HIGH/FAST highlight share.**
- **From the code:** each frame highlights the nearest, the highest and the fastest contact, so at most 3, whatever
  n is. A contact that is two of them stacks two tags on one circle.
- **The generator keeps the three distinct:** 3 circles and 3 tags every frame, 3 of 60 contacts (5 %).
- **W5‴'s real traffic:** 3 or fewer of n = 18-37 (8-17 %).
- **The per-frame highlight cost is the same in both.**

**W5⁗:**
- **The centre:** E2:08's own location, read from its page into memory only. Never printed, logged or written, and
  E2:08's config is not touched (as ruled, the same privacy as K6's re-centring).
- **Does anything N adds scale with label rows? No.**
  - `LabelLines.h`, `AircraftInfoFields` and `LabelLayout` are unchanged since `962ccb7`.
  - N's per-frame additions (the outline, the layer push, the sweep over weather, the span recording) all return
    early unless the layer is shown: `DrawWeatherUnder`'s first test, `WxOutlineNow`, and `DrawSweepOverWeather`'s
    first test.
  - In local mode `WxEnabled()` is false.
  - **So W5⁗ keeps the non-ICAO hexes:** no enrichment at all, and nothing to answer locally.

### The checker's follow-ups, frozen before the code

**The fixture.** `test/host/fixtures/wx_screen_dots.json`, measured from 10-29's frames, not from the source:
- the frames: every finished RP6 frame (A, B and off: 54);
- the scan: every candidate centre in rows 218-230 and r in {2, 3}, whose `fill_circle` raster is wholly one dot
  colour;
- the keep rule: positions in ≥ 90 % of the frames.

| | check | predicted |
|---|---|---|
| **F1** | the fixture's positions | exactly 4: (102, 224, r 3, 0x07E0), (114, 224, r 2, 0x0280), (126, 224, r 2, 0x0280), (138, 224, r 2, 0x0280), each in 54 of 54 frames (216 instances). Any other candidate in under 10 % of the frames. The fixture's sha256 is recorded here when it is written |
| **F2** | the selftest's D1 and D2 | drawn from the fixture, not from `src` |

**Counted apart, by cause.** Every marker whose pass depends on an excluded neighbour is listed and counted apart by
what touched it:
- **screen dot:** a weather-coloured neighbour inside a complete dot;
- **label:** every remaining weather-coloured neighbour is also a label colour;
- **highlight:** 0xF81F is no weather colour, so the highlight can never be a marker's weather neighbour. Its column
  is 0 by construction. Its exclusions are counted in (1).

A marker with both causes is listed with both, and counted once in the total. "0 without an outline" is printed beside
the counts by cause.

| | check | predicted |
|---|---|---|
| **C1** | the selftest | D1: counted apart by screen dot 1. D2: by label 1. L1: by label 1. Every other case as before |
| **C2** | 10-29's frames, trustworthy only | **A:** (1) 0 exceptions, highlight 16. (2) 0 without an outline; counted apart **4**: screen dot 2 (the white dart, `m1-f0`, `m1-f2`), label 2 (the yellow dart, `m2-f0`, `m2-f2`), highlight 0. **PASS.** **B:** (1) 0, highlight 10, **PASS** ((2)'s counts reported). **off:** unchanged, **PASS** |
| **C3** | the same frames, not dropped | all three **UNTRUSTWORTHY** |
| **C4** | the sabotages | S-hl-colour exactly `H2`. S-hl-off exactly `H1`. S-dot-anywhere exactly `D2` (it reads screen dot 1, not label 1). **S-dot-slot exactly `D1`** (the original miss stays on record; with the dots drawn from the fixture, the checker's moved positions no longer agree). **S-dot-slot′:** slot 2 moved 1 px in a copy of the fixture, exactly `D1`; **its control**, the copy unmoved, nothing red. S-label-pass exactly `L1`, `D2`. S-label-all exactly `L2`, "no outline, look A", "the old r=4 disc outline". **S-dot-silent** (a dot-touched marker passed and not counted) exactly `D1` |
| **C5** | `--anchors` | every anchor present exactly once |

**Outside the set:** stop and report.

**F1 amended before the scan ran (2026-10-30):**
- **The error:** the scan as frozen also counts the r 2 discs that fit wholly inside the active r 3 dot (centred 1 px
  either side of it). Those would appear in every frame, so F1's "exactly 4" could not come true.
- **The rule added, before any frame was scanned:** a candidate is kept only if no other candidate of the same colour
  in the same frame has a raster that contains its raster (the maximal discs).
- F1's prediction is unchanged.

### Results for the checker's follow-ups (2026-10-30)

| | read | verdict |
|---|---|---|
| **F1** | the scan (`measure_dots.py`, scratchpad) over 54 finished frames kept exactly 4 positions: (102, 224, r 3, 0x07E0), (114, 224, r 2, 0x0280), (126, 224, r 2, 0x0280), (138, 224, r 2, 0x0280), each in 54 of 54 frames (216 instances). Every other candidate is a weather blob at x 170-173, in at most 2 frames. `test/host/fixtures/wx_screen_dots.json`, sha256 `bf89c2ad053e0781ff92b366b22809ba0a5c06185b948bf521b8714421c61628` | **as predicted** (with the maximality rule amended in before the scan) |
| **F2** | D1 and D2 draw their dots from the fixture (`fixture_dots()`), never from `src` | done |
| **C1** | the selftest: D1 counted apart by screen dot 1, D2 by label 1, L1 by label 1; every other case as before | **as predicted** |
| **C2** | 10-29's frames, trustworthy only. **A:** (1) 0 exceptions, highlight 16; (2) 0 without an outline, **counted apart 4: screen dot 2** (the white dart, frames 3 and 5, `m1-f0`/`m1-f2`), **label 2** (the yellow dart, frames 6 and 8, `m2-f0`/`m2-f2`), highlight 0; **PASS**. **B:** (1) 0, highlight 10, **PASS** ((2): 95 without an outline, counted apart 30, all label). **off:** unchanged, **PASS** | **as predicted** |
| **C3** | the same frames, not dropped | all three **UNTRUSTWORTHY**, **as predicted** |
| **C4** | the sabotages: S-hl-colour `H2`; S-hl-off `H1`; S-dot-anywhere `D2`; **S-dot-slot `D1`**; S-dot-silent `D1`; S-label-pass `L1`, `D2`; S-label-all `L2`, "no outline, look A", "the old r=4 disc outline"; **S-dot-slot′ `D1`**, **its control nothing red**. The real checker and fixture unchanged | **as predicted** |
| **C5** | `--anchors`: 9 plants, 9 anchors, all present exactly once | **as predicted** |

- **Run on two Pythons:** the selftest and C5 also ran under WSL's Python 3.12.3, with the same result.
- **S-dot-slot's first run (nothing red) stays on record above.** It turns `D1` red only now, because the selftest no
  longer draws from the positions the checker grades against.
- **Tonight's redo is graded both ways:** by this checker, and by the one before `1494bcd`, which `wt-anchors` holds
  as blob `a8d06e46e598`.

## Rulings of 2026-10-30 ~18:25Z: K6's labels, and #510's --control

**K6's labels: route (a)**, ruled: "Measure what customers run, through the draw path itself, not extrapolated."

**The factory default, from `AircraftInfoFields.cpp` and `LabelLines.h`:**
- Five fields ship on: callsign, type, operator, ground speed, barometric altitude.
- At most 3 lines draw, by `PRIORITY` (type, callsign, barometric altitude, speed, then the table's order).
- **So a default contact draws type, callsign and barometric altitude.** Operator ranks below the 3-line cap and is
  not drawn.

**What each synthetic contact fills:**
- callsign and barometric altitude from `/blips`;
- type, and operator as ruled, from the proxy's local `/v1/enrich`.

**K6's run, as ruled:**
- **Before the arm:** the run record holds E2:08's 16 label fields' on/off states (names and states only).
- **For the arm alone:** the factory default is set (5 on, 11 off).
- **At the end, and in `finally`:** the recorded states are restored, read back, and one boolean is printed:
  `label fields as before`.
- **The announcement carries the manual undo:** "If the run dies, the record names E2:08's label fields and their
  states; re-tick them on its page."

### #510's --control: the seven drivers, frozen before the code

- **The contract** (`sabotage_common.control_mode`, #510): the driver's own unplanted run, each suite's count checked
  against its `CONTROL_TABLE`.
- **Every one of the seven suites prints `ok` lines and no count line.** Measured in WSL (g++ 13.3, Python 3.12.3),
  each built and run as its driver builds and runs it:

| driver | suite | count |
|---|---|---|
| `sabotage_wx_fb_check` | `wx-fb-check.py` (the selftest) | ok 31 |
| `sabotage_wx_legend_html` | `test_wx_legend_html` | ok 8 |
| `sabotage_wx_look_select` | `test_wx_look_select` | ok 2 |
| `sabotage_wx_outline` | `test_wx_outline` (on the real `src`) | ok 3 |
| `sabotage_wx_policy` | `test_wx_policy` | ok 27 |
| `sabotage_wx_s2` | `test_wx_s2` (on the real `include`) | ok 10 |
| `sabotage_wx_sweep` | `test_wx_sweep` | ok 5 |

**Each count lives in one place,** a constant read by both `main()` and `CONTROL_TABLE`.
- **`main()`'s own unplanted run checks it too:** a count off is the rig (exit 2), not a pass.
- **`outline` and `s2` have no unplanted run in `main()` today.** They gain one, before their plants.

| | check | predicted |
|---|---|---|
| **Z1** | each driver's `--control`, under #510's `sabotage_common` | `CONTROL <driver>: 1 suite(s), all as the table`, exit 0, at the counts above |
| **Z2** | each driver's own run | as before: every sabotage as predicted, exit 0. Its unplanted count is now checked too |
| **Z3** | the control's own control: a copy of each driver with its count one too high | `1 OFF`, exit 1, for all seven |
| **Z4** | when main is merged after #510 lands | `test/host/sabotage_common.py` conflicts add/add. This branch's copy is main's pre-#510 blob (`09f8af21f6aa`), so **main's is taken whole**. The seven get the `if sc.wants_control():` dispatch, before `--anchors`. `run.sh`'s control pass lists the seven as all as the table |

**Until then:** a red `host-tests` whose only FAILs are the seven "has no --control mode" lines is expected. Each report
says so.

**Outside the set:** stop and report.

### Results for the seven drivers' --control, before the merge (2026-10-30)

| | read | verdict |
|---|---|---|
| **Z1** | each driver's `control()` and `CONTROL_TABLE`, run through **#510's own** `control_mode` (its `sabotage_common.py`, blob `a27f8772a313`, loaded from outside the repo in place of this branch's pre-#510 copy). In WSL, g++ 13.3.0, Python 3.12.3: all seven read `1 suite(s), all as the table`, exit 0 | **as predicted** |
| **Z2** | each driver's own run, its unplanted count now checked by `main()` from the same constant: all seven exit 0, every sabotage as before, every real header unchanged | **as predicted** |
| **Z3** | each table with its count one too high: all seven read `1 OFF`, exit 1 | **as predicted** |
| **Z4** | the merge of main after #510 lands | waits on #510 |

- **The dispatch is not wired yet.** This branch's `sabotage_common.py` has no `wants_control`, so wiring it now would
  break every normal run of these drivers, and `run.sh` runs two of them.
- **It goes in at the merge**, as Z4 says. Until then, a red `host-tests` whose only FAILs are the seven
  "has no --control mode" lines is expected.

### Z4: #510 on main, merged (2026-10-30)

#510 landed at 18:21:23Z (`31cb44c`), and #445 read CONFLICTING. GitHub runs no PR CI on a conflicting PR, so the
watcher read **NO CI** on `4aefbec` and stopped, as it should.

| | read | verdict |
|---|---|---|
| **Z4** | **The merge:** its only conflict was `test/host/sabotage_common.py`, add/add, and **main's was taken whole** (blob `a27f8772a313`). `run.sh` auto-merged. **The seven** got the `sc.wants_control()` dispatch before `--anchors`; `outline` and `s2`'s argv test now reads it too. **Both passes, every driver, in WSL** (g++ 13.3.0, Python 3.12.3): every `--anchors` all present exactly once; every `--control` all as the table, the seven included, except main's `sabotage_wx_towns.py`, which SKIPs for its stated reason (the Census archive). `sabotage_controls_control.py` exit 0. `outline` and `s2` run as before | **as predicted** |

**Z4 in CI** (`db557f3`, every run finished): 36 runs, 33 success, 3 skipped, none failed.
- `host-tests`' control pass lists the seven as `1 suite(s), all as the table`.
- 25 drivers: 24 run, 1 skipped (main's towns driver). `ALL HOST TESTS PASSED`. #445 reads CLEAN and MERGEABLE.

### The generator, built (`tools/wx-replay/synth_feed.py`; not graded until a run)

**What it does, as designed above and amended:**
- one deterministic feed;
- W5⁗'s non-ICAO contacts on its n schedule;
- K6's 60 enrichable contacts, alternating two 40-contact sets under the request's limit, with a local
  `/v1/enrich` for exactly those hexes;
- contacts 0, 1 and 2 always the nearest, the highest and the fastest;
- circular tracks that never leave the disc.

**Its selftest** reads the non-ICAO and military ranges from `src/SpecialAircraft.cpp`, and passes its 12 checks.
**Shown able to fail:** three planted breaks, each turning exactly its own check red.
- K6's hexes moved into the non-ICAO range;
- the fastest contact slowed;
- the schedule shifted a plateau.

**Next:**
- the proxy's K6 routes (`/blips` and `/v1/enrich` answered locally, logged by route as local or forwarded);
- the two drivers (the label fields recorded, set and restored; the logbook and leaderboard refusal; W5⁗'s local-mode
  switch and its restore).

### The proxy's K6 routes: frozen before the code

**`tools/wx-replay/proxy.py --synth-k6`.**
- Without the flag, nothing changes: the RP6 sessions run as before, and only `/wx/cref` is answered locally.
- **With it:**
  - **`GET /blips`** is answered from the generator, re-centred on the query and honouring its `limit`. The query is
    held in memory for that request only.
  - **`GET /enrich/{hex}`** is answered locally for exactly K6's 60 hexes, and forwarded for any other hex.
  - **Every other route** is forwarded unchanged.
  - **The log** gains one disposition, `synth`, inside its fixed fields. `STATUS` adds `blips_synth`,
    `blips_forwarded`, `enrich_synth` and `enrich_forwarded`.

| | check | predicted |
|---|---|---|
| **P1** | the selftest's earlier cases | unchanged, all pass |
| **P2** | new selftest cases, with a synth proxy over the stand-in upstream | `/blips`: 200, `v` 1, 40 rows, nothing reaches the stand-in. A second `/blips` carries the other set (its first row is contact 20). `/enrich/<a K6 hex>`: 200, type and operator filled, nothing forwarded. `/enrich/abcdef`: forwarded (the stand-in sees it). The log holds `blips synth`, `enrich synth` and `enrich forwarded` lines, all fixed fields, with no coordinate, query or header. `STATUS` counts `blips_synth=2 enrich_synth=1 enrich_forwarded=1` |
| **P3** | `sabotage_proxy.py`: its existing plants | as before |
| **P4** | a new plant, **S-synth-leak**: K6's own hexes forwarded, not answered | exactly the case "nothing forwarded for a K6 hex" red |

**Outside the set:** stop and report.

### Results for the proxy's K6 routes (2026-10-30)

| | read | verdict |
|---|---|---|
| **P1** | the selftest's earlier cases, all pass | **as predicted** |
| **P2** | the new cases, all pass. `/blips` gives 40 rows with nothing forwarded, then the other set (its first row is contact 20). A K6 hex's enrich is answered locally, and `abcdef`'s is forwarded. The log reads `blips synth` ×2, `enrich synth`, `enrich forwarded`, in fixed fields, with no coordinate, query or header. `STATUS` reads `blips_synth=2 blips_forwarded=0 enrich_synth=1 enrich_forwarded=1` | **as predicted** |
| **P3** | `sabotage_proxy.py`: the unplanted control passes (it now copies `synth_feed.py` beside its copy), and all 8 existing plants turn the selftest red | **as predicted** |
| **P4** | **S-synth-leak**: the selftest exits 1, but with **`KeyError: 't'`** and no FAIL line, not with exactly the named case red | **OFF** |

**P4, off as graded: the cause is the selftest, not the proxy.**
- **The mechanism:** the new case reads `je["t"]` **before** `check()`. So when the plant forwards a K6 hex's enrich, the
  stand-in's reply has no `t`, and the selftest dies on the lookup instead of failing the one case.
- **The alternative, excluded:** that the plant did not apply. The driver asserts the needle once and the copy
  changed, and the crash is in exactly the line the plant redirects.
- **The remedy, not made until ruled:** read the fields inside the check (`je.get("t")`), so a wrong answer is a FAIL
  line, not a crash. The plant is then predicted to turn exactly that case red.

**CI on `94e8631`** (every run finished): 36 runs, 33 success, 3 skipped, none failed. `host-tests` passed.

### W5⁗'s local feed, built (`tools/wx-replay/local_feed.py`; not graded until a run)

**What it does:**
- **Requests:** it answers `GET /data/aircraft.json` for E2:08 alone. Any other client gets 403 and any other path 404.
  Nothing is forwarded anywhere.
- **The feed:** `synth_feed.Feed("w5", 36)` on the schedule from each arm's start (the `ARM` command).
- **The centre and range** arrive on stdin (`CENTRE`) and live in memory only. Until they arrive, every request
  gets 503.
- **The log** is five fixed fields: time, `aircraft.json`, served/refused/missing, status and n. No coordinate, query
  or address.

**Tested:**
- **Its selftest:** 8 cases, passing. While writing it, two cases first failed on a race: the handler replied before
  noting the request. It now notes first, so the count is never behind the reply.
- **Shown able to fail:** three plants in memory each turned their own case red: the allow-list dropped, a coordinate
  in the log, the arm's clock ignored.

**E2:08's starting state, read today (names and booleans only):** `data-source` cloud, `local-url` empty.
- So W5⁗'s restore is `data-source` back to cloud and `local-url` cleared. No private value is held anywhere.
- **W5⁗ refuses to start unless both still read so,** and the logbook and leaderboard read off.

**CI on `24eb1b8`** (every run finished): 36 runs, 33 success, 3 skipped, none failed. `host-tests` passed.

**G4 amended before anything ran (2026-10-30):**
- **The error:** G4 as frozen ("12 polls a minute in every window: the local feed polls on the same cadence machine")
  is wrong.
- **What the code says:** `CurrentPollIntervalMs()` applies the active/idle/night cadence to the cloud source only.
  The local source polls every **1000 ms** (`LOCAL_FETCH_INTERVAL`, `AircraftManager.cpp`'s source setup).
- **G4 now:** 0 touches, and **about 60 polls a minute** in every window, on both images.
- **What else follows:**
  - the windows' placement at boot + 3 min, which kept them inside the cloud's active cadence, is moot in local mode.
    It stays, so the arms keep W5‴'s timing;
  - at boot, local mode prints `[source] local receiver: <URL>`, so W5⁗'s traces hold the PC's LAN address beside
    E2:08's own. Traces stay out of the repo, and are never quoted.
- **When it was caught:** reading the poll code to build the driver, before the driver existed.

### W5⁗'s and K6's drivers, built (scratchpad; not graded until their runs)

| file | sha256 (12) | what |
|---|---|---|
| `w5pppp_run.py` | `351f7cfef7d8` | W5‴'s arms on the local feed. Refuses unless the session is clear of the D0 slot and the overnight watch, and the start state holds (wxlook, layer on, look A, logbook off, leaderboard off, source cloud, local-url empty). Location and radius are read into memory for the feed. local-url, then source local. Each arm `ARM`s the feed. The restore runs at the end and in `finally`, and is read back as "feed source as before" |
| `w5pppp_read.py` | `ce17ce7313d9` | W5‴'s statistic, control and floors. VOID polls band 54-66 (G4 as amended). G1 (n against the plateau; lines within 10 s after a step transitional). Derived by `make_w5pppp_read.py` (`57a839b711ee`). Its inherited selftest passes |
| `k6_run.py` | `87e6ee89b09c` | `replay_redo.py`'s RC1, RS1-RS3 and RS5, with the K6 arm in place of RP1/RP2/RP6. The proxy runs with `--synth-k6`, then `MODE fresh`. Refuses unless the logbook and leaderboard are off and the window is clear of both blocked windows. The label fields are recorded, set to the source's default, and restored at the end and in `finally` (never raising there). The read is 10 min after 2 min of retention. Derived by `make_k6.py` (`5dc88ac5b9d6`) |
| `k6_read.py` | `20f8acbb87df` | K6a-K6c, the touch gate, RS-K (enrich and photo forwarded 0 at the clear), "label fields as before". Its `[health]` pattern parses all 20 lines of a W5‴ trace |

**A count corrected (not a prediction):**
- **The error:** the 18:25Z section above says "E2:08's 16 label fields". **There are 15** (`AircraftInfoFields.cpp`'s
  table). The 16th was `infotext`, the master switch, which is not a field.
- **How it was found:** the generated driver asserted 16 and would have stopped at the start, a rig failure.
- **The fix:** the driver now holds no count. It refuses unless the page's label fields and the source's are the same
  set.

**When they can run** (the blocked windows are checked in UTC by both drivers):
- **The free span:** between the overnight watch's end and the D0 slot, roughly 13:10Z-17:40Z for W5⁗ (about
  2 h) and 13:10Z-18:55Z for K6 (≥ 50 min), or after 21:45Z.
- **Each in its own announced window.**
- **First:** `wt-wxdevice` is fast-forwarded to this branch's head once the overnight watch ends, so N, the proxy and
  the feeds are #445 as it now stands.

**The D0 hold, lifted (ruled 2026-10-30 ~21:05Z):**
- D0 is done: production is `31cb44c`. Nothing changed for devices beyond the inert basemap route and #499's UK code.
- **The daily 19:45-21:45Z hold on E2:08 is lifted.** D4's production deploy gets its own slot later.
- **The two drivers now block only tonight's RP6 redo and overnight watch** (2026-10-31 05:55-13:05Z), a dated
  interval. D4's slot is added when it is sent.
- **New hashes:** `w5pppp_run.py` `a75bd29d5f3b`, `k6_run.py` `7871627d386f` (from `make_k6.py` `04831d2eaba4`).
- Everything else stands, T7 included: it still waits on the test identity.

## The RP6 redo and the overnight touch watch (2026-10-31, 06:00-13:09Z; announced 11 PM-6 AM PDT)

**The redo** (`REPLAY-session-20261031T0600Z`): window opened 06:00:30Z, the driver done at 06:54:36Z. Every step ran:
- RC1, RS1, RS2, the override set;
- RP1, RP2;
- the three RP6 arms, 6 moments each, every frame finished;
- RS5 (cleared, the 5 min after, the server-side record);
- the recovery, RS3's scan, the proxy stopped.

It ended inside its 85 min ceiling because the steps were done.

Graded by `replay_read.py` as frozen (`a3e39089a5d5`). It loads `wt-wxdevice`'s checker, which is the new one
(`acee925`, blob `bac9f35bce1e`):

| | read | verdict |
|---|---|---|
| RC1, RP1, RP2, RP3, RP4 | as the reader states them (RP1: S-old not drawn, 0 rebuilt; RP2: replaced, 1 rebuilt, weather drawn; RP3: 36 `[perf]` lines, median 12 polls; 50 `/blips` points through the proxy) | **as predicted** |
| RS1-RS5 | RS3's scan: 83 files, the key, the id and the address not found, the log in fixed fields only. The proxy stopped and its port refuses. The PC's own request got 403. Production recorded E2:08 through the proxy. `cloud-url` blank after, and production's `/blips` in the 5 min after | **as predicted** |
| **RP6 A** | **PASS**, 18/18 frames finished, 0 touches | **as predicted** |
| **RP6 B** | **UNTRUSTWORTHY**, 18/18 finished, 0 touches | **OUTSIDE THE SET** |
| **RP6 off** | **PASS**, 18/18 finished, 0 touches | **as predicted** |

**RP6 B, outside the set: the cause, read in the frames.**
- **Two of B's 18 frames** (`m1-f2` and `m4-f2`) show the beam's head as **two blobs**, so the wedge locator refuses them,
  as written.
- **The beam's head** is a filled r 2 disc in 0xAFF5, drawn at the disc's edge (r ≈ 120). The outer range ring (r 119)
  crosses it.
- **Near the bottom of the screen, the ring's 1 px line cuts the head clean in two:**
  - `m1-f2`: 10 px at y 238 and 3 px at y 236;
  - `m4-f2`: 8 px at y 237 and 8 px at y 235.
  - Each pair is separated by one ring row, at the same x.
- **So the instrument refuses an angle where the ring bisects the head.** It is not a frame defect. A and off did not hit
  that angle this time.
- **With those two frames dropped, B grades PASS:** (1) 0 ring exceptions. (2) is not graded in look B.
- **The remedy, not made (it needs predictions and a ruling):** the locator counts head-coloured pieces as one head
  when only ring pixels separate them.

**Graded by both checkers, as ruled:**

| arm | the old checker (`a8d06e46e598`, before `1494bcd`) | the new checker (`bac9f35bce1e`, `acee925`) |
|---|---|---|
| A | **FAIL**: (1) 94 ring exceptions, all "a wedge colour outside the wedge"; (2) 1 without an outline | **PASS**: (1) 0, **highlight 94**; (2) 0 without an outline, counted apart 0; screen dots 72 |
| B, not dropped | UNTRUSTWORTHY | UNTRUSTWORTHY (the head split, above) |
| B, dropped | **FAIL**: (1) 69 | **PASS**: (1) 0, **highlight 69**; (2) not graded, 8 counted apart (all label) |
| off | PASS | PASS |

**RP6's two causes, confirmed on the redo's own frames:**
- **(1) The ring exceptions are the NEAR/HIGH/FAST highlight.** Every one of the old checker's 94 (A) and 69 (B)
  exceptions is a pixel the new checker sets apart as highlight, by geometry. The counts match exactly.
- **(2) The old checker's one marker without an outline in A is the active screen dot**, not a dart: frame 0, x 99-105,
  y 221-227, 37 px, which is the r 3 dot at (102, 224) exactly. The new checker does not grade a complete screen dot as
  a marker; it is among its 72 screen dots, 4 a frame. No dart in A passes by an exclusion (counted apart 0).

**The overnight touch watch** (`watch_overnight.py`, trace `trace-overnight-2026-10-30-2354.log`):

| | read | verdict |
|---|---|---|
| **touch events** after RP6's end (06:39:01Z) to 13:00:00Z | **0** | **as predicted** |
| **liveness** | 5,692 periodic lines, **no BLIND span** over 2 min, the gap between the two traces included | the 0 is not blind |
| **after 13:00Z** | `read_mac` exit 0. The page: layer on, look A, `cloud-url` blank. Production's record shows E2:08's own `/blips` (5 points in 13:01-13:06Z) | **as ruled** |

**CI on `484a789`, red, and not from this branch (2026-11-02):**
- **The totals:** 36 runs, 32 success, 3 skipped, **1 failure**: `host-tests`. Its only FAIL is "the WXC1 decoder test did
  not compile".
- **The diagnostic:** `test_wx_crop.cpp:47:51`, `-Werror=mismatched-new-delete`, on a runner whose `Image:` line reads
  **`ubuntu-26.04` (g++ 15)**.
- **The file is main's (#429) and byte-identical on both** (blob `c24c7444c813`). Main's last green `host-tests`
  (`4763f4d`) ran on `ubuntu-24.04`. Every workflow asks for `ubuntu-latest`, which GitHub is moving to 26.04 run by run.
- **The same diagnostic** once failed under g++ 11.4. Its exemption lapsed when CI settled on 13.3.
- **`run.sh` exited 2 at "== WxCrop ==",** so every later block is **unrun on g++ 15**, not passed: the wx sweep, policy
  and legend suites, the anchors and control passes. This run says nothing about them.
- **Not fixed here.** It is main's test, and every PR and main will meet it as the image rolls out. Raised for a ruling:
  - pin `runs-on: ubuntu-24.04` for `host-tests`;
  - make the test compile under g++ 15 in main (its replacement `operator new`/`delete` pair);
  - or both.

## Rulings of 2026-11-04 ~04:45Z (read from `484a789` and `2ff8c3d`)

Recorded as received (Daniel pasted them):
- **The redo and the watch: accepted.** Every row as predicted except RP6 B. Its UNTRUSTWORTHY verdict stays on record
  with its cause (the outer ring at r 119 bisects the beam's head in `m1-f2` and `m4-f2`).
- **RP6 B's head: remedy approved, predictions first.** The fix, its control, its sabotage, then a re-grade of the
  redo's frames and 10-29's. Predicted by the ruling: B PASS on all 18; A and off unchanged. With that, RP6 is complete.
- **P4: remedy approved.** Read the fields inside the check (`je.get`), and re-register P4 with the miss kept.
  - **A rule for every selftest of mine from now:** a case fails by its own FAIL line. A crash is an instrument
    failure, never a pass or a red.
- **"Counted apart": settled** (ruled 10-30, done in `acee925`). Nothing is open there.
- **CI red on 26.04: not #445's.** Ruled (pinned images, the test fixed, `run.sh` continuing past a failed block) and
  assigned to Weatherscope's follow-up PR.
  - **Until it lands:** a red run whose only failure is "the WXC1 decoder test did not compile" is recorded as the known
    image issue. No other failure is read past.
- **K6 and W5⁗: go.** W5⁗ now, K6 after the P4 fix, each in its own window announced in Pacific time (PST since 11-01).
- **`records-device`:** when the map server's mint script adds it to the token file, the production-record reader reads
  `records-device` if present, else `blip-device`, and never prints it. Daniel removes `blip-key` and `blip-device` only
  when #513 says so.

**W5⁗'s window:** announced as 8:58 PM to about 11:15 PM PST (Nov 3). The driver actually opened at **04:51:09Z
(8:51 PM PST)**, 7 min before the announced start. It is recorded here, not corrected after the fact. Its results
follow when it ends.

### RP6 B's head: frozen before the code

**The fix, in `wedge_mask`:**
- The head is still found as 8-connected pieces of the head colour.
- **Two pieces are one head when a single ring pixel is 8-adjacent to a pixel of each,** that pixel showing its own
  ring's colour (it sits on a ring's raster, in that ring's colour). Pieces join transitively.
- **Nothing else joins.** That means no other colour, no ring-coloured pixel off a ring, and no path of more than one
  pixel.
- The centroid is still taken over the head's own pixels. A bridge pixel is never part of the head.

**Why exactly one pixel:**
- The device's rings are `drawCircle` 1 px lines. In `m1-f2` and `m4-f2` the two pieces lie one ring row apart, at the
  same x.
- A longer bridge along a ring would join any two heads that touch it. M5's two heads, 1.5 rad apart, both touch the
  outer ring.

**The selftest's own raster, read as a design aid (`head_split_explore.py`, scratchpad; it reads no capture):**
- Over 3,600 beam angles, the outer ring cuts the drawn head into 2 pieces at **406** angles, and every one of those
  pairs has ring bridges.
- At θ = −3.03 (0.11 rad from the cases' default of π) the pieces are 3 and 5 px, with 5 bridging ring pixels.
- θ = π itself is not split. That is why no existing case met this.

| | check | predicted |
|---|---|---|
| **J0** | the selftest's 31 existing cases | unchanged, all as before. **M5 two heads** stays UNTRUSTWORTHY, "2 blobs" (no single pixel touches both) |
| **J1** | new case: look A, the beam at θ = −3.03, its head cut in two by the outer ring | **PASS**; the locator line names one head at the disc's edge |
| **J2** | new case, its CONTROL: the same frame with the bridging ring pixels painted black (0x0000), so a non-ring pixel separates the pieces | **UNTRUSTWORTHY**, "the beam's head: 2 blobs" |
| **J3** | sabotage **S-head-join-off** (the join removed), in `sabotage_wx_fb_check.py` | exactly `J1` red. The same planted copy run on the redo's B frames `m1-f2` and `m4-f2` reads **UNTRUSTWORTHY**, "2 blobs", for both |
| **J4** | sabotage **S-head-join-any** (a bridge of any colour) | exactly `J2` red |
| **J5** | the driver's `--control` and `--anchors` | `OK_COUNT` 33 (31 + J1 + J2), all as the table; every anchor present exactly once |
| **J6** | the redo's frames, as `replay_read.py` runs them (finished, not dropped) | **B: PASS on all 18**, (1) 0 exceptions; its highlight and counted-apart totals reported, not predicted. **A: unchanged**, PASS, (1) 0, highlight 94; (2) 0 without an outline, counted apart 0. **off: unchanged**, PASS |
| **J7** | 10-29's frames | **Not dropped:** all three still UNTRUSTWORTHY. Their other untrustworthy frames trip the ring-coverage check (9 / 5 / 4), which the fix does not touch. **Trustworthy only:** B and off unchanged (no B or off frame tripped on the head). **A** holds the one "2 blobs" frame, and either: **(i)** its pieces are separated only by a ring pixel, so it joins and is graded, and A is predicted still PASS, with its changed counts reported and the frame named; or **(ii)** they are not, so it is refused as before and A is unchanged. Which branch is reported, with the pixels between the pieces |

**Outside the set:** stop and report.

### P4, re-registered (the miss kept): frozen before the code

**P4's miss stays on record:** S-synth-leak crashed the selftest (`KeyError: 't'`) instead of failing its case.

**The fix, as ruled:**
- Every K6 case reads its fields inside the check: `.get`, and a body that is not JSON reads as `{}`. So a wrong answer
  is a FAIL line, never a crash.
- **`sabotage_proxy.py` applies the new rule:** a plant whose copy writes a traceback is **BAD** (an instrument failure),
  never red. The 8 earlier plants each turned red by FAIL lines on their last run (`proxy-sab.out`). So they are
  predicted to stay `ok`.

**One amendment to the ruling's expected result, worked from the code before any run:**
- **The ruling expects** "S-synth-leak turns exactly its own case red". Read from the code, the plant reaches four
  cases:
  1. **"nothing forwarded for a K6 hex"**, its own case.
  2. **"the K6 log"** compares the whole log, dispositions included. Under the plant the K6 hex's line genuinely reads
     `enrich forwarded`. The case observes the leak itself.
  3. **"STATUS counts each route"**, likewise: `enrich_synth=0 enrich_forwarded=2` is the leak, counted.
  4. **"any other hex's enrich is forwarded"** reads `len(seen) == 1` across the whole run. The leak's own forward makes
     it 2. That is a **cascade**: abcdef was forwarded correctly.
- **Fixed alongside `.get`:** case 4 now reads its own request. The stand-in sees exactly one new request, and it is
  `/enrich/abcdef`.
- **Not changed:** cases 2 and 3. Making them blind to the K6 hex's disposition would weaken them. If the reviewer wants
  exactly one red, they become checks of agreement with the stand-in, not with the expected routing. That is the
  reviewer's call.

| | check | predicted |
|---|---|---|
| **P1′** | the unplanted selftest | every case PASS, exit 0 |
| **P3′** | `sabotage_proxy.py`'s 8 earlier plants, under the traceback rule | each `ok`, red by FAIL lines, no traceback |
| **P4′** | **S-synth-leak** | selftest exit 1, **no traceback**. FAIL lines exactly, in order: "nothing forwarded for a K6 hex: its enrich is answered locally", "the K6 log: ...", "STATUS counts each route by disposition". "any other hex's enrich is forwarded" PASS |
| **P5′** | **S-other-cascade**, a new plant: case 4's old cumulative read restored, together with S-synth-leak | FAIL lines exactly, in order: own case, "any other hex's enrich is forwarded", the K6 log, STATUS. So the decoupling is what keeps case 4 green under P4′ |

**Outside the set:** stop and report.

### Results for P4, re-registered (2026-11-04)

**The fix, as made:**
- Every K6 case reads through `_json()` (`{}` for a body that is not a JSON object) and `.get`.
- The "other hex" case reads only its own request (`seen[n0:]`).
- `sabotage_proxy.py` counts a plant red only when its copy exits 1 with FAIL lines and no traceback. A traceback is
  BAD: an instrument failure.
- The new plant **S-other-cascade** carries two edits.

**First, a run that is not the graded one, kept:**
- **What happened:** the first patch to `sabotage_proxy.py` failed its own anchor assertion (a heredoc), so the **old**
  driver ran against the patched `proxy.py`.
- **What it showed:**
  - S-synth-leak failed by 3 FAIL lines, with no traceback. P4′'s three, though the old driver graded them against
    its single expected line.
  - **S-allow's copy crashed:** `ConnectionAbortedError: [WinError 10053]`, where its last run (`proxy-sab.out`) had
    turned red by 2 FAIL lines.
- **What followed:** a race was in view before any graded run, so the graded driver was **run three times**, and all
  three are reported. One sample of a race reads whichever way it lands.

| | run 1 (04:56Z) | run 2 (04:57Z) | run 3 (04:58Z) | verdict |
|---|---|---|---|---|
| **P1′** the unplanted selftest | every case PASS | every case PASS | every case PASS | **as predicted** |
| **P3′** the 8 earlier plants | all `ok`, by FAIL lines | **S-instr BAD: a traceback**, `ConnectionAbortedError` (WinError 10053) | all `ok`, by FAIL lines | **OFF** (run 2) |
| **P4′** S-synth-leak | exactly the 3 lines, in order | **4 lines**: "any other client: 403, an other/refused line, and nothing forwarded" first, then the 3 | exactly the 3 lines, in order | **OFF** (run 2) |
| **P5′** S-other-cascade | exactly the 4 lines | exactly the 4 lines | exactly the 4 lines | **as predicted** |

**Off as graded. The cause is the selftest's refused-client case, not the P4 fix, read from the code:**
- **The case:** "any other client: 403, an other/refused line, and nothing forwarded" (a proxy that allows only
  127.0.0.2, asked from 127.0.0.1). It runs before every K6 case, in every plant's copy.
- **Race 1, a FAIL that is not the code's property:**
  - The refused path replies first and notes second (`self.reply(403, ...)`, then `P.note("other", "refused", ...)`).
  - The case reads the log the moment its response arrives, so the line can still be missing.
  - It is the race `local_feed.py`'s selftest met on 10-30, fixed there by noting first.
- **Race 2, a crash:**
  - The refused connection is closed with the request still unread on the socket, so Windows can reset it.
  - The client then reads `ConnectionAbortedError` instead of the 403, inside `_ask`, outside any check. Under
    the 11-04 rule that is an instrument failure.
- **The alternative, and why the data excludes it:** that the P4 fix or the new plant caused it.
  - S-instr's plant touches only the scan, after this case.
  - S-allow (the accidental run) and S-instr (run 2) have nothing in common but this case.
  - Runs 1 and 3 of the same code are clean.
- **Not fixed: it waits for a ruling.** The remedy proposed:
  - the refused path notes before it replies, and drains the request before closing;
  - the selftest's `_ask` returns a status of `None` on a connection error, so a broken exchange is that case's FAIL
    line, never a crash.
  - Predicted: then all four rows as registered, on 3 runs of 3.
- **K6 holds behind it,** as its dependent ("K6 after the P4 fix").
- **On record:** the race was in the selftest in every earlier run. Those runs met it in neither direction.

**The production-record reader (`ae_watch.py`, scratchpad), switched as ruled:**
- The mint script's line is already in the token file: `records-device` present, True.
- `e208()` now reads `records-device` if present, else `blip-device`, and the HKCU variable only while it exists.
- Read back as booleans: the id came from `records-device`. It is 16 hex, and it equals the `blip-device` line: True.
- Nothing printed but those names and booleans. `ae_watch.py` is sha256 `dbad89c4b838` now.

### Results for RP6 B's head (2026-11-04)

**The fix:** `head_pieces()` and `join_across_rings()` in `scripts/wx-fb-check.py` (blob `d79136285dbf`), called by
`wedge_mask`. Its selftest case `J1` uses θ = −3.03 (`J_THETA`). It asserts the ring really cuts that frame's head in
two, so the case cannot pass vacuously. `J2` paints black every pixel touching both pieces. The sabotages are in
`test/host/sabotage_wx_fb_check.py`.

The re-grades are `regrade_j.py` (`1b3b739d70d2`) and `regrade_j_why.py` (`54a7610869f8`), scratchpad, run on the
new checker in `wt-merge510`. Finished frames only, selected as `replay_read.py` selects them.

| | read | verdict |
|---|---|---|
| **J0** | 31 earlier cases unchanged. M5 two heads: UNTRUSTWORTHY, "2 blobs" | **as predicted** |
| **J1** | PASS: "the beam at −3.032 rad, its head 119.0 px out, beam hits 101/101" | **as predicted** |
| **J2** | UNTRUSTWORTHY, "the beam's head: 2 blobs" | **as predicted** |
| **J3** | S-head-join-off: exactly `J1` red. On the redo's B frames, the planted copy reads `m1-f2` and `m4-f2` **UNTRUSTWORTHY, "2 blobs"**. The real checker reads both PASS (the head 119.6 and 119.1 px out) | **as predicted** |
| **J4** | S-head-join-any: exactly `J2` red | **as predicted** |
| **J5** | `--control`: 33 ok, all as the table. `--anchors`: 11 plants, 11 anchors, all present exactly once. Every earlier sabotage as before. The real checker and the fixture are unchanged | **as predicted** |
| **J6** | **The redo, not dropped:** B **PASS on all 18**, (1) 0 exceptions, highlight 80; (2) not graded, counted apart 8 (all label). **A: PASS**, (1) 0, highlight 94; (2) 0 without an outline, counted apart 0 (unchanged). **off: PASS** (unchanged) | **as predicted** |
| **J7** | **10-29, not dropped:** A, B and off all **UNTRUSTWORTHY** (their ring-coverage frames). **Trustworthy only:** B unchanged (13 graded, 5 dropped, highlight 10, 95 without an outline, counted apart 30, all label). off unchanged (14 graded, 4 dropped). **A: three frames joined, not one;** see below | **OUTSIDE THE SET** (A) |

**J7's A, outside the set: the premise was wrong, not the fix.**
- **What was predicted:** one "2 blobs" frame, joining or not.
- **What the frames hold:** **three**: `m1-f1`, `m2-f1` and `m4-f1`.
  - Without the join, read by both the S-head-join-off copy and 10-30's checker (blob `bac9f35bce1e`), A drops
    **9 = 6 ring coverage (`m3-f0..f2`, `m5-f0..f2`) + 3 head**.
  - A fourth split head, `m3-f1`, is dropped first by the ring check.
- **All three join (branch (i)).** In each, only ring pixels separate the pieces, in the r 119 ring's colour 0x0640:
  - `m1-f1`: 3 + 10 px, 5 ring pixels between;
  - `m2-f1`: 3 + 13 px, 5 between;
  - `m4-f1`: 5 + 8 px, 7 between.
- **The joined frames are graded, and A reads PASS:** 12 graded, 6 dropped. (1) 0 exceptions, highlight 26. (2) 0
  without an outline, counted apart 5 (screen dot 2, label 3).
  - The three newly graded frames add highlight 10 and one label case.
  - These are reported, not predicted.

**A correction to the 10-29 record** (in "RP6, read for its cause"): it reads "every one but one trips on 'ring r=...'
... the other is 'the beam's head: 2 blobs' in A". **It is 6 and 3, not 8 and 1.** The total (9 of 18) was right; the
split was not. J7's premise was copied from that line. **Caught by:** listing every dropped frame with its reason
before reading J7, once the dropped count fell by 3, not 1.

**RP6's completion waits on the ruling for J7's A.** Nothing else depends on it.

**PC load during W5⁗, recorded so it can be checked against the arms:**
- the sabotage runs, 04:56-04:58Z;
- these re-grades, about 05:03-05:07Z.

The device measures its own frames, and the PC only serves the feed. G2's O-against-O control is what would show an
effect.

### Results for W5⁗ (2026-11-04, 04:51-06:51Z; announced 8:58-11:15 PM PST, opened 8:51 PM)

**The run:** `w5pppp_run.py` (`a75bd29d5f3b`), all ten arms O1-N5, each flashed and read as designed.
- O = `962ccb7`; N = this branch at `2ff8c3d`.
- The feed served **6,004** requests with **0** refused (`arms=10`, `last_n=36`).
- Graded by `w5pppp_read.py` as frozen (`ce17ce7313d9`): **exit 2, INSTRUMENT.**

| | read | verdict |
|---|---|---|
| **G4** | 0 touches in every arm. `[perf]` polls 58-59 a minute (amended band 54-66) | **as predicted** |
| **G1** | 83 lines at their plateau, **6 off**, 16 transitional | **OFF** |
| **G2** | the control, (O1+O3+O5) − (O2+O4): −0.8 ms over **3** shared bins (28, 32, 36) | **INSTRUMENT** (floor: 4 bins) |
| **G3** | the grade, N − O: **+1.1 ms** over 4 bins (24 +1.2, 28 +1.0, 32 +0.7, 36 +1.55) | not graded: the run is INSTRUMENT. Reported, and it lies outside ±1 ms |

Per arm (p95 median, ms): O1 54.75, N1 56.4, O2 55.15, N2 55.2, O3 55.0, N3 56.1, O4 55.7, N4 55.8, O5 54.15, N5 56.7.
Lines per arm 10-11.

**G1 OFF, read for its cause: a timestamp boundary, not a wrong count.**
- **The six lines:**
  - O2, O3, O4 and O5 each have one line at "since 270 s" with n = 28, where the reader's plateau is 24;
  - N5 has one at 360 s (n = 32, plateau 28) and one at 450 s (n = 36, plateau 32).
- **Every one carries exactly the NEXT plateau's count, and sits within 1 s before its step.**
- **The mechanism:** the reader measures `since` from the flash's return, a fractional time, but the trace's line
  stamps are whole seconds (`RX`'s `%H:%M:%SZ`). So a line up to 1 s after a step can read as before it, outside the
  transitional window `[step, step + 10 s]`.
  - The feed's own log puts the steps at +269.2 to +270.8 s from each flash. Its stamps are whole seconds too.
- **The alternative, and why the data excludes it:** a feed or retention fault would put n somewhere other than a
  plateau. Each of these lines holds the next plateau exactly, and only at a step's edge.

**G2 INSTRUMENT, read for its cause:**
- The first plateau (24, 180-270 s) is 90 s long. Its first line falls under the window's 30 s rule (`t − 30 s ≥ on`),
  and the boundary lines above went to bin 28. So bin 24 kept fewer than 3 lines on the two-arm side (O2 + O4).
- The control met 3 bins, under its floor of 4.
- The frozen design predicted "about 3 lines per arm" per plateau. For the first plateau that was not true.

**PC load during the arms, recorded as ruled out or not.** On the bench PC:
- the P4 sabotage runs, 04:56-04:58Z (in O1);
- the RP6 head re-grades, about 05:03-05:07Z (O1's end, N1's start);
- the WebAssembly builds for Daniel's demo request, about 05:30-06:00Z (N2, O3, N3).

The device measures its own frames, and the PC only serves the feed. **This is not excluded:** the control is the
instrument that would show it, and the control did not reach its floor.

**The restore missed, and E2:08 sat on a dead local feed for ~8 h. Outside the set: stop and report.**
- **What happened:**
  - N5's trace closed at 06:45:03Z. The s3-128 drops into ROM download mode when a trace closes (recorded 3/3, 10-22).
  - The restore ran 20 s later: `cfg` exit 1, "config page did not answer". The `finally` restore failed the same way.
  - The wxlook flash then brought the board back with **`data-source` still `local` and `local-url` still set**.
  - The driver read that back, said so ("after: wxlook is not back in its start state"), and stopped.
  - The feed had already stopped, so **from 06:51Z E2:08 polled an address with nothing behind it** until it was
    restored by hand at **14:44:05Z** (`cfg_post.py`: data-source cloud, local-url cleared). It was read back as
    `feed source as before: True`.
- **Production's record agrees** (`ae_watch.py`, the id from `records-device`): E2:08's last points at 04:50Z, none
  until 14:40-14:45Z, then `/blips`, `/config` and `/airports` again.
- **The cause is a second path that missed what the first one established.**
  - Each arm's next FLASH is what brought the board out of download mode after its trace closed.
  - The restore came after the LAST trace with no flash before it, and nothing in its path ran the recovery
    (`read_mac`) the redo's driver runs before its page reads.
- **The remedy, not made (it waits for a ruling):** before the restore, the driver runs `read_mac` and waits for the
  page. If the restore still fails, it re-attempts after the final flash, before stopping.
  - **K6's driver, read for the same miss: it does not have it.** It restores the label fields and clears
    `cloud-url` while its trace is still open, and runs `read_mac` after the close before its last page read.
  - **Its one exposure is a margin:** a 22 min trace against a timeline of up to 21 min (the first `[wx]` line by
    4 min, 2 min of retention, the 10 min read, RS5's 5 min). A slower first line would close the trace before the
    restore. This is said here so the ruling can cover it.
- **Nothing private was written anywhere:** the location stayed in memory, and the URL lives only in the scratchpad's
  private file.

## Rulings of 2026-11-04 ~17:05Z

- **W5⁗: INSTRUMENT accepted.** G3's +1.1 ms is reported, not graded.
  1. **The restore remedy is mandatory before any driver runs again:**
     - every driver runs `read_mac` and waits for the page before any restore;
     - a failed restore is retried after the final flash;
     - a restore that still fails stops and reports at once;
     - K6's driver closes its trace only after the restore and its read-back, not at a fixed 22 min.
  2. **G1:** any line within 1 s of a step is transitional (the stamps are whole seconds). Re-registered with the miss
     kept.
  3. **G2:** every plateau is lengthened so that each yields at least 3 lines per arm on the two-arm side. Predictions
     first.
  4. **The bench PC does nothing heavy during a measured window:** no builds, sabotage runs or re-grades.
  5. **Before the next W5:** find from the code what N adds per frame on the layer-off path.
- **P4:** the race remedy is approved: note before reply, drain before close, and `_ask` returns `None` on a connection
  error. Predicted: all four rows, on 3 runs of 3. Then K6, with the restore remedy above.
- **RP6:** complete; the corrected premise is accepted. `records-device` is accepted. The TouchWatchdog comment is done
  as queued.

### P4's race remedy, as ruled: frozen before the code

**Read from the code before writing it: the order is not only the refused path's.** All eleven of the proxy's replies
reply first and note second. Two more selftest cases read the log or the counts the moment a reply arrives: "the K6
log" and "STATUS counts each route by disposition". Both read right after the forwarded `/enrich/abcdef`, so race 1
reaches them too, though it has not landed in any run. "Note before reply" is therefore made on **every** path.

**The remedy, as it will be made:**
- **Note before reply, on all eleven paths.** A reader that holds a reply then holds its line.
  - **What this changes:** a line is now written for a reply that is about to be sent. If the send then fails, the line
    stands. It records the disposition, not the delivery.
  - `error_json` notes as well as replies, so its three callers stop noting its return value.
- **Drain before close, on the two refused paths.** These are the two paths that close with request bytes possibly
  unread:
  - the 403 for another client (any body that client sent);
  - the 501 for a chunked body, which is never read.

  Each one stops sending (`shutdown(SHUT_WR)`), reads and discards until the client closes or 1 s passes, then closes.
  That is a lingering close. The forwarded paths that close have read the whole request first, so they are unchanged.
- **`_ask` returns `(None, [], {}, b"")` on a connection error** (`OSError` or `http.client.HTTPException`). A broken
  exchange then fails its case by a FAIL line.
- **Named, not changed:**
  - **What remains:** the replay cases unpack the crop's bytes (`struct.unpack_from`) outside a check. A broken
    exchange there would still be a traceback, which is an instrument failure by the 11-04 rule.
  - **Why it is left:** they run on the allowed client and never close, so neither race reaches them.
- **The plants are untouched:** `sabotage_proxy.py` is unchanged, and every needle stays in `proxy.py` exactly once
  (the driver asserts it).

| | check | predicted, on each of 3 runs |
|---|---|---|
| **P1′** | the unplanted selftest | every case PASS, exit 0 |
| **P3′** | the 8 earlier plants, under the traceback rule | each `ok`, red by FAIL lines, no traceback |
| **P4′** | S-synth-leak | exit 1, no traceback, exactly the 3 FAIL lines in order: own case, the K6 log, STATUS |
| **P5′** | S-other-cascade | exactly the 4 FAIL lines in order: own case, "any other hex's enrich is forwarded", the K6 log, STATUS |

**Outside the set,** on any run and any row: stop and report. K6 holds.

### Results for P4's race remedy (2026-11-04, 17:08-17:10Z)

**The remedy, as made** (`proxy.py` sha256 `840e6e43545d`; `sabotage_proxy.py` unchanged, `afb63de32c6f`):
- every path notes before it replies, all eleven;
- the two refused paths close by a lingering close (`drain()`);
- `_ask` returns a status of `None` on a connection error.

The plants' 11 needles were each found in `proxy.py` exactly once before the runs.

| | run 1 (17:08:01Z) | run 2 (17:08:57Z) | run 3 (17:09:53Z) | verdict |
|---|---|---|---|---|
| **P1′** the unplanted selftest | 42 PASS, 0 FAIL, exit 0, stderr empty | the same | the same | **as predicted** |
| **P3′** the 8 earlier plants | all `ok`, by FAIL lines, no traceback | the same | the same | **as predicted** |
| **P4′** S-synth-leak | exactly the 3 lines, in order | the same | the same | **as predicted** |
| **P5′** S-other-cascade | exactly the 4 lines, in order | the same | the same | **as predicted** |

**What these runs can and cannot show:**
- **They show:** no traceback and no stray FAIL line in 3 × 11 copies, where 1 run of 3 had both before.
- **They cannot show the race is gone.** A race that landed once in three runs can miss three in a row by chance.
- **What does exclude it is the order:** a case now reads the log only after a reply that was written after its line.
  For race 2 the guarantee is weaker: a reset can no longer crash the selftest, and the lingering close makes it
  unlikely.

**K6 now waits only on the restore remedy,** in its own announced window.

### The restore remedy, as made in K6's driver (before its run)

**`k6_run.py`:** `7871627d386f` (kept as `k6_run.v1.py`) became `810cb54c3bba`. The doc's earlier row reads
`87e6ee89b09c`, from before the W5⁗ window's edits. `k6_read.py` is unchanged (`20f8acbb87df`): it reads
`label_fields_as_before` and the clear's STATUS, and both are still written.

**The ruling's four points, as applied to K6:**
1. **read_mac and the page before any restore.**
   - **The restore at the end of the read runs with the trace open** (point 4). The board is up, and the trace holds
     the port, so esptool cannot open it and there is no download mode to leave. That restore waits on the page.
   - **After the trace's close:** read_mac (up to three attempts), the page (up to 180 s), then the read-back.
   - **A run that stops before any trace opened:** read_mac and the page come first.
2. **A failed read-back is retried after the recovery.** K6 flashes nothing, so its last board-changing step is the
   trace's close.
3. **A retry that fails stops the run and says so at once:** "RESTORE FAILED", with the manual undo. Nothing more is
   measured: the server-side reads are skipped. The scan and the proxy's stop still run.
4. **The trace closes only after the restore, its read-back, the clear and RS5's 5 min.** It starts with a 45 min cap
   and the driver ends it (`kill`). If it ever ends at the cap first, that is recorded (`trace_hit_cap`). The window
   minimum rises from 50 to 60 min.

**Rehearsed, not reasoned about:**
- **The rehearsal:** `k6_restore_rehearsal.py` (`619197ef6d06`) runs the driver's own functions, extracted unmodified,
  against a stubbed page, cfg_post and esptool.
- **R1 to R6 all fired as written:**
  - R1: normal;
  - R2: off, then the retry puts it back;
  - R3: the retry does not verify, so RESTORE FAILED;
  - R4: the page is dead, so RESTORE FAILED;
  - R5: a running trace is killed, then read_mac, then the page, in that order;
  - R6: a trace that ended at its cap is recorded.
- **Its controls, two plants in copies:**
  - the retry removed turns **exactly R2** BAD;
  - the recovery after the close removed turns **exactly R5** BAD.

**The image:** E2:08 runs `wxlook` from `2ff8c3d`, flashed at the end of W5⁗. Nothing under `src/`, `include/`,
`lib/` or `platformio.ini` has changed from there to this branch's head, so K6 needs no flash. Its trace's `[build]`
banner is read as usual.

**The next W5's driver** gets the same four points when G1′ and G2′ are built.

### Item 5: what N adds per frame with the layer off, read from the code

**What was compared.** Both of W5⁗'s arms ran the shipping env `blipscope-s3-128`: O from `962ccb7`, N from
`2ff8c3d`. Code that only the bench image compiles (`WX_LOOK_AB`) is left out. With the layer off, `wx-layer` is absent
or false, so `WxEnabled()` is false.

| where | how often | what N runs that O did not |
|---|---|---|
| `loop()`: `DrawWeatherUnder` | every frame | one store, then `WxEnabled()` (four loads) is false: return |
| `loop()`: `DrawSweepOverWeather` | every frame, sweep on | one compare (`wxShowing` is not `Crop`): return |
| `DrawRadar`: `DrawWeatherNote` | every frame | one compare: return |
| `DrawRadar`: `WxOutlineNow()` | every contact | one compare, false: no outline is drawn |
| `DrawRadarSweep`, via `DrawRadarSweepBeam` | every frame | the beam's end is computed again: one more `cos` and one more `sin` |
| `Update()`: `wxpolicy::ShouldFetch` | every loop pass | `enabled` is false: return |
| `FetchRequest` / `FetchResult` | every poll | two empty `String`s and a few integers more, no allocation |
| `ProjectAt` | every contact and trail point | nothing: `radarproj::Project` is the same body with the same types, inline, and is held bit-identical by its host test |

**Together that is a few microseconds a frame,** about three orders of magnitude under G3's +1.1 ms. So the code does
not account for +1.1 ms as added work.

**What remains, named and not excluded:**
- **Placement.**
  - N's shipping image is **19,808 B larger** (1,949,680 against 1,929,872, the two images W5⁗ flashed).
  - The draw path runs from flash through the cache, so moving it can change frame time without adding any work.
  - Nothing read so far excludes this. Testing it means N against N with only a layout shift.
- **The instrument.** G2's own control moved −0.8 ms between identical O images, over 3 bins. +1.1 ms is the same
  order as the instrument's own spread, which is why the run is INSTRUMENT.
- **The PC.** The WebAssembly builds ran during N2, O3 and N3 (recorded above). The device measures its own frames, but
  the PC served the feed.

**For the ruling on G2′:** the next W5 measures the same two images, so this reading does not change its design. A
layout-only control (N against N with a shift) would separate placement from the instrument, as an extra arm or a run
of its own. That is the reviewer's call.

### The next W5 (W5⁵): G1′ and G2′, frozen before the code

**W5⁗'s misses stay on record:** G1 OFF on 6 step-edge lines, and G2 INSTRUMENT (3 shared bins against a floor of 4).
The rulings (~17:05Z): G1, any line within 1 s of a step is transitional; G2, every plateau lengthened so each yields
at least 3 lines per arm on the two-arm side; the restore remedy; the PC quiet in the window.

**The design, changed only where ruled:**
- **The feed's schedule** (`synth_feed.SCHEDULE`, W5 only; K6's sets are untouched):
  - n is 24 until 330 s after the flash, 28 to 480 s, 32 to 630 s, then 36;
  - so the steps are at **180, 330, 480 and 630 s** (180 is 24 → 24, as before);
  - every plateau is **150 s** long, where it was 90.
- **The window:** from 180 s to **780 s** after the flash (10 min, was 6). Each arm's trace is held **14.5 min**.
  - **Ten arms,** O1 N1 … O5 N5, about 2 h 50 min in all, so the window asked for is **3 h 15 min**.
- **G1′, the transitional rule:** a line whose whole-second stamp lies from **1 s before** a step to 10 s after it is
  transitional (was 0 to 10 s after).
- **Lines per plateau, worked before the code** over every phase of the 30 s health tick, with whole-second stamps,
  G1′'s exclusion and the window's 30 s rule:
  - the minimum per arm is **3** at n = 24 and **4** at n = 28, 32 and 36;
  - so the two-arm side (O2 + O4) holds at least 6 lines in every bin.
- **The restore** (the ruling's points 1 to 3):
  - after each trace closes, the next step is the flash, which leaves download mode;
  - after the last arm: read_mac and the page, then the restore and its read-back;
  - a failed read-back is retried after the final `wxlook` flash, and if it still fails: **RESTORE FAILED**, said at
    once.
- **The PC, made checkable rather than promised:**
  - the driver refuses to start an arm while a build or test process runs (`em++`, `clang`, `xtensa`, `pio`,
    `scons`, `node`, `vitest`);
  - it records the PC's CPU load once a minute through every arm;
  - an arm whose load exceeds 50 % for 2 minutes in a row is marked **PC-LOADED** and reported, not graded.
- **Unchanged:** O = `962ccb7`, N = this branch's head, both the shipping env; G3's ±1 ms; G4 (no touch; polls 54-66 a
  minute); the reader's statistic (medians of p95 per bin, ≥ 3 lines per side per bin, the control's floor of 4 bins).

| | check | predicted |
|---|---|---|
| **G1′** | every line outside G1′'s transitional window | n at its plateau (± 1) on **every** line, in every arm |
| **G2′** | the control, (O1+O3+O5) − (O2+O4) | **4** shared bins (24, 28, 32, 36), each side ≥ 3 lines per bin, and the control within **± 1 ms** |
| **G3** | the grade, N − O, at matched n | within **± 1 ms**. Item 5 above names placement as a way it could fall outside with no added work |
| **G4** | touches, and polls a minute | 0 touches; 54-66 polls in every minute read |
| **G5** | the restore | "feed source as before: True" after the final flash, with no retry needed |
| **G6** | the PC | no arm refused or marked PC-LOADED |

**Outside the set** (any row, or a reading this table does not name): stop and report. That includes an arm with fewer
lines than worked out above, since that would mean the phase arithmetic is wrong.

## Ruling of 2026-11-04 ~17:50Z: a per-product age limit, before #445 merges

**The reading that led to it** (the UK data session, A3.15 on `docs/uk-data-r1`): at #445's 600 s age limit, UK radar
(`opuk`) blanks **5.5 %** of the time, 7.3 times an hour. Even an ideal ingest would blank 2.2 %, because OPERA's
frames arrive about 252 s late. At 720 s the figure is 0.69 %.

**Ruled:**
- **The server states each product's limit with the crop.** The channel, a response header or a field in the crop's
  header, is agreed with the UK data session, which proposes it.
- **#445 reads it, clamps it to [600, 900], and defaults to 600** when it is absent or invalid. `cref` stays at 600.
- **Predictions first:** a host test for the read, the clamp and the default, with a sabotage: the clamp removed lets
  5,000 through.
- **It joins #445's remaining items** (K6 and W5). The geography layer still starts the day #445 merges.

**Where it stands:** waiting on the UK data session's channel proposal. The read's test depends on the channel. The
clamp and the default do not, and they are registered together with the read once the channel is known, so the
predictions are frozen once.

### Results for K6 (2026-11-04, 17:38-18:00Z; announced 9:40-10:50 AM PST, opened 9:38 AM)

**The run:** `k6_run.py` (`810cb54c3bba`, the restore remedy), graded by `k6_read.py` as frozen (`20f8acbb87df`, **exit
1**). E2:08 ran `wxlook` from `2ff8c3d`, unflashed. The trace was read twice, 10 s apart, at 61,986 B both times.

| | read | verdict |
|---|---|---|
| **K6a** | n = 60 on **19/19** `[health]` lines | **as predicted** |
| **K6b** | allocFail 0, hardFail 0, no DATA STALE | **as predicted** |
| **K6c** | the median p95 at n = 60: **102.0 ms** (19 lines, 99.3-104.3) | **OFF** (76-86) |
| **RS-K** | at the clear: enrich forwarded 0, photo 0 | **as predicted** |
| labels | "label fields as before: True" | **as predicted** |

The touch gate read 0 touches. The scan read key, id and address found **no** (14 files read, 0 missing). The proxy
stopped, and its port refuses connections.

**The restore remedy's first real run, as designed:**
- 17:52:17Z: the labels were restored and read back, while the trace was open;
- 17:52:18Z: the clear;
- 17:57:19Z: RS5's 5 min, then the trace closed;
- then read_mac (exit 0, first attempt), the page, and "as before: True". No retry was needed.

**K6c, off. The frame, taken apart** from the bench image's own timers (medians over the 19 lines):

| part | per frame |
|---|---|
| frame | avg 99.9 ms, p95 102.0 ms; the device's own residual **+18.1 ms** |
| clear (the layer copy) | 5.1 ms |
| sweep (blend) | 6.9 ms |
| outline (look A) | 11.2 ms, **0.186 ms per contact** (the model said 0.1625) |
| everything else | about 77 ms |

Average and p95 are close (99.9 and 102.0), so this is a steady cost, not spikes.

**The alternatives, named:**
- **The label lines: the leading candidate, not excluded.**
  - K6 drew the factory default's **five** label lines (callsign, type, operator, speed, altitude) on 60 contacts,
    all of them filled, since the synthetic enrich supplies the type and the operator.
  - The frozen model (35.9 + 0.800 × n) was fitted on W5‴'s arms. There E2:08 shows only its type line, and W5's
    hexes are non-ICAO, so enrichment settles offline and even that line is empty. Those arms drew no label text, so
    the model's slope holds no label cost.
  - The device has no label timer. The test is K6's arm again with E2:08's own labels, as a second arm.
- **The outline's excess,** 0.186 against 0.1625 ms per contact: +1.4 ms at 60. It is not the size of the miss.
- **The PC: excluded.** The last build ended at 17:33:41Z, and the window opened at 17:38:19Z. During the window the
  PC ran git, `gh` and text edits only.

**What the frozen decision would do, and why it waits:**
- **The decision as frozen:** above 85 ms, look A drops its outline above a count set from this measurement.
- **Why it would not work:** at n = 60 this frame without its outline is about 91 ms, still over 85. The rule assumed
  the outline was the margin, and with five filled label lines it is not.
- **So nothing is changed.** Off-prediction: stop and report. The decision, and whether K6 is re-run with E2:08's own
  labels beside the factory default's, are the reviewer's.

## Ruling of 2026-11-04 ~18:25Z: the age limit's channel, and #445's side, frozen before the code

**The channel, ruled:**
- the server sends **`X-Wx-Max-Age: <seconds>`** on every 200 and 304 whose served product is `opuk` (720);
- `cref` sends none, and errors send none;
- the server side is the UK data session's #522, which also documents the device side (`docs/wx-age-limit.md`).

**#445's side, as ruled:**
- read the header on `/wx/cref`'s 200 and 304: 1 to 5 digits, clamped to [600, 900], and 600 when it is absent or
  invalid;
- a 304 restates it for the held frame;
- the host test covers the read, the clamp, the default and the 304 case;
- **the sabotages:** with the clamp removed, 5000 gets through; and a 304 that loses the header falls back to 600,
  never to the old value.

**The design:**
- **`WxPolicy.h`, a new property (h):**
  - `MaxAgeFromHeader(const char*)`: 1-5 ASCII digits, clamped to [600, `kMaxAgeCapS` = 900], and 600 for anything
    else, absence included;
  - `State` holds `maxAgeS`, the held frame's limit:
    - a replacing 200 sets it from its own header;
    - every 304 sets it from its header, so an absent header gives 600;
    - a query change resets it to 600;
    - a refused 200 and an error leave it alone, because the held frame did not change.
  - **(c) becomes the held frame's limit:** `WhatToShow` hides at `maxAgeS`, not at a fixed 600.
- **`OnResponse` gains the header's value, with no default argument,** so a caller that forgets it does not compile.
  The never-sent path passes `nullptr`, since its status is an error and the value is never read.
- **The device:**
  - `HttpRequestManager::GetBytes` collects `X-Wx-Max-Age` (five headers, was four) and returns it;
  - `FetchResult` carries it;
  - `ConsumeWeather` hands it to `OnResponse`.
  - The `[wx]` line's format is unchanged, because readers parse it.
- **The wiring, checked from the source (`check_wx_wiring.py`, a new check WA1):** `GetBytes` collects
  `X-Wx-Max-Age`, and `ConsumeWeather`'s `OnResponse` call passes the fetched value. This is the second path the
  policy test cannot see: a header never collected would read as "absent", 600, forever, and every policy test would
  stay green.

| | check | predicted |
|---|---|---|
| **AL1** | the read | `"720"` → 720, `"600"` → 600, `"900"` → 900, `"00720"` → 720 |
| **AL2** | the clamp | `"5000"`, `"99999"` and `"901"` → 900; `"599"`, `"1"` and `"0"` → 600 |
| **AL3** | absent or invalid | absent, `""`, `"abc"`, `"72O"`, `"-720"`, `"+720"`, `" 720"`, `"720 "`, `"7.2e2"`, `"123456"`, `"0x2D0"` → 600 |
| **AL4** | a 200 | with `720`: shown at 720 s old, hidden at 721. With none: hidden at 601 |
| **AL5** | a 304, the held frame at 720 | a 304 with `720`: still 720. A 304 with **none: 600** (hidden at 601), never 720. A 304 with `5000`: 900 (shown at 900, hidden at 901) |
| **AL6** | what leaves the limit alone | a refused (older) 200 carrying `900` leaves 720; a 503 leaves 720; a query change gives 600 |
| **AL7** | 200,000 random steps, with headers drawn from {none, 600, 720, 900, 5000, abc} | (c) never shown older than the held limit; (h) never shown older than 900 at all, and after every 304 and every replacing 200 the held limit equals that reply's clamped header: **0 violations** each |
| **AL8** | `test_wx_policy` | **34** `ok` lines (was 27: six table rows and one random line, all (h)); every earlier line unchanged; exit 0 |
| **AL9** | `sabotage_wx_policy.py` | the control passes at 34. **S-h1, the clamp removed:** exactly (h) red. **S-h2, a 304 without the header keeps the old value:** exactly (h) red. Every earlier plant still turns exactly its own property red, with S-c1 re-anchored to the new (c) line |
| **AL10** | `check_wx_wiring.py` | WA1 passes. Its selftest plant, the header dropped from `GetBytes`' collect list, turns **exactly WA1** red. The earlier checks and plants are unchanged |
| **AL11** | the shipping env and `wxlook` | both build. Their `[wx]` lines are unchanged |

**Run on both compilers** (WSL g++ 13.3, and MinGW, which the sabotage driver uses), then `run.sh` in full.

**Outside the set:** stop and report.

**One amendment, found while writing the test and before any run. The miss stays on record.**
- **The two rows that collide:**
  - AL4 and AL5 say "hidden at 721" and "hidden at 601" in rows tagged (h);
  - AL9 says S-c1, which deletes `WhatToShow`'s age check, turns **exactly** (c) red.
- **Both cannot hold:** with the age check gone nothing is ever hidden, so those (h) rows would go red beside (c).
  AL7's "(h) never shown older than 900" has the same flaw.
- **The amendment keeps every plant on exactly its own property**, as AL9 requires:
  - **(h) checks the held limit itself, and "shown at the limit":**
    - AL4: a 200 with `720` holds 720 and is shown at 720 s old; with none, it holds 600;
    - AL5: a 304 with none holds **600**, never 720;
    - AL7 (h): the held limit is never above 900, and after every 304 and every replacing 200 it equals that reply's
      clamped header.
  - **Hiding past the limit stays (c)'s job:** (c)'s table row (hidden at 601 with no header), and (c)'s random check,
    which now compares against the **held** limit.
- **The counts are unchanged:** 34 `ok` lines, 6 table rows and 1 random line in (h).

**A second amendment, also before any run: AL10 becomes two checks, each with its own plant.** The wiring check reads
one source file per check, and WA1 spans two.
- **WA1 (GetBytes):** `HttpRequestManager.cpp` collects `X-Wx-Max-Age`, passes the collect list's own size rather
  than a literal count, and returns the value. **Its plant,** the header dropped from the list, turns exactly
  WA1 (GetBytes) red.
- **WA1 (AircraftManager):** the fetch task stores the value in the result, `ConsumeFetchResult` passes it on, and
  `ConsumeWeather`'s `OnResponse` call hands it over. **Its plant,** that call passing `nullptr` instead, turns exactly
  WA1 (AircraftManager) red.
- **Why the second plant is needed:** without it, the second half would be a check that has never been seen to fail.

### Results for the age limit (2026-11-04)

**As made:**

| file | sha256 (12) |
|---|---|
| `WxPolicy.h` | `29ff1918fc04` |
| `test_wx_policy.cpp` | `a57418706c3a` |
| `sabotage_wx_policy.py` | `9ba5147149a2` |
| `check_wx_wiring.py` | `0d024e67cb9b` |

`HttpRequestManager` and `AircraftManager` carry the header, as designed.

| | read | verdict |
|---|---|---|
| **AL1-AL6** | every (h) table row `ok`, on MinGW and on WSL g++ 13.3.0 | **as predicted** (AL4 and AL5 as amended) |
| **AL7** | 200,000 random steps: (c) 0 violations against the held limit; (h) 0 | **as predicted** |
| **AL8** | **34** `ok` lines, exit 0, on both compilers; the 27 earlier lines unchanged | **as predicted** |
| **AL9** | the control passes at 34. S-h1 → exactly (h). S-h2 → exactly (h). S-c1, re-anchored → exactly (c). Every other earlier plant → exactly its own property, **except S-b2: `['b', 'h']`** | **OFF** (S-b2) |
| **AL10** | WA1 (GetBytes) and WA1 (AircraftManager) pass. Each plant turns exactly its own check red, and the six earlier checks and plants are unchanged | **as predicted** (as amended) |
| **AL11** | `blipscope-s3-128` 1,950,144 B and `blipscope-s3-128-wxlook` 1,952,896 B both build. No `[wx]` print line is changed | **as predicted** |

**`run.sh` in full on WSL (g++ 13.3.0): exit 2, from the rig alone.** No xtensa toolchain, and no Pillow for
Weatherscope's R0/R0b. Every other block passed, including the anchors pass (`sabotage_wx_policy.py`: 12 plants, 18
anchors, each present exactly once), its control, and WA1 with its selftest. CI is the authority.

**AL9, off as graded. The cause is the test's sixth (h) row, read from the code:**
- **The row:** "a refused 200 leaves the held limit" refuses the 200 by sending an **older** frame.
- **What S-b2 does:** it removes "never backwards", so that older 200 is taken, and with it its own limit of 900. The
  (h) row then sees 900 where it expects the held 720.
- **So this is a cascade from (b) into (h)**, the same shape as P4′'s case 4. The (h) code is not at fault: S-h1 and
  S-h2 each turn exactly (h) red, and the random (h) check stays clean under S-b2 (0 violations), because it reads the
  actual outcome.
- **The alternative, and why the data excludes it:** that the (h) code is wrong under (b)'s break. The random (h)
  check, which follows each reply's actual outcome, reads 0 violations under S-b2. Only the table row, which assumes
  the refusal, goes red.
- **The remedy proposed, not made (it waits for a ruling):**
  - make the row's refused 200 one that answers a **superseded query**, a refusal reason no plant touches;
  - predicted: S-b2 → exactly (b), and every other row as above.
  - The other way is to predict S-b2 → `['b', 'h']` as a true cascade. The reviewer's call.

### W5⁵'s driver and reader, built (scratchpad; not graded until the run)

| file | sha256 (12) | what |
|---|---|---|
| `w5p5_read.py` | `a85b26de97db` | Derived from W5⁗'s frozen reader by `make_w5p5_read.py`, every needle found exactly once. G2′'s steps and plateaus; G1′'s transitional rule (from 1 s before a step); the lines-per-plateau floor (3, 4, 4, 4: under it is outside the set); G5 and G6 read from the driver's record. Its selftest passes, including a new case showing the 1 s edge exists: a line 0.6 s before a step is transitional under G1′ and would read OFF under the old rule |
| `w5p5_run.py` | `33a8a8512ae2` | W5⁗'s driver with only the ruled changes (detailed below) |

**What `w5p5_run.py` changes:**
- **The window:** each one runs from boot + 3 to boot + 13 min; traces 14.5 min; the session check spans 195 min.
- **The restore remedy, in one function (`finish()`) that runs on every path, a stop included:**
  - read_mac and the page come before the restore, after the last trace's close;
  - wxlook is flashed back, then a failed restore is retried once after that flash;
  - if it still fails: RESTORE FAILED, exit 3.
  - W5⁗'s flash-back sat after its `try/finally`, so it never ran on a stop. Now it is inside.
- **G6, the PC:**
  - an arm waits while a build or test process runs, and is refused after 10 min;
  - the CPU load is sampled every minute, and an arm is PC-LOADED on two consecutive samples over 50 %.
- **The 2026-11-04 hold** (from 21:30Z, until Daniel lifts it) is a blocked window in the driver itself.

**Rehearsed on its own functions** (`w5p5_rehearsal.py`, `ede9692a005b`, against stubs):
- **R1 to R8 all fired as written:**
  - R1: read_mac before the restore;
  - R2: the retry after the flash succeeds;
  - R3: RESTORE FAILED, exit 3;
  - R4: the retry still runs when the flash-back fails;
  - R5: a stop mid-arm, so no read_mac, but the flash-back runs;
  - R6: refused after 10 min of a busy PC;
  - R7: PC-LOADED needs two consecutive samples;
  - R8: the hold refuses a session that would cross 21:30Z.
- **Its controls, two plants:**
  - read_mac removed turns **exactly R1** BAD;
  - the retry removed turns **exactly R2 and R4** BAD.

**When:** W5⁵ needs about 3 h 15 min of E2:08. It starts only after Daniel lifts the hold, in its own announced
window.

## Main merged in (2026-11-04), and what it surfaced: frozen before the code

**The merge:** main brought 18 commits into this branch with no textual conflict, as `3068ea2`. It holds locally
until the remedies below are ready, so CI goes from green to green.
- The Wi-Fi guard reads 0 findings, so none of my records needs redacting.
- The device-id, runner, concurrency and wiring guards pass, and `blipscope-s3-128` builds.

**Four failures surfaced, none of them in the firmware.** Main's `run.sh` now runs every driver and lints driver
counts, and #531 changed a line a #445 tool reads.

**The ruling (~21:15Z): remedies 1-3 approved; AL9 ruled.** One correction is noted below at (3).

| | check | predicted |
|---|---|---|
| **M1** | `wx-fb-check.py` takes the dot count from `InCarousel`'s **device branch** (it must read exactly `return s != Screen::Follow;`) and asserts `DrawScreenIndicator`'s new lines (`CarouselCount()`, `!InCarousel(...)`) | on the merged tree it reads its sources with no refusal; 4 dots at the positions `test/host/fixtures/wx_screen_dots.json` pins (fixture unchanged); `sabotage_wx_fb_check.py --control` back to **ok 33** |
| **M1, the plant** | in a copy of the tree, `InCarousel`'s device branch also leaves out Stats | the tool's guard **refuses** (exit 4, naming `InCarousel`'s device branch) |
| **M1h** | the host case: `check_wx_wiring.py` gains **CAR**, which evaluates the device branch over the `Screen` enum and pins the count at **4** (Radar, List, Stats, Connect) | CAR passes. The selftest gains CAR's plant (the same "leaves out Stats"), which turns **exactly CAR** red: 9 plants, each exact (was 8) |
| **M2** | `sabotage_wx_outline.py` takes the root from its own path and the compiler from the environment, as `sabotage_wx_policy.py` does. The explicit `<root> <compiler>` `run.sh` passes is still accepted | run with no arguments, **every plant's line equals** its run with the old arguments (same compiler); `--anchors` and `--control` unchanged |
| **M3′** | **corrected, and it needs the reviewer's OK** (see below) | the lint flags **0** drivers; `sabotage_wx_look_select.py`'s output unchanged; the lint's own `--control` still passes |
| **AL9′** | `TableH`'s sixth row refuses its 200 by a **superseded query**, a reason no plant touches. A new plant, **S-h3**, applies a refused reply's header anyway: the header is taken right after the 200's interval reset, before any refusal | S-b2 → exactly **(b)**; S-h3 → exactly **(h)**; every other plant as before; the control at **34**; `--anchors` **13 plants, 19 anchors**, each once (was 12 and 18) |
| **M4** | `run.sh` on WSL g++ 13.3 | the only failed blocks are the rig's (no Pillow, no xtensa). The sabotage controls and drivers in full pass |
| **M5** | `blipscope-s3-128`, then `blipscope-s3-128-wxlook` (single-env, free space checked) | both build |
| **M6** | CI | predicted from finished runs and main at the push, before the push |

**M3′, corrected.** The ruling's (3), "reads the 2 from its table's own count", rested on my description, and that
description was wrong.
- **What the two flagged lines are:** both `return 2`, the driver's rig exit code. They equal its `ok` count of 2 only
  by coincidence.
- **Why the ruled remedy would be wrong:** reading the count there would turn an exit code into `len(...)`.
- **The lint's own mechanism for this is a PIN:** by file, exact text and reason, as it already does for a mask in
  `sabotage_wx_server_crops.py`.
- **The correction:** pin the two lines, with the reason "the rig's exit code, equal to the ok count 2 by coincidence".
- **It holds for the reviewer's OK:** made locally, and pushed only after that OK.

**Amended before any run: what M1 moves.** M1 rewrites the line `S-dot-slot` plants on (`shown, dots = count - 1,
[]` becomes `shown, dots = len(in_carousel), []`), so that plant is re-anchored to the new line. It keeps its meaning,
dots placed for `SCREEN_COUNT`, as `shown, dots = count, []`.
- Predicted: `sabotage_wx_fb_check.py` turns exactly **D1** red for it, as before.
- Every other plant: as before.
- Its `--anchors`: the same count, each once.

**Outside the set:** stop and report.

### Results (2026-11-04, local; nothing pushed)

| | result | verdict |
|---|---|---|
| **M1** | selftest PASSED; 4 dots drawn as the fixture pins (fixture unchanged); `sabotage_wx_fb_check.py --control` **ok 33**; the full driver AS PREDICTED (`S-dot-slot` exactly **D1**, re-anchored); `--anchors` 11 plants, 11 anchors, each once | AS PREDICTED |
| **M1, the plant** | the checker's control on the copy passed (exit 0); with the plant it **refused, exit 4**: `InCarousel's device branch changed: re-derive` | AS PREDICTED |
| **M1h** | CAR passed: `['Radar', 'List', 'Stats', 'Connect']`, `CarouselCount() = 4`; the selftest's 9 plants each turned exactly their own check red | AS PREDICTED |
| **M2** | with no arguments, the outline driver's lines were **identical** to its run with `<root> g++` (both exit 0); `--anchors` 2 plants, 4 anchors; `--control` ok 3 | AS PREDICTED |
| **M3′** | the lint flags **0** (3 pinned lines); its `--control` passed 6/6; `sabotage_wx_look_select.py` AS PREDICTED, exit 0 | AS PREDICTED (but held for the reviewer's OK) |
| **AL9′** | S-b2 → exactly **(b)**; S-h3 → exactly **(h)**; all 13 plants AS PREDICTED; the control at **34**; `--anchors` **13 plants, 19 anchors**, each once | AS PREDICTED |
| **M4** | `run.sh` on WSL g++ 13.3.0, 21:29:49Z-21:35:30Z, exit 2. Failed blocks: the rig's two (no xtensa toolchain; no Pillow for R0/R0b, the last block, so nothing went unrun) **and the full driver pass, red on `sabotage_wx_s2.py` alone** (IndexError, below). The anchors and controls passes passed | **OFF**: one block outside the set |
| **M5** | `blipscope-s3-128` and `blipscope-s3-128-wxlook` both build (25.8 GB free before, 25.6 GB after). This commit changes no firmware source | AS PREDICTED |
| **M6** | not predicted: the push is held while the two items below are ruled | HELD |

**On the record about the M1 plant: two copies failed their control before one passed.** The copy was incomplete
both times. First `include/WxSweep.h` was missing, then LovyanGFX's `glcdfont.h`. Because the unplanted copy refused
as well, neither run could distinguish anything, and neither was read as a result.

**OUTSIDE THE SET: two failures the frozen table did not have. Stopped; no fix until the reviewer rules.** "Four
failures surfaced, none of them in the firmware" was incomplete. Both misses came from reading only what my local runs
exercised. `#445`'s last CI (`8fb24fb`, on the merge ref) already showed both:

1. **`sabotage_wx_s2.py` has M2's defect:** `ROOT, CXX = sys.argv[1], sys.argv[2]`, an IndexError under `run.sh`'s
   full pass. CI's host tests on both legs failed on it, and so did M4 here. After M2 it is the only driver that
   reads `sys.argv[1]`.
   - Remedy proposed: M2's change, applied to it as well.
2. **The web build fails to compile `src/AircraftManager.cpp`:** at `:3290`, `wxSprite.setBuffer(wxLayer565,
   SCREEN_SIZE, SCREEN_SIZE, 16)` meets an `LGFX_Sprite` with no `setBuffer`. That class is the web renderer's
   draw-recording shim (`tools/web-renderer/shim/LovyanGFX.hpp`). It has `createSprite` and `getBuffer`, but no
   `setBuffer`.
   - Seen in CI's `web-renderer` `build` on `8fb24fb`. Not reproduced here: web builds wait for 30 GB free, and C:
     has 25.6 GB.
   - Remedy proposed: give the shim a `setBuffer` that does what its `createSprite` does (no allocation in the shim
     either). Only the web build changes; the device's bytes do not.
   - Whether a second error follows the first is unknown. `build.sh` compiles one file at a time under `set -e`, and
     `AircraftManager` is the first, so no later file and no link was attempted. The rest of that file compiled.

**Ruled (~21:55Z):** M1, M1h, M2, AL9′ and M5 accepted. M4 off, with the miss kept. M3′ OK. (1) gets M2's change,
predictions first. (2) gets a `setBuffer`, with a condition: read the firmware's uses of the buffer first. The local
chain is backed up to `backup/wx-device-merge-1104` (`50e359c`).

**M2b, frozen before the code: (1), `sabotage_wx_s2.py`.**

| | check | predicted |
|---|---|---|
| **M2b** | `sabotage_wx_s2.py` takes its root from its own path and its compiler from `$CXX`, as M2 does. The explicit `<root> <compiler>` that `run.sh` passes is still honoured | with no arguments, its output is **identical** to its run with the old arguments (same compiler, g++ 13.3). `--anchors` and `--control` are **identical** to their runs before the change. The lint flags **0** |
| **M4′** | `run.sh` on WSL g++ 13.3 | the only failed blocks are the rig's two (no xtensa toolchain; no Pillow) |

**Outside the set:** stop and report.

**M2b, results:** as predicted.
- With no arguments, the output is byte-identical to the old-argument run (g++ 13.3.0). The driver's sha moved
  `823282732f07` → `ca179be40cd1`, so the change applied.
- `--anchors` (6 plants, 6 anchors) and `--control` (ok 10): byte-identical to their runs before the change.
- The lint flags 0.

**M4′, result:** as predicted. `run.sh` on WSL g++ 13.3.0, 21:56:06Z-22:01:34Z, exit 2.
- The only failed blocks are the rig's two: no xtensa toolchain, and no Pillow for R0/R0b.
- The full driver pass is green: 26 run, 1 skipped (towns, as always), and `sabotage_wx_s2.py` AS PREDICTED.

**(2), read before the code: the ruling's condition cannot be met by a `setBuffer`. Stopped for a new ruling.**
1. **The ruling's test, answered.** The firmware writes `wxLayer565` only through the sprite (`fillScreen`,
   `drawPixel`, `:3387`/`:3391`). It READS it directly: `memcpy(dst, wxLayer565, ...)` at `:3433` (the flat path, on
   every shown frame) and `:2071` (`CheckLayerCopy`, `WX_LOOK_AB` only). By that test, the shim uses the given buffer.
2. **But the shim has no pixels.** It records vector commands, and `LGFX_Sprite::getBuffer()` returns `this` as a
   non-null token.
   - The flat path copies 115,200 B into `dst = sp.getBuffer()`, which is over the canvas sprite object.
   - `DrawSweepOverWeather` writes `uint16_t` pixels through the same pointer.
   - In a web build that reached the weather path, either one is memory corruption, however `setBuffer` is written.
3. **The web build never reaches that path today.** `web_config.cpp`'s map has no `wx-layer`, so `wxLayerEnabled`
   is false. `AllocateWeatherBuffers()` (`:912`) never runs, and `setBuffer` is compiled but never called.
4. **A second build failure is predicted, not observed.** `web_http.cpp` defines `HttpRequestManager` without
   `GetBytes`, which the fetch task calls at `:2896`. Emscripten fails the link on an undefined symbol by default,
   and `build.sh` sets no override.
5. **So "the smoke frames show the weather layer drawn" is a feature, not a fix.** It needs:
   - `wx-layer` on in the web config;
   - a `GetBytes` in `web_http.cpp` that fetches `/wx` through the site's Worker (the site session's side);
   - a raster form for a per-pixel layer in a vector shim (today, 57,600 `drawPixel` per rebuild);
   - the two raw-pointer paths kept out of the web build.

**Options:**
- **(A) Compile only, with weather staying off on the site, as it is today.**
  - `setBuffer` mirrors `createSprite`: it records w, h and depth, and the layer is never enabled, so its contents
    are never read.
  - `web_http.cpp` gains a `GetBytes` that answers as a network failure.
  - The off-ness is made structural: a check fails if the web config turns `wx-layer` on while `getBuffer()` is a
    token.
  - Acceptance: CI's web build green, its smoke and carousel checks as on main, and device bytes unchanged (only
    `tools/web-renderer/` changes).
- **(B) Weather on the website.** A separate item after #445. It needs Daniel's go and the site session's Worker
  side.

**Recommended: (A) for #445.**

**Ruled (~22:25Z): (A), with one change.** The shim's `setBuffer` fails loudly instead of imitating `createSprite`:
reaching it means a per-pixel path was reached, and that must stop rather than corrupt memory. (B) is a separate item
after #445.

**(A), frozen before the code.** Read first:
- **Link gaps:** #445 adds only headers. Of the `.cpp` files it changes, the web build compiles `AircraftManager`
  and `CloudFeed` (`CloudFeed` gains one URL function). Every external call #445 added has a definition in the shims:
  `heap_caps_*`, `mbedtls_sha256`, `ESP.getFreePsram`, `micros`. Of `HttpRequestManager`'s methods, only `GetBytes`
  is undefined there. So `setBuffer` (compile) and `GetBytes` (link) are the two gaps.
- **Main's web run (`43afaac`), per model:** smoke 10 `ok`, carousel 5 `ok`.

| | change / check | predicted |
|---|---|---|
| **WR1** | the shim's `LGFX_Sprite::setBuffer(void*, int32_t, int32_t, uint8_t)` prints a message naming the per-pixel weather layer and `wx-layer`, then aborts | CI's web build **compiles and links both models** (s3-128, s3-21) |
| **WR2** | `web_http.cpp`'s `GetBytes` answers as a dead socket: status 0, `len` 0, `etag` and `maxAge` empty, no request, no counter moved | (with WR1) |
| **WR3** | CI's smoke, each model | **10 `ok`, 0 FAIL, `WEB RENDERER SMOKE AS PREDICTED`**, as on main |
| **WR4** | CI's carousel, each model | **5 `ok`, `CAROUSEL AS PREDICTED`**, as on main |
| **WR5** | `tools/web-renderer/check_wx_off.mjs`: the web config's map turns `wx-layer` on (an entry whose value is not `"false"`) while the shim's `getBuffer()` is the stand-in. Any other form of `getBuffer()` is refused (exit 2), never guessed. `build.sh` runs it and its `--selftest` before compiling, so CI runs both for each model | on this tree: **exit 0**. `--selftest`: control (an unplanted copy) **exit 0**; plant (`{"wx-layer", "true"}` in a copy of the web config) **exit 1**; the plant asserted applied; the real files' sha256 unchanged |
| **WR6** | the diff from `519edec` | touches only `tools/web-renderer/` and `docs/`, so device bytes cannot change |
| **M6** | CI | predicted from finished runs and main at the push, and committed before the push |

**(A), local results** (the code is `9391d28`):
- **WR5:** as predicted. The tree reads OFF (exit 0). `--selftest`: the control exits 0 and the plant exits 1; the
  real files are unchanged (`3fba26a44b83`, `316ddcd512b7`). Under g++ 13.3.0 the shim's `setBuffer` parses, and the
  firmware's call (`:3290`'s exact form) resolves. `bash -n build.sh` is clean.
- **WR6:** as predicted. The diff from `519edec` touches `docs/wx-device.md`, `docs/web-renderer.md` and five files
  under `tools/web-renderer/`. Nothing else in `run.sh` or the workflows reads `tools/web-renderer/`.
- **WR1-WR4:** these are CI's (a local web build waits for 30 GB).

**M6, frozen before the push. Main at the push** is `c039a5efda86`, read twice. It is one commit past my merge (#532:
`docs/` and `proxy/` only, no workflow changed) and merges clean with this head.
- **From finished runs:**
  - main's push `43afaac`: 40 check-runs (4 workflows);
  - #531's PR head: 40 (36 success, 4 skipped: `promote`, `version`, `ship-alert`, `publish`);
  - `8fb24fb`: 41, which is main's 40 plus #445's `build (blipscope-s3-128-wxlook)`;
  - the backup branch's first push: one `print-cards` push run (1 job, success).
- **The pull_request runs:** the same 4 workflows as `8fb24fb`. With main in the base, the PR's diff no longer
  touches `proxy/`, `dashboard/`, the print-card or provisioner paths.
- **The push run:** the push diff `8fb24fb..head` carries main's change to `.github/workflows/print-cards.yml`.
  Print-cards is the only workflow that runs on a push to a branch other than main, so it runs once (the Q69 shape).
- **Predicted, on the pushed head:** **42 check-runs: 38 success, 4 skipped, 0 failure.**
  - the 4 skipped are `promote`, `version`, `ship-alert` and `publish`;
  - the web-renderer `build` passes, with WR3/WR4 as predicted;
  - both host-test legs pass;
  - `build (blipscope-s3-128-wxlook)` passes;
  - `print-cards` passes.
- **The backup branch then takes the same head:** its diff from `519edec` touches no print-cards path, so it adds no
  run.
- **Counted only when no run is queued.**

**M6 and WR1-WR5 in CI, on `1b5bc66` (pushed 22:17:15Z; read at 22:31:48Z, with no run queued twice in a row):
all as predicted.**
- **M6:** 42 check-runs, 38 success, 4 skipped (`publish`, `promote`, `ship-alert`, `version`), 0 failure. The runs:
  `device-ids`, `no-traffic-captures`, `web-renderer` and `firmware` on pull_request, and `print-cards` on push.
- **WR1:** the web build compiled and linked both models; smoke ran against each model's loader.
- **WR3:** smoke 10 `ok` per model (20 in all), `WEB RENDERER SMOKE AS PREDICTED` twice.
- **WR4:** carousel 5 `ok` per model (10 in all), `CAROUSEL AS PREDICTED` twice. 0 `FAIL` lines in the job.
- **WR5 in CI:** `check_wx_off` read OFF and its selftest passed (control exit 0, plant exit 1) before each model's
  compile.
  - CI's shas of the two real files (`ba5c04802783`, `b3ae1d0d6521`) differ from the local run's (`3fba26a44b83`,
    `316ddcd512b7`). The difference is line endings alone: this worktree is CRLF, and LF-normalised the local files
    give CI's shas, which are also the blobs at `HEAD`.

**The abort case (ruled ~22:40Z), frozen before the code.** Read first:
- **Where the abort is reached:** `wx-layer` is read in `AircraftManager::Initialise()` (`:911`), which calls
  `AllocateWeatherBuffers()` and so `setBuffer` (`:3290`). The web build's `web_start()` calls `Initialise()`
  synchronously, so a module started with `wx-layer` `"true"` must stop inside `_web_start()`.
- **How emscripten aborts:** `abort()` reports `Aborted(...)` through the module's `printErr` and throws a
  `RuntimeError` whose message begins `Aborted(`. The shim's own line goes out first, through the same `printErr`.
- **With the abort removed:** `setBuffer` returns and the module runs on. No crop is ever held, because `GetBytes`
  is a dead socket, so `WhatToShow` says Nothing and the raw-buffer paths are never reached. Nothing throws and
  nothing is printed: the two worlds differ in exactly what the case reads.
- **Where it can run:** a web build needs emscripten, and a local one waits for 30 GB. Every row below is CI's. A
  workflow step is needed for the sabotage, because the existing steps run fixed commands.

| | change / check | predicted |
|---|---|---|
| **AB1** | `smoke.mjs` gains **R7**: a fresh module with `CONFIG` plus `wx-layer` `"true"`. Its fetch is the scene's, so no network. `_web_start()` and 30 frames run inside a `try`. R7 holds when something was thrown with `Aborted` in its message **and** `printErr` carried the shim's own line. That line is read from `shim/LovyanGFX.hpp`'s `setBuffer`, taken from the other side, never retyped; if it cannot be read, the result is INSTRUMENT (exit 2) | CI, each model: R7 `ok`, its line showing the thrown `Aborted(` and the message printed. Smoke **11 `ok`**, 0 FAIL, `WEB RENDERER SMOKE AS PREDICTED`. R3-R6 as before (10 `ok`) |
| **AB2** | `tools/web-renderer/sabotage_setbuffer.mjs`: in a COPY of `tools/web-renderer` (same depth, so `build.sh` resolves the repo), `setBuffer`'s fprintf and abort are replaced by `createSprite`'s body. The anchor is asserted once and the copy asserted changed; the real shim's sha is compared before and after. s3-128 is built from the copy, and `smoke.mjs --r7-only` is run on it. Its control is `smoke.mjs --r7-only` on the real `web-dist/s3-128`. A new step in `web-renderer.yml` runs it after smoke | the plant applies and the real shim is unchanged. **Sabotaged: exit 1, R7 the only FAIL**, its line showing nothing thrown and the message absent. **Control: exit 0, R7 `ok`.** The driver prints `SETBUFFER SABOTAGE AS PREDICTED` and exits 0 |
| **AB3** | carousel, each model | 5 `ok`, `CAROUSEL AS PREDICTED`, as before |
| **AB4** | the diff from `80edf65` | touches only `tools/web-renderer/`, `docs/` and `.github/workflows/web-renderer.yml`, so device bytes cannot change |
| **AB5** | CI on the pushed head, with main re-read at the push | the push diff touches no print-cards path, so no push run. The same 4 pull_request workflows run: **41 check-runs, 37 success, 4 skipped** (`publish`, `promote`, `ship-alert`, `version`), 0 failure. The web job lengthens by about one model's build (~40 s) |

Local, before the push: `node --check` on both scripts, and the driver's message reading and plant (exported
functions) run against the real shim.

**Outside the set:** stop and report.

**The abort case, local results (before CI):**
- Both scripts pass `node --check`.
- `smoke.mjs --print-setbuffer-message` reads the shim's line back whole: `web renderer: LGFX_Sprite::setBuffer
  reached -- the per-pixel weather layer (wx-layer) cannot run on a stand-in with no pixels; stopping`.
- `plant()` on the real shim: it applies once, leaving no abort and no message, and refuses a second application
  ("found 0 times").
- The planted shim parses under g++ 13.3.0, with the firmware's call followed by code.
- The workflow YAML parses (13 steps in `build`, the new one before the upload). The runner guard reads 30 `runs-on`
  lines, 0 `ubuntu-latest`.
- **AB4:** as predicted. The diff from `80edf65` is `tools/web-renderer/smoke.mjs`, the new
  `sabotage_setbuffer.mjs`, `docs/` and `.github/workflows/web-renderer.yml`.
- AB1-AB3 and AB5 are CI's.

**What WR5 cannot see, said here so it is not mistaken for coverage:** a page can pass `wx-layer` at runtime through
`web_config_set`, and the website's own page code is in another repo. That path is WR1's to stop: the module aborts
with the message, never corrupts memory. The abort itself is never reached today and nothing here makes it fire. A
smoke case that starts a module with `wx-layer` on and expects the abort would prove it. That is not ruled, so it is
offered, not built.

**Outside the set:** stop and report.

## Ruling of 2026-11-06 ~04:40Z: the avionics look (Daniel's decision, the Blipscope only). The plan, before predictions

Started after #540's 08:05Z reading, as ruled. Nothing below is code, and nothing is frozen yet: five points are the
reviewer's to decide first, because each one changes what the predictions say.

**What is there today** (read at `baac7575`):
- **The layer's colour** is `wxs2::EchoAt(code, pct)` = `Dim(wxpalette::Rain(code), pct)`: Weatherscope's table,
  read through `WxPalette.h`.
  - At rest the layer is at the look's percent: A 40, B 25. Code 1 has its own, ×55/40 (WD7): A 55, B 34.
  - The lit sweep (look 4, `WxSweep.h`) raises a code from that percent toward 100 at the beam, through the same
    `EchoAt`.
  - 14, 15 and dry come from `WxPalette.h`'s `kNoCoverage`, `kMissingHatch` and `kDry`. The layer has no snow: the crop
    carries no type until WXC1 v2.
- **The planes:**
  - colour: `altitudeColor()` when the altitude-colour setting is on, plain green when it is off, grey at no-data;
  - faded by `RadarBlipBrightness`, floor 0.30;
  - look A only: a 1 px black outline, the marker drawn 8 times at 1 px offsets (WD5), measured at **0.1625 ms per
    contact** (W5) and **0.186** (K6, 60 contacts, five label lines).
- **The legend** (`WxLegendHtml.h`) draws every swatch from `wxs2::Pixel888`, so the swatches follow the layer by
  construction. Its rows are Weatherscope's: Light rain 1-4, Moderate 5-7, Heavy 8-10, Hail possible 11-13.
- **`check-wx-legend.py`** asserts `EchoAt`'s source line as written (`return wxpalette::Dim(wxpalette::Rain(code),
  pct);`).

**The plan:**
1. **`include/WxAvionics.h`**, the Blipscope's own table. It is pure C++11 and reuses only `WxPalette.h`'s `Rgb` type
   and `Dim()`:

   | code | dBZ | colour |
   |---|---|---|
   | 1 | 15-20 | dim green (0, 90, 0) |
   | 2-3 | 20-30 | green (0, 200, 0) |
   | 4-5 | 30-40 | yellow (240, 220, 0) |
   | 6-7 | 40-50 | red (230, 0, 0) |
   | 8-13 | 50+ | magenta (255, 0, 255) |

   Anything else is dry. `WxS2.h`'s `EchoAt` reads it in place of `wxpalette::Rain`. Its header comment's "ONE table"
   is amended for this case, citing the ruling. `WxPalette.h` is not touched.
2. **Plane colour with the layer shown** (`wxpolicy::Show::Crop`): a pure function in the same header. Cyan
   (0, 255, 255) below 3,000 m and white (255, 255, 255) at and above it.
   - An unknown altitude (NaN) gets white, as `altitudeColor` treats it today.
   - Emergencies (red), no-data grey, and every reticle, ring and badge are unchanged.
   - With the layer not shown, today's colours.
3. **The edge:** today's outline (8 black copies at 1 px), drawn whenever the layer is shown (Q1).
4. **The tests,** in a new `test/host/test_wx_avionics.cpp`:
   - **AV1, every band edge:** codes 1, 2, 3, 4, 5, 6, 7, 8 and 13 map to their colours at 100 %, and 0, 14, 15 and 16
     give no echo colour.
   - **AV2, flat inside a band:** codes in one band are equal at every percent from 0 to 100.
   - **AV3, Weatherscope's table is unchanged:** a 64-bit FNV-1a over the values of every `WxPalette.h` constant
     (`kRainTable`, `kRain75`, `kRain1`, `kSnowTable`, `kSnowTopCode`, `kDry`, `kNoCoverage`, `kMissingHatch`,
     `kHatchPeriod`), pinned to the value read at the freeze. It hashes values, not file bytes, so a comment edit is
     not a table edit.
   - **AV4, the planes' colour:** 2,999.9 m is cyan; 3,000.0 m is white; NaN is white.
   - **AV5, neither plane colour is a layer colour:** at every fade from 0.30 to 1.0 (10⁻⁵ steps, the device's
     truncation), in RGB565, neither matches any colour the layer can draw, in either look, across the lit sweep's
     whole range of percents. Pixels 14 and 15 are included.
   - **The two ruled sabotages, in `sabotage_wx_avionics.py`:**
     - **S-AV-read:** `EchoAt` reads `wxpalette::Rain` again → exactly AV1 red. Code 3 alone would survive, because
       Weatherscope's code 3 is also (0, 200, 0).
     - **S-AV-edit:** one value of Weatherscope's table changed by one → exactly AV3 red. `test_wx_palette.cpp`'s own C3
       checks would go red too, since they hold the table to the pinned file.
5. **What moves with it:** the expected colours in `test_wx_s2.cpp` and `test_wx_sweep.cpp`, the legend test, and
   `check-wx-legend.py`'s source-line assert, with every driver over them run before any push.
   - Each moved case, and each driver's set, is frozen once the questions below are ruled.
   - Nothing changes in the web build: its layer stays off, and `check_wx_off` still guards that.

**The edge's cost, as far as it can be predicted now:**
- **Look A:** no change. It already draws exactly this edge, and swapping the marker's colour costs nothing.
- **Look B,** if it gains the edge (Q1): **+0.16 to 0.19 ms per contact** (W5's 0.1625 and K6's 0.186). That is about
  **+5.5 to 6.3 ms at 34 contacts** and **+9.8 to 11.2 ms at 60**.
- **Against #445's budget, the firmware's own gate:** frame p95 under the model (35.9 + 0.800 × n) plus 10 ms, and an
  absolute ceiling of 85 ms.
  - At E2:08's usual counts (16 to 34), B with the edge stays within the gate by the same arithmetic that holds for A.
  - At 60 contacts, K6 already put A at 102 ms, over the ceiling, with five label lines. B with the edge would land
    where A is. That is K6's open question, not a new one.
- **Measured in Daniel's bench window:** the outline's own timer (`outlineFrameUs`, the WX_LOOK_AB build), per contact,
  in look B, and the window's `[health] BUDGET BROKEN` lines.

**The five questions for the reviewer:**
- **Q1, the edge in look B.** Look B is "below the fade floor, no outline" by its definition. The ruling gives every
  plane an edge while the layer is on. Does B gain it? My reading is **yes**.
- **Q2, code 1's percent.** "Look 4 keeps its dim and lit percentages" is read here to include WD7's ×55/40 for code 1.
  At rest, dim green is then (0, 50, 0) in A and (0, 31, 0) in B; without it, (0, 36, 0) and (0, 23, 0). Keep ×55/40?
  My reading is **keep**: it changes the table and nothing else.
- **Q3, the legend's rows.** Weatherscope's rows straddle the new bands: "Light rain" 1-4 would show dim green, green,
  green and yellow. The proposal is five rows by band, labelled in dBZ (15-20, 20-30, 30-40, 40-50, 50+), plus "No
  radar coverage" and "No data". Or keep Weatherscope's rows?
- **Q4, the altitude-colour setting.** With the layer shown, cyan and white replace both the altitude colours and the
  plain green of a device with the setting off. Is that right?
- **Q5, what "fits" means.** The proposal: in Daniel's window, look B's frame p95 with the edge stays under the
  firmware's gate at the window's contact count (0 `BUDGET BROKEN` lines), and the edge's own timer reads 0.16-0.19 ms
  per contact. Outside that band, "instrument": stop. If it does not fit, B ships white and cyan without the edge, and
  that is said.

**Outside the set:** none yet. The predictions are frozen after the ruling.

### The ruling (~15:07Z), and the avionics look's predictions: frozen before the code

**As ruled:**
- **Q1:** look B gets the edge while the layer is on.
- **Q2:** code 1 keeps ×55/40. At rest, dim green is (0, 50, 0) in A and (0, 31, 0) in B.
- **Q3:** five band rows, named in words: Very light, Light, Moderate, Heavy, Intense.
- **Q4:** with the layer on, cyan and white replace both the altitude colours and the plain green. This is tied to
  the layer being on, not to a frame being present.
- **Q5:** as proposed, with the edge's timer reported apart from B1's on−off reading.

**One point of the ruling is held, for a fact the code contradicts: the "Snow" row.**
- The ruling adds "Snow" (blue) "because snow still draws". On the Blipscope it does not:
  - the server sends WXC1 **v1** crops (`proxy/src/wx/crop.ts`), which carry no precipitation type;
  - the device's decoder (`WxCrop.h`), layer and colour code (`WxS2.h`) have no snow path;
  - `WxLegendHtml.h`'s header says so ("the layer cannot draw snow until WXC1 v2 brings the type").
- **Two running guards already refuse a snow row:** `check-wx-legend.py` ("a snow row: the layer cannot draw snow")
  and the legend test's `[L1]`.
- **The alternative, and why it is excluded:** snow arrives as reflectivity and draws in the band colours. That is
  true, but then a blue swatch in the legend would name a colour the scope never draws.
- **So the legend below has no Snow row**, and that one point waits for a ruling. Everything else proceeds.

**What changes in the code:**

| | change |
|---|---|
| **C1** | `include/WxAvionics.h`, new. It holds the five ruled colours and `Echo(code)`: 1 dim green; 2-3 green; 4-5 yellow; 6-7 red; 8-13 magenta; anything else `kDry`. It also holds `Plane(altM)`: cyan (0, 255, 255) below 3,000 m; white at 3,000 m and above, and for NaN. It uses `WxPalette.h` only for the `Rgb` type and `kDry`. |
| **C2** | `WxS2.h`: `EchoAt` becomes `wxpalette::Dim(wxavionics::Echo(code), pct)`. The "ONE table" comment is amended, citing this ruling. `Outline(Look)` is retired, since its only caller is C3. |
| **C3** | `AircraftManager::WxOutlineNow()` returns **`wxLayerEnabled`** (the `wx-layer` switch), in both looks and whatever frame is showing. Today it is `wxShowing == Crop && Outline(look)`. |
| **C4** | The marker's base colour: no-data grey as today; otherwise **`wxLayerEnabled ? Plane(alt) : today's`**. Emergencies (`DrawEmergencyAlert`), every reticle, ring and badge, and the fade are unchanged. |
| **C5** | `WxLegendHtml.h`'s rows: Very light (1), Light (2-3), Moderate (4-5), Heavy (6-7), Intense (8-13), No radar coverage (14), No data (15). The header comment follows. |
| **C6** | `WxLookSelectHtml.h`: look B's label "Fainter rain, no outlines" is false after Q1. It becomes **"Fainter rain"**, and A's becomes **"Brighter rain"**. Both looks now outline the planes. |
| **C7** | `check-wx-legend.py` and `wx-fb-check.py` read the band colours from `WxAvionics.h` in place of `WxPalette.h`'s rain table, with the new source lines asserted. `wx-fb-check.py` adds cyan and white to the planes it can see. |
| **C8** | `WxPalette.h` and every Weatherscope file: **untouched**. The diff from `31eed11f` touches none of `src/weatherscope/`. |

**The new tests, in `test/host/test_wx_avionics.cpp`:**

| | check | predicted |
|---|---|---|
| **AV1** | every band edge at 100 %, against the ruling's values typed in the test: codes 1, 2, 3, 4, 5, 6, 7, 8 and 13; and 0, 14, 15 and 16 give `kDry` | ok |
| **AV2** | flat inside a band: 2 = 3, 4 = 5, 6 = 7 and 8 = 9 = ... = 13 at every percent 0-100 | ok |
| **AV3** | Weatherscope's table: FNV-1a 64 over 71 bytes, in this order: `kRainTable`, `kRain75`, `kRain1`, `kSnowTable`, `kSnowTopCode`, `kDry`, `kNoCoverage`, `kMissingHatch`, `kHatchPeriod`. Each `Rgb` counts as r, g, b; each int as one byte | **17800467619102092433**, read from the source at freeze time. It is written in decimal because a 16-hex literal trips the device-id hook |
| **AV4** | `Plane()`: 0 m, -100 m and 2,999.9 m cyan; 3,000.0 m and 12,000 m white; NaN white | ok |
| **AV5** | across faded planes and the layer's colours, compared in RGB565: cyan and white faded from 0.30 to 1.0 (10⁻⁵ steps, the device's truncation), against every layer colour in each look (codes 1-13 from the look's own percent to 100, plus 14's and 15's colours) | **0 equal** |
| **AV6** | the at-rest anchors, typed in the test: A: 1 → (0, 50, 0), 2 → (0, 80, 0), 5 → (96, 88, 0), 7 → (92, 0, 0), 13 → (102, 0, 102). B: 1 → (0, 31, 0), 2 → (0, 50, 0), 5 → (60, 55, 0), 7 → (58, 0, 0), 13 → (64, 0, 64) | ok |

**What moves in existing tests:**
- `test_wx_s2.cpp`:
  - WD4b's expected colours come from the ruled table typed in the test, not from `WxPalette.h`;
  - its anchors are AV6's;
  - WD4e (light rain below code 2 in L*) holds: (0, 50, 0) < (0, 80, 0) in A, and (0, 31, 0) < (0, 50, 0) in B;
  - WD4d holds: no band colour equals an unfaded plane colour;
  - the "plane outline" info line goes, with `Outline()`;
  - WD4f stays information only.
- `test_wx_legend_html.cpp`: `[L1]` reads the seven labels above and still no snow. `[L2]`'s anchor becomes A code 1 =
  `rgb(0,50,0)`. `[L3]` and `[L4]` are unchanged, with 15 swatches.
- `test_wx_look_select.cpp`: the two labels of C6.
- `test_wx_sweep.cpp` and `test_wx_outline.cpp`: **unchanged and passing**. The sweep grades `Lit565` against
  `EchoAt` relatively, and the outline test reads the call site, which stays.

**The sabotages:**
- **The two ruled ones, in a new `sabotage_wx_avionics.py`:**
  - **S-AV-read:** `EchoAt` reads `wxpalette::Rain` → exactly **{AV1, AV2, AV5, AV6}** red.
    - AV2: Rain's codes 2 and 3 differ ((0, 255, 0) and (0, 200, 0)), and so do 8 to 12.
    - AV5: Rain's code 13 is white, and the lit sweep raises it to (255, 255, 255), an unfaded white plane.
  - **S-AV-edit:** `kRainTable[0]`'s red byte plus one → exactly **{AV3}** red. `test_wx_palette.cpp`'s own checks
    would go red too, but this driver runs only `test_wx_avionics`.
- **Plus the guards this change needs:**
  - **S-AV-alt:** `Plane()`'s `<` becomes `<=` → exactly {AV4}, since 3,000.0 m turns cyan.
  - **S-AV-plane:** `Plane()` returns the live green → exactly {AV4, AV5}. A faded green (0, 80, 0) is look A's code 2.
- **`sabotage_wx_s2.py`:** its three plants on `EchoAt`'s line are re-anchored to the new line, keeping their meaning.
  - **"code 13 as the table's black"** and **"S-t2 code 1 from the old blue"** keep `kRainTable[0]`, which still
    compiles: their sets are unchanged, {WD4b A, WD4b B}. Under S-t2 the old blue stays below code 2 in L*.
  - **"the dim dropped": its set moves**, from {WD4b A, WD4b B, WD4d A, WD4d B} to **{WD4b A, WD4b B}**. Weatherscope's
    undimmed green and yellow were plane colours; no undimmed avionics colour equals an unfaded plane colour in
    RGB565. Its comment is changed to say so.
  - The other three plants, and the unplanted run's `OK_COUNT` (10), are unchanged.
- **`sabotage_wx_legend_html.py` and `sabotage_wx_look_select.py`:** their sets as before, with the labels moved.
- **All drivers are run before any push,** and so is the driver-count lint.

**Where they run:** `run.sh` under `wsl -d Ubuntu-24.04` (g++ 13.3), with free space checked first. The only failed
blocks are the rig's two (xtensa, Pillow). Then `blipscope-s3-128` and `blipscope-s3-128-wxlook` build.

**The cost, and Q5's reading, for the bench window (frozen before that window, with its protocol):**
- **The edge's own timer** (`outlineFrameUs`), in look B: **0.16-0.19 ms per contact per frame.** Outside that band
  reads "instrument": stop.
- **B1 reports the layer itself:** (on − off) **minus the edge's timer**, beside the raw on − off. With look B's edge,
  the raw figure includes about 6 ms of plane drawing at 34 contacts.
- **0 `[health] BUDGET BROKEN`** at the window's contact count. The 60-contact case stays K6's question.
- **Daniel's three, his call and not graded:** dim green at 15-20 dBZ, or nothing below 20; the lit sweep on these
  colours; the plane edge.

**CI:** predicted at the push, from finished runs that postdate main's last job-set change and from main at the push.
#445 also needs main merged in first, with its own predictions, because its last run predates both #549 and #552.

**Amended before any code (C7, `wx-fb-check.py`):**
- **Its plane colours need no addition.** Cyan and white are already two of `altitudeColor`'s five, which it reads
  from the source.
- **Its rule (2), "outlines, look A", becomes "outlines, both looks",** because Q1 gives look B the edge. `--look B`
  then grades (2) as `--look A` does.
- **Its rule (3), "an outline drawn while no layer is shown", stands as written** for the `--off` arm, the switch off.
  C3 ties the edge to the switch, so a switch-off frame still has no edge. A frame with the switch on and no crop
  showing (stale, or outside coverage) now draws the edge. No arm captures that state, and nothing claims to grade it.
- **Its selftest:** a look-B case of rule (2) is added, a marker with no edge beside weather, which must FAIL. The
  selftest's count rises by that one case.

**The reviewer's ruling of ~15:16Z on the held Snow row:** leave it out. Recorded as ruled, beside Q3: **the reviewer's
miss.** Q3's premise, "snow still draws", was wrong: the Blipscope has no snow path, so a blue row would describe
nothing it draws. The rest of the ~15:07Z ruling stands. C5's seven rows are final.

**Amended before C3 and C4 were written: "the layer is on" is `WxEnabled()`, not the bare switch.**
- `WxEnabled()` (`AircraftManager.cpp`) is `wxLayerEnabled && wxBuffersOk && useCloudSource && !cloudUrl.isEmpty()`:
  the switch on, the buffers allocated, and the cloud source in use. It does not depend on whether a frame is
  present, which is what Q4 asks.
- **Why not the bare switch:**
  - with a failed allocation, the header's own comment says the layer stays off;
  - on OpenSky or a local feed, the layer never draws.
  In both cases the bare switch would turn the planes cyan and white over no weather at all.
- **C3:** `WxOutlineNow()` returns `WxEnabled()`. **C4:** the marker's base colour is
  `WxEnabled() ? Plane(alt) : today's`, with no-data grey first as today.

### Re-registered (ruling of ~15:18Z, Daniel's decision): drizzle hidden. Before the code that touches code 1

**As ruled:**
- Code 1 (15-20 dBZ) is **not drawn** on the Blipscope: it draws as dry. Codes 2-13 are unchanged.
- Q2's ×55/40 for code 1 is moot.
- The legend loses "Very light".
- The bench window shows this cockpit default. Bringing drizzle back is a one-line change and its own ruling.

**"Draws as dry" means exactly what code 0 does, in the layer and under the sweep.** Giving code 1 a black colour
would not do it: look 4's `Lit565` would then draw code 1 as black inside the green wedge, a hole where code 0 shows
the wedge's green.

**What changes against the frozen C1-C8:**

| | change |
|---|---|
| **C1′** | `WxAvionics.h` gains `kFirstDrawn = 2` and `Drawn(code)` (codes `kFirstDrawn`-13). `Echo()` returns `kDry` for any code not drawn. `kDimGreen` stays in the table, so drizzle comes back by setting `kFirstDrawn = 1`: the one line the ruling names. |
| **C2′** | `WxS2.h`: `EchoAt` and `Pixel888` draw a code only when `wxavionics::Drawn(code)`, so code 1 gives `kDry` and the background, as code 0 does. `CodePercent` stays, dormant: its code-1 branch reaches no pixel while `kFirstDrawn` is 2. Its comment says so. |
| **C2″** | `WxSweep.h`'s `Lit565` lights a code only when `wxavionics::Drawn(code)`. Anything else, code 1 included, is the wedge's green, as code 0 is. The call text `wx-fb-check.py` asserts, `LitPercent(wxs2::CodePercent(code, pct), lvl)`, is unchanged. |
| **C5′** | The legend's rows: Light (2-3), Moderate (4-5), Heavy (6-7), Intense (8-13), No radar coverage (14), No data (15). **6 rows, 14 swatches**, and no swatch for code 1. |
| **C7′** | `check-wx-legend.py` and `wx-fb-check.py` read the drawn codes as `kFirstDrawn`-13 from `WxAvionics.h`. Code 1's colour and percent leave their weather and lit sets. |

`wxcrop::IsEcho` is unchanged. It is the crop's own meaning, used by Weatherscope and the replay tools; the
Blipscope's drawing decides through `Drawn()`.

**The tests, restated (`test_wx_avionics.cpp`, 7 checks):**

| | check | predicted |
|---|---|---|
| **AV1** | the band edges at 100 %: 2, 3, 4, 5, 6, 7, 8 and 13 their colours; **code 1 dry (the ruled addition)**; 0, 14, 15 and 16 dry | ok |
| **AV2** | flat inside a band, as frozen | ok |
| **AV3** | Weatherscope's table hash, **17800467619102092433**, as frozen | ok |
| **AV4** | `Plane()`, as frozen | ok |
| **AV5** | faded cyan and white against the layer's colours (codes 2-13 through the lit range, plus 14 and 15) | 0 equal |
| **AV6** | the anchors, **8** (code 1's two dropped). A: 2 → (0, 80, 0), 5 → (96, 88, 0), 7 → (92, 0, 0), 13 → (102, 0, 102). B: 2 → (0, 50, 0), 5 → (60, 55, 0), 7 → (58, 0, 0), 13 → (64, 0, 64) | ok |
| **AV7** | **code 1 draws exactly as code 0**: `Pixel888` on a 16 × 16 patch, and `Lit565` at every level 0 to `kPeak`, in both looks | ok |

**`sabotage_wx_avionics.py`, 5 plants:**
- **S-AV-drizzle (the ruled one):** `kFirstDrawn = 1`, so code 1 is drawn dim green → exactly **{AV1, AV7}**.
- **S-AV-read:** `EchoAt` reads `wxpalette::Rain` → exactly **{AV1, AV2, AV5, AV6}**, as frozen. `Drawn()` still
  gates code 1, so AV7 stays green.
- **S-AV-edit** → {AV3}. **S-AV-alt** → {AV4}. **S-AV-plane** → {AV4, AV5}. All as frozen.

**`test_wx_s2.cpp`, still 10 `ok` lines:**
- WD4b: codes 2-13 are the table at the look's percent and never the background; **code 1 is `kDry`**. Its anchors
  are AV6's.
- **WD4e is retired:** light rain below code 2 in L* has no subject once code 1 is not drawn. **WD4g** takes its
  place: code 1 is the background at every pixel of a 16 × 16 patch. The driver's parser widens from `WD4[a-f]` to
  `WD4[a-g]`.

**`sabotage_wx_s2.py`, 5 plants (was 6):**
- **"S-t1 code 1 at the plain percent" is retired.** It plants into `CodePercent`'s code-1 branch, which reaches no
  pixel now, so it could not turn anything red: a plant that cannot fire proves nothing.
- **"S-t2 code 1 from the old blue":** its inserted line comes before `Drawn()`, so code 1 is drawn → **{WD4b A,
  WD4b B, WD4g A, WD4g B}**.
- **Unchanged:** "code 13 as the table's black" {WD4b A, WD4b B}; "the dim dropped" {WD4b A, WD4b B}, as amended at
  `68a87fbc`; "B at A's factor" {WD4b B}; "14 drawn as 0" {WD4c A, WD4c B}.
- The copy tree gains `include/WxAvionics.h`, as does `sabotage_wx_look_select.py`'s. Neither changes a set.

**`test_wx_legend_html.cpp`:**
- **[L1]:** the 6 labels above, and no snow.
- **[L2]:** echo swatches for 2-13 (12 found), each `wxs2`'s colour. The anchor is A's code 2, `rgb(0,80,0)`. There is
  no `data-code="1"`.
- **[L3]:** unchanged.
- **[L4]:** no '%', and **14 swatches**.

**`wx-fb-check.py`'s selftest:** one look-B case of rule (2) is added, as amended.

**Amended before any run: S-t2's set is {WD4b A, WD4b B}, not {WD4b A, WD4b B, WD4g A, WD4g B}.** I mis-evaluated it.
`Pixel888` gates on `Drawn()` itself, so a code-1 colour planted in `EchoAt` never reaches a pixel: WD4g, which reads
`Pixel888`, stays green, and only WD4b, which reads `Echo()`, goes red. Its set therefore equals its old one.

**Also made in the code step, changing no set:**
- `sabotage_wx_legend_html.py`'s S-leg keeps its meaning, one level off: code 5 is now typed as `rgb(98,90,0)`, the
  avionics yellow at 41 %, where the layer draws `rgb(96,88,0)`. It was `rgb(105,105,0)`, Weatherscope's yellow at
  41 %. The plant would have turned [L2] red either way; the change keeps its comment true.
- `sabotage_wx_look_select.py`'s S-label is re-anchored on the new label, as "Brighter rai".

**Amended before `wx-fb-check.py` was edited: its selftest, case by case.** Rule (2) was gated
`r2 = "n/a" if look != "A"`. Opening it to look B changes what two existing look-B cases mean, since both draw markers
with no edge:
- **"look B, no outline (weather on the middle ring, ungradable in B)"** becomes "look B, the edge drawn (...)", with
  the edge drawn. Predicted **BLIND**, as before: (1) has nothing gradable, since that ring's colour is a weather
  colour of B.
- **"look B, weather across the outer ring"** becomes "look B, the edge drawn, weather across the outer ring".
  Predicted **PASS**, as before.
  - From the source's rings (119, 78, 39): the marker's centre sits 33.5 px from the outer blob's centre (radius 30),
    so weather lies 2-3 px out and (2) is exercised.
- **New: "look B, no edge, weather across the outer ring"** → **FAIL**. Its 1 px border is wet.
- **The synth's rain colour:** it drew "code 8, red" as (255, 0, 0) at the look's percent, and code 8 is now magenta.
  It becomes codes 6-7's red, (230, 0, 0) at the look's percent, still guarded by its `assert rain in weather`.
- **Every other case: as before.** The selftest reads **34** cases (33 + 1), and `sabotage_wx_fb_check.py`'s
  `--control` count moves 33 → 34 in its one place.

**Outside the set:** stop and report.

### Results, first local run (2026-11-06, 15:31Z; WSL Ubuntu-24.04, g++ 13.3.0): three readings off, stopped

**As predicted:**
- **`test_wx_avionics`:** AV1-AV7 ok. AV3 read 17800467619102092433, the pinned value.
- **`sabotage_wx_avionics`:** S-AV-drizzle {AV1, AV7}; S-AV-read {AV1, AV2, AV5, AV6}; S-AV-edit {AV3}; S-AV-alt {AV4};
  S-AV-plane {AV4, AV5}. The real headers were unchanged.
- **`test_wx_s2`:** 10 ok. WD4f, information only, reads "2 3" in A and "none" in B.
- **`sabotage_wx_s2`:** all 5 plants as predicted, S-t2 included, as amended.
- **The legend:** `test_wx_legend_html` reads 6 rows and 14 swatches in each look; `sabotage_wx_legend_html` S-leg →
  {L2}.
- **The look select:** `test_wx_look_select` K1 and K2 ok; `sabotage_wx_look_select` S-label {K1}, S-default {K1,
  K2}.
- **The outline:** `test_wx_outline` 3 ok, and `sabotage_wx_outline`'s 2 plants as before.
- **`check-wx-legend.py --selftest`:** 7 of 7.

**Off, three readings. All three are my predictions and test scaffolding, not the firmware:**
1. **`test_wx_sweep` [W2]: FAIL, 236 mismatches** (predicted unchanged and passing). `sabotage_wx_sweep`'s control
   then failed, which is a rig reading.
   - **The cause:** W2 lists the lit codes as 1-13, with code 1 at ×55/40. Since the drizzle ruling, code 1 shows the
     wedge's green. Per look, that is 117 mismatched levels (`Green565` is 0 only at levels 0-3) and 1 at the beam,
     so 2 × 118 = **236**, exactly.
   - **The alternative, and why it is excluded:** a fault in `Lit565` for a drawn code, 2-13. Any such fault would add
     mismatches beyond 236, and AV7, which grades code 1 against code 0 directly, passed.
   - **My miss:** the re-registration said "the sweep grades `Lit565` against `EchoAt` relatively". W2 also states
     which codes are lit, in its own words, and I did not read that far.
2. **`wx-fb-check` selftest, "look B, the edge drawn (weather on the middle ring, ungradable in B)": PASS** (predicted
   BLIND).
   - **The cause:** read from the checker's own `load_source`, **no ring colour is a weather colour of either look**.
     The middle ring, `0x0200` (0, 64, 0), was Weatherscope's code 2 at B's 25 %, which is what made it ungradable.
     So the ring is gradable now, and (1) is exercised and passes.
   - **The consequence, and it is the larger finding:** the checker's ungradable-ring branch cannot be reached with
     the real palette in either look. It is dormant, and that case was its only exercise.
3. **`wx-fb-check` selftest: crashed at "L1 a label-and-weather stroke"** with "the stroke means nothing".
   `sabotage_wx_fb_check` crashed with it.
   - **The cause:** that case hard-codes the stroke as `0x0320`, Weatherscope's A code 2 at (0, 102, 0). The only
     colour that is both a label colour and a weather colour of A is now **`0x0280`**, the avionics green at 40 %.
   - Its assertion is the guard working: it refused a case that no longer means anything.
   - **Not read:** the cases after L1 (L2, J1, J2) and the driver's plants.

**Proposed fixes (not applied):**
- **F1, W2:** the lit codes become 2-13, typed in the test (drizzle hidden), and code 1 joins "others, the wedge
  green". The code-1 percent leaves W2.
- **F2:** the middle-ring case becomes "look B, the edge drawn, weather on the middle ring" → **PASS**. Plus a new
  **branch case**: the same frame graded with the middle ring's colour added to look B's weather set → **BLIND**. That
  keeps the dormant branch under a test, since the real palette no longer reaches it.
- **F3:** the stroke's colour is drawn from the sets, `min(label ∩ weather[look])`, which is `0x0280` today. Its
  assertion stays, so a palette with no such colour still refuses the case.

**New frozen predictions, for the re-run after a ruling:**
- `test_wx_sweep`: W2 ok, 0 mismatches; every other row as before.
- `sabotage_wx_sweep`: its control passes, and every plant as its driver states.
- `wx-fb-check --selftest`: **35** cases (34 + the branch case), every one as its row states, with L1 PASS, L2 FAIL,
  J1 PASS and J2 UNTRUSTWORTHY.
- `sabotage_wx_fb_check`: `OK_COUNT` 35 in its one place, and every plant as its driver states.
- **Then:** every changed test and driver again, `run.sh` in full under WSL, and both builds.

**Outside the set:** stop and report.

### The ruling (~15:39Z): F1-F3 approved, misses kept. The re-run (16:30Z): one reading off, stopped

**As predicted:**
- `test_wx_sweep`: W2 ok, **0 mismatches**, and every row passes.
- `sabotage_wx_sweep`: its control passes, and its 4 plants read as stated: S-w {W3-in}; S-span {W3-in, W5a};
  S-spanrec {W3-in, W5a, W5b}; S-noclr {W3-in, W5a}.
- `wx-fb-check --selftest`: **35 ok, 0 FAIL**, so the run reached L1 and every case after it:
  - L1 PASS, L2 FAIL, J1 PASS, J2 UNTRUSTWORTHY;
  - the middle-ring look-B case PASS, and the synthetic branch case BLIND.
- Everything else as in the first run: `test_wx_avionics` and its 5 plants; S2, legend, look select and outline, with
  their drivers; `check-wx-legend` 7 of 7.
- `sabotage_wx_fb_check`: its control passes, and 10 of its 11 plant rows read as stated.

**Off: `sabotage_wx_fb_check`'s S-label-all.**
- **The reading:** red {L2, "no outline, look A", "the old r=4 disc outline", **"look B, no edge, weather across the
  outer ring"**}. The frozen set has the first three.
- **The cause:** the plant replaces rule (2)'s wet-border FAIL with `if False:`, so every case that expects (2) to
  fail a marker goes red. The case I added is look B's twin of "no outline, look A", and it fails through the same
  line.
- **The alternative, and why it is excluded:** the plant breaking something else in look B. Excluded because the
  plant's only change is that one line, and the case's FAIL in the clean run comes from it ("without an outline 1").
- **My miss, and it is a known shape:** a new case moves older drivers' whole sets (memory `sabotage-drivers-not-in-ci`,
  "register before running"). I registered the selftest's new cases and its count, and not the plants that grade them.

**Proposed fix (not applied):** S-label-all's set gains "look B, no edge, weather across the outer ring", in the code
and its docstring. Predicted on the re-run: all 11 plant rows as stated, and the driver exits 0.

**Outside the set:** stop and report.

### The ruling (~16:33Z): the S-label-all fix approved, miss kept. Results, and the next predictions

- **`sabotage_wx_fb_check`, re-run (17:00Z): as predicted.** All 11 plant rows as stated; S-label-all red {L2, "look
  B, no edge, weather across the outer ring", "no outline, look A", "the old r=4 disc outline"}. Exit 0. The checker
  and its fixture were unchanged.
- **Standing from this ruling:** for every new case, before freezing, check each existing plant against it, and
  restate any set it joins.

**Predicted before they run:**

| | run | predicted |
|---|---|---|
| **R1** | `bash test/host/run.sh` under `wsl -d Ubuntu-24.04` (g++ 13.3) | **exit 2, with exactly the two environment blocks failed**, as on every WSL run: "the same TU, for the board" (no xtensa) and "Weatherscope R0 and R0b" (no Pillow). Everything else is green, and specifically: the new "WX avionics" block, 7 ok, and its driver AS PREDICTED; WxS2, the legend, the look select, the sweep and the outline as above; "sabotage anchors", every anchor once, the avionics driver's 5 included; "sabotage controls", every driver's control, the avionics driver at 7 and the fb-check driver at 35; the driver-count lint, 0 flagged |
| **R2** | `pio run -e blipscope-s3-128` | builds, exit 0 |
| **R3** | `pio run -e blipscope-s3-128-wxlook` | builds, exit 0 |

The two builds run one at a time, after a free-space check (30 GB floor). **Outside the set:** stop and report.

**R1, read (17:01-17:07Z): as predicted, with one item outside the stated set.**
- `run.sh` exit 2, with exactly the two environment blocks failed: "the same TU, for the board" and "Weatherscope R0
  and R0b". These are the only `FAIL` lines.
- **As named:**
  - "WX avionics": 7 ok, and its driver AS PREDICTED;
  - anchors: avionics 5 plants and 5 anchors, fb-check 11 and 11, all present exactly once;
  - controls: the avionics driver and the fb-check driver, each "all as the table";
  - the driver-count lint: 28 drivers, 0 flagged, 3 pinned lines.
- **Outside the set: `sabotage_wx_towns.py` reads SKIP** in both the controls pass and the drivers pass ("28
  driver(s): 27 run, 1 skipped").
  - Its reason: it needs the Census archives (`WX_TOWNS_GAZ`, `WX_TOWNS_SUBEST`), which "no CI runner holds". It is
    counted apart and never passed, by design, and it has nothing to do with this change.
  - My R1 said "everything else is green" and did not name it. It is the same shape as the WSL two-block note: an
    environment fact the prediction must name. It is reported, not explained away.
  - **Proposed:** WSL predictions name it from now on, as a third environment item beside the two blocks.
- The merge and the push wait for the ruling on this item. The builds (R2, R3) do not depend on it and go ahead.

**R2 and R3, read: as predicted.** Built from PowerShell, one at a time, incrementally (both build directories already
existed in this worktree):
- `blipscope-s3-128`: SUCCESS, exit 0, 69 s (17:10-17:11Z);
- `blipscope-s3-128-wxlook`: SUCCESS, exit 0, 68 s (17:11-17:12Z), with 30.8 GB free at its start.

### Main merged into #445: frozen before the merge

**Read first (read-only, 17:13Z):**
- Main is 40 commits ahead of #445's merge base, `43afaacd4bd8` (2026-11-04).
- `git merge-tree` finds **one conflict**: `scripts/check-no-bench-hooks.sh`, the `MARKERS` line. Main (#552,
  `84409651`) added `"[ota-bench]"`; #445 added `"[wx-bench]"`.
- The 7 other files changed on both sides auto-merge: the firmware workflow, `web-renderer.yml`, `docs/web-renderer.md`,
  `platformio.ini`, `skus.yml`, `test/host/run.sh`, `tools/web-renderer/build.sh`.
- **Job keys:** main added exactly one job, `ota-identity` (#552), and #445 adds none. `web-renderer.yml`,
  `device-ids.yml` and `no-traffic-captures.yml` have the same job keys at the base, on main and on #445. Main's
  matrix lost the 8 s3-146 legs (#549).

| | step | predicted |
|---|---|---|
| **MG1** | `git merge origin/main`, at its head then, named | exactly that one conflict. Resolved as the union, main's marker first: `... "[bench-force-starve]" "[ota-bench]" "[wx-bench]" )`. No other conflict |
| **MG2** | `run.sh` under WSL | exit 2: exactly the two environment blocks failed, and `sabotage_wx_towns.py` SKIP in both driver passes (now named); everything else green, the avionics block and drivers included |
| **MG3** | both builds | SUCCESS |
| **MG4** | `check_device_ids.py` and `check_wifi.py`, before the push | OK, 0 findings |
| **MG5** | CI on the pushed head, read only when nothing is queued, twice | **34 check-runs: 30 success, 4 skipped** (`publish`, `promote`, `ship-alert`, `version`), 0 failed |

**MG5 is derived by the rule, not read from a baseline.** No finished run of this PR's workflow set postdates main's
last job-set change (`84409651`); main's last workflow change, `259e8688`, adds a step. The derivation is AB5's 41
(37 success + 4 skipped), minus the 8 s3-146 legs, plus `ota-identity`: 34. **Outside the set:** stop and report.

**The ruling (~17:15Z):** the towns skip is accepted and named in every WSL prediction from now on. The merge is
approved as predicted, and MG5 is accepted as a derived prediction.

**Results (2026-11-06, 17:15-17:25Z):**

| | read | verdict |
|---|---|---|
| **MG1** | merged origin/main at `c2caa9d43609` as `3dad828b`. Exactly one conflict, `check-no-bench-hooks.sh`, resolved as `... "[bench-force-starve]" "[ota-bench]" "[wx-bench]" )`; `bash -n` clean. Main's commits since the 17:13Z read are docs only, with no workflow or `skus.yml` change | **as predicted** |
| **MG2** | `run.sh` under WSL exit 2. Failed: exactly "the same TU, for the board" and "Weatherscope R0 and R0b". `sabotage_wx_towns.py` SKIP in both driver passes ("30 driver(s): 29 run, 1 skipped"; main brought 2 drivers). The avionics block and its driver green; the count lint 0 of 30 flagged | **as predicted** |
| **MG3** | `blipscope-s3-128` and `blipscope-s3-128-wxlook` SUCCESS, about 60 s each. 31.5 GB free at each start: 1,258 MB of this session's own `node_modules` in 6 finished scratch worktrees was deleted first, by path, after listing their sizes | **as predicted** |
| **MG4** | `check_device_ids.py`: no real device id (1,683 files). `check_wifi.py`: names 0, BSSIDs 0, LAN 0, OK | **as predicted** |

MG5 is read after the push.

**MG5, read (17:40Z): OFF.** CI on `503dd96563fa`: 34 check-runs (as predicted), but **2 failures**: `sku-readers`
and `ota-identity`. As ruled, the bench window does not start, and it moves.
1. **`sku-readers`:** "these files reference the firmware workflow and are not on the reviewed list: docs/wx-device.md".
   - **The cause:** my merge-prediction text above named the firmware workflow's file, once. The 10-26 ruling forbids
     exactly that, and it was in my notes.
   - **The alternative, and why it is excluded:** an older mention brought in by the merge. Excluded: the file at the
     merge base has none, and the one at the head is in my new paragraph.
2. **`ota-identity`:** "`test/fixtures/ota/identities.txt` is not what the fleet derives; fleet only:
   `blipscope-s3-128-wxlook - s3-128`".
   - **The cause:** #552's table lists every env that compiles `OtaUpdater.cpp`. #445's `skus.yml` adds that bench
     env, and the merge brought main's table without its row.
   - **The alternative, and why it is excluded:** a broken derivation. Excluded: the check names exactly that one env,
     and nothing else differs.
   - MG5's count was derived from job keys; the job's CONTENT reads the fleet's envs, and I did not apply it.

**My process misses, recorded:**
- **I did not run the firmware workflow's own jobs locally before the push.** My off-prediction notes ask for exactly
  that. Both failures would have shown locally.
- **While reading the cause, I ran `check_ota_identity.py --emit-table`, expecting a preview. It writes the table.**
  The working copy was changed by one row, `+blipscope-s3-128-wxlook - s3-128`. It was restored from HEAD at once, and
  its blob hash then equalled HEAD's. Nothing was committed or pushed. That was a mutating command used to answer a
  question.

**Proposed fixes (not applied):**
- **P1:** the paragraph says "the firmware workflow" in place of its file name. The rule is not to name the file, so
  the doc is not added to `ALLOWED_MENTIONS`.
- **P2:** `identities.txt` gains exactly that one row, by `--emit-table` (the check's documented remedy). The diff is
  one line.

**New frozen predictions, for after a ruling:**
- Locally, before the push: `skus.py --check-readers` passes; `check_ota_identity.py --check-table` passes; the
  device-id and Wi-Fi checks pass.
- CI: **34: 30 success, 4 skipped, 0 failed.**
- **The window:** at 18:45Z still, if the ruling lands by about 18:05Z (the fixes, the local checks, the push, and
  about 15 min of CI). Otherwise, a time Daniel picks.

**P1 and P2 ruled (~17:57Z) and pushed as `c8234d7639a3` (18:01Z).** The local checks read as predicted:
- `skus.py --check-readers`: OK, 16 reviewed mentions;
- `check_ota_identity.py`: `--selftest`, `--fleet-sabotage`, `--fleet` and `--check-table` all pass;
- the device-id and Wi-Fi checks: OK.

**CI, read (18:19Z): OFF.** 34 check-runs: 27 success, 4 skipped, **3 failed**: `host-tests` and its two legs
(ubuntu-24.04 and 26.04). As ruled, the window does not start, and Daniel picks a new time.
- **The cause: P2's row moved #552's frozen counts.** `test_ota_identity` and `test_ota_install` read
  `identities.txt`. With 8 identities (was 7), the unplanted runs read:

  | row | read | frozen |
  |---|---|---|
  | R1 | 24/24 (8 × 3) | 21/21 (7 × 3) |
  | M1 | 38 accepted, 26 refused | 27, 22 |
  | M2 | 78 of 78 | 66 of 66 |
  | M3 | 16 accepted, 48 refused (22 cross-scope) | 11, 38 (16) |
  | O10 | 16 no-record | 14 |

  Every matrix reads **"0 off the rule"**: the accept rule holds on every pair, and only counts frozen on 7
  identities moved. The `sabotage_ota_*` drivers' controls failed on those same unplanted rows. The O4-ii and O4-iii
  FAIL lines in the log are inside the drivers' PLANTED runs, where S-ID1b turns them red by design.
- **This is by design.** `test_ota_identity.cpp`'s header: "A new env changes them, and that is deliberate: a new
  identity is the moment to re-read the rule, so the frozen numbers fail rather than follow."
- **The alternative, and why it is excluded:** a fault in the OTA rule from #445's code. Excluded: #445 changes no OTA
  file; every matrix reads 0 off the rule; and `503dd96563fa`, the same firmware without the row, passed `host-tests`.
- **My miss:** a table row has readers beyond its own check. I ran the checks the ruling named, but not `run.sh`
  after P2, and the table's other readers are host tests. It is the "new rows move older drivers' sets" shape again,
  one level up: a new fleet row moves frozen test counts.

**Re-reading the rule for the new identity, as the test asks.** `blipscope-s3-128-wxlook` derives (scope none, board
s3-128), the same identity as `blipscope-s3-128` and `blipscope-s3-128-joindiag`. So an s3-128 radar would accept
that image, and the bench image would accept a radar image. **Its consequence is nil today:** the env is slug-less, so
no binary is published and no OTA path offers it. That is the reading for a ruling.

**Proposed, for a ruling (none applied):**
- **(a), recommended:** the frozen counts take the 8-identity values the runs read: R1 24/24; M1 38, 26, 0; M2 78 of
  78; M3 16, 48 (22), 0; O10 16, 0, 0, 0. The sabotage drivers' sets are re-checked against the new row, as the
  standing rule asks. This is #552's file, so it is the OTA identity owner's ruling.
- **(b):** keep the bench env out of the OTA identity set: it does not compile `OtaUpdater.cpp`. That is a build change
  to a bench image, and a reason the table cannot see.
- **(c), not proposed:** dropping the env from `skus.yml`, which would take a built env out of CI (the 1.75" lesson).

**Predicted after (a):** `run.sh` under WSL, everything green but the two environment blocks and the towns skip; the
OTA drivers as their sets state; CI **34: 30 success, 4 skipped, 0 failed**.

### Daniel's bench window (ruled ~17:15Z: 18:45Z, about 45 min, once Daniel confirms): frozen before it opens

**The protocol is the replay session's** (RC1, RP2, RP6's three arms, RS1-RS6, the restore remedy, the scan: "The
replay route" and the K6 driver's rules). A driver derived from `replay_redo.py` runs it. **The changes, all to fit
45 min:**
- **A flash first:** `bench-flash.ps1 -PioEnv blipscope-s3-128-wxlook -Board blipscope-bench -AppOnly -NoCapture`,
  from this branch's pushed head, `503dd96563fa`. App only, so NVS and E2:08's settings are kept.
- **RP1 (S-old, the age limit's sabotage) is dropped.** It was proven on 10-29 and 10-31 and is not this window's
  question. MODE fresh is set before the reboot, so the first `[wx]` line after it is the fresh crop.
- **The arms are shorter:** A 10 min, B 6 min, off 6 min (were 11 each), each after a 60 s settle following its
  setting.

**Predicted:**

| | check | predicted |
|---|---|---|
| **V1** | the flash, and which image runs | bench-flash exit 0. The page's look select reads exactly "Brighter rain" and "Fainter rain", labels only this build carries. The boot banner reads `[build] env=blipscope-s3-128-wxlook` and `[wx-bench]` |
| **V2** | the start state, read after the flash | layer on, look A, cloud-url blank. Otherwise the driver stops before RC1 |
| **V3** | RC1 and RP2 | the crop tool exits 0; the device's parser reads the crop Ok. The first `[wx]` line after the reboot is `replaced` with the fresh frame, and `layer rebuilt` follows |
| **V4, the edge's own timer** | the `[health] outline=` lines inside each arm, per contact (the line's average divided by the `[health] frame` line's n) | **0.16-0.19 ms per contact, in arm A and in arm B**. Outside that band reads "instrument": stop. Arm off: no `outline=` line |
| **V5, B1's on−off, reported apart** | medians of the `frame p95` lines wholly inside each arm | **reported, not graded**: (A − off) and (B − off), each raw and minus that arm's edge time per frame. The layer's own cost was measured directly at 3.82 ms (push − fill) |
| **V6, over-budget lines** | `[health] BUDGET BROKEN` in each arm | **0** in every arm, at the window's contact count (reported). The 60-contact case stays K6's |
| **V7, the restore** | RS5 | the cloud-url cleared, layer on, look A; no proxy request in the 5 min after; the page "as before" |
| **V8, RS3** | the scan | no address, key, id or coordinate in the driver's log, the proxy's log or the run record |

**Daniel's three, his call and not graded:** drizzle hidden (the cockpit default); the lit sweep on the new colours;
the black edge on the cyan and white planes.

**The window holds nothing else.** This session starts no build, test or other flash from the window's start to
RS3's end. The driver does not measure the PC's load (W5⁵'s did), so that is a statement about this session, not a
reading. **Outside the set** (any row, or a reading this table does not name): stop and report.

**Amended before the window opened: three rows, after the reader's control.** The reader was run against the 10-31
replay session (an older image, n = 5-7). That run is its control: it must fail V1 (nothing flashed) and V4 (no edge
in look B then). It did both, and it showed three of my rows were wrong:
- **V4, as frozen, could not hold.** The firmware prints `outline=0/0us` when nothing is drawn, so the layer-off arm
  has outline lines, reading 0.
  - **V4 now:** the edge is drawn in both on arms (median above 0 ms per frame) and not in the off arm (0), graded at
    any n.
  - **V4b, the band, 0.16-0.19 ms per contact:** graded only at a median n of 16 or more. At n = 6 the control read
    **0.195**, the timer's fixed overhead spread over few contacts; the band was measured at 16-60.
- **V6:** graded at a median n of 16 or more in every arm, and reported below that. **The prior, stated:** the 10-31
  replay read A 0 of 20, B **6 of 21**, off 0 of 20, at n = 5-7. Look B sat at the gate, up to 3.5 ms over it, before
  any edge existed.
- **V7:** STATUS's `since_last_request_s` moves by itself (1 → 301). Every other field must be equal, and that one must
  read 295 s or more.

**The tools, by sha256:**
- the driver `replay_av.py`, `f3a22a87cb8b`, generated by `make_av.py`, `e0040299201a`, from `replay_redo.py`, with
  every edit asserted;
- the reader `av_read.py`, `33fd09b89740`.

**The reader's control on 10-31:** V1 OFF, V4 OFF (as it must). V2, V3, V7 and V8 as on that session. V4b and V6
reported, at n = 6.

**Added before the window, by the ~17:45Z ruling:**
- **V9, after:** E2:08 goes back on the **shipping build**, `blipscope-s3-128`, app only, with its normal cloud feed.
  It is verified **before RS3's scan**:
  - a 2 min trace after a `read_mac` reboot shows `[build] env=blipscope-s3-128`, and no `[wx-bench]`;
  - the page reads layer on, look A, cloud-url blank.
  - **Predicted:** all four true. The driver runs this step whatever happened above it.
- **Every BUDGET BROKEN line** is reported with its look, its plane count and the edge timer beside it (the nearest
  `outline=` line, per frame and per plane).
- **The tools, re-hashed:** the driver `replay_av.py`, `2e479f392ded` (generated by `make_av.py`, `377ddb5d581f`); the
  reader `av_read.py`, `9b45155ce1fa`.
- **The reader's control on 10-31, re-run:** V1, V4 and V9 OFF, as they must be. Its 6 look-B BUDGET BROKEN lines are
  listed with planes 5-7 and an edge of 0.00, the old image's.
- **The window now runs about 50 min:** the shipping step adds about 5.

**Outside the set:** stop and report.

### Daniel's bench window, results (2026-11-06; E2:08; recorded after the ruling of ~21:25Z)

**Window 1 (19:45Z): stopped at RC1, before any look was shown.** The crop tool refused correctly: `wt-mainenc` was at
`048ed7be9466`, and main had taken #556 and #573 in `proxy/src/wx/` (ingest files only; the guard reads the whole
directory). A dirty checkout is excluded: `git status` there was clean. **My miss:** the pre-window checks never re-ran
the crop tool against current main. E2:08 had been flashed before the refusal and was restored to the shipping build,
verified, by 19:49:58Z. Its settings never moved, since RC1 ran before the Cloud URL was set. RS3 did not apply, as no
proxy started; a substitute scan with a planted control found no address in the session's 6 files.

**The fix (ruled ~19:55Z).** `wt-mainenc` onto `origin/main`; the crop tool run alone first (exit 0, crop `58903e952374`,
byte-identical to the earlier runs, encoder `36d0b65`); RC1 moved ahead of the flash; and the restore gated on a bench
flash having been attempted, so a refused check costs the board no flash at all. Rehearsed after window 2, when main
moved again and RC1 refused naturally: exit 1, "SHIP skipped", no flash, no contact with the board. **Before any later
window, `wt-mainenc` goes back onto main; RC1 refuses until it is.**

**Window 2 (19:58Z, 45 min; session `T1958Z`).** The re-stated predictions all read as predicted: RC1 before V1; the crop
and encoder above; driver `07c283e1463c`. Look A ran 20:02:31-20:12:37Z.

| | predicted | read | verdict |
|---|---|---|---|
| **V1-V3** | the flash and labels; the start state; crop, parser, first `[wx]` replaced, one rebuild | so | as predicted |
| **V4** | the edge drawn | A 6.12 ms/frame | as predicted |
| **V4b** | 0.16-0.19 ms a plane | **A 0.149 ms** at median n 41 | **OFF** |
| **V5** | reported | (A - off) p95 +13.6 ms raw, +7.5 ms net of the edge | reported |
| **V6** | no budget broken | A **0 of 20** | as predicted |
| **V7-V9** | end state, quiet after the clear; the scan; the shipping restore | 301 s quiet, proxy counts unchanged; 63 files, key seen, nothing found; banner shipping, `[wx-bench]` absent | as predicted |

**V4b stays on record as a miss** (ruling ~21:25Z): the band assumed a constant per-plane cost, and the cost has a fixed
term (0.195 at n = 6 on 10-31). The timer is sound, the edge is drawn, Daniel judged it on the glass, and the fit holds
where it matters: 0 frames over budget. **The edge ships.**

**B and layer-off are not graded, by Daniel's call.** He asked to see look A again, and it was set by hand at 20:15:04Z,
mid arm B, so B's later frames and the off arm ran with look A set. The switch is recorded in the session.

**Daniel's calls, on look A:** the lit sweep on the new colours looks right; keep the edge on the planes; he prefers look
A to look B. Drizzle hidden was already ruled.

**E2:08 afterwards:** shipping build, its normal cloud feed, verified at 20:40:42Z. Production's record shows its requests
in the 5 minutes after the clear: blips 71 (weighted), enrich 3, config 1, airports 1.

### The ruling (~18:26Z): (a). Results (2026-11-06, 18:28-18:35Z, local; then pushed)

**The misses stay on record:** mine (`run.sh` not re-run after P2) and the reviewer's (the ~18:00Z block named four
checks and left out the host tests that read `identities.txt`). (b) and (c) are declined.

- **The five frozen counts take the 8-identity values,** with the comments that state them:
  - `test_ota_identity.cpp`: R1 24/24; M1 38, 26, 0; M2 78 of 78; M3 16, 48 (22), 0;
  - `test_ota_install.cpp`: O10 rows 8, 16 no-record, 0, 0, 0.
  - Nothing else in #552's files changes.
- **Every OTA driver's set, re-checked by the rule before any run:**
  - S-ID1b (Accept compares the board only): {M3, O4-ii, O4-iii, I2 x4}, unchanged. M1 and M2 stay green because
    their pairs are same-scope or cross-board; cross-scope same-board pairs still exist.
  - S-ID2b (Accept compares the scope only): {M1, M2, M3, O4-v-a, O4-v-b, I1 x4}, unchanged.
  - The install driver's S-O8a, S-O8b and S-ID3 each keep O10, which goes red by its flash calls, not by the count.
  - None needed a change.
- **Before the run:** no other session's vitest, sabotage or `run.sh` process, on Windows or in WSL; TIME_WAIT 18.
- **`run.sh` under WSL: as predicted.**
  - Exit 2, with exactly "the same TU, for the board" and "Weatherscope R0 and R0b" failed, and `sabotage_wx_towns.py`
    SKIP in both driver passes.
  - The OTA identity suite: 22 checks, 0 failures (R1, M1, M2 and M3 at their new values). O10: "8 identities x 2
    pre-check heads: 16 no-record".
  - `sabotage_ota_identity.py` 6 AS PREDICTED lines and `sabotage_ota_install.py` 3; their anchors and controls as the
    tables; the count lint 0 of 30 flagged.
- **The four checks:** `skus.py --check-readers` OK; `check_ota_identity.py` `--selftest`, `--fleet-sabotage`,
  `--fleet` and `--check-table` all pass; device ids OK; Wi-Fi OK.
- **CI on the push, predicted:** 34 checks: 30 success, 4 skipped, 0 failed.

## The layer on by default (Daniel's decision, ruled 2026-11-06 ~20:25Z): predictions, frozen before the code

**The ruling:** from v19 an unset `wx-layer` reads as on, in AircraftManager and on the config page; an owner's saved
`false` stays off; a host test for unset, `true` and `false`; a sabotage that restores today's default and turns exactly
the unset case red; CI predicted before the push.

**Why no ConfigMigration entry.** CLAUDE.md says a change to a default needs one. It does not here: `wx-layer` has **0
occurrences** at tag `v18`, so no shipped board has the key saved, and v18's form cannot write it. Every board that
updates reads it as unset. Only a board that ran a #445 bench image can hold a saved value, and that value stands.

**A path the ruling did not list, found reading what relied on the old default.** The website's renderer has no pixels
(`getBuffer()` is a token), and smoke's R7 proves `wx-layer` on aborts it. Its config map (`web_config.cpp`) has **no**
`wx-layer` entry, and `check_wx_off.mjs` passes "absent" as off. Flip the default alone and every page load of the website
aborts, with that check green: absent stops meaning off. The ruled position (the website does not draw weather, (A))
needs the entry written down and the check changed to refuse absence. Included here for that reason.

**The rule, and where it lives.** A new `include/WxLayerSwitch.h`, `wxlayerswitch::On(const char* stored)`: on for unset or
`"true"`, off for anything else, the sweep's own idiom (`displaySweep`). AircraftManager reads through it; the page's
default becomes `"true"`. A new header rather than a line in `WxPolicy.h`, so no existing suite or driver moves.

| | predicted |
|---|---|
| **WS1** | `On("")` (unset) is **on** |
| **WS2** | `On("true")` is **on** |
| **WS3** | `On("false")` is **off**: an owner's saved choice stands |
| **WS4** | any other value (`"TRUE"`, `"1"`, `"on"`) is **off**, as the sweep's rule does |
| **S-WS-today** | restoring today's rule (`== "true"`) turns **exactly WS1** red |
| **S-WS-always** | `return true` turns **exactly WS3, WS4** red |
| **S-WS-notfalse** | `!= "false"` turns **exactly WS4** red |
| **WD5b** (re-registered) | `check_wx_wiring.py`: AircraftManager's one read is `wxlayerswitch::On(configServer.GetStoredString("wx-layer").c_str())`; the page's defaults are all `"true"`. Its two plants become today's read and today's default, each turning exactly its own check red. The other checks and plants do not move |
| **WO1** | `web_config.cpp`'s map carries `{"wx-layer", "false"}`; `check_wx_off.mjs` reads `"false"` and exits 0 |
| **WO2** | `check_wx_off.mjs` refuses an **absent** entry (exit 1), with a new selftest plant that removes it; its existing control and plants hold |
| **WO3** | smoke R1-R7 and R7's sabotage pass in CI: the website still draws, without weather |
| **B1** | `blipscope-s3-128` and `blipscope-s3-128-wxlook` build |
| **run.sh** (WSL, g++ 13.3) | exits 2 from the two environment blocks ("the same TU, for the board", "Weatherscope R0 and R0b"), with `sabotage_wx_towns.py` SKIP, and nothing else red; the new "WX layer switch" block passes |
| **CI** | **34 = 30 success, 4 skipped, 0 failed**, from #445's finished run on `6ab863383dc4`: the same four workflows (device-ids, firmware, no-traffic-captures, web-renderer), and that run already carried the workflow change #445 merged, main's last |

**Stated so they are not found later:**
- **Who gets it.** `skus.yml` has one shipping radar SKU, `blipscope-s3-128`, the board this layer was benched on. The
  build-only radar SKUs inherit the default and have never run the layer on glass.
- **Outside coverage.** A board whose crop is all no-coverage shows the small grey note "No weather coverage" (WD3 f), no
  overlay. From v19 that note is on by default for those owners.
- **Requests.** An enabled board polls `/wx` every 60 s (WD3 e), so each v19 board adds up to 1,440 requests a day.
- **Non-cloud boards.** `AllocateWeatherBuffers()` runs on the switch, not on `WxEnabled()`, so an OpenSky or local board
  now spends its PSRAM buffers and never fetches. PSRAM only; no internal heap.
- **The label** stays "Weather radar (beta)". Whether "(beta)" stays on a default-on feature is Daniel's call.

**Outside the set:** a reader of the default that this section does not name, or any row above reading otherwise: stop.

**Corrected 2026-11-06 21:39Z, before any code ran (my miss).** This section first named `include/WxSwitch.h`,
`wxswitch::On`, `test_wx_switch.cpp` and a "WX switch" block. Main already has a `test_wx_switch.cpp` and a "WxSwitch"
block: Weatherscope's theme switch (A12.43). The write was refused. The names above are now `WxLayerSwitch.h`,
`wxlayerswitch::On`, `test_wx_layer_switch.cpp`, `sabotage_wx_layer_switch.py` and "WX layer switch"; every row and
every prediction is unchanged.

### The layer on by default, results (2026-11-06, 21:39-21:47Z, local)

| | read | verdict |
|---|---|---|
| **WS1-WS4** | unset on, `"true"` on, `"false"` off, any other value off | as predicted |
| **S-WS-today** | restoring today's rule: red rows `WS1` | **as predicted, exactly the unset case** |
| **S-WS-always** | red rows `WS3`, `WS4` | as predicted |
| **S-WS-notfalse** | red rows `WS4` | as predicted |
| **WD5b** | AircraftManager's 1 read through `wxlayerswitch::On`; the page's 1 default `"true"`; each of today's rules, planted, turns exactly its own check red; every other check and plant unmoved | as predicted |
| **WO1** | `check_wx_off`: exit 0, `wx-layer "false"` in the map (8 entries) | as predicted |
| **WO2** | the entry removed: exit 1; control and the `"true"` plant hold | as predicted |
| **B1** | `blipscope-s3-128` and `blipscope-s3-128-wxlook` built, stamped after the code commit | as predicted |
| **run.sh** (g++ 13.3.0) | exit 2 from exactly "the same TU, for the board" and "Weatherscope R0 and R0b", `sabotage_wx_towns.py` SKIP, nothing else red; "WX layer switch" passes | as predicted |

**WO3 and CI** are read on the push.

**My misses, both before any reading:** the name collision corrected above; and the driver's first plants ended in a
`//` comment, which swallowed the closing brace of a one-line function, so they did not compile. That was the rig
(exit 2), not a reading: the plants now use `/* */`.

### Main merged into #582 after #571 (ruling 2026-11-07 ~01:06Z): predictions, frozen 02:35:41Z before the merge

Read first, read-only: `git merge-tree` against `0867145c` is clean, with no conflict in any file, `wx-device.md`
included, because the window record went in mid-file. #571 changed `AircraftManager.cpp`, `ConfigurationWebServer.cpp`
and `run.sh` but neither `skus.yml` nor any workflow, and `web_ota.cpp` but not `web_config.cpp`.

| | predicted |
|---|---|
| **the merge** | no conflict; the result's tree is `012aa0476659` |
| **WS1-WS4 and the sabotages** | as before: S-WS-today exactly WS1; S-WS-always exactly WS3, WS4; S-WS-notfalse exactly WS4 |
| **WD5b** | 1 read through `wxlayerswitch::On`; 1 page default `"true"`; every plant turns exactly its own check red |
| **WO1, WO2** | `wx-layer "false"`, 8 entries, exit 0; the entry removed, exit 1 |
| **WO3** | read in CI: smoke R1-R7 and R7's sabotage pass |
| **B1** | `blipscope-s3-128` and `blipscope-s3-128-wxlook` build |
| **run.sh** (WSL, g++ 13.3) | exit 2 from exactly "the same TU, for the board" and "Weatherscope R0 and R0b", `sabotage_wx_towns.py` SKIP, nothing else red, #571's new blocks included |
| **CI** | **34 = 30 success, 4 skipped, 0 failed**: the same four workflows as this PR's run on `bcf976fa`, which read exactly that, and nothing since has changed the job set |

**Outside the set:** any row reading otherwise: stop.

### #582's re-read after #571, results (2026-11-07, 02:35-02:48Z, local)

| | read | verdict |
|---|---|---|
| **the merge** | no conflict; the tree differs from the predicted `012aa0476659` only by the 19 lines of this section's predictions, which I committed first and did not allow for | as predicted, bar my own commit |
| **WS1-WS4, S-WS-today/always/notfalse** | exactly `WS1`; exactly `WS3`, `WS4`; exactly `WS4` | as predicted |
| **WD5b** | 1 read through `wxlayerswitch::On`; 1 page default `"true"`; each plant turns exactly its own check red | as predicted |
| **WO1, WO2** | exit 0, `wx-layer "false"`, 8 entries; the entry removed, exit 1 | as predicted |
| **B1** | both images built after the merge | as predicted |
| **run.sh** (g++ 13.3.0) | exit 2 from exactly "the same TU, for the board" and "Weatherscope R0 and R0b", `sabotage_wx_towns.py` SKIP, nothing else red, #571's blocks included | as predicted |

**WO3 and CI** are read on the push.

## v19 ships without weather (Daniel's decision, ruled 2026-11-07 ~16:03Z): predictions, frozen 16:25:01Z before the code

**The ruling.** Weather and maps ship together, in the same Blipscope version, both on by default. v19 ships when it is
ready, without weather. This replaces "v19 ships with weather on". #582's default and its bench row stand for the joint
release, and the `/wx` cost work moves with weather.

**The shape.**
- **One switch:** `[weather] layer` in `platformio.ini`, empty today, read by `[cloud] prod` and `staging`. The joint release
  sets it to `-DWX_LAYER_SHIPS` on one line.
- **`wxlayerswitch::kShips`** is a compile-time constant. `On()` is false for every stored value when it is false, and the fetch
  task's weather branch tests it, so the compiler removes that branch and the `/wx/` path with it. Never reached is not the
  same as not there.
- **The page:** `WXSECTION` returns nothing unless the switch is on: no box, no look select, no legend.
- **Hidden, never unticked, needs no special case.** `SaveToggle` writes `"false"` only for a name the form declared in
  `cfg-toggles` (`include/ConfigVocabulary.h`), and `wx-look` is saved only if sent. A page that renders neither sends neither,
  so both keys stay absent, and the joint release's default still reaches every board. DO4's hazard does not arise.
- **The bench env `blipscope-s3-128-wxlook` keeps it on,** and so does the web build: R7 proves the layer aborts the website's
  renderer, and that needs the layer compiled in. Its config map still says `"false"`.

| | predicted |
|---|---|
| **WF1** | with the flag undefined, `kShips` is false and `On()` is off for unset, `"true"` and `"false"`: a stored key cannot turn it on |
| **WS1-WS4** | unchanged, with the flag defined |
| **S-WF-on** | `kShips` true in the off build turns exactly WF1 red |
| **WP1** | `check_wx_wiring.py`: the markup holding `name="wx-layer"` is compiled only under `WX_LAYER_SHIPS`, and the empty branch exists. Its plant shows the section unconditionally and turns exactly WP1 red. Every other check and plant is unmoved |
| **WI1** | a new `scripts/check-no-weather.sh`, run on the shipping image in CI: none of `/wx/`, `name=\"wx-layer\"`, `Brighter rain`, `[wx] buffers` in it, anchored on `[build] env=` (no anchor is BLIND, never a pass) |
| **WI2, the control** | `--expect` on the `wxlook` image: every one of those strings **present**. A list that found nothing would otherwise pass |
| **WI3** | its `--selftest`: a planted string fails, an anchor-less file is BLIND |
| **WO1-WO3** | `check_wx_off.mjs` unchanged; web smoke R1-R7 and R7's sabotage pass |
| **B1** | `blipscope-s3-128` and `blipscope-s3-128-wxlook` build; the shipping image is smaller than today's |
| **run.sh** (WSL, g++ 13.3) | exit 2 from exactly the two environment blocks, `sabotage_wx_towns.py` SKIP, nothing else red |
| **CI** | **34 = 30 success, 4 skipped, 0 failed**: the same four workflows as #582's run on `3a868b966fcf`. A new step in an existing job does not change the count |

**The bench row, after the code, on E2:08 with the key absent** (the one-time image, as before; predictions restated before its window):
no `[wx]` buffers and no fetch in 4 minutes; no weather control on the page; after a save, the key still reads absent.

**Outside the set:** any row reading otherwise, or the `/wx/` string surviving in the shipping image: stop.

### v19 ships without weather, results (2026-11-07, 16:25-16:59Z, local)

| | read | verdict |
|---|---|---|
| **WF1-WF3** | `kShips` false; unset off; a stored `"true"` off | as predicted, **restated** (below) |
| **S-WF-on** | red rows `WF1`, `WF2`, `WF3` | as restated |
| **S-WF-rule** (added) | `On()` ignoring `kShips`: red rows `WF2`, `WF3` | as restated |
| **WS1-WS4 and their three plants** | unchanged | as predicted |
| **WP1** | the markup is under `WX_LAYER_SHIPS`, the other branch empty; its plant turns exactly WP1 red | as predicted |
| **WI1** | **OFF on the first two builds.** Clean on the third: none of the four strings | see below |
| **WI2, the control** | all four strings in the `wxlook` image | as predicted |
| **WI3** | `--selftest`: each planted string fails, an anchor-less file is BLIND | as predicted |
| **WO1, WO2** | `check_wx_off.mjs` unchanged | as predicted |
| **B1** | both images built; shipping is 17.5 KB smaller than `wxlook` | as predicted |
| **run.sh** (g++ 13.3.0) | **a third failed block on the first run** (below); on the re-run, exit 2 from exactly the two environment blocks, `sabotage_wx_towns.py` SKIP, nothing else red | as predicted on the re-run |

**WI1, my miss.** The first build still held `[wx] buffers`: `AllocateWeatherBuffers()`'s call site tested the runtime member, not
`kShips`, so the function stayed linked. Gating the call removed the symbol, and the second build **still** held the string: the
linker drops unused functions but not literals merged into a shared section. An orphan, then, not live code, and 0 weather
symbols remained in the ELF, which excludes live code. The allocator's body is now compiled under the switch. **The lesson for
this check:** a string in an image does not prove live code, but its absence does prove the code is gone, and absence is the
direction the check relies on.

**Ruled ~18:12Z:** both fixes accepted (`22e3af9c`, `b381fec6`). The prediction "none of these strings" stays on record as my miss: a
string check also reads literals the linker keeps after it has dropped their code. `scripts/check-no-weather.sh` says so in its header.

**run.sh, my miss.** `OK_COUNT_OFF = 1` made the count lint flag every ordinary `1` in the driver as a repeat of the table count. WF1
is split into three rows, so the count is 3, and a plant now shows which guarantee broke.

### v19's bench row on E2:08: as predicted on every row (2026-11-07, 21:30-21:47Z)

**The candidate** is `blipscope-s3-128` at #609's head `972d5347fafd`, image sha `3f4bedd6e177`, built after fix 2 and never rebuilt during
the window. **The key images** are at bench commit `fbc954856b23`: `wxkey` `d7ac1d9557c9` and `wxclear` `a7e23a9dffdf`. Each was scanned
before the window: no crash-bench marker, no `PlantedPanic`, and its own marker present. The crash-bench image was the control, with
its markers and symbol found. The preflight pinned all three shas and found no input newer than any image.

| row | read | verdict |
|---|---|---|
| **VB0** | `wx-layer` "true", 82 keys: the read can see a key | as predicted |
| **VB1** | `wx-layer` absent; 82 to 81 keys; the only name lost is `wx-layer`, none gained; Wi-Fi rejoined. **This cleared E2:08's saved "true"**, written in #445's windows and saved again by #582's row at BW5 | as predicted |
| **VB2** | the candidate, no save, 4 minutes: shipping banner, 0 `[wx` lines, 0 bench lines. Control: 14 `[health]`, 3 `[cloud]` | as predicted |
| **VB3** | the page: 0 weather controls, no legend words, no placeholder left. Control: the form and the Cloud URL field are there | as predicted |
| **VB4** | `trail` flipped and restored, each save read back as the only field changed (80 fields, 43 boxes, `wx-layer` not among them); then `wx-layer` absent, 81 keys, the names identical to VB1's | as predicted |
| **VB5** | E2:08 ends on the candidate: banner, 0 bench lines, 0 `[wx` lines (8 `[health]`, 3 `[cloud]`), the page clean | as predicted |

**E2:08 ends in the state every v19 board will be in:** the candidate, with `wx-layer` absent. When the joint release turns
`[weather] layer` on, an absent key reads as on (WS1), so this board will show weather with no save.

**The first window stopped at 18:56Z, and that is my miss.** `bench-flash -AppOnly` runs `pio run` before it writes. `wxkey` had been built
at 03:03Z, and the bench branch took four crash-bench commits at 05:40Z, so the build recompiled 2 translation units and relinked it.
I had proved by hand that the candidate had no input newer than its image, and never ran the same check on the key images. The
frozen guard, an image whose bytes or time change, stopped the window before any row was graded, and E2:08 was restored to the
candidate. Ruled ~19:08Z: the stop stays on record as my miss, and the window's preflight now checks every image against its own
inputs, fails a stale one, and pins each image's sha. Both checks were seen failing before the second window: the inputs check on
`wxclear` before its rebuild, naming the two changed files, and the pin with a planted wrong sha.

**Seen and not graded:** the first window's restore ran the candidate with the key presumably still "true", and showed 0 `[wx`
lines in 2 minutes. That is WF3's guarantee on glass, but no row predicted it and the key was not read.

**#609 merged** at 21:54:13Z as `848330eb2863`, at the approved head `972d5347fafd`, under Q-M1. Its first attempt refused
because main's head had one red leg, a package download reset before any compile; that leg was re-run and passed first.

## The neighbour step and the frame checker (2026-12-09)

From v21 on, a NEAR, HIGH or FAST tag moves when it would land on another aircraft's badges, or on the clock, the page
dots, the STALE banner, the touch strip or the NEEDS VERIFY row (`badgeplace::PlaceAvoiding`, `include/BadgePlace.h`).
`scripts/wx-fb-check.py` sets a highlight's pixels apart by where its tags can be, so it had to learn that a tag can be
somewhere else. This section says how, and what it cannot see.

### Why it reads a moved tag and does not predict it

The first design computed where the firmware would put a tag and accepted only that box. It cannot work: a frame does
not hold what the answer depends on.

- A move is refused when it covers more of the other aircraft's **labels**. Their width and line count come from the
  aircraft's data and the owner's settings.
- Which of two aircraft was placed first depends on their **addresses**.
- A neighbour's MIL, SPC, HELI or NEW badge is an obstacle too, and the checker does not look for those.

Each of these makes such a checker fail a tag that is exactly where it belongs. So a moved tag is **read**.

### The rule

A pixel in the highlight's colour, outside the wedge, is the highlight's when it is one of these:

- **(a)** on a highlight's circle (as before);
- **(b)** in a box the tags can have at `PlaceAll`'s own answer (as before);
- **(c)** in the 24 x 8 box of a moved tag that can be read in this frame. The box is where one tag row of a circle's
  contact goes at one of the other 13 candidates, where the whole set still fits the disc. All of NEAR, HIGH or FAST
  shows there, and every other pixel of that colour in the box is a circle's or the wedge's.

`highlight_centres` returns a circle's true centre and its neighbours, which would let (c) read a tag 1 px out of place.
So (c) uses one centre a circle: the one whose own raster shows strictly more of the colour than every returned
neighbour's.

Whether the firmware chose the right candidate is `test/host/test_badge_neighbour.cpp`'s question, not this script's.

### KR-KO: no tag over the clock or the page dots

A second verdict, beside the weather ones and never mixed with them. On a trustworthy frame whose clock can be read at
the place it was measured, no tag ink lies over the clock or the dots. Both rectangles were measured on stored frames
(`test/host/fixtures/wx_clock.json`, 42 frames; `wx_screen_dots.json`), not read from `include/ChromeBox.h`.

- A highlight's own circle may cross them: it marks the aircraft, and the rule does not move it.
- **A red is a defect, or a refusal.** The rule leaves a tag where it is when no place is free. For one aircraft alone
  near the clock that never happens (0 of 274,226 host cases). With other badges around it can, so the line prints how
  many circles the frame has.
- "Exercised" counts the circles whose lowest tag, left where `PlaceAll` puts it, would show ink there whatever its word
  and whatever else the contact wears. A pass with none says nothing about the rule, and the report says so.
- Exit 5 means the weather checks pass and KR-KO fails.

The 48 stored frames hold no such circle (clock read in 42, exercised 0, red 0), so no real frame has tested KR-KO yet.

### What holds it

| row | what it checks | result |
|---|---|---|
| MR1 | the port's 13 candidates, fit flag and boxes against the C++ (`--parity`) | 115,200 cases, 0 differences; `PlaceAll`'s 1,036,800 still 0 |
| MR2a, MR2b | a tag moved one row down, and a tag flipped to the other side, both across the middle ring | PASS; main's checker, with only its source lines updated, FAILS both |
| MR3a-d | the moved tag with a pixel missing, 1 px off its place, as a solid box, without its aircraft's circle | FAIL, each |
| MR4 | another aircraft's circle across the moved tag's box | PASS |
| MR5 | how much more the checker accepts with a moved tag | 1.11 and 1.15 times |
| KR1-KR4, KR8 | the clock rows: covered, moved clear, circle only, no clock, box but no ink | as their names say |
| the scenes | where each scene's tags go is the C++'s answer (`badge_place_dump --scenes`) | 6 scenes, 0 differences |

`test/host/sabotage_wx_fb_check.py` and `test/host/sabotage_badge_port.py` break each part on purpose and name the cases
that must turn red.

The scenes were searched for, not built to pass: of 96,800 pairs of aircraft, 4,937 met MR2a's conditions, and the one
with the most ring pixels was taken. MR2b: 3,485 of 96,800. KR2: 78 of 3,008 places.

### What it does not see

- **A moved tag partly covered by something drawn later is not read, so it FAILS.** The line then says "moved tag partly
  covered?" with the count of glyph pixels that show. A later aircraft's label, marker, trail, badges or circle can do
  it, and so can a toast, the zoom text, the hold ring or the alert ring.
- **A highlight circle more than about half covered gives no centre** (fewer than 20 of its pixels show), so its tag is
  not accounted for and the frame FAILS, whether the tag moved or not. The checker had this limit before the step was
  read too. Near the clock the circle's pixels would also count as tag ink, so KR-KO could show a false red; how often
  is not measured.
- **Two highlighted aircraft exactly 1 px apart** tie, and neither centre is kept: a moved tag there FAILS, and near the
  clock their circles count as tag ink. Rare, and loud rather than silent.

The reviewer ran the first two on made-up crowds: two sets of 4,000 groups of three highlighted aircraft, a two-line
label on every contact, two plain aircraft as well, placements from the C++, no weather drawn. These are synthetic
sweeps, not a rate on real frames.

| spread of the aircraft | scenes with a moved tag | would FAIL | moved tags partly covered | circles over half covered |
|---|---|---|---|---|
| 22 px either way | 2,360 | 82 | 46 | 38 |
| 40 px either way | 1,167 | 23 | 17 | 6 |

The last two columns count aircraft, not scenes. The partly covered moved tag is the more common of the two, and it is
new with this reading. No moved tag that showed whole was missed. If stored captures start to hit either limit, a rule
for it is registered from the measured rate.

### The glyphs are a fixture

`test/host/fixtures/glcd_glyphs.json` holds the 22 characters the script needs, because a capture is often graded in a
tree that was never built. `--glyphs` (run by `run.sh`) holds it to the LovyanGFX version `platformio.ini` pins and,
where the library is present, to its font. A missing or damaged fixture stops the script with the rig exit, 4.

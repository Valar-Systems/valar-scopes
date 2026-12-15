# The aircraft marker's black edge, kept as a finished shape

While the weather layer is on (the default since v20), every aircraft on the radar has a 1 px black edge, so a marker never has
the same colour as the weather under it. The edge is 8 black copies of the marker, one per 1 px offset, and then the marker.
That is 9 drawings per aircraft in every frame.

The finished picture only changes when the aircraft turns, and a heading only changes when the server's answer brings a new one.
So [include/MarkerShape.h](../include/MarkerShape.h) keeps the finished picture as short horizontal runs (at most 40; the most
seen is 36) and paints those. A frame that only paints works out no angle and fills no triangle.

## What it guarantees: the same pixels

A shape is kept only where the picture cannot depend on the aircraft's position. Everywhere else the 8 copies are drawn as
before, and that code stays in [src/AircraftManager.cpp](../src/AircraftManager.cpp).

| drawn as before when | why |
|---|---|
| a corner of the marker lies within 0.0001 px of a whole pixel (about 1 heading in 120) | float rounding can put it on either side, depending on the position |
| a dart is less than 12 px from the left or top edge | a conversion to a whole number rounds the other way below zero |
| the table is full of shapes drawn in this frame | nothing in use is replaced |
| there is no memory for the table | it is 25,600 B of PSRAM, allocated after the weather layer's own buffers |
| the website's build | it records drawing calls and scales them up, where short runs would look blocky |

Shapes are found by marker kind, heading and the radar's rotation, never by aircraft. Two aircraft with the same heading share
one, and an aircraft that leaves needs no clean-up. The marker is drawn once into a 32 x 32 scratch picture by the graphics library
itself, so the firmware holds no copy of the library's code.

## How it is checked

- `test/host/test_marker_shape.cpp`: 2,160,000 single cases, 2,000 frames of 75 turning aircraft and 200 frames of 300 aircraft,
  each compared pixel by pixel with today's drawing. "Today" is `DrawAircraftTriangle`'s own text, cut out of the source when the
  test runs (`cut_marker.py`), so a marker changed in one place only is red. Its drawing calls are LovyanGFX's algorithms, ported
  for the test only (`lgfx_raster.h`).
- `test/host/sabotage_marker_shape.py`: 14 breaks, each red on its row.
- `test/host/run_marker_scratch_lgfx.sh` (a block of `run.sh`): the scratch through the real LovyanGFX 1.2.21, the copy under
  `.pio/libdeps`, with guard bytes around the buffer. No library, or another version, is BLIND (exit 2), never a skip.
  `check_setbuffer_depth.py` makes every `setBuffer` below 16 bits go through `markershape::AttachScratch`, and
  `sabotage_marker_scratch_lgfx.py` breaks both on purpose. The ported drawing above could not have caught the bug these exist
  for; see the board's first hour below.

**If you change the marker** (its sizes, a new kind, its corners), change `markershape::Corners` and `DrawOnce` with it. The host
test tells you.

## On the board: `edge=` on the `[health] frame` line

The periodic `[health] frame` line carries `edge=<drawn>/<copies>/<full>`, between `die=` and `interval=`:

| number | counts |
|---|---|
| drawn | aircraft markers drawn with the black edge on (the weather layer showing) |
| copies | of those, drawn as the 8 copies: any row of the table above |
| full | of those copies, the ones whose set had all 4 ways drawn in that same frame: no way was free for a new shape |

All three count from boot, like `allocFail=` and `tls=`, and wrap at 2^32. At 50 aircraft and 30 frames a second, `drawn` wraps
after about 33 days, so read the change between two lines mod 2^32, never one line alone. Over a run:

- the layer was on throughout: `drawn` grows in every window that has aircraft (`n=` above 0);
- how often a marker fell back to the 8 copies: the change in `copies` over the change in `drawn`;
- whether the table ever filled: the change in `full` is above 0.

`drawn` and `copies` are counted beside the lookup in `DrawRadar` (`cut_marker.py`'s W1 checks they sit right after it), and
`full` by `markershape::Find` itself, on its one null that means the table was too small (`test_marker_shape.cpp` H3 and H6-H8).
`DrawRadar` runs once a frame on every board today; a board that draws in bands would count each marker once per band.

## Why #787's outline was slower, and why this is not the same

PR #787 also drew the edge once, but worked the outline out again for every aircraft in every frame: 8 copies into a small
picture in memory, then the runs. On the board it was slower than the 8 copies (docs on that PR). This one does that work once per
heading, so the frames between two answers only paint runs. Whether it is faster is the board's answer, not this page's.

## Measured on the board

On the bench Kit S3 (1.28", E2:08), with the weather layer on and 40 made-up aircraft. Every row and its meaning were written
down before the bench image was built.

**One image held every way of drawing**, so code placement was the same for all of them. Placement alone has moved this frame
by up to about 2 ms between two builds, which is why a gain had to be past 3 ms to count:

| scene | how the edge is drawn |
|---|---|
| OLD1, OLD2 | the 8 copies, as today |
| KEPT1, KEPT2 | from kept shapes |
| MAKE | every shape made again in every frame: the cost when every heading changes at once |
| O-CTRL | the 8 copies plus a planted 2 ms of work, to prove the timing can see 2 ms |
| K-CHECK | untimed: each frame drawn both ways and compared pixel by pixel |

### First hour, Sun 13 Dec 2026: stopped at the pixel check

K-CHECK found 8,345,011 pixels different over 2,363 frames, so the hour stopped before any timing was read. The planted
one-pixel control read 1, so the comparison itself was working.

The cause was the graphics library. `setBuffer(buf, w, h, 8)` in LovyanGFX 1.2.21 sets only the colour converter's depth, and
the sprite's panel stays at 16 bits. So the library wrote two bytes a pixel into a scratch of one byte a pixel: the shapes
came out scrambled, and the writes ran past the end of the buffer. The host test's ported drawing (`lgfx_raster.h`) could not
show this, because it is not the library. `markershape::AttachScratch` now sets the depth before `setBuffer`, and the
real-library test above holds it there.

### Second hour, Mon 14 Dec 2026: faster, with the same pixels

- **Pixels:** K-CHECK: 2,403 frames and 94,950 aircraft drawn, **0 pixels different** from the 8 copies, and the planted
  control read 1. In that scene 95.8 % of markers were drawn from a kept shape. The rest were drawn as before, for the reasons in
  the first table.
- **The control:** O-CTRL's edge took 1.92 ms longer than OLD1's (planted: 2.0 ms), and no other part of the frame moved by
  more than 0.04 ms.
- **Memory:** the table took its 25,600 B of PSRAM, and the scratch was attached through `AttachScratch` once, as the image
  reports.

Frame times in ms:

| scene | median frame | 95th percentile | longest | the edge's own time (median) |
|---|---|---|---|---|
| OLD1 | 69.91 | 72.60 | 118.27 | 8.65 |
| OLD2 | 69.72 | 72.54 | 117.62 | 8.61 |
| KEPT1 | 62.08 | 65.59 | 110.85 | 3.93 |
| KEPT2 | 62.52 | 66.22 | 110.87 | 3.85 |
| MAKE | 70.69 | 74.09 | 119.64 | 8.69 |
| O-CTRL | 71.78 | 74.88 | 119.51 | 10.57 |

**The grade:** the mean of KEPT1 and KEPT2 minus the mean of OLD1 and OLD2 is **-7.52 ms a frame**. The two OLD runs differ by
0.19 ms, so the noise allowance was its 0.30 ms floor. Past -3.0 ms is the registered "faster than placement can explain", so
the kept shapes are faster on the board, not only in this build.

**The worst case:** MAKE is 0.88 ms slower than the 8 copies. That is what a frame costs if every aircraft's heading changes at
once. A normal frame between two server answers is a KEPT frame.

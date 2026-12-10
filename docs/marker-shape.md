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
- `test/host/sabotage_marker_shape.py`: 11 breaks, each red on its row.
- The same comparison through the real LovyanGFX 1.2.21, run by hand for the PR.

**If you change the marker** (its sizes, a new kind, its corners), change `markershape::Corners` and `DrawOnce` with it. The host
test tells you.

## Why #787's outline was slower, and why this is not the same

PR #787 also drew the edge once, but worked the outline out again for every aircraft in every frame: 8 copies into a small
picture in memory, then the runs. On the board it was slower than the 8 copies (docs on that PR). This one does that work once per
heading, so the frames between two answers only paint runs. Whether it is faster is the board's answer, not this page's.

## Measured on the board

Not yet measured. The rows are registered before the bench image is built.

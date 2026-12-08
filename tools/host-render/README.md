# Host render

Pictures of the radar screen at any panel size, drawn by the firmware's own code on a computer.

The radar's translation units (the same list the web renderer builds) are compiled natively and linked
against the **real LovyanGFX rasteriser** (`LGFX_LINUX_FB`, `Panel_NULL`, sprites only). So every pixel is
the one LovyanGFX would put in the backbuffer on the device. The web renderer is not used for this: its
canvas replay draws with the browser's anti-aliasing, which would flatter a sharp version.

## What it needs

- Linux with g++ (written on WSL Ubuntu-24.04, g++ 13.3) and Python 3 (for one patch step).
- LovyanGFX, ArduinoJson and QRCode at platformio.ini's pins. `LIBDEPS=<dir>` points at them; the default
  is `.pio/libdeps/blipscope-s3-128` in this checkout.

## Build and run

```sh
tools/host-render/build.sh <240|480|720> <new-out-dir>
<out-dir>/host-render <out.ppm> <serial.log> <IATA> <seconds> <fps> [default-range]
```

- `CAP_PX=<n>` (480 and 720 only) builds with the smooth font at a cap height of n px (`-DSHARP_CAP_PX`;
  include/UiScale.h lists the caps that have a font). Unset, the layer's default: 7 x the scale.
- `default-range` leaves `radius` and `radius-unit` unset, so the firmware takes its own default range (100 mi),
  and scales the scene's distances to fill it. Without it the radius is 40 km, as every earlier frame was.

- 240 builds the 1.28's variant, 480 the 2.1's, and 720 is the 2.1's variant with `SCREEN_SIZE` set to 720
  in the staged copy only (a host-only size; no env has it).
- The tree is copied to `<out-dir>/stage`; `include/LGFX.h` is replaced there by `host/LGFX.host.h`. The
  checkout is never written.
- `build.sh` **refuses an out-dir that exists** and deletes nothing. Give every build a new directory.
- LovyanGFX is built once into `$(dirname out-dir)/lgfx-host-1.2.21-p2`, from a copy whose `LGFXBase.hpp`
  enables the Arduino `String` overloads under `LGFX_HOST_STRING` (asserted when patched).

## The scene

- The centre is a **public airport**, named by its IATA code and taken from the firmware's baked
  `include/Airports.h`. No other location is ever used, and none is written anywhere by this tool.
- 14 synthetic aircraft are placed as km offsets from that centre (`host/host_scene.cpp`), and served
  to the firmware's own cloud-feed client as `/blips` and `/enrich` answers (`host/host_http.cpp`).
  Every other request gets a 404.
- Time is virtual: `millis()`, `micros()`, `esp_timer` and `time()` all read one clock, which starts at
  2026-12-08T20:00:00Z and advances 1/fps per frame. Randomness is seeded. A run is deterministic, so two
  builds of one tree give byte-identical frames.

## What it is for

- **Byte identity at 240:** the 240 frame from a branch must equal the 240 frame from its base. That is the
  early check that a change for the big screens did not reach the 1.28's picture.
- **Pictures at 480 and 720:** the frame is the backbuffer, read back as RGB888 into a PPM.

The 1.28's real proof before any merge is the device-image comparator, not this tool.

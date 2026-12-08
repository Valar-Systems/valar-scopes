# Big screens: the plan

**Status: a plan, no code.** Written 2026-11-12 by the P4 session. The owner ruled **GO** at 17:26Z: "GO for the build,
after v20's content freeze, as planned." So nothing here starts before **v20's content freeze**, and every step
registers its predictions in this file before its code, as docs/p4-40-bringup.md did.

## 1. The screens

The radar on round touch screens, the big ones seen at arm's length:

| screen | panel | diameter | px per mm | mm per px | how it runs | status |
|---|---|---|---|---|---|---|
| 1.28" Kit S3 | 240 | 32.5 mm | 7.38 | 0.135 | device | shipping; **its output does not change** |
| 2.1" Waveshare 2.1B (`blipscope-pro-s3-21`) | 480 | **54.08 mm** | 8.88 | 0.113 | device | to be sold (the owner, 17:26Z); bench bring-up first; shipping in skus.yml is its own decision, aimed at v21 |
| 2.8" Waveshare 2.8C | 480 | **70.64 mm** | 6.80 | 0.147 | device | to be sold, January (the owner, 2026-12-07); bench bring-up from Tue 8 Dec (the 2.1/2.8 session) |
| P4 4.0" | 720 | **102.12 mm** | 7.05 | 0.142 | device | bench (docs/p4-40-bringup.md) |
| 7" | 1080 | 172.8 mm | 6.25 | 0.160 | web build | the owner, 17:06Z |
| 8.2" | 1080 | **208.60 mm** | 5.18 | 0.193 | to be decided | **not here yet** (the owner, 2026-12-07) |
| 15.7" | 960 | ~399 mm | 2.41 | 0.416 | kiosk app / app.valarscopes.com WebAssembly | venue screen |
| 23.6" | 1280 | ~599 mm | 2.14 | 0.468 | kiosk app / app.valarscopes.com WebAssembly | venue screen |

Sources:
- **1.28":** the nominal diagonal, 32.5 mm.
- **2.1": measured by the owner,** 53.48 mm across the lit screen (2026-11-12, ~19:20Z). It replaces the nominal
  53.3 mm used until then. Every 2.1" figure below is computed from 53.48.
- **P4:** Waveshare's display area for the 4-inch module (bench row B1 measures it).
- **7":** 1080 px at 0.16 mm per pixel (the owner).
- **15.7" and 23.6":** docs/web-kiosk-card.md. They agree with the owner's pixel sizes (0.42 and 0.47 mm) to within 1%.
- **2026-12-07, the owner's final sizes:** 2.1B 54.08 mm, 2.8 70.64 mm, 4.0 102.12 mm, 8.2 208.60 mm. The rows above carry them; every figure they move is in the section "The owner's final screen sizes" at the end.

## 2. The design rules (the owner, 17:26Z)

1. **Text: the smaller of the mm target and today's share of the screen, with the 2-px floor.** The target is a 3.8 mm
   cap height (20 arcminutes at 650 mm). Today's share is the 1.28"'s cap height per pixel of diameter: 7.3 px of
   cap on a 240-px disc. The floor: no text stem under 2 px, anti-aliased, smooth fonts only.

   | screen | 240 | 480 | 720 | 1080 | 960 | 1280 |
   |---|---|---|---|---|---|---|
   | smallest cap | 7.3 px, today | 14.6 px (share) | 21.9 px, 3.09 mm (share) | 23.8 px, 3.8 mm (target) | 12.7 px, 5.28 mm (floor) | 12.7 px, 5.94 mm (floor) |

   The font measures a 0.730 em cap and stems of 0.115 to 0.120 em. The floor is computed on the thinnest stem
   (0.115 em), so it holds for every glyph. The stage-1 pictures sized look (iii) assuming a 7.0-px cap per text
   unit, so their 720 and 1080 text is 4% over the 3.8 mm target. The rule above uses the measured cap.

2. **Lines** follow the same shape: the smaller of 0.5 mm and today's 1 px per 240 px of diameter, with the 2-px floor.
   This applies the text rule to lines (p4's reading). The owner's floor already covers them.
3. **Touch**, p4's proposal as adopted: **tap radius = the smaller of 7 mm and 28/240 of the diameter; swipe = the smaller
   of 10 mm and 40/240 of the diameter.** **The numbers are frozen only after a finger session on the real 7" and
   23.6"**: the owner's hands, scheduled through the orchestrator.
4. **The 1.28" output stays unchanged.** Any change to its look goes to the owner separately. The floor never applies to
   it: its lines are 1 px and its smallest stem 1.2 px today.
5. **The 2.1" gets the 1.28" design at exactly 2x.** At the measured 53.48 mm, every rule above picks today's share,
   so every size doubles:
   - cap 14.6 px (1.63 mm);
   - tap radius 56 px (6.24 mm);
   - swipe 80 px (8.91 mm);
   - lines 2 px (0.22 mm).

   That holds **up to 60 mm**, where 7 mm meets 28/240 of the diameter; 53.48 mm is 10.8% under that. The text and
   line rules hold to 120 mm. The 2x equality is a test (section 4), so a glass over 60 mm is caught by it rather
   than discovered.

## 2a. The 2.1's v21 order (the owner, 2026-11-12, ~19:26Z)

**The 2.1 is a v21 SKU; the big screens follow v20's content freeze.** The owner's order for the 2.1:

1. **Speed and swipes first:** touch in its own fast task, then where the frame time goes, then "the Weatherscope's
   method: static layers drawn once and reused". blipscope-5c, on the 2.1.
2. "Then the 2x layout from the big-screens work, the Connect QR included." That is step 7 below.
3. Then F5's vertical timing and the chirp default (blipscope-5c).

This plan takes 5c's item-1 results for the 2.1 rather than measuring it again (steps 5 and 13), and cites them as
5c's once they exist.

## 3. Steps

Sizes are elapsed days for the step's owner, counted from the day it can start. **F** is v20's content-freeze day.

| # | step | owner | waits on | size |
|---|---|---|---|---|
| 1 | **one build route.** Pictures and goldens come only from models built by `build.sh`: `web-960` and `web-1280` (#668), the existing `s3-128` (240) and `s3-21` (480), and `web-720` and `web-1080`, which do not exist yet. The p4 rig's local overrides retire. | blipscope-5c (tools/web-renderer) | #668 merged | 1 |
| 2 | **the units layer.** Each variant states its glass diameter in mm (`variant::SCREEN_DIAMETER_MM`); one header turns the rules of section 2 into pixels, `constexpr` on every device build. No call site changes yet. Section 4's proof rows are registered and run here first. It also lists every face drawn in fixed 240-px rows (the card; the Connect face's `ConnectLayout.h`, found in the 2.1's bring-up, #676; any other a sweep finds), so steps 6 and 7 cover them all. | p4 | F | 2 |
| 3 | **screen size at run time in the web build.** `SCREEN_SIZE` and everything `Layout.h` derives from it become run-time values in the web build only; device builds stay `constexpr`. One WebAssembly file for every web screen. | blipscope-5c | step 1 | 4 |
| 4 | **text by the rule.** Every `setTextSize` call becomes a text role (label, body, title) sized by rule 1; the smooth font in the web build at every size. | p4 | step 2 | 3 |
| 5 | **lines, icons and touch by the rules.** Stroke width as a primitive (wide lines on the device, `lineWidth` in the web renderer), with the floor; `TAP_RADIUS`, `SWIPE_MIN` and the hold drift from rule 3, provisional until step 10. **The touch measurement has moved to the speed plan** (docs/speed-plan.md): samples per swipe against swipe speed, and the touch task itself. S2 covers the 2.1 (blipscope-5c's) and S4 the other boards and the web build. This step only sizes the thresholds. | p4 (blipscope-5c reads the renderer change) | step 2 | 3 |
| 6 | **the List on the whole disc.** Rows sized in mm across the full disc, so more rows on bigger screens, not fixed 240-px rows. | p4 | steps 4 and 5 | 2 |
| 7 | **the detail card and the Connect face on the whole disc.** The card's fixed 240-px rows (title at y = 136, facts from y = 162) become a flow over the whole disc. The Connect face's QR stops being 4 px per module at row 90 with fixed rows below it (`ConnectLayout.h`): on the 2.1 that QR is 148 px, 31% of the disc, and sits high. It scales as the boot setup QR already does (`SetupQr.h`). | p4 | steps 4 and 5 | 3.5 |
| 8 | **radar labels that do not pile up on the big screens.** Placement and de-collision in mm, fuller labels where they fit. Graded by a host sweep (placed against refused, over every start), per CLAUDE.md's instrument rule. | p4 | steps 4 and 5 | 3 |
| 9 | **golden pictures in CI**, every release: the scripted scene (virtual clock, scripted tap and swipe, the stage-1 rig's method) at **240, 480, 720, 1080, 960 and 1280**, from step 1's models. Each golden asserts its pixel minimums from the display list. The 240 golden is section 4's rendering proof and the 480 golden its 2x test. | blipscope-5c (CI, web renderer); p4 writes the scene script | step 1; steps 4 to 8 for the final images | 3 |
| 10 | **the finger session.** The owner's hands on the real 7" and 23.6", with the step-3 build; tap and swipe frozen from it. Each swipe's sample count is recorded beside the thresholds (the speed plan's S4). | the owner, scheduled through the orchestrator; p4 runs it | steps 3 and 5 | 1 session |
| 11 | **the detailed map** (map-server's read (d), 2026-11-12 18:00Z). One web class serves every big screen: the web build sends `class=web`, and the server applies the web ε (75 m, one line width at 1280) and a 384 KB non-terrain cap. Terrain stays at today's 3 levels, upscaled smoothly on the client, because the source has no finer detail. One stored package per point and radius. The device path is untouched and proven byte-identical. Then the integration: the web shim adds `/basemap`, behind the same auth as `/blips`. | blipscope-cb (map-server) for the package; p4 for the integration | the package: part 2's sea code PR on main, F, **the owner's ruling on (d) section 2** (customer-visible), a production deploy slot. The integration: the package | package: 3; integration: 2. Off the critical path if the package starts by F + 14 |
| 12 | **speed on the real 23.6".** Frame time in the kiosk app at rest, in a dense sky and with a card open; static layers (rings, map) cached if it misses. The speed plan's S8 is this same measurement, and its S5 builds the static layers in the shared drawing code, which the web build inherits. | p4, on the owner's hardware | step 3; section 5 | 1 to measure, 2 if caching is needed |
| 13 | **the 2.1" and the P4 on glass.** The 480 and 720 layouts on the boards, with a smooth font on the device. **Frame cost on each board now belongs to the speed plan** (docs/speed-plan.md): S2 for the 2.1, blipscope-5c's, starting from #676's 9.7 frames/s at 480 px; S7 for the P4, measured, not scaled. **A scan-out reading on each board** (F5 of #676). On the 2.1 the picture is **wrapped vertically**: the frame's top rows (N, "100mi", the ring's top arc) appear at the bottom of the glass. blipscope-5c's comparison of the owner's photo with /diag/fb rules out a mechanical offset. The leading hypotheses:<br>- the bounce-buffer refill out of phase. The driver scans two PSRAM framebuffers through a 20-line bounce buffer (`Panel_ST7701_esplcd.cpp`, `BOUNCE_LINES = 20`), so this wraps by a whole multiple of 20 lines;<br>- the porches (`s3_21.h`'s, `LGFX.h`'s `offset_y`, the ST7701's own): any other count.<br>`s3_21.h`'s pixel-clock comment still says there is no bounce buffer; the driver says otherwise, so that comment is stale. **The reading: a numbered-row test frame photographed on the glass, at boot and again under network load.** The wrap's line count separates the two hypotheses, and whether it moves shows whether it is fixed. **/diag/fb reads the backbuffer, not the buffer being scanned, so a centred /diag/fb proves the drawing only, never the scan-out; the photographed numbered rows are the scan-out reading.** The P4 takes the same numbered-row reading: its DSI scans a 720x720 16-bit framebuffer (~1 MB) from PSRAM (porches in `p4_40.h`). Measured and recorded here; any fix is its own step. | p4; the 2.1"'s bring-up owner | each board's bench bring-up first | 2 each |
| 14 | **the owner judges each golden on glass**, every release. | the owner | step 9 | each release |

**Critical path (p4):** units 2 + text 3 + lines and touch 3 + List 2 + card and Connect 3.5 + labels 3 + map
integration 2 + speed 1 to 3 = **19.5 to 21.5 elapsed days** from F. Steps 1, 3 and 9 run alongside on blipscope-5c's
side, and step 11's package on map-server's.

**The date: F + 22** for everything except step 13, which follows each board's bench bring-up. v20's plan
(docs/v20-plan.md, on main since #673) puts F at **November 21-25**, so **F + 22 is December 13-17**. The date moves one
day for each day F moves. **The first review on glass, with the finger session, is at F + 17**: the radar, the List,
the card and the Connect face by the rules, before the map. That is December 8-12.

How the date moved on 2026-11-12:
- **19:13Z, from F + 21 / F + 16 to F + 23 / F + 18:** the 2.1's findings added one day for the touch measurement and
  half a day for the Connect face.
- **The owner's v21 order (section 2a)** added none.
- **~19:45Z, back to F + 22 / F + 17:** the touch measurement moved to the speed plan (docs/speed-plan.md).

**Together with the speed plan, the date depends on who carries its remaining work** (docs/speed-plan.md, section
2b). The owner chose (a) at 20:10Z, so the 1.28" speed work happens before F, as v20 work. After F:
- **F + 22** if a second session carries the speed plan's remaining items (staffing 2);
- **F + 26** if p4 carries them too (staffing 1).

**F itself now depends on (a)'s checkpoint** (speed-plan 2b): Nov 21-25 if M3 is on track, later if not. That puts the
big screens at **Dec 13-17** in the best case, on staffing 2.

## 4. How "the 1.28" output stays unchanged" is proven

The claim has three parts, and each has its own instrument. Every row runs with a planted control that must fail
before its pass counts. Anything outside the set below is a stop that comes to the orchestrator.

| claim | instrument | passes when | control |
|---|---|---|---|
| **the values**: every rule at 1.28" gives today's pixel literal | a host test over a table taken from today's source (every text size, stroke, tap and swipe constant) | every row equal | one row moved by 1 px fails |
| **the image**: the shipping 1.28" image is unchanged | **#656's comparator** on `blipscope-s3-128` at the base and at the change, built by the C5 method (`SOURCE_DATE_EPOCH`, one worktree path) | the images differ in no byte outside the five rebuild regions (CLAUDE.md), or, where code moved, #656's comparator decides them equivalent | a planted change to one draw constant is reported |
| **the rendering**: what the 1.28" draws is unchanged | the **240 golden** (step 9): pixel-identical to the base, and its display list (every draw call, in order) hashed frame by frame | every pixel and every hash equal | a planted 1-px move changes them |
| **the 2.1" is the 1.28" at exactly 2x** | a host test: every role at (480 px, 53.48 mm, measured) equals twice its value at (240, 32.5) | every row equal | a diameter of 61 mm fails the tap and swipe rows (55.1 and 78.7 px). At exactly 60 mm they still give 56 and 80 px, so 60 cannot be the control |

**Where #656 stands, and the stop it implies.** The units layer is `constexpr` on devices, so the 1.28" is expected to
fold to the same literals and the byte comparison to decide every step. If a step does change 1.28" code (a function
changes size, say), only a layout-invariant comparator can show equivalence. #656 records that the current one cannot
decide a change that alters a function's size; its next step is in progress. So **a step that cannot keep the 1.28"
image byte-identical does not touch the 1.28" build until #656's comparator can decide it.** That is a registered stop,
not something to work around.

## 5. What is needed from the owner

1. **Done 17:26Z:** the go, the text rule, the layout scope, the touch rule, and the 2.1".
   **Still to rule, through the orchestrator:** map-server's read (d) section 2. It covers one web map class for every
   big screen, terrain kept at today's three levels, and a 384 KB non-terrain cap. It is customer-visible, and step 11's
   package waits on it.
2. **The real 23.6" for the speed test (step 12), and the 7" and 23.6" for the finger session (step 10):**
   - one 2 to 3 hour session with each screen on, after step 3 lands, the kiosk app installed;
   - each screen's make and model, its Android and WebView versions, and the kiosk app's version;
   - a USB debugging path (adb), so a performance trace can come from the WebView. If that is not allowed, the speed
     test falls back to an on-screen frame counter, a weaker measurement;
   - each glass's active diameter measured with a ruler, to confirm 172.8 mm and 599 mm;
   - the 15.7" too, if it is to hand (not blocking).
3. **His judgement on glass for each release's goldens** (step 14).

## 6. Risks, named before they happen

- **Run-time `SCREEN_SIZE` (step 3) is the widest change.** Everything `Layout.h` derives is `constexpr` today. In the
  web build each derived constant becomes a second path, in CLAUDE.md's sense. Its proof is the 240 golden holding in
  the web build too.
- **The map package's size is measured; its drawing cost is not.** Per read (d), the web package is 211-241 KB at a
  40 km disc and 311-509 KB at 162 km; today's device package is at most ~211 KB. Its cost: under $0.20 a month at
  600 screens, inside the included allowances. What one frame costs to draw on the 23.6" waits for step 12, which
  comes before the owner's last review, so a slow frame is found by measurement, not by the owner.
- **Deeper terrain is not in this plan.** The z9 source is ~234 m/px at 40 N, and a 1280-px disc at 40 km wants
  62 m/px. Scaling today's levels adds bytes (up to ~5 MB) and no detail. Finer terrain would need a new ingest,
  which is its own decision.
- **A wrapped picture is a layout risk while it lasts.** The 2.1's frame wraps vertically by ~2 mm (~18 px) (F5; not
  mechanical). Any face that draws to the disc's edge (the ring, edge labels, the card's flow in step 7) shows its top
  rows at the bottom. Steps 6 to 8 keep an edge margin until step 13's numbered-row reading names the cause
  (bounce phase or porches).
- **Scan-out from PSRAM is a risk to measure, not a known one.** A larger device panel scans more PSRAM per frame,
  beside the CPU's own traffic: the 2.1 does it through a 20-line bounce buffer, and the P4's DSI scans ~1 MB a frame.
  Whether that holds up is what step 13's at-boot and under-load readings measure. The web screens draw through the
  browser and are not exposed. This sits beside the frame-speed risk below because both are scan-out against CPU
  traffic.
- **A slow frame is also a touch problem.** The 2.1 runs at 9.7 frames/s at 480 px. If touch is sampled once per
  frame (unmeasured, step 5), every screen that draws slowly also misreads swipes. That is why step 5 measures sample
  counts and step 10 records them.
- **Speed on the Android screen is unmeasured.** The stage-1 rig ran 21,600 frames in about 4 s on a desktop, which says
  nothing about the kiosk's WebView.
- **The 2.1"'s 2x holds for a glass up to 60 mm.** The measured 53.48 mm is 10.8% under that, and the test in section
  4 would catch a panel batch over it.

## 7. Where the stage-1 work lives

The picture rig is kept outside every repository: the harness, a renderer copy with a line-width knob, the job list,
the page generator, both runs' logs and the 36 PNGs. It is not a build route, and step 1 replaces it. The look-(iii)
overrides (a web-only text scale and screen size) were never committed and never ship.

## 8. News from the owner, 2026-11-18 (recorded below the frozen text; nothing above is changed)

The owner, verbatim (relayed by the orchestrator, 18:08Z): "my go of Nov 12 stands (build after v20's content freeze),
and p4's plan says the same. If something new needs my ruling, name it in one line. News for that plan: the 7-inch
sample has shipped. It has two Type-C sockets, and one of them is 12V power, so power must never go into the USB one.
The 16-inch is Android 11 with 4 GB memory and mains power; its supplier is installing the 1.1.0 app before shipping
and will send the WebView version."

> **HARDWARE SAFETY RULE: THE 7-INCH HAS TWO TYPE-C SOCKETS, AND ONE OF THEM IS A 12 V POWER INPUT.**
> - **12 V never goes into the USB socket.** A 12 V supply in the wrong socket can destroy the board.
> - **Label first, connect second.** When the sample arrives, the two sockets are identified from the supplier's
>   documentation or the board's markings, and each is physically labelled ("12 V POWER IN" / "USB") BEFORE anything
>   is plugged into either. If the two cannot be told apart with certainty, nothing is connected and the supplier is
>   asked.
> - **Nothing is powered through the USB socket.** Power comes only through the labelled 12 V socket, from a 12 V
>   supply. The USB socket carries data only.
> - **Until the labels are on, the board is not connected to anything**: no power, no PC, no bench step. No p4 step
>   asks for the 7-inch to be connected before that, and the only socket ever cabled to a PC is the one labelled USB.

**What the news settles, against section 5's asks:**
- The 7-inch: shipped. Its make, model and versions are still to come (section 5, item 2).
- The 16-inch: Android 11, 4 GB of memory, mains power. The supplier installs the kiosk app 1.1.0 before shipping and
  will send the WebView version. The WebView version is the one this plan needs most, because the web build runs in it
  (section 6: "Speed on the Android screen is unmeasured."); the adb path for a trace is still to be asked.
- Read here as the plan's 15.7" venue screen (section 1: 960 px, about 399 mm). If it is a different screen, its size
  and resolution are needed for section 1.

**The schedule is unchanged:** nothing for the big screens is built before v20's content freeze (the owner's go of
2026-11-12, restated today); the steps and dates of section 3 stand.

### 8a. The 16-inch, confirmed by the owner as LISTING figures (2026-11-18, 18:14Z)

The owner, verbatim (relayed by the orchestrator): "For p4: yes, the 16-inch is the plan's 15.7-inch venue screen,
960x960, round. Those are the listing's figures. When the unit arrives I'll measure the lit glass with a ruler, and the
screen session's real-screen report will confirm the resolution."

- **The 16-inch IS section 1's 15.7" venue screen: 960 x 960, round.** These are the LISTING's figures, not measurements.
- **Confirmation is pending on two counts**, both when the unit arrives:
  1. the owner's ruler measurement of the LIT glass, its diameter in mm (section 1's "~399 mm", from docs/web-kiosk-card.md, is
     likewise not a measurement until then);
  2. the screen session's real-screen report of the resolution.
- **Nothing is graded on the listing alone.** Any row that depends on this screen's size or resolution (its px/mm, the
  design rules' sizes on it) waits for both confirmations, and is never graded from the listing.

## The owner's decision, 2026-11-22: the production port on the 2.1" and the 2.8" is native USB

**The owner, verbatim** (stamped 04:29Z, relayed by the orchestrator at 04:32:45Z): "Decision for the 2.1-inch and the
2.8-inch: the production port is the native USB port, as on the 1.28. My enclosure covers the UART port, which stays a
bench-only port. Record it, and put it in the big-screens plan: the production builds send logs and take flashing over
native USB, and the factory sheet names that port. No work on this before v20's freeze. If anything on either board
makes native USB unusable for flashing or power, tell me now, before I print a batch."

**His follow-up, verbatim:** "Both boards use the same ESP32-S3 as the 1.28 and boot from the native USB port; I checked
that myself."

- **What it fixes:** on the 2.1" and the 2.8", the production builds send their logs and take flashing over the S3's
  native USB port. The factory sheet names that port. The UART port is bench-only, and the enclosure covers it.
- **When:** no work on it before v20's freeze.
- **What our records said when asked (p4, 2026-11-22 ~04:37Z, read-only):**
  - The 2.1"'s pin map (`include/variants/s3_21.h`) leaves GPIO19/20, the native USB pins, free.
  - Its env today sends serial to UART0 (`platformio.ini`: "Serial goes to UART0 (no ARDUINO_USB_CDC_ON_BOOT)"), so the
    decision implies that build change after the freeze.
  - The board's VBUS and power path, and everything about the 2.8", are not known from our records.
- **The 2.1" question CLOSED, 2026-11-22.** The owner, stamped 05:10Z, relayed by the orchestrator at 05:11:11Z, an
  excerpt of a longer message, verbatim: "2.1 native: it works. I know this board and don't need to test it. Close the
  question and take the November 12 "unknown device" note off the list." The 2.8"'s facts stay not known from our
  records.

## 2026-11-28: the 7" is round, 177.8 mm (append only; the rows above are left as written)

The owner, verbatim (relayed by the orchestrator, 2026-11-28, passed to p4 by valarscopes-screen): "7in: 177.8. shape:
round".

- **The 7"'s visible area is ROUND, 177.8 mm in diameter (7.0 in).** It supersedes the 172.8 mm in section 1's table
  (the 7" row) and in section 5's measuring step ("to confirm 172.8 mm and 599 mm"). That step now confirms 177.8 mm.
- **The derived figures move with it**, computed rather than copied: 1080 / 177.8 = 6.07 px per mm (was 6.25), and
  177.8 / 1080 = 0.165 mm per px (was 0.160). Section 1's "1080 px at 0.16 mm per pixel" reads 0.165 from here on.
- The old 172.8 and its 6.25 / 0.160 were consistent with each other, so the table was arithmetically right for the
  wrong diameter.
- **What else it touches, checked line by line:** section 2's sizing rules (text, lines, touch) are formulas in the
  diameter, so they take 177.8 as their input unchanged. ONE STATED FIGURE may move and is NOT recomputed here:
  section 2's "their 720 and 1080 text is 4% over the 3.8 mm target" was worked at the old 7" pixel size (0.160 mm).
  It is re-derived with the units layer (step 2), not by hand.
- The same value goes to the web app session for the K1 card and credit sizing (screen-diameter-mm = 177.8).

## 2026-11-30: after v20's freeze, the owner's two rulings (append only; the plan above is left as written)

The owner, verbatim, both relayed to p4 by the orchestrator on 2026-11-30 (no action before v20's freeze):

- **02:09Z:** "Big-screen work after v20's freeze, as planned. The 8.2" and 15.6" stay sold out on the store until it
  is done and I've looked at it on the screen. When it's planned, include the home update rhythm judged on the screen
  itself, not only kiosk mode."
- **02:11Z:** "The native Linux renderer trial: on hold until the firmware has text that scales and a map that draws at
  any size. Plan that work once, after the freeze, for every large screen together."

What that adds to this plan, and what it doesn't:

- **The release gate for the 8.2" and 15.6" listings is his own look on the screen**, after the work is done. They stay
  sold out until then.
- **The home update rhythm is judged on the screen itself, kiosk mode OFF as well as ON.** The orchestrator's context:
  with kiosk off, the screen slows to the firmware's idle and night poll rates. So a plan judged only in kiosk mode
  would miss the rhythm an owner actually sees.
- **The native Linux renderer trial waits** for two firmware properties, text that scales and a map that draws at any
  size. It is then planned ONCE, for every large screen together, not per screen.
- **Interim, a sizing only** (the orchestrator, 02:11Z): the owner has asked the app session to size the 2.1" (480 px)
  web layout on the 7" and the 15.6". Nothing is built before the freeze; its answer comes to p4 when it lands.

## 2026-11-30: a correction to the 2026-11-28 7" note (append only)

That note's last line says the 177.8 mm "goes to the web app session for the K1 card and credit sizing
(screen-diameter-mm = 177.8)". **There is no such key.** valarscopes-screen, passing on valarscopes-app-09's finding
(src, include and tools/web-renderer at HEAD, v19 and origin/main), reports that the firmware has no physical-size
config key at all. The K1-K4 card keys are design only (docs/web-kiosk-card.md, #632). So the 177.8 mm is a number
for the plan and the units layer (step 2), not a value any build reads today. The rest of the 7" note stands: round,
177.8 mm, 6.07 px per mm, 0.165 mm per px.

## 2026-11-30: a size setting, the 15.6" is round, and range R3 (append only; the plan above is left as written)

Three items from the owner, each relayed to p4 by the orchestrator on 2026-11-30. All three are for after v20's freeze.

### A per-screen size setting is a requirement

The owner chose the third of three options the orchestrator offered (relayed to p4 at 03:52:20Z). His words:
"A real size setting (small / medium / large, or a slider). This comes naturally once the firmware draws text that
scales, which is the big-screen work you've put after v20's freeze. It's the proper version."

- **A per-screen SIZE SETTING is a REQUIREMENT of the big-screen work.** It is built on the text that scales, and it is
  set from the config page.
- Why he chose it: in the true-size pictures he found the 2.1" (480 px) layout too small on the 7-inch, with labels of
  3.7 mm against 7.4 mm today. He did not take the interim middle step.

### The 15.6" is round

The owner, about 02:40Z: "15.6: round". So the 15.6-inch's visible area is round.

- **Its 396.2 mm diameter is COMPUTED from 15.6 in (15.6 x 25.4 = 396.24 mm), not measured.**
- **A flag on section 1's 15.7" venue-screen row ("~399 mm").** That figure is also a conversion: 15.7 in gives
  398.78 mm, from docs/web-kiosk-card.md. The two differ by 2.54 mm. This note does not settle whether the store's
  15.6" and section 1's 15.7" are the same screen. If they are, the owner's ruler measurement of the lit glass (8a,
  item 1) decides the diameter, and nothing is graded on either converted figure before it.

### Range R3: 100 and 150 nm for club screens

The owner chose "range: as recommended" on valarscopes-screen's range-sizing-2026-11-30.md, in the version
54e8218c95b9 (the file has since had only the ruling appended). Its step "R3: 100 and 150 nm" is now part of the
big-screen work, together with the size setting. R3, as that version states it:

> **R3: 100 and 150 nm.**
> - **Firmware, web build only (p4 or 5c):** lift `MAX_DEGREES = 2.0` (OM `src/AircraftManager.cpp:1025`). Today north-south tops out at about 222 km (120 nm); east-west clamps above 33.5° latitude at 100 nm; 150 nm is clamped everywhere (app-09). Also raise `BLIPS_LIMIT` with the app's limit. Their size.
> - **5c:** a bucket or radius rule beyond 160 km, through WorldDO or a new bucket. Their size: Phase 4' itself is about 3.5 working days.
> - **p4:** the big-screen size setting and label de-collision, already planned after v20's freeze (BSP steps 6-8; "F + 22").
> - **app-09:** caps per feed, about 0.5 working days on top of R2.
> - **Waits on:** v20, the any-location licensing (Q3/6/7 and Q4/5/8, and the global plan), and his deploy OK.

What that brings into this plan:

- **The 2° scope clamp, lifted in the web build only**, as R3 says (the orchestrator confirmed this scope at 05:06Z).
  The clamp's own comment says it keeps the OpenSky box inside its rate-limit area, so lifting it on the boards is a
  separate decision with its own cost; the big screens run the web build. On main (ea6fa1c1) it is
  src/AircraftManager.cpp:1025.
- **The 40-aircraft limit**, raised with it. The file's check RF6: "A busy fixture at 150 nm returns rows out to the
  rim only once both limits are raised."
- **Labels that do not pile up** (de-collision), with the size setting: BSP steps 6-8.
- **5c going beyond the 160 km bucket.**
- **The any-location licence**, which R3 waits on.
- **Club screens use nautical miles** (the orchestrator). R1 and R2 are not p4's.

## The owner's final screen sizes, 2026-12-07

His words (17:00Z, relayed by the orchestrator): "Screen sizes, final. These are accurate; use them as they are. 2.1B =
54.08 mm, 2.8 = 70.64 mm, 4 = 102.12 mm, 8.2 = 208.60 mm. The 2.8 and 8.2 get their own rows in the big-screens table.
The table's figures for the 1.28, 7 and 15.7 stand. The 8.2 is not here yet. No more measuring is needed from me."

Section 1's rows now carry them. Every figure elsewhere in this file that they move, old beside new (the rules
themselves, section 2, are unchanged; only their inputs move):

| where | was | now |
|---|---|---|
| section 1, 2.1" row | 53.48 mm, 8.98 px/mm, 0.111 mm/px | 54.08 mm, 8.88 px/mm, 0.113 mm/px |
| section 1, 4.0" row | 101.52 mm, 7.09 px/mm, 0.141 mm/px | 102.12 mm, 7.05 px/mm, 0.142 mm/px |
| section 2, rule 1's table, the 720 column | 21.9 px, 3.09 mm (share) | 21.9 px, 3.11 mm (share; the 3.8 mm target would be 26.8 px) |
| section 2, rule 1's table, the 480 column (2.1") | 14.6 px (share) | 14.6 px, 1.64 mm (share; the target would be 33.7 px) |
| rule 5 and section 6: the 2.1"'s margin under 60 mm | 53.48 mm, 10.8% under | 54.08 mm, 9.9% under: still exactly 2x |
| section 4, the 2x test row | (480 px, 53.48 mm, measured) | (480 px, 54.08 mm): every row still equal |

**The 2.8" (480 px, 70.64 mm), its own row.** Text 14.6 px, 2.15 mm (share; the target would be 25.8 px). Lines 2 px.
It is over 60 mm, so touch is no longer exactly 2x: **tap = 7 mm = 47.6 px** (2x would give 56 px = 8.24 mm) and
**swipe = 10 mm = 68.0 px** (2x would give 80 px = 11.77 mm). On the 2x shortcut, the 2.8"'s objects still sized in
pixels are therefore tap and swipe; drawing at 2x with touch taken in mm meets every rule (the 2.1/2.8 session's third
option, listed for the owner, not decided).

**The 8.2" (1080 px, 208.60 mm), its own row; not here yet.** Text 19.7 px, 3.8 mm (the target; the share would be
32.9 px, the floor 12.7 px). Lines 2.6 px (0.5 mm). Tap 7 mm = 36.2 px; swipe 10 mm = 51.8 px. How it runs (a device or
the web build) is to be decided.

The 1.28", 7" and 15.7" stand as this file has them.

## 2026-12-08: the rules at every size, and what is still in pixels (append only; the plan above is left as written)

Item 3 of the owner's sizes check (his note of 2026-12-07, 16:43Z). Two parts: section 2's rules computed for each of
his seven screens at his final sizes, and the list of objects still sized in pixels. Nothing here is built or flashed.

### The rules at his seven sizes

Computed by a script from section 2's formulas, not by hand. It reproduced every figure already in this file before
any new figure was believed. The rules:

- text cap = the smaller of 3.8 mm and today's share (7.3 px per 240 px of diameter), floor 12.7 px (a 2-px stem at
  0.115 em, cap 0.730 em);
- line = the smaller of 0.5 mm and 1 px per 240 px, floor 2 px;
- tap radius = the smaller of 7 mm and 28/240 of the diameter;
- swipe = the smaller of 10 mm and 40/240 of the diameter.

The floor never applies to the 1.28" (rule 4). In brackets: which term decides.

| screen | px | mm | px/mm | text cap | line | tap radius | swipe |
|---|---|---|---|---|---|---|---|
| 1.28" | 240 | 32.5 | 7.38 | 7.3 px, 0.99 mm (today) | 1 px (today) | 28 px, 3.79 mm (today) | 40 px, 5.42 mm (today) |
| 2.1B | 480 | 54.08 | 8.88 | 14.6 px, 1.64 mm (share) | 2 px (share) | 56 px, 6.31 mm (share) | 80 px, 9.01 mm (share) |
| 2.8 | 480 | 70.64 | 6.80 | 14.6 px, 2.15 mm (share) | 2 px (share) | **47.6 px, 7 mm (mm)** | **68.0 px, 10 mm (mm)** |
| 4.0 | 720 | 102.12 | 7.05 | 21.9 px, 3.11 mm (share) | 3 px (share) | **49.4 px, 7 mm (mm)** | **70.5 px, 10 mm (mm)** |
| 7" | 1080 | 177.8 | 6.07 | 23.1 px, 3.8 mm (mm) | 3.0 px, 0.5 mm (mm) | 42.5 px, 7 mm (mm) | 60.7 px, 10 mm (mm) |
| 8.2" | 1080 | 208.60 | 5.18 | 19.7 px, 3.8 mm (mm) | 2.6 px, 0.5 mm (mm) | 36.2 px, 7 mm (mm) | 51.8 px, 10 mm (mm) |
| 15.7" | 960 | ~399 | 2.41 | **12.7 px, 5.28 mm (floor)** | **2 px, 0.83 mm (floor)** | 16.8 px, 7 mm (mm) | 24.1 px, 10 mm (mm) |

- **The 7" is 177.8 mm**, the owner's 2026-11-28 figure, which supersedes the 172.8 mm still printed in section 1's
  row (rows are left as written). His 2026-12-07 "the 7 stands" is read as that value. At 172.8 mm the same rules
  would give cap 23.75, line 3.12, tap 43.75, swipe 62.50 px. The 1080 column of rule 1's table (23.8 px) was worked
  at 172.8 mm.
- **The 15.7" is ~399 mm**, as its row has it. The floor decides both text and lines there: its mm targets (9.1 px of
  cap, 1.2 px of line) are under the floor.
- **Where the 2x/3x shortcut stops matching the rules:** only touch, and only on the 2.8 and the 4.0. Text and lines
  follow today's share up to 120 mm, so k times the 1.28" is exactly the rule for the 2.1B, the 2.8 and the 4.0.

### What is still in pixels

Read at two places, with counts from a script over each drawing function (read only, `git show`; the counts are the
script's; the classification by hand):

- the **shortcut path** (option U: the 240 design drawn k times larger; `p4/u-4inch`, `p4/s3-21-2x`);
- the **sharp path** (the shared sharp layer, `weatherscope/sharp-layer` at `5b6e0d9cd6ff`, not yet on main: the
  panel drawn natively, with the 240 design's numbers written as `ui::Px(n)`).

**On the shortcut path (2.1B x2, 2.8 x2, 4.0 x3), two things:**

1. **Touch on the 2.8 and the 4.0.** The tap radius (28) and the swipe (40) are compared in UI pixels, so they grow
   with k instead of following the mm rule. The 2.8 gives 56 px (8.24 mm) against 47.6, and 80 px (11.77 mm) against
   68.0. The 4.0 gives 84 px (11.91 mm) against 49.4, and 120 px (17.02 mm) against 70.5. The 2.1B is exact.
2. **The face of the text, on all three:** the 1.28"'s bitmap font drawn k times larger. The size passes the floor,
   but rule 1 asks for an anti-aliased, smooth font. This is the owner's look; he rejected the 4.0's 3x picture at
   Sitting 1 (2026-12-07).

**On the sharp path, by object.** The layer converts the radar face's main drawing and two overlays: 115 converted
calls. Still in pixels:

- **Touch, all four thresholds, in PANEL pixels:**
  - `TAP_RADIUS = 28` in HandleTap;
  - `SWIPE_MIN = 40` in ProcessTouchSample and in ClassifyStroke;
  - `SWIPE_PX = 40` in LongPressPolicy.h.

  Main has no UI scale, so on a natively drawn panel a 28-px tap is 3.15 mm on the 2.1B, 4.12 mm on the 2.8 and
  3.97 mm on the 4.0, against 6.31 / 7 / 7 mm. A swipe is 4.5 / 5.9 / 5.7 mm against 9.0 / 10 / 10 mm. **This is the
  first thing any sharp build must fix** before a finger touches it. Writing them as `ui::Px(28)` / `ui::Px(40)` gives
  the share; the mm rule needs the panel's diameter.
- **Radar-face overlays still at 1x text:**
  - the stale marker (2 text);
  - the weather note (1);
  - the zoom overlay (3 text, 2 lines);
  - the hold ring (1 line);
  - the claim, rank and follow-decline toasts (1 text + 1 line each).
- **The other screens, untouched:**
  - List, Stats, Connect, the no-location screen (1 text each; the no-location screen also 2 lines);
  - the reset menu (1 + 1);
  - the detail card (10 text, 2 lines, and its fixed 240-px rows);
  - the aircraft silhouette (2 lines);
  - Follow: the track, HUD, route strip, local face, route arc, waiting face, route globe, post-flight card and face
    glyph (13 text, 42 lines);
  - boot and setup: the name's font ladder (7), the default font (1), the phone-connected screen (1), the splash's fit
    (5), the join diagnosis (1), and the update bar (1 line).

Converted, for the record:

- DrawRadar (43), DrawAircraftTriangle (28), DrawRadarCircles (10);
- DrawEmergencyAlert (7), DrawOverheadAlert (4);
- DrawScreenIndicator (6), DrawClock (6);
- the beam (3), DrawAirports (2), DrawAircraftInfo (2), DrawAircraftTrail (2), DrawZoomOverlay (2).

DrawRouteGlobe's two hits were a local lambda that happens to be named `strokeLine`, so the globe counts as raw.

These are steps 4-8 of section 3 (text roles, lines, touch, the card on the whole disc). The list is what those steps
must reach.

## 2026-12-08: the owner's text limit, 2.0 mm, and the badge rule (append only; the plan above is left as written)

His words (17:31Z, relayed by the orchestrator), after the three 4-inch pictures at 2.0, 2.5 and 3.0 mm capitals:

> "text size: 2.0
> Two rules with it:
> 1. A badge (NEAR, FAST, HIGH, MIL) never runs past the round edge at any text size. Near the edge it goes on the inner
>    side of its aircraft.
> 2. The 2.0 mm limit covers the 2.1, 2.8 and 4-inch. The 8.2 gets its own text look when the unit is here.
> Labels overlapping airport codes: not now. Put it on the v22 list."

### Rule 1, text, gains an upper limit on the 2.1, 2.8 and 4-inch

The rule becomes: **the cap height is the smaller of the 3.8 mm target and today's share, then at most 2.0 mm on the 2.1,
2.8 and 4-inch, and never under the 12.7 px floor.** The other screens are unchanged:
- the 1.28 is today's output (rule 4);
- the 7" and 15.7" keep section 2's rule;
- the 8.2" gets its own text look when the unit is here.

Computed by script from section 2's formulas (the same rows as "the rules at every size", above):

| screen | px | mm | share | before the limit | 2.0 mm is | after | the limit |
|---|---|---|---|---|---|---|---|
| 1.28" | 240 | 32.5 | 7.3 px | 7.3 px, 0.99 mm | - | 7.3 px | not applied (rule 4) |
| 2.1B | 480 | 54.08 | 14.6 px | 14.6 px, 1.64 mm | 17.75 px | **14.6 px, 1.64 mm** | **does not bite**: the share is already under 2.0 mm |
| 2.8 | 480 | 70.64 | 14.6 px | 14.6 px, 2.15 mm | 13.59 px | **13.6 px, 2.00 mm** | **bites** (-7%) |
| 4.0 | 720 | 102.12 | 21.9 px | 21.9 px, 3.11 mm | 14.10 px | **14.1 px, 2.00 mm** | **bites** (-36%) |
| 7" | 1080 | 177.8 | 32.9 px | 23.1 px, 3.80 mm | - | 23.1 px | not applied |
| 8.2" | 1080 | 208.60 | 32.9 px | 19.7 px, 3.80 mm | - | - | its own look, later |
| 15.7" | 960 | ~399 | 29.2 px | 12.7 px, 5.28 mm (floor) | - | 12.7 px | not applied |

What follows from it:
- **Drawn caps are whole pixels and the limit is an upper bound, so they round DOWN.**
  - 4-inch: 14 px = 1.99 mm. This is the picture he chose, and the layer's existing 14-px font.
  - 2.8: 13 px = 1.91 mm, because 14 px would be 2.06 mm.
- **The 2.8 cannot meet the limit on the 2x shortcut.** There its text is the 1.28's drawn twice, 14.6 px = 2.15 mm, and
  the shortcut has no way to shrink it. So the 2.8 meets his rule only with the sharp layer. If January ships the 2.8 on
  2x, its text is 0.15 mm over the limit, and that is his call to make, not a default.
- **The 2.1B is unchanged**, on the shortcut or sharp.
- The limit makes the 4-inch's text smaller than the share rule wanted, so its labels take less room.

### The badge rule, as he worded it

**A badge (NEAR, FAST, HIGH, MIL) never runs past the round edge at any text size. Near the edge it goes on the inner side
of its aircraft.** It applies on every screen. Seen in the three 4-inch pictures: at 18 and 21 px the FAST/HIGH badge
reached past the left edge (the 2.1/2.8 session's measurement: 222 and 418 px of text outside the circle). At 14 px it
still reached 20 px outside. So the rule is needed at his chosen size too, not only at the larger ones.

### Not now

Labels overlapping airport codes or each other: **on the v22 list** (his words). It was seen in today's 720 frame as well,
so it predates the sharp layer.

The implementation of both rules in the layer is the 2.1/2.8 session's. This file records the rules and their numbers.

### Text and plane size are STEPS, read from one place (his addition, 17:40Z)

His words (relayed by the orchestrator):

> "3. Build for what comes later: I will give customers control over text size and plane size. In the sharp layer both
> are values read from one place, in fixed steps, never numbers fixed per board. Today's defaults are the first step:
> text at the 2.0 mm limit, planes at the 1.28's share of the screen. No setting ships in v21."

and for v22: "two settings, 'Text size' and 'Plane size', each Standard, Large and Larger, with Standard the default. Each
step gets approved pictures on every screen size. Taps stay sized in millimetres whatever the plane size."

So the rules above are written as steps:

| step | name (v22) | text cap | planes | ships |
|---|---|---|---|---|
| **0** | Standard (the default) | the rule above: the smaller of the target and the share, at most **2.0 mm** on the 2.1, 2.8 and 4-inch, never under the 12.7 px floor | **the 1.28's share of the screen** (S = SCREEN_SIZE / 240) | v21, as the only step, with no setting |
| 1 | Large | a larger step, to be approved in pictures on every screen size | a larger step, the same way | v22 |
| 2 | Larger | the same, one step more | the same, one step more | v22 |

- **Both values are read from ONE place in the sharp layer**, as a step index into a table, never a number fixed per
  board. Step 0's table entry is today's defaults above, and no board carries its own text or plane number.
- **Taps and swipes stay in millimetres whatever the plane size**: rule 3 (tap 7 mm, swipe 10 mm, or 28/40 per 240 px
  under 60 mm) does not scale with the plane step. A bigger plane does not mean a bigger tap target, and a smaller one does
  not mean a smaller one.
- Steps 1 and 2 have no numbers yet: each step gets approved pictures on every screen size before it has one.

### The one named exception: the STALE line at 3.0 mm (his rulings, 22:48Z and 22:55Z)

His words, relayed by the orchestrator and quoted in the 2.1/2.8 session's REG-STALE-CAP:

> 22:48Z: "big screens: LARGER. Capitals about 3 mm on the 2.1, 2.8 and 4-inch (one and a half times the tags), same box."
>
> 22:55Z, asked because the two descriptions disagree on the 2.1: "STALE on the 2.1: 3 mm".

So the STALE line, the radar's "the data is old" banner, and **nothing else**, has capitals of at most **3.0 mm** on the 2.1,
2.8 and 4-inch. It uses the mm term only, with no share-of-the-screen term, and is floored like every cap. The share term is
left out because on the 2.1 it holds the tags at 14 px, which would give "one and a half times the tags" = 21 px = 2.37 mm, not
the 3 mm he asked for.

| screen | px/mm | STALE cap | the tags (step 0) |
|---|---|---|---|
| 2.1B | 8.876 | **26 px**, 2.93 mm | 14 px, 1.58 mm |
| 2.8 | 6.795 | **20 px**, 2.94 mm | 13 px, 1.91 mm |
| 4.0 | 7.0505 | **21 px**, 2.98 mm | 14 px, 1.99 mm |

- Every other piece of text stays under the 2.0 mm limit. A cap check treats the STALE line as the only allowed exception.
- The 1.28 is untouched. The 8.2 gets its own look later.
- The layer's code is the 2.1/2.8 session's: UiScale.h kStaleCapMaxMm, StaleCapPx and kStaleCapPx, with a static_assert that
  every panel's STALE cap has a font.

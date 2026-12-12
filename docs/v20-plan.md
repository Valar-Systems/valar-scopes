# v20: weather and maps, on by default (a plan, drafted 2026-11-12)

**The plan as of 2026-11-12 17:40Z, written by the reviewer from every session's list.** The owner made v20 the
main track on 2026-11-12 (15:29Z), effective from v19's promote (15:38:46Z). Built on `docs/map-release-plan.md`
(2026-11-07). Nothing here is ruled except where it quotes the owner. The digest carries v20's done / next /
blocked / slip from here on; this file is updated when the date moves.

## Scope (the owner, 2026-11-12 15:29Z)

- **Weather and maps together, both on by default, town names on.**
  - Note (2026-12-01): the owner ruled "towns: off" on 2026-11-25 20:02Z; the code follows that (ConfigMigration.h:70).
- **The head-read fix** (#660, the same patch as v19's #651).
- **#630** (W2: X-Blip-Model is the OTA identity) and **#634** (map fetch, step A).
- **Everything else on main since C** (`3a322758eadc`): 26 commits as of `c73aee2f1a5b`. The code among them:
  - #630 W2, #634 step A, #650 step B's refusal (CB10), the FillRing fix (`f3fee349`), #660 the head read;
  - proxy/Worker: #643 /healthz for every weather product, #646, #649 W5 (Weatherscope NWS feeds), #639's builder
    variant, #633 ingest deploy claim, #653 merge-by-rule.
  The rest is docs.

## The cut's first gate (the owner)

#630 and #634 change OTA code that v19 lacks, so **v20's O11 pre-flight runs on the real v20 candidate**:
- a v19 board must accept v20;
- v20 must install a later image;
- anything touching board identity or the record format gets its own ruling first (`RELEASING.md`).

## The frame-rate gate (the owner, 2026-11-12)

"Drawing speed is a top priority for me. Make it a measured requirement." In his words:
- "Measure v19's frame times on E2:08 first, as the baseline."
- "With map and weather both on, v20's radar is held to a frozen bar, measured on every candidate. My starting
  point: p95 frame time 50 ms or less (20 fps or better)."
- "Bring me the baseline and the proposed bar before the map code is graded."

**The bar, frozen by the owner (2026-11-12 19:55Z), before the baseline was measured:** "I watched 10, 20, 24, 30
and 60 fps side by side. 20 fps is my minimum (p95 at or under 50 ms). 24 is the target. Nothing above 24 is
chased." "The bar is read with 40 aircraft on screen, map and weather on. 20 and 80 are reported beside it." The
firmware tracks at most 60 aircraft (`MAX_AIRCRAFT`), so 80 cannot be shown. The owner (20:10Z): "Keep 60 as the
high point. Don't raise the tracking limit; that would cost frame time."

**v20 as planned misses the bar.** Early readings put v19 alone at 74.5 ms p95 with 41 aircraft, and weather adds
about 13 ms. The owner chooses now, not at the pre-flight: "By tomorrow, p4 sizes two things: (a) reaching 20 fps at
40 aircraft with map and weather on; (b) v20 no slower than v19 at the same traffic. Then I choose: hold v20 for (a),
or ship (b) on time and make 20 fps v21's bar. The speed plan starts now, since both need it."

**The owner chose (a) (2026-11-12 20:10Z): "v20 doesn't ship until it meets the bar."** p4's plan with sizes goes to
him on 2026-11-13. From it, the reviewer sets v20's new date and what it does to the big-screen dates. The map and
weather work carries on in parallel. The baseline comes first, because the sizing needs it; map-client finishes the
map grading right after it, and any part of that grading that needs neither the bench board nor frame numbers goes
ahead now.

How it runs:
1. **The baseline** (map-client, which holds the frame-time instrument; one window on E2:08). It is registered before
   the window: the image and its identity (v19's behaviour plus the instrument, with the instrument's own cost
   measured); the scenes (the radar face at the bench's home and at a dense airport; a fixed zoom ladder that the
   radar's 10-minute idle zoom return cannot undo; the aircraft count printed with each sample); the frame
   definition (every frame, nearest-rank p50/p95/p99/max; map-rebuild frames counted separately and included in the
   gate's p95); sample counts; predictions; a control first (a planted per-frame delay of known size must move p95 by
   that size); and the escape hatch (anything outside the set stops).
2. **The bar** is the owner's, above: p95 at or under 50 ms at 40 aircraft drawn, map and weather on; 20 and 60
   reported beside it. Under his choice (a), v20 is held to it. **How it is read (the owner, 2026-11-12 23:00Z):**
   "Traffic: (b). The bar is read on a recorded real traffic picture at a busy airport where the board holds its full
   ~40 aircraft, replayed identically every time. The recording is chosen and pinned before any v20 candidate is
   measured. The packed scenes and the 60 row stay on every report as labelled stress figures." "Reading: the worst
   of the six scenes (two homes x three zooms) must have p95 at or under 50 ms. The median isn't used." The six are
   two recordings, each at a busy airport, each at 25, 50 and 100 miles (the owner, 23:31Z: "100 is the board's default
   view and where real traffic fills the screen"; 10 miles may be reported beside it, outside the bar); map-client
   records them from Blipscope's own feed with the board's shipping query and pins them by sha256 before any
   candidate. v19's re-read before C1 uses the same six scenes.
3. **Every candidate.** O11's pre-flight (blipscope-5c) runs map-client's procedure (`docs/frame-time-bench.md`)
   on the pinned recordings, through the bench's cloud-path hook so that map and weather draw as shipped, and reads
   the worst of the six against the bar before the cut. A candidate over the bar does not ship: it goes to the owner
   with its numbers.
4. **The standing rule (the owner):** "every change to drawing code reports its frame time on the bench, before and
   after. A slowdown beyond the margin frozen in its registration stops it."

**The owner's speed rulings (2026-11-28, 05:30Z), for O11's pre-flight and the release check:**
- **"speed gate: port it."** map-client ports the six-scene gate onto the v20 code, registration first. The port must
  not take the test board or map-client away from the owner's Sunday sitting, Monday's D4 or the 24-hour run; if it
  would, the owner is told which it costs before it happens.
- **A deadline:** a clean six-scene reading by **Fri 4 Dec 18:00Z**. Past it, the owner judges v20 at the release check
  on the labelled stand-ins plus the release build's own live reading. The release does not wait past the deadline for
  the tool.
- **The stand-ins** run now, as an early warning, each labelled "not the bar": the fixed-scene reading on the real v20
  build, and the frame bench's simulated map and weather scenes, each with the faster clock and once more at the new
  type-only default.
- **"xa: replace."** XA (the replay-against-live check) is replaced by a new check whose pass line is written down
  before it runs, so it can still fail. The earlier XA result stays on record as a miss.
- **Over 50 ms:** the result goes to the owner at the release check with the worst scene, the same scene at the new
  type-only default, and v19's figure on the same scene.
- **No new speed work after the freeze without the owner's word.**

## Work remaining, by session

*(collected 2026-11-12; sizes are elapsed days, including review; each assumes a first reading as predicted)*

| owner | item | size | waits on |
|---|---|---|---|
| map-server | 1. Part 2 to its end (the sea path's evidence; KB4 under the owner's ruling, KB5, KB7, P2-M, the pictures) | 1-2 d | (B')'s registration (the owner ruled (B') 2026-11-12 16:57Z); his picture review |
| map-server | 2. #652 merge (docs) | 0.5 d | part 2's last read |
| map-server | 3. The Q-W4 code PR (dense-area code + the sea path in proxy/src; PARITY for the ingest clip) | 3-5 d | part 2 accepted; review; CI. **Longest server pole** |
| map-server | 4. The sea store on R2 (12,021 puts, ~1.76 GB; write, verify, repair, verify, seal) | 1 d | #3 merged; the month's Class A re-read |
| map-server | 5. Staging reading of #3 + #4 (16 points) | 1 d | a staging slot |
| map-server | 6. Deploy-inputs code (#562; not a release gate) | 1 d | nothing: Q-DB1-3 were ruled 2026-11-06 (the owner, as reviewer); `map-release-plan.md`'s "not yet given" was wrong |
| map-server | 7. D4: the map on in production | 1-2 d | #5 as predicted; the owner's announcement of production resources and his OK |
| map-client | 1. Step B's + C's bench: one no-hands window on E2:08 (~2 h 45 of board time), then the reads and records | 1 d | the window opened (requested 2026-11-12) |
| map-client | 2. CBF2, the owner's eyes on glass: the label's look (Q-MB5) and names under rain (Q-MB7) | 0.5 d once held | the owner's window |
| map-client | 3. The merges: #659 (step B), then step C rebased, re-read, its PR and CI | 1 d | row 1 (not row 2) |
| map-client | 4. D, the setting: the map on by default, town names on by default with their own switch; DO1-DO4, DOC1-DOC2, the config page, the off checks; a row asserting a board saved on v19 comes up with both on | 2 d | row 3; its registration ruled. Its merge waits on row 2 |
| map-client | 5. E, the bench and soak: DOC3, S1's two airports, memory, a soak on a fetched map | 3-4 d | **a production /basemap (map-server's D4) for the final pass**; row 4; E2:08 windows |
| weatherscope | 6a. The pre-ship per-function accounting with #656's comparator. Ruled by the orchestrator (2026-11-26 00:56:26Z): "Weatherscope takes ALL of 6a: it writes the fresh P-REDO pair's and P-FLIP's expected-change sets from the diff"; map-client reviews them as the code's author, a read, not a write. It runs on M_E. | 0.5 d | #656; M_E named |
| map-client | 6b. The pre-ship image-level text check (a third instrument, shown on controls first) | 1-1.5 d | nothing to start; its final read waits on the candidate |
| map-client | **The flip** (named by the orchestrator, 2026-11-26 00:54:01Z): `[weather]` `layer = -DWX_LAYER_SHIPS` (`platformio.ini:154`), and the CI step that requires the shipping image to carry NO weather replaced by one that requires it to carry the weather and the map. Without it v20 publishes with neither, and CI stays green. A draft PR with its predictions (`docs/blipscope-map-client-steps.md`, "The release flip"). "THE CUT IS THIS PR'S SQUASH." | 0.5 d | merges only on the orchestrator's reads, after 6a's record, 6b's final read and step E's soak (and so after the 480 gate, which is in M_E) |
| blipscope-5c | The proxy bill (proposal, Logs, a KV cache, KV writes, and /wx's F1: `latest` cached per colo) | 5-6 d | read-only to start; deploys under the claim; plan or billing changes are the owner's. **Not before the cut** (the owner, 2026-11-28: "bill: nothing before the cut"); its KV cache (#689) deploys after v20's first week (2026-11-13) |
| blipscope-5c | The fresh-boot automation (commissioned) | ~3.5 d | the owner's three choices (the Wi-Fi password file, the claim tap, the config-page reset) |
| blipscope-5c | O11 pre-flight on the real v20 candidate | ~2 d after the candidate | the candidate; #630's identity confirmed on it |
| blipscope-5c | The cut (FW_VERSION 20, CHANGES-customer v20, v19's steps 2-7 shape) | 4-5 d after the content freeze | the content freeze; O11 (not the proxy bill: the owner, 2026-11-28) |
| blipscope-5c | Step 8 (v19's week after), daily to 11-19 | 7 d, ~15 min/day | nothing |
| blipscope-5c | **The card bug (the owner, 2026-11-12 17:26Z: v20 content):** a no-photo card with Follow offered drops route, type and operator on the 1.28"; fixed with a test that fails on today's code first, confirmed on a real board | ~2 d (#670; every no-photo or photo-loading card, since v9) | its before/after look to the owner before merge; a bench slot on E2:08 |
| blipscope-5c | Pro 2.1 bring-up (independent; build-only) | ~1.5 d | the owner's window |
| uk-data | 1. #641, stage 3's record with S3-7 | 0.5 d | approved at eddafad3; merges once main's CI re-run reads green |
| uk-data | 2. The OPERA outage watch (daily, read-only); on return, re-read the ten and the 14 opuk points | 0.5 d on return | OPERA (upstream since 2026-11-11 ~20:10Z) |
| uk-data | 3. If OPERA isn't back by 2026-11-14: assess EUMETNET's ORD API as a second way in (0.5 d); build and redeploy the ten (2-3 d) | 0.5 d + 2-3 d | the date; a ruling |
| uk-data | 4. Route the nine continental products (registration 0.5 d; nine deploys 3-5 d, or ~1 d if one deploy may carry all nine) | 1-5.5 d, NOT on v20's path | OPERA publishing; proxy slots. The owner, 2026-11-12: continental Europe is not on v20's path (adding it later needs no firmware, confirmed both sides) |
| uk-data | 5-6. The 7-day re-reads (~11-13 cost and MD-6; ~11-18 Class A), with the OPERA rows re-registered to 7 days after its return | 0.5 + 0.25 d | the dates |
| uk-data | 7. December's Logs price (bytes per event, read-only) | 0.5 d | nothing |
| uk-data | 8. Optional levers: cref map-from-R2 (2-3 d, ~$0.20/mo); /wx edge caching F1-F3 (2-3 d, scales with the fleet) | 2-3 d each | rulings; slots |
| weatherscope | Nothing on v20's path (what the weather layer uses from Weatherscope, WxPalette.h, WxBasemap.h's FillRing and WxCrop.h, is on main; the layer uses cref, opuk and mrms, not shsr) | 0 | nothing |
| weatherscope | **#656, the layout-invariant comparator (commissioned 2026-11-12). ON v20's CRITICAL PATH:** the owner ruled (2026-11-12 03:39Z) that the per-function accounting is redone with #656's comparator before maps are switched on in any customer image, and v20 does exactly that | ~1 working day (#669 open; step 3 running) | its CI; two conditions (a guard control, a licence line) |
| p4 | #648 (build-only P4 envs): HELD until after v20's cut (the owner, 2026-11-12 16:57Z) | 0 for v20 | |
| p4 | The big-screen build plan (`docs/big-screens.md`): starts after v20's content freeze; on staffing 2 it lands F + 22, about December 15-18 | 0 for v20 | F |

## Risks known so far

- **New York's map** rests on KB4 (B'), the owner's ruling: repair a crossing island, not drop it, with a frozen
  limit; Jones Beach Island is the case. The added bytes at each NY point sit near the 32 KB cap.
- **OPERA**, Europe's radar, has been down upstream since 2026-11-11 ~20:10Z. Continental Europe is off v20's path,
  but note that v20's UK weather (opuk) is ALSO an OPERA product. While OPERA is down, a UK board shows no radar
  (503, so nothing drawn) until it returns. If OPERA is still down at the cut, v20 ships with UK weather dark. Continental boards get "No weather
  coverage" until their products are routed.
- **The proxy bill** gates nothing before the cut (the owner, 2026-11-28: "bill: nothing before the cut"); its KV cache
  (#689) deploys after v20's first week of fleet reads (2026-11-13). The figures at 600 boards are why it stays planned
  (Logs ~$166, KV reads ~$115, KV writes ~$54 a month). Log sampling must not drop the breaker/upstream_skip instruments.
- **The frame-rate gate** (above): v20 as planned misses the owner's bar. The measured v19 baseline (2026-11-12,
  E2:08, map and weather off, each p95 +-1.54 ms) is 76.6-81.8 ms at 40 aircraft on the packed bench traffic; a live
  San Francisco reading puts a realistic 40 near 63 ms (an estimate until the recordings are measured). Weather adds
  about 13 ms at 40. The owner chose (a), so v20 holds until the speed work meets the bar; on realistic traffic the
  push task is the lever that decides whether the date below holds.
- **The ingest's clipper (PARITY):** RESOLVED 2026-11-12: the hand-written rect clip and the full TS ingest equal
  GEOS and the dry run exactly; no dependency.

## Commissioned right after promote (the owner, item 4)

- **#656**, the layout-invariant image comparator: weatherscope. It feeds `RELEASING.md`'s fix-only skip and the
  map's pre-ship gate (per-function accounting before maps go into a customer image).
- **The fresh-boot automation plan**: blipscope-5c. So v20's cut doesn't need the owner's hands.

## The speed workstream (the owner, 2026-11-12): it starts now

This is shared by all boards, with targets measured on glass. The owner (19:55Z): 20 fps is the minimum, and "24 is
the target. Nothing above 24 is chased." So the targets are 24 fps on the 1.28" and on the P4, and at least 20
(ideally 24) on the 2.1". The number for the Android screens waits until the owner has looked at the 23.6-inch
screen itself. The methods come first: "static layers drawn once and reused, touch read on its own schedule, and
drawing overlapped with the panel push." "Its plan comes to me with sizes before any code." The plan is p4's, and it
takes in the 2.1's v21 steps (blipscope-5c), the static-layer method (weatherscope) and the frame-time instrument
(map-client). It was planned for after v20's freeze. The owner moved it to now, because both (a) and (b) need it.

**Accepted (the owner, 2026-11-12 20:34Z):** "I accept the speed plan as written: docs/speed-plan.md and
docs/m3-push-task.md ... with C1's outcomes fixed as they stand. Staffing 2: p4 carries P1-P3 (the profile, the push
task, the map profile); weatherscope carries P5 (the weather cut) and P6 (the label cache). Go." The cloud reviewer's
two additions to the push task are part of what he accepted: a flash-write row (an update install and a settings save
while the push task runs) and a longer soak before the riskier push design is chosen for good.

## Brought to the owner early (item 5)

- **Weather's pricing**, free or part of a paid plan: about $0.05-0.08 per board per month once past the free
  tiers (`docs/wx-cost.md`); today's fleet ~$0.79/mo; the $2 allowance runs out at 50-84 boards; 600 boards
  ~$29-46/mo.
- **The SeamlessHSR price**: about $1.00-1.40 a month, flat in board count. The owner said yes (2026-11-12 17:12Z),
  and raised the Cloudflare overage allowance to $10 a month. R2 bills in whole millions, rounded up.
- **blipscope-5c's proxy bill work** (Logs, a KV cache, KV writes, /wx's `latest` cached): 5-6 days; not before F or
  the cut (the owner, 2026-11-28).
- **The account-wide budget** (#671, uk-data): every cost estimate adds its line and states the account total; the
  digest flags any allowance over 80%.

## Critical path, owners, date

**Target: v20 promoted by 2026-12-01** (the reviewer, 2026-11-12, set from p4's plan for (a) as the owner asked;
planning range November 27 - December 1, on staffing 2 with one extra round for the weather and label work). It is
reset at C1, about November 16, when the push task's gain is known:
- 20 ms or more: on track, and the date may pull in to November 25-30;
- 10-20 ms: partial; the 80 MHz display bus (with the incoming-inspection check) goes to the owner then;
- under 10 ms: failed; the bus, then two levers that change the look (a cheaper sweep blend, less label and trail
  work per frame), both the owner's rulings; the date is not sizable until he rules (roughly December 3-10 or later).
The content freeze F moves to about November 23-26, and the speed work (p4, weatherscope, map-client; about 6
elapsed days) runs beside the map path below.

**The map-and-weather path's own estimate (before the frame-rate gate): November 25-30.** The 11-07 estimate was November
21-29, so the late end slips by about a day, and the early end by four. Days are elapsed days from 2026-11-12.

**The critical path is the map's server side, then the client's final bench, then the cut:**

| # | step | owner | days | lands |
|---|---|---|---|---|
| 1 | Part 2 of the sea path to its end (KB4 under (B'), KB5, KB7, P2-M, the owner's picture review) | map-server | 1-2 | Nov 13-14 |
| 2 | #652 merged | map-server | 0.5 | Nov 14 |
| 3 | The Q-W4 code PR (dense-area code + the sea path; PARITY already passes) | map-server | 3-5 | Nov 17-19 |
| 4 | The sea store on R2 | map-server | 1 | Nov 18-20 |
| 5 | The staging reading of 3 + 4 | map-server | 1 | Nov 19-21 |
| 6 | D4, the map on in production (the owner's announcement and OK) | map-server | 1-2 | Nov 20-23 |
| 7 | The client's final bench pass and soak on a production map (E), then the pre-ship accounting (6a, #656) | map-client | 1-2 after D4 | Nov 21-25 |
| 7a | **The flip** merges: the map and the weather compiled into the shipping image (after 6a's record, 6b's final read and E's soak); the cut is its squash | map-client | 0.5 after E's soak | after E |
| F | **Content freeze**: the map, weather on by default, the card fix, the speed work to the bar (the proxy bill is not part of F: the owner, 2026-11-28) | everyone | | **Nov 23-26** (the map path alone: Nov 21-25) |
| 8 | O11 pre-flight on the real v20 candidate, including the frame-rate gate, then the cut (fresh-boot, tag, prerelease, bench flash, verify, promote) (this table's row 8; v19's step 8, the week after, is the work table's "Step 8 (v19's week after)" row) | blipscope-5c | 4-5 after F | **Nov 27 - Dec 1** (the map path alone: Nov 25-30) |

**Off the critical path but due before F** (each fits inside steps 1-7):
- map-client: the B + C merges, D (the setting), 6b (the image-level text check);
- weatherscope: #656 (~1 day, Nov 13);
- blipscope-5c: the card bug #670 (~2 days), the fresh-boot automation (~3.5 days); the proxy bill is no longer due
  before F (the owner, 2026-11-28: "bill: nothing before the cut");
- uk-data: the account-budget file (#671).

**What would move the date:**
- the sea path (KB4 (B') and P2-M's memory at New York against the builder's limit). An off reading costs about
  half a day; a second one on a row goes to the owner;
- D4's production window and the owner's availability for its OKs;
- the client's soak on a production map: it can't start before D4;
- the frame-rate gate: the owner chose (a), so v20 holds for the speed work until a candidate meets the bar.
Not on the path: continental Europe (the owner, 2026-11-12: it goes live by deploys when OPERA returns); the Pro
2.1 (aimed at v21); the big-screen build (it starts after F).

## Carried gates (already ruled)

- **Before maps go into any customer image:** per-function accounting with #656's comparator (the owner,
  2026-11-12 03:39Z), and step C's image-level text check, whose tool passes its own controls first (the owner,
  2026-11-12 15:07Z).
- **KB4 (the sea path):** (A), (B') repair with a frozen limit then stop, repairs counted on the build record, the
  added bytes predicted at each NY point, and (C) shown failing first (the owner, 2026-11-12 16:57Z; his 16:24Z
  island-size stop is withdrawn).
- **The 1.28" look:** any change to it goes to the owner separately (2026-11-12 17:26Z). #670's fix brings him
  before/after pictures.

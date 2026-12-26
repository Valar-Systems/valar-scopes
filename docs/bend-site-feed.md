# The Bend site feed: live aircraft for valarscopes.com

**Asked by Daniel, 2026-10-21.** valarscopes.com shows live aircraft over Bend, Oregon. Its Worker (`valarscopes-site`, in the same Cloudflare account) calls the proxy through a **service binding**. The requirements:
- serve only the Bend area;
- never trigger an upstream fetch;
- be reachable only through the binding, with no device credentials;
- carry no enrichment;
- add no upstream load and only cheap CPU to device traffic;
- be self-contained behind one switch, so it can be removed in one small PR.

**Changed 2026-11-04 (Daniel): the writer rule is now 10 s, not 30 s.** See "The 10 s writer throttle" at the end.
The sections below are the original design and its records, and they keep the 30 s they were written with.

**Changed 2026-12-24 (the owner): the feed may ask adsb.fi itself, while somebody is looking.** See "Our own ask" at the
end. It replaces "never trigger an upstream fetch" and "add no upstream load" in the list above, and check B8 for a
person's read. It has a switch of its own, and with that switch off everything here still holds as written.

**His decisions (2026-10-21):**
1. **A durable snapshot, in a Durable Object.** KV's worst-case visible age is about 100 s, and KV can't enforce once-per-30 s strictly across colos.
2. **The write runs in `waitUntil`** and can never slow or fail a device response; its errors are counted.
3. **At most one write per 30 s, across every isolate and colo,** checked against the stored row's own time.
4. **The age is shown, and no planes are shown once the snapshot is more than 2 minutes old.**
5. **Reads are cached for up to 10 s in the visitor's colo,** so a traffic spike can't flood the one instance.
6. **The worst-case age stays under 90 s,** predicted in its typical and worst cases.
7. **Centred on downtown Bend without publishing his tile.** When a device fetch covers downtown, the snapshot keeps only the planes inside a fixed **30 mi (48.28 km)** circle around 44.06 N, 121.31 W, and only when that whole circle lies inside the fetched area. Nothing about the device's tile, radius bucket or limit is ever stored or served.
8. **Predictions first, with a sabotage for each condition, and a reviewer approval.** Daniel does the deploy.

This document freezes the design and the predictions **before any code**.

## The design

**One file: `proxy/src/sitefeed/bend.ts`.** It holds the writer hook, the Durable Object class `BendSnapshotDO`, and the entrypoint `BendFeed`.

**The switch:** `SITE_FEED_BEND = "on"` (a var). Anything else is off. When off, the device path makes **no** Durable Object call, and the entrypoint answers `{ available: false, reason: "disabled" }`.

**The writer, on the device path:**
- **Where:** a hook in `blips.ts`'s `buildFresh`, after a successful upstream fetch. It is handed the **full** normalised list from the upstream, before the device's `limit` cut. The cut list would be incomplete, and its edge, a disc centred on the device's tile, would reveal the tile.
- **When:** only when the whole circle fits inside the fetched area: `haversine(D, tileCentre) + R ≤ upstreamDistNm(bucket) × 1.852 km`, where D is downtown Bend and R is 48.28 km.
- **What:** the aircraft within R of D, plus the upstream's `t` and the source's name. Nothing from the request is kept: no tile, bucket, limit or device.
- **How often:**
  - **a per-isolate guard,** at most one send per isolate per 30 s, which keeps Durable Object traffic small;
  - then `ctx.waitUntil(stub.fetch(…))`, with its rejection caught and counted (`write_error`).
- **Safety:** the whole hook sits inside `try/catch`, and the device's response never awaits it.

**The Durable Object, `BendSnapshotDO`** (one instance, `idFromName("bend")`):
- **A write** reads `storage.get("snap")` and **refuses** (counted as `refused_30s`) when the stored row's own `writtenAt` is within 30 s of now. Otherwise it stores the new snapshot.
- **The 30 s rule lives in storage, not in memory,** so it holds across isolates, colos and a Durable Object restart.
- **A read** returns the stored row.

**The reader, the entrypoint `BendFeed`** (`WorkerEntrypoint`, RPC method `snapshot()`):
1. It reads the colo cache (`caches.default`, a fixed internal key, 10 s).
2. On a miss it reads the Durable Object and puts the result in the colo cache for 10 s.
3. It computes `age_s = now − t`. **Over 120 s, `aircraft` is `[]` and `stale` is `true`,** decided on the server, so no site can show old planes.
4. **No snapshot** gives `{ available: false, reason: "empty" }`, the equivalent of a 503.
- `bend.ts` imports nothing from `upstreams/`. (Until 2026-12-24: it now takes adsb.fi's address and headers from there, see "Our own ask".)
- **It isn't an HTTP route at all.** Public requests reach the default `fetch` handler, which has no path to it. A named entrypoint is reachable only through a service binding that names it.

**The binding, for `valarscopes-site`:**
```toml
[[services]]
binding = "BLIPSCOPE_BEND"
service = "blipscope-proxy"
entrypoint = "BendFeed"
```
The site calls `await env.BLIPSCOPE_BEND.snapshot()`.

**A second consumer (2026-11-08):** `valarscopes-app` (app.valarscopes.com) binds the same entrypoint in the same way, and reads at most every 10 s in production and every 30 s in previews. Nothing here changes for it. The feed is still Bend only, and showing any other place still needs adsb.fi's operator's OK first.

**The response, v1:**
```json
{ "available": true, "v": 1,
  "centre": { "lat": 44.06, "lon": -121.31 }, "radius_km": 48.28,
  "t": 1761080000, "age_s": 23, "stale": false,
  "source": "adsb.fi", "attribution": "aircraft data: adsb.fi",
  "aircraft": [ { "hex": "a1b2c3", "cs": "ASA123", "lat": 44.1, "lon": -121.2,
                  "alt_ft": 31000, "gs_kt": 452, "track_deg": 271, "vrate_fpm": 0,
                  "category": 3, "seen_s": 2 } ] }
```
- `source` is `adsb.fi` or `adsb.lol`. The relay used isn't exposed.
- For adsb.lol, `attribution` reads `aircraft data © adsb.lol contributors, ODbL 1.0`.

**The counts,** in Analytics Engine, with no location: `written`, `skipped_not_covered`, `skipped_isolate_guard`, `refused_30s` and `write_error`.

## The age a visitor sees (the prediction Daniel asked for)

It has three parts:
- **u:** the upstream's own lag at fetch, 0-10 s;
- **w:** the time since the last accepted write. That is the 30 s gate, plus the wait for the device's next tile refresh, r;
- **c:** the colo cache, 0-10 s.

`blips.ts` refreshes a tile at least every 12 s while a device polls (`DEFAULT_STALE_SERVE_MS`), so **r ≤ 12 s**.

| | u | w | c | total |
|---|---|---|---|---|
| **typical** | ~3 | ~15 + r/2 ≈ 21 | ~5 | **~29 s** |
| **worst, while his Blipscope runs** | 10 | 30 + 12 | 10 | **≤ 62 s**, under the 90 s bar |
| **his Blipscope off** | | | | the age grows; past 120 s the response carries no planes |

## Predictions (frozen before any code)

Each has a sabotage that must turn it red. Unless stated, they are vitest checks in the Workers pool.

| | check | predicted |
|---|---|---|
| **B1** | geometry | `covers()` is true when D's circle fits inside the fetched circle and false 1 m past the boundary. Only aircraft within R of D are kept |
| **B2** | privacy | For a device tile **away from downtown** (44.10/-121.25, bucket 160, limit 5): the stored row and `snapshot()` contain no key but the ones above, `centre` equals the downtown constant, and the JSON text contains neither the tile's lat nor its lon string. *Sabotage S-B2:* the writer uses the tile as the centre, and the check goes red |
| **B3** | completeness | A device asking `limit=5` while 20 aircraft are inside the circle gives a snapshot with **20**. *Sabotage S-B3:* building from the `limit`-cut list goes red |
| **B4** | condition 2, never slows or fails a device | With the Durable Object's `fetch` rejecting, the device's `/blips` response is 200 and byte-identical to the switch-off response, and `write_error` is counted once. *Sabotage S-B4:* awaiting the write in-line turns the device's request into an error, and the check goes red |
| **B5** | condition 3, 30 s across isolates | On a fake Durable Object state whose storage outlives the instance: a write at t0 is accepted; at t0+10 s on a **new instance** it is refused; at t0+31 s it is accepted. *Sabotage S-B5:* keeping the last-write time in an instance field lets the new-instance write through, and the check goes red |
| **B6** | condition 4, no stale planes | A snapshot 121 s old gives `aircraft: []`, `stale: true`, `age_s: 121`. At 119 s the planes are present. *Sabotage S-B6:* removing the cutoff goes red |
| **B7** | condition 5, the colo cache | Two `snapshot()` calls 5 s apart make **one** Durable Object read. One 11 s later makes a second. *Sabotage S-B7:* skipping the cache goes red |
| **B8** | never upstream | `snapshot()` with no stored row gives `{available:false, reason:"empty"}`, with **0** fetches to any host. *Sabotage S-B8:* a fall-back to the upstream chain goes red |
| **B9** | the switch | Off: the device path makes 0 Durable Object calls, and `snapshot()` gives `reason:"disabled"`. On: it writes |
| **B10** | nothing else moves | Every existing proxy test passes unmodified, and `tsc` is clean |

**After Daniel's deploy (read-only, like SC7):**
- **L1:** `written` > 0 and `write_error` = 0 over the first hour.
- **If `written` stays 0 while `skipped_not_covered` grows:** the 30 mi circle doesn't fit his device's fetched area. Stop and tell him, with no location in the report.
- **L2:** the age the site reads, at least twice 10 minutes apart while his Blipscope runs, is **≤ 62 s**. Over 90 s: stop.

**Outside the set:** stop and report.

## Removing it (also in `proxy/README.md`)

The whole footprint, removed in one PR:
- `src/sitefeed/bend.ts` and its test;
- the hook in `blips.ts`: the `import` (`bendWriter`, `OnFetched`); the `onFetched` parameter of `buildFresh` and its one call, and of `revalidate`, which passes it on to `buildFresh`; and `siteFeed`, made once in the handler and passed in three places (two `buildFresh` calls and one `revalidate`);
- each consumer's `[[services]]` binding: `valarscopes-site`'s and `valarscopes-app`'s;
- the export line in `index.ts`;
- the `SITE_FEED_BEND` var;
- the README section.

**A Durable Object class can't simply be deleted.** The same PR adds a `[[migrations]]` entry with `deleted_classes = ["BendSnapshotDO"]` in place of the binding. Turning the switch off first stops all writes and reads without a deploy of code.

## Not decided here, for Daniel

**Licensing for a public page.**
- The README records adsb.fi's written caching and redistribution permission (2026-07-30), and my notes record that it covers customer devices.
- Whether it covers showing the data on a **public website** isn't recorded.
- adsb.lol's ODbL requires attribution wherever its data is shown.
- The response carries `attribution` so the credit can't be dropped by accident. Whether adsb.fi's grant extends to the site is for Daniel to confirm before it goes live.

## Addendum 1, 2026-10-21 (before any code): the configuration check

Cloudflare's docs say named environments **do not inherit** Durable Object bindings, so the binding must be repeated under `env.staging` and `env.production`, beside one top-level `[[migrations]]` entry (`new_sqlite_classes = ["BendSnapshotDO"]`). That asymmetry is invisible in the file, so it is checked on what would ship, not on what was written:

| | check | predicted |
|---|---|---|
| **B11** | `npx wrangler deploy --dry-run --env staging` and `--env production`; nothing is deployed | each lists the Durable Object binding `BEND_SNAPSHOT` (class `BendSnapshotDO`) and the var `SITE_FEED_BEND`. *Sabotage S-B11:* with the production binding removed, the production dry-run doesn't list it, and the check goes red |

## Results: local (2026-10-21, before CI)

Graded on `5c055b3`. Every check came out as predicted, and every sabotage turned its check red. Each plant asserted that its anchor appeared exactly once and that the file changed, and each was restored and verified against the commit.

| | read | sabotage |
|---|---|---|
| **B1** | `covers()` is true 1 m inside the bucket-80 boundary and false 1 m outside it; never true for bucket 40; only planes within R kept | (structural; B2-B3 depend on it) |
| **B2** | from the tile 44.10/-121.25, the stored row's keys are exactly `aircraft, source, t`, and it contains neither `44.10` nor `-121.25` | **S-B2** (tile as centre): red |
| **B3** | the device got its `limit` of 5, and the snapshot holds all **20** planes inside the circle and none of the 3 outside it | **S-B3** (the `limit`-cut list): B2/B3 red, and B9 red too (it also expects 20) |
| **B4** | the Durable Object's `fetch` rejects: the device gets 200 and a body identical to the switch-off response (apart from `t`), and `write_error` is counted once | **S-B4** (awaited in-line): red |
| **B5** | written at t0, refused at t0+10 s on a new instance, written at t0+31 s | **S-B5** (instance field): red |
| **B6** | at 121 s: `aircraft: []`, `stale: true`; at 119 s the planes are present | **S-B6** (no cutoff): red |
| **B7** | one Durable Object read for reads at 0 s and +5 s; a second at +11 s | **S-B7** (no cache): red |
| **B8** | empty gives `{available:false, reason:"empty"}`, with exactly one `GET /get` and **0** global `fetch` calls | **S-B8** (an upstream fall-back): red |
| **B9** | off: 0 Durable Object calls and `disabled`. On, against the **real** Durable Object binding: written, and read back with 20 planes and the downtown centre | (S-B3 above) |
| **B10** | the full proxy suite: **44 files, 585 tests passed**, every existing test unmodified; `tsc` clean | (n/a) |
| **B11** | `wrangler deploy --dry-run` for staging and production each list `env.BEND_SNAPSHOT (BendSnapshotDO)` and `env.SITE_FEED_BEND ("on")` | **S-B11** (production binding removed): not listed, so red |

**What B11 showed beyond its prediction:** with the production binding removed, the dry-run **still exits 0**. Wrangler would deploy production with the feed silently off (`enabled()` needs the binding). That's the reason the check reads the artifact rather than the file or the exit code. A CI step that runs this dry-run would make it permanent. I'd propose that separately.

**Still to come:** CI on this push. L1 and L2 follow Daniel's deploy.

## Addendum 2, 2026-10-21 (before the code it predicts): the adsb.fi permission, and Bend only by construction

**The permission, as the owner reported it (2026-10-21):** adsb.fi's operator is OK with valarscopes.com showing live adsb.fi data **for Bend only.**
- This answers the licensing question in "Not decided here" above, for that scope and nothing wider.
- Showing any other location needs adsb.fi's OK first.
- Every page that shows the data credits adsb.fi **with a link to adsb.fi.**

**So the feed stays Bend-only by design.** There is one fixed downtown-Bend snapshot and **no way to ask for any other place.** That is now checked, not just stated:

| | check | predicted |
|---|---|---|
| **B12** | Bend only, by construction | `BendFeed.prototype.snapshot` takes **no** parameters (`length === 0`). Called with a place anyway (`snapshot(45.52, -122.68)`), it returns the downtown-Bend `centre` and `radius_km`, and the Durable Object namespace is asked for the name `"bend"` and nothing else. *Sabotage S-B12:* a `snapshot(lat, lon)` that recentres the answer turns the check red |
| **B13** | the credit carries its link | every `available: true` response carries `attribution_url`: `https://adsb.fi` for adsb.fi, and `https://adsb.lol` for adsb.lol, alongside its ODbL `attribution`. *Sabotage S-B13:* removing the field turns the check red |

L1 and L2, after Daniel's deploy, are unchanged. **The deploy is unblocked on the adsb.fi side.** It still waits for the Weatherscope session's review and the reviewer's approval of #458.

### Results for addendum 2 (graded on `9d378d5`)

| | read | sabotage |
|---|---|---|
| **B12** | `snapshot.length === 0`. Called with Portland (45.52, -122.68), it returns the downtown `centre` and `radius_km` 48.28, and the namespace was asked only for `"bend"` | **S-B12** (a `snapshot(lat, lon)` that recentres): red |
| **B13** | `attribution_url` is `https://adsb.fi` for adsb.fi and `https://adsb.lol` for adsb.lol | **S-B13** (field removed): red |

The full proxy suite passes (44 files, 587 tests), and `tsc` is clean. The README section now carries the permission, its Bend-only scope, and the linked credit.

## Correction, 2026-10-21 (found by the Weatherscope session's review at `4d20fb8`)

"The counts" in the design section lists **`skipped_isolate_guard`, but the code never emits it.** That was deliberate in the code and left wrong in this document.
- **Why it isn't counted:** the per-isolate guard is hit on nearly every tile refresh that covers Bend. One Analytics Engine point per refresh would be steady write traffic for no information, since the guard only keeps Durable Object traffic small. The 30 s rule's real refusals are counted, as `refused_30s`.
- **So the counts are four:** `written`, `skipped_not_covered`, `refused_30s` and `write_error`. That matches `proxy/README.md` and `src/sitefeed/bend.ts`. `skipped_not_covered` is itself rate-limited, to once per isolate per 30 s, and is emitted only for fetches that overlap the circle.

## Addendum 3, 2026-10-21 (before any code): v2, three pass-through fields, and a staged production deploy

**Asked by Daniel:** the website needs three more fields per aircraft, **passed through from adsb.fi as received**:
- the type code (readsb `t`);
- the type name (`desc`);
- `dbFlags`, the bitfield (military, interesting, PIA, LADD), **unchanged**.

Registration and operator are **not** wanted. The rest of the shape is kept, and `v` is bumped.

**The design:**
- **The writer is handed the upstream's raw records**, not the normalised list, because normalisation drops these three fields. It normalises them itself, for position, altitude and so on, exactly as `blips.ts` does.
- **The three fields are copied verbatim under their upstream names** (`t`, `desc`, `dbFlags`), with no renaming, so "as received" is literal.
- **A value of the wrong type is refused,** not coerced: `t` and `desc` must be strings and `dbFlags` a non-negative integer. Anything else, or absence, is `null`. A coerced value would be a plausible-shaped wrong answer.
- **`v` becomes 2.** Snapshots stored by v1 code have no such fields, so the reader fills them with `null` ("not received"), never with an invented value.

**The staged production deploy (Daniel's standing deploy rule, step 2):** production's `SITE_FEED_BEND` is set to **`"off"`** here. The first production deploy then ships #450, #458 and this with the Bend writer **dormant**, and the existing service is checked. A one-line reviewed change sets it to `"on"`, followed by another check. Staging stays `"on"`.

| | check | predicted |
|---|---|---|
| **B14** | the pass-through fields | for upstream records carrying `t: "B738"`, `desc: "BOEING 737-800"`, `dbFlags: 1`, the snapshot's aircraft carry exactly those values, and `v` is **2**. A record without them gives `null` for each. *Sabotage S-B14:* dropping `dbFlags` from the copy turns the check red |
| **B15** | refused, not coerced | `t: 738` (a number), `desc: {}` and `dbFlags: "1"` (a string) each give `null`, never `"738"`, `"[object Object]"` or `1`. *Sabotage S-B15:* `String(t)` turns the check red |
| **B16** | nothing unwanted | each aircraft's keys are exactly the v1 set plus `t`, `desc` and `dbFlags`. An upstream `r` (registration) and `ownOp` (operator) are **not** passed through. *Sabotage S-B16:* copying `r` turns the check red |
| **B17** | a v1 row read by v2 code | an aircraft stored without the three fields is served with each one `null`, and `v` is 2 |
| **B18** | the switch | the production dry-run lists `SITE_FEED_BEND ("off")`; the staging dry-run lists `("on")` |
| **B1-B13** | unchanged | every existing Bend test passes. The tests that build upstream bodies already go through the raw path |

**After the deploy:**
- **The off-stage:** `/healthz` reports the commit, and the fleet's own request statuses are unchanged (read from Analytics Engine, which needs no smoke credential).
- **The on-stage:** L1 and L2 as before.

### Results for addendum 3 (graded on `c069f47`)

| | read | sabotage |
|---|---|---|
| **B14** | `t: "B738"`, `desc: "BOEING 737-800"` and `dbFlags: 1` come through exactly; absent fields read `null`; `v` is **2** | **S-B14** (`dbFlags` dropped): red |
| **B15** | `t: 738`, `desc: {}` and `dbFlags: "1"` each read `null` | **S-B15** (`String(t)`): red |
| **B16** | each aircraft's keys are exactly the v1 ten plus `t`, `desc` and `dbFlags`; `r` ("N12345") and `ownOp` ("SOMEONE LLC") appear nowhere in the stored JSON | **S-B16** (`r` copied): red |
| **B17** | a v1 row is served as `v: 2`, with the three fields `null` | (structural) |
| **B18** | dry-runs: staging `SITE_FEED_BEND ("on")`, production `("off")`; both list `BEND_SNAPSHOT (BendSnapshotDO)` | (n/a) |
| **B1-B13** | unchanged and passing; the test file only gained lines | (n/a) |

- **The suites:** the full proxy suite passes (44 files, 594 tests) and `tsc` is clean.
- **One type correction, made before grading:** stored aircraft (`StoredAircraft`) make the three fields optional, because v1 rows really lack them. Served aircraft always carry all three.

## Addendum 4, 2026-10-21 (before its code): one circle test, from the Weatherscope session's review of `27e906a`

**The finding.** `extractRaw` tested the circle, then built each aircraft with `extract([a])[0]!`, which tested it **again**. Two copies of one rule: if they ever disagree, an aircraft is emitted as `{t, desc, dbFlags}` alone, with no `hex`, `lat` or `lon`, and the `!` hides that from the type checker. The reviewer showed it: `<=` changed to `<` in `extract` alone passed all 14 tests, because the boundary is tested only through `extract`, at ±10 m.

**The change:**
- **One predicate,** `inCircle(a)`, decides membership.
- **One conversion,** `toSite(a)`, builds an aircraft.
- `extract` and `extractRaw` both use both, so they can't disagree, and the `!` goes.

| | check | predicted |
|---|---|---|
| **B19** | for aircraft at R − 1 m, R − 1 cm and R + 1 m, via `extractRaw` | every output carries `hex`, `lat` and `lon`. **Membership equals `extract`'s** for the same aircraft: in, in, out. *Sabotage S-B19:* a second, stricter circle test in `extractRaw` alone turns B19 red, and makes no partial aircraft |
| **S-B17** (the reviewer's, recorded) | the reader's `?? null` fill removed | B17 red. The reviewer ran it at `27e906a`, and it failed exactly B17 |

B1-B18 are unchanged.

### Results for addendum 4 (graded on `570cec0`)

| | read | sabotage |
|---|---|---|
| **B19** | at R − 1 m, R − 1 cm and R + 1 m, `extractRaw` emits `b19001` and `b19002`, each with `hex`, `lat` and `lon`. That is the same membership as `extract` | **S-B19** (a second, stricter circle test in `extractRaw` alone): red |
| **S-B17** | the reader's `?? null` fill removed: B17 red | (reproduces the reviewer's run) |

There is now one circle test (`inCircle`) and one conversion (`toSite`), and the `!` is gone. The full proxy suite passes (44 files, 595 tests); `tsc` is clean.

## Addendum 5, 2026-10-22 (before its code): the switch on, with LADD aircraft shown (Daniel's decision)

**The reviewer asked (2026-10-22):** settle LADD before the feed goes on. The recommendation was to drop
LADD-flagged aircraft on the server. The answer was to be frozen as a prediction with a sabotage, and Daniel's
answer recorded in this PR.

**Daniel's decision, 2026-10-21, as he gave it:** "LADD, Daniel's decision, 2026-10-21: the public feed shows all
aircraft, LADD-listed ones included. Record it as Daniel's decision in the PR that switches the feed on. No LADD
filter is needed."

**So this PR adds no filter, and it makes the decision structural rather than remembered.** A test asserts that a
LADD-flagged aircraft **is** served with its flags. If someone later adds a filter without a new decision, that
test fails. The readsb `dbFlags` bits are 1 military, 2 interesting, 4 PIA, 8 LADD.

| | check | predicted |
|---|---|---|
| **B20** | a LADD aircraft (`dbFlags` 8) and a LADD + PIA one (`dbFlags` 12), both inside the circle, through the device path and then the reader | **both stored and both served**, with `dbFlags` **8** and **12** unchanged. *Sabotage S-B20:* a LADD filter in `extractRaw` (drop if `(dbFlags & 8) !== 0`) turns B20 red |
| **B21** | the dry-runs | production lists `env.SITE_FEED_BEND ("on")` (it was `"off"`); staging lists `("on")`; both list `BEND_SNAPSHOT (BendSnapshotDO)` |
| **B1-B19** | unchanged | pass. The full proxy suite passes, and `tsc` is clean |

**The order.** This PR deploys **only after #461's S2** has put the Bend code into production with the switch off
and checked the existing service. Then it merges and deploys, and these are read:
- **L1 and L2,** as frozen above.
- **The fleet's own traffic,** with #461's P5 rules and instrument. A = 5-65 min after this deploy, B = the 60 min
  before it. Fleet 5xx and 4xx in A: 0. Devices in B but not A: 0. The `/blips` count A/B: 0.4-2.5.
- **SC7:** usage rows keep arriving, from at least 4 devices in A, every one arity `u8`.
- **`sitefeed` events** appear in production: `written` > 0 within the first 10 min (L1's first half, early).

**Outside the set:** stop. In production, roll back to the S2 version, which has the switch off.

### Results for addendum 5 (graded on the code commit; local, before CI)

| | read | verdict |
|---|---|---|
| **B20** | the Bend file passes **16/16**. The LADD (`c20001`, `dbFlags` 8) and LADD + PIA (`c20002`, 12) aircraft are stored and served with 8 and 12 | **as predicted** |
| **S-B20** | a LADD filter planted in `extractRaw`: **B20 red**. **B16 also red,** because its one fixture aircraft carries `dbFlags: 8`, so the filter drops it and B16 finds no aircraft. `bend.ts` was restored byte-identical | **as predicted** (B20 red). B16's red is that same filter acting on a LADD fixture |
| **B21** | the dry-runs: production `env.SITE_FEED_BEND ("on")`, staging `("on")`; both `env.BEND_SNAPSHOT (BendSnapshotDO)` | **as predicted** |
| **B1-B19** | the full proxy suite: **48 files, 637 tests**, all pass; `tsc` clean | **as predicted** |

**Not yet deployed.** It deploys after #461's S2. L1, L2, the fleet traffic, SC7 and the early `written` count are
read then.

## Addendum 6, 2026-10-23 (before the deploy): the `sitefeed` instrument's positive control

**Why it is here.** #461's S2 put this code into production with the switch off (2026-10-23, 14:49:38Z, version
`e31772f4`). Its control for the `sitefeed` instrument, "events on staging > 0", read **0** and was ruled **BLIND**:
staging's 14 `/v1/blips` requests since its deploy were all refused 401, so the writer never ran there. Nothing has
yet shown that the instrument can see an event.

**Daniel's decision (2026-10-23), as given:** "Prove the sitefeed instrument at #464 instead, where the writer runs in
production: freeze a positive control there, with sitefeed events appearing within a stated number of minutes of
switching the feed on."

**The instrument.** Analytics Engine, dataset `blipscope_proxy`, the points `count()` in `src/sitefeed/bend.ts` writes:

```sql
SELECT blob2 AS event, SUM(_sample_interval) AS n FROM blipscope_proxy
WHERE index1 = 'sitefeed' AND timestamp >= toDateTime('<T1>') AND timestamp < toDateTime('<T1 + 10 min>')
GROUP BY event
```

T1 is the moment `deploy.sh` confirms production's `/healthz`. `event` is one of `written`, `refused_30s`,
`skipped_not_covered` and `write_error`.

**The number: 10 minutes.** A device whose fetched area overlaps the circle produces an event within about 30 s of
its first fetch: the writer counts `written`, `refused_30s` or `write_error` for each send, or `skipped_not_covered`
when the area overlaps but does not contain the circle, at most once per isolate per 30 s. A device polls `/blips`
every 5-15 s by day and every 60 s at night (the defaults in `src/CloudFeed.h`; the fleet config can change them).
Even at night, ten minutes is ten fetches, which leaves a wide margin.

**Read twice.** The window is read at T1 + 15 min and again at T1 + 20 min, after Analytics Engine's lag. The two reads
must agree before either is graded.

| read over `[T1, T1 + 10 min)` | what it means | then |
|---|---|---|
| **`written` ≥ 1, `write_error` 0** (the prediction) | the instrument sees events, and the writer stores | **control passes.** It is L1's first half, early. Go on to L1, L2, the fleet traffic and SC7 |
| events ≥ 1, `written` 0, `skipped_not_covered` ≥ 1 | the instrument sees events. The circle does not fit any fetched area (L1's branch) | **stop and tell Daniel,** with no location in the report |
| `write_error` ≥ 1 | the writer reached the Durable Object and failed (L1 fails) | **roll back** to the version before this deploy, and tell Daniel |
| 0 of every event, **and** the site shows a fresh snapshot (age ≤ 62 s, as L2 reads it) | the writer works, and the instrument cannot see it | **the instrument is unreliable: stop and decide with Daniel.** The feed stays on, since it is working |
| 0 of every event, and the site shows no fresh snapshot, or cannot be read | either no device near Bend fetched, or the writer is not wired. Nothing here separates the two | **roll back** to the version before this deploy, and tell Daniel. Retried with his Blipscope confirmed running |
| the two reads differ | Analytics Engine is still settling | read a third time 5 min later. If it still moves: **BLIND, stop** |
| anything else | outside the set | **stop, and roll back** to the version before this deploy |

**The other half is already measured.** S2's A window, `[14:54:38Z, 15:54:38Z)` on 2026-10-23, ran this same code
with the switch off. Its `sitefeed` read is recorded in #461, and cannot be graded on its own. Paired with this
control, it shows the instrument separating off from on.

**"The version before this deploy"** is S2's `e31772f4`, unless #461's S3 deploys first. Daniel's order puts the
weather layer first, so S3 is expected to deploy first, and this PR follows it. The version to roll back to is read
from `wrangler deployments list` at deploy time and recorded on this PR. This deploy's B window starts only after
S3's A window has closed, so the two fleet comparisons never overlap.

## The on-stage, recorded (2026-11-04; ruled by the reviewer ~17:05Z)

**What happened.** The staged sequence ran, but not as planned here:
- **The off-stage** was #461's S2, 2026-10-23 (version `e31772f4`, switch off), as addendum 6 records.
- **The switch went on** with a production deploy right after #464 merged. #464 merged at 2026-10-26 16:33:02Z, and
  production's first `sitefeed` event of any kind is at **16:58:58Z**, 26 minutes later. That was despite the hold
  recorded on 10-26 (no site reader for L2).
- **Who deployed is not established here.** `wrangler deployments list --env production` names it, and needs the
  OAuth login.
- **On 2026-11-04** production's `/healthz` reports `31cb44c` (the map server's D0, 10-30). That commit's
  `wrangler.toml` sets production `SITE_FEED_BEND = "on"`.

**The ruling:** leave production as it is. This deploy is recorded as #464's on-stage.

**L1, read from production's Analytics Engine** (dataset `blipscope_proxy`, production's own; staging writes to
`blipscope_proxy_staging`):

| | read | verdict |
|---|---|---|
| **L1**, the first hour (16:58:58-17:58:58Z, 10-26) | `written` **45**, `write_error` **0** (also `refused_30s` 72, `skipped_not_covered` 64) | **passes** |
| `write_error` since | **13**, each isolated: 10-27 13:20:21Z (2), 10-28 14:29:29Z and 15:05:18Z, 10-29 16:14:21Z, 16:14:35Z, 18:15:22Z, 18:16:33Z and 18:16:36Z, 10-30 15:30:15Z, 15:30:18Z, 15:30:55Z and 16:10:37Z. **None since 10-30 16:10:37Z** | recorded |
| `written` in all, to 2026-11-04 16:42:47Z | 17,197 | the writer runs every day |

- **L2 is not read.** It needs a site reader, which does not exist yet.
- **Addendum 6's positive control is not graded.** Its window starts at T1, the deploy's `/healthz` confirmation,
  which was not recorded. The first event (16:58:58Z) is reported instead.

**No production deploy follows this record.** #512's `/credits` lines go live with the map server's D4, and
production deploys stay with the map server.

## The 10 s writer throttle (Daniel, 2026-11-04): frozen before the code

**Why.** The dedicated Bend feeder is running, and the website measured the snapshot's age: median 21 s, max 42 s,
under the 30 s writer throttle. With the site's own hold added, its radar crossed its 45 s STALE line too often.

**The change: one constant.** `WRITE_MIN_INTERVAL_MS` goes from `30_000` to `10_000` in `src/sitefeed/bend.ts`.
- It sets three things: the per-isolate send guard, the Durable Object's global rule (read against the stored row's
  own `writtenAt`), and the period of the `skipped_not_covered` count.
- **No new upstream load.** (True of this change; since 2026-12-24 see "Our own ask".) `bend.ts` fetches nothing and imports nothing from `../upstreams`. The feeder already
  polls every 5 s; this changes only how often the snapshot is saved.
- **The event keeps its name, `refused_30s`,** so its readers and its series continue. It now counts refusals by the
  10 s rule. This is proposed for the reviewer: the alternative, a rename, starts a new series.

**Read first.**
- **The baseline, from production's Analytics Engine** (read 2026-11-04 23:54Z; counts only; full hours with the
  feeder up, 19:00-22:00Z):
  - `written`: 107, 106, 106, 106 an hour, so one accepted write every ~34 s on average;
  - `refused_30s`: 189, 165, 208, 123;
  - `skipped_not_covered`: 107, 109, 117, 104;
  - `write_error`: 0.
- **What drives the rate:** `blips.ts`'s fresh TTL is 3 s, so a device polling every 5 s refreshes its tile, and
  calls the writer, on nearly every poll. Today it is the 30 s guard that binds. At 10 s, the first refresh at least
  10 s after a send sends again.
- **What a deploy carries:** production runs `f740f10`. Main's bundle paths (`proxy/src`, `proxy/pages`,
  `proxy/wrangler.toml`, `proxy/package.json`) have no commit since, so a deploy of main after this merges carries
  this change only. It is re-read at the deploy.
- **Main's Workers suite** (CI on `c039a5e`; #533 since is docs only): 884 passed, 1 skipped (885); the dashboard
  suite 104.
- **The CI shape:** #532, which touched `proxy/` and `docs/` only, ran firmware, workers, no-traffic-captures and
  device-ids: 41 check-runs, 38 success, 3 skipped (`promote`, `ship-alert`, `version`).

| | check | predicted |
|---|---|---|
| **T1** | B5, rewritten for the new rule and pinned to the literal value: a write at t0 is accepted; at t0+9.999 s, on a NEW instance, refused; at t0+10 s, accepted. Plus `WRITE_MIN_INTERVAL_MS === 10_000` | passes. **S-B5** (the rule kept in an instance field) turns it red. **S-B5b** (the constant back at `30_000`) turns it red. Both are run locally, in a copy, and observed failing |
| **T2** | the Workers suites, local and CI | proxy **884 passed, 1 skipped (885)**, B5 rewritten in place with no test added or removed; dashboard **104** |
| **T3** | the diff | `proxy/src/sitefeed/bend.ts` (the constant and its comments), `proxy/test/sitefeed-bend.test.ts` (B5), `proxy/README.md`, `docs/bend-site-feed.md`. No import added to `bend.ts` |
| **T4** | CI on the PR head | **41 check-runs: 38 success, 3 skipped, 0 failure**, the shape of #532. Main re-read at the push |
| **T5** | production, the first two full hours after the deploy | `written` **between 220 and 360** in each, and **never above 360** in any full hour: the Durable Object's rule allows one write per 10 s, so a count above 360 would mean the rule is broken. `write_error` **0**. `refused_30s` and `skipped_not_covered` rise. `/healthz` shows the merge commit; `smoke-prod.sh` passes |
| **T6** | the age the website measures, measured as before (the website's to read) | **median 8-14 s** (was 21 s); **max ≤ 30 s** over a sample like the last (was 42 s). The model's bound is u ≤ 10, plus w ≤ 10 + 12 (the gate plus at most one refresh), plus c ≤ 10, = **42 s**, so the snapshot alone stays under 45 s. The site's own hold is added on top, and it is the site's |

**Outside the set:** stop and report.

**Who deploys is not settled by this section.** The standing rule of 2026-11-04 ~17:05Z, recorded above, keeps
production deploys with the map server. Daniel's message asks for "deploy". Which applies is asked before the deploy,
not assumed.

**Local results (2026-11-05, before CI)** (the code is `51805c6`):
- **T1:** as predicted. On the one file, `test/sitefeed-bend.test.ts`, the control passes 16/16.
  - **S-B5b** (the constant back at `30_000`): 1 failed, 15 passed. The red is B5 alone.
  - **S-B5** (the rule kept in an instance field): 1 failed, 15 passed. The red is B5 alone.
  - `bend.ts` was restored from its bytes each time (sha `364b8669fdcd`), never by git.
- **T3:** as predicted. The diff is the four files named, and `bend.ts`'s imports are unchanged.
- **T2, local: BLIND twice. The instrument failed both times; neither is a result.**
  - The Workers runtime lost its module service (`ConnectEx(): #1225 ... refused`, then "No such module") and
    vitest stopped partway.
  - The second attempt started at 4,153 TIME_WAIT sockets, under the 8,000 gate, and its own run took the count to
    15,673. So the full suite exhausts this machine's ephemeral ports by itself.
  - T2 rests on CI.

## The feeder's night cadence, and keeping the newest snapshot (Daniel, 2026-11-05 ~04:25Z): frozen before the code

**Why.** #536's T5 showed every untouched scope polling every 60 s at night (the firmware's solar rule), so the
snapshot can be ~75 s old, and the web build shows STALE. Daniel would rather the feeder keep its daytime cadence
than relax the site's rule. A review of who can write (any covering device, E2:08 and the production smoke test
included) found one real gap: the store accepts a write 10 s after its last save without checking the data's own
time, so an older upstream response can replace a newer snapshot.

**His decisions:**
1. **The cadence: a per-device override layer in the proxy's config**, keyed by device id in the fleet's KV config
   (`cfg:fleet.devices`) and applied last. It gets one entry, for the feeder: the day interval at night. Every
   unlisted device is unchanged, there is no firmware change, and deleting the entry undoes it.
2. **The snapshot: keep the newest.** The store refuses a snapshot whose data is older than the one it holds, and
   counts each refusal as its own event. Any covered writer may write; there is no preferred writer.

**Read first:**
- `/config` is reached only past the auth gate, so the handler takes the **verified** id from it (`auth.bucket`,
  `dev:<id>`, lowercased by `authenticate`), never the raw header.
- Config precedence today: BASE < baked model < KV defaults < KV model. 9 tests in `config.test.ts`.
- The store's rule today is the 10 s interval only. 16 tests in `sitefeed-bend.test.ts`. The Workers suite on main
  reads 884 passed, 1 skipped (885).
- **The feeder's model, inferred:** every Bend stream polled exactly every 60 s at night. An s3-146 or s3-21 would
  poll every 45 s, so the feeder is taken to be an **s3-128**, whose day idle interval is **15 s**. Its entry is
  `{ "pollNightMs": 15000 }`.

### 1. The per-device layer

**The change:**
- `handleConfig(request, env, deviceId)` resolves to {...BASE, ...model, ...KV defaults, ...KV model, ...KV
  `devices[deviceId]`}, where `deviceId` is the verified identity.
- A `devices` that is not a plain object, or an entry that is not one, is ignored, and the device then gets exactly
  the config it gets without the layer.

| | check | sabotage, which must turn exactly it red |
|---|---|---|
| **D1** | a listed device gets its entry: `pollNightMs` 15000, every other field as its model resolves | |
| **D2** | an unlisted device of the same model gets a body **byte-identical** to the one with no `devices` layer | **S-D2:** the first entry applied to every device |
| **D3** | precedence: with the KV model at `pollNightMs` 30000 and the device entry at 15000, the answer is 15000; `pollIdleMs`, absent from the entry, comes from the KV model | **S-D3:** the device layer spread before the KV model |
| **D4** | the lookup uses the verified, lowercased id: a request whose header carries the id in upper case still matches its lower-case entry | **S-D4:** the raw header read instead of the verified id |
| **D5** | `devices: null`, or an entry that is a string: the config equals the no-layer config, with no 500 | **S-D5:** the shape guard removed (the lookup on `null` throws) |

D1's sabotage is S-D3, so it is not separate. Predicted: `config.test.ts` reads **14** tests (9 + D1-D5), all
passing.

### 2. Keep the newest

**The change:**
- `BendStore.write` keeps the 10 s rule **first** (`refused_30s`). Then it refuses a snapshot whose upstream time `t`
  is **strictly older** than the stored one's, returning `refused_older`. An equal `t` is accepted.
- The Durable Object answers 204 written, 409 `refused_30s`, and **412 `refused_older`**. The writer counts 412 as
  `refused_older`, never as `write_error`.

| | check | sabotage, which must turn exactly it red |
|---|---|---|
| **N1** | stored `t` = 100; 10 s later, on a **new instance**, `t` = 99 is `refused_older`, and the store still reads `t` = 100 | **S-N1:** the age check removed |
| **N2** | an equal `t` (100), 10 s later: `written` | **S-N2:** `<=` in place of `<` |
| **N3** | a newer `t` (101), 10 s later: `written` | (S-N1's control: N3 stays green under it) |
| **N4** | older **and** within 10 s: `refused_30s`, the interval first | **S-N4:** the age check moved before the interval |
| **N5** | on the device path, a Durable Object answering 412 is counted `refused_older` once, and `write_error` 0 | **S-N5:** 412 mapped to `write_error` |

Predicted: `sitefeed-bend.test.ts` reads **21** tests (16 + N1-N5), all passing. The Workers suite reads **894
passed, 1 skipped (895)**: 884 + 5 + 5. The dashboard suite stays at 104.

**The docs:** `proxy/README.md`'s count list gains `refused_older`, and its config precedence gains "< KV device".

### After the code: no deploy before #536's T5′ read at 19:05Z

- **The deploy:** as ruled, staging then production, `deploy.sh` from the merge commit, read after main's
  **finished** CI. What it carries is listed first, and the rollback target recorded.
- **Its checks:** `/healthz` shows the commit and `smoke-prod.sh` passes. The test identity is unlisted, so its
  `/config` is unchanged: `pollNightMs` 60000.
- **The KV entry,** only after the deploy is verified:
  - `cfg:fleet` is read, the one `devices` entry is merged in, and the value is written from a temporary file
    (`--path`), so the id is on no command line and in no output. The id comes from the token file's
    `feeder-device` line and goes into production KV only, never into the repo or any record.
  - The read-back is verified structurally, as one boolean: `devices` holds exactly one key, equal to the token
    file's id, whose value is `{ "pollNightMs": 15000 }`, and every other field of `cfg:fleet` is unchanged.
  - Daniel power-cycles the feeder.
- **The night reading:** registered before it is read, once the feeder has re-fetched its config.
  - Production `written` at **225-242 an hour** at night. The daytime derivation applies: the feeder at 15 s
    controls it, and E2:08 at 60 s fits no extra write into a 15 s gap.
  - The new `refused_older` count is read beside it.
  - Ages like the daytime prediction (median 10-16 s, max ≤ 30 s) are the website's to read.

**Outside the set:** stop and report.

### #536's T5′, read at 19:05Z on 2026-11-05: as predicted on the graded hour

**The rule, as registered at 03:38Z (hours amended ~04:07Z).** Each hour was predicted at
`written` 225-242, never above 360, with `write_error` 0. An hour in which a Bend device reaches
80 or more weighted `/blips` requests in any 10-minute bin is **touched**: reported, not graded.
The `feeder-device` line was present at 16:58Z, so the touched rule read the two Bend devices by
id (the feeder and E2:08). Neither id is printed. The reader is `t5p_read.py`, sha256
`e39c35cdecee`.

| hour | written | refused | skipped | write_error | feeder max / 10 min | E2:08 max / 10 min | verdict |
|---|---|---|---|---|---|---|---|
| 17:00-18:00Z | **240** | 315 | 240 | 0 | 40 | 56 | **as predicted** |
| 18:00-19:00Z | 253 | 256 | 240 | 0 | 51 | **83** (touched) | reported, not graded |

**Each hour also had 11 devices,** with a fleet-wide maximum of 123 and 152. Those are
non-Bend devices, which the touched rule does not read.

**The 18:00Z hour's 253 is above the band, but it was not graded.** E2:08 crossed the touched
line (83 ≥ 80), so the rule fixed in advance takes that hour out of grading, whatever its count.

**#540's deploy no longer waits on T5′, but it still waits on the ruling** on its own
off-prediction: S-N2 turned N2 **and** B5 red; the suite total was off because of a stale
baseline; and D5's string case cannot fail.

### #540: the ruling of ~19:35Z, re-registered and frozen before anything runs

**Re-registered, the misses kept:**
- The Workers total for the first head was **907** (main's 897 at `131c0f7`, plus 10).
- **S-N2's set is {N2, B5}.** B5 guards "an equal time is accepted", so the code stands.
- The TIME_WAIT gate is a script that refuses to start a run above 8,000.

**D5: the case the ruling asks for cannot be built against this guard. Shown by running it, for
a ruling.**

The ruling asks for a malformed-entry case that the shape guard decides. Each shape was run with
the guard removed:

| `devices` / entry | unguarded result |
|---|---|
| entry a string, a number, an array, or `null` | **identical** to the no-layer config. Spreading a primitive adds only numbered keys, and the response reads named fields only |
| `devices` a string or an array | identical: the lookup returns `undefined` |
| **`devices: null`** | **throws `TypeError`, and `/v1/config` fails for every device** |

So the guard decides exactly one case, `devices: null`, and that is the one where a bad KV entry
would break `/v1/config` for everyone. **D5's `null` case already is that check, and it failed
under S-D5.**

A malformed field inside an object entry, such as `{ "pollNightMs": "15000" }`, does reach the
listed device. The firmware is already safe from it: `src/CloudFeed.cpp:214` applies the field
only if `is<unsigned long>()`, and `:233` clamps night to at least idle.

**Proposed, for the ruling:**
- **(a)** D5 becomes the `null` case alone, renamed for what it guards ("a null `devices` must not
  break /v1/config for any device"), and asserts that two different devices both get 200. S-D5 is
  its sabotage. The string case is dropped as a non-check.
- **(b)** Option (a) plus a field-level guard in the proxy that applies only finite, positive,
  numeric fields from an entry. That case can fail, but it duplicates what the firmware already
  refuses.

(a) is recommended.

**CI for the new head, from #540's own finished run after #549.** That run is `ebbee6f`, tested
merged into `dd1246e`, and read 33 check-runs (30 success, 3 skipped), Workers **910 passed, 1
skipped (911)** (main's 900 at `788dab3`, plus 10), and dashboard 104. Main has since moved to
`a3091cd` (#551), which is docs only and changes no count. **Predicted for the new head:**
- 33 check-runs: 30 success, 3 skipped;
- Workers 910 + n passed, 1 skipped, where n is the number of cases the D5 ruling adds (0 under
  (a), 1 under (b));
- dashboard 104.

**The deploy bundle, predicted before the dry run.** The proof will be `wrangler deploy --dry-run
--env production --outdir ... --metafile` from the merge commit, reading the esbuild metafile's
`inputs`.
- **In the bundle:** #540's `src/config.ts`, `src/index.ts` and `src/sitefeed/bend.ts`, and #534's
  `src/basemap/handler.ts`, `src/index.ts` and `src/metrics.ts`.
- **Not in the bundle:** #537's `src/wx/ingest-worker.ts` and `src/wx/ingest-dev-worker.ts`, and
  #541's `src/basemap/worker.ts`.
- The changed-file list is complete. `git diff 9eb8dde..a3091cd -- proxy/src` names exactly those
  six, plus #540's own.
- **Any other changed file in the inputs: stop and ask.**

**Rollback targets, recorded first** (ruled): staging **`3b12b9ea`**, production **`c8f33459`**.
They are re-read from `wrangler deployments list` before the deploy. A target that no longer
matches what is serving is a stop.

**The order,** after the D5 ruling:
1. the change, then CI as predicted;
2. the reviewer's approval at a SHA, then the merge;
3. main's **finished** CI;
4. the bundle proof from the merge commit;
5. staging, then production, by the merge commit's name, **before #548 merges**;
6. verify (`/healthz` reports the commit; `smoke-prod.sh`);
7. the feeder's KV entry (the id never printed), then Daniel power-cycles the feeder;
8. the night reading, registered before it is read.

### #540: D5 (a) and the device-entry tool (ruled ~19:50Z), frozen before they run

- **D5 is now the `null` case alone:** "a null devices layer must not break /v1/config for any
  device". Two different devices (`TEST_DEVICE` and the allowlisted `OTHER_DEVICE`) each get 200
  and the body they get without the layer. The string-entry case is dropped as a non-check, for
  the reason recorded above (shown by running it). **S-D5** (the guard removed, as before) turns
  red exactly {D5}.
- **`scripts/fleet-device-entry.ts`** writes the feeder's `cfg:fleet` entry. It replaces the
  hand-written steps above.
  - **The device** is the token file's `feeder-device` line, never printed. `token-file.ts`
    learns the key, a list-only change.
  - **Values:** it refuses any value that is not a whole number from 1000 to 4294967295, which is
    what `src/CloudFeed.cpp` applies unchanged (`is<unsigned long>`, and the 1000 ms floor every
    poll interval inherits). The check runs before anything is read or written.
  - **The write:** it reads, merges, writes from a temporary file, and reads back as one
    boolean.
  - **Its one test,** in `test/fleet-device-entry.test.ts`, covers the accepted and refused
    values, the merge and the read-back with its control. **S-W** (the whole-number check
    loosened to accept `15000.5`) turns red exactly that test.
- **Local, before the push:** `config.test.ts` reads 14 and `fleet-device-entry.test.ts` reads 1,
  all green, behind the port gate.
- **CI for the new head (the tool's test lands in the Workers suite):** 33 check-runs, 30
  success, 3 skipped, 0 failed; Workers **911 passed, 1 skipped (912)**, which is 910 plus the
  tool's one test (D5 is rewritten in place); dashboard 104. Main is at `a3091cd`, which is docs
  only. If main moves before CI runs, the base is re-read and the counts re-derived before the run
  is judged.
- **Then, pre-approved:** merge at that head with `--squash --match-head-commit`, no `--admin`.
  The order recorded above follows.

**Local, graded before the push: as predicted.** The control ran `config.test.ts` 14 and
`fleet-device-entry.test.ts` 1, all green, behind the port gate. **S-D5** turned red exactly {D5};
**S-W** turned red exactly {the tool test}. Both were restored by bytes, sha checked.

### #540 deployed (2026-11-05), the feeder's entry written, and the night reading registered

**The merge.** #540 was squash-merged as `3e0a444`, pinned to its head `e3b94fc`, after CI read
as pre-approved:
- 33 check-runs: 30 success, 3 skipped, 0 failed;
- Workers 911 passed, 1 skipped (912);
- dashboard 104.

Main's own CI on `3e0a444` then finished: 33 check-runs, 31 success, 2 skipped, 0 failed, read
twice 60 s apart. All four workflows succeeded.

**The bundle proof, from the merge commit.** `wrangler deploy --dry-run --env production
--metafile` took 49 inputs.
- **Changed since production's `9eb8dde` and in the bundle, exactly:** `src/basemap/handler.ts`,
  `src/config.ts`, `src/index.ts`, `src/metrics.ts`, `src/sitefeed/bend.ts`.
- **Not in the bundle:** `src/wx/ingest-worker.ts`, `src/wx/ingest-dev-worker.ts` and
  `src/basemap/worker.ts`.
- **#543 (`788dab3`), carried and accepted,** touches only its dev ingest config, a script and a
  doc. `deploy.sh` deploys the basemap builder only with `--builder`.
- **Main had moved by one commit** (#552, firmware OTA identity), which touches no `proxy/` file.
  `deploy.sh` reported it and did not block.

| | staging | production |
|---|---|---|
| rollback target, read before and again just before the deploy | `3b12b9ea` | `c8f33459` |
| deployed from `3e0a444` by `deploy.sh` | 20:24Z, version `968d9f23` | 20:26Z, version `5e7f481c` |
| `/healthz` commit, read twice | `3e0a444`, `3e0a444` | `3e0a444`, `3e0a444` |
| `smoke-prod.sh` as the test identity | PASS 38, FAIL 0 | PASS 38, FAIL 0 |
| the test identity's `/config` (unlisted) | `pollNightMs` 60000 | `pollNightMs` 60000, before and after the entry |

**The first staging smoke was refused before sending anything.** `BLIP_KEY` was inherited by
the shell, a known stale copy, and the script runs only as the test identity. It was re-run with
`BLIP_KEY` and `BLIP_DEVICE` unset.

**The feeder's entry**, written with `scripts/fleet-device-entry.ts` (the id from the token file,
never printed):
- the dry run read `devices entries 0 -> 1; setting pollNightMs = 15000 on the feeder` and wrote
  nothing;
- the write, at 20:27:31Z, read back `read-back verified: true`.

**Next:** Daniel power-cycles the feeder, so it fetches its new config.

#### The night reading, registered before it is read

**Hours:** 2026-11-06 **06:00-07:00Z** and **07:00-08:00Z** (22:00-24:00 PST), night by the
solar clock in Bend.

**The precondition:** Daniel's power-cycle, reported before 06:00Z. If it has not happened, the
reading moves to the next night and is re-registered, not read.

**The reader:** a copy of `t5p_read.py` with these hours and N0 added. It prints counts only and
never an id; its sha is recorded before it runs.

| | check | predicted | outside the set |
|---|---|---|---|
| **N0**, did the cadence take | the feeder's maximum weighted `/blips` in a 10-minute bin, in each hour, read by its id | **35-45**, one poll every 15 s (40). The old night cadence (60 s) would read about 10 | about 10: the entry did not reach the feeder. **Stop** |
| **N1**, per hour | production `written` | **225-242**, never above 360, `write_error` 0 | **stop and report** |
| **N2** | `refused_older` per hour | reported beside N1, with no band: the first night reading of the new counter | |
| **touched** | an hour in which **E2:08** reaches 80 or more in a 10-minute bin | reported, not graded. The feeder's own rate is the subject now, so the rule reads E2:08 only | |

The ages a visitor sees (median 10-16 s, maximum ≤ 30 s) are the website's to read.

**The precondition is met.** Daniel power-cycled the feeder at about 20:31Z on 2026-11-05.

**N0 amended before any run.** As registered, N0 read the feeder's **maximum** 10-minute bin
against 35-45. Data already in hand shows that band fails on noise alone.
- T5′ read the feeder's maximum bin at **51** at this same 15 s cadence. Cache hits are sampled at
  10% and weighted ×10, so a single bin is noisy.
- **N0 is now the hour's mean per 10-minute bin** (the hour's weighted total / 6) against
  **30-50**. That still separates 40 (15 s) from about 10 (the old 60 s night cadence).
- **The touched rule applies to N1 only.** N0's subject is the feeder, so N0 is graded every hour.

**The reader** is `n540_read.py`, sha256 `1a66b80f70bb`. It runs once, at 08:05Z on 2026-11-06,
from a timer.

**The power-cycle, as reported (both recorded, neither reconciled):**
- Daniel's message in this session said "power cycled just now". It arrived at about 20:31Z by this
  session's clock.
- The reviewer's block of about 21:28Z relays that it was power-cycled "by ~21:27Z". That block's
  labels ran ahead of the clock by roughly 15-20 minutes (`docs/device-activation.md`, "Record
  fix").

Either way it was before 06:00Z, so the precondition holds, and the reading goes ahead as
registered (the reviewer confirmed this in the same block).

#### The night reading, read: as predicted on every graded check

The timer ran `n540_read.py` once, at **08:05:58Z** on 2026-11-06. Its sha256 still read
`1a66b80f70bb`, the registered one. It printed counts only and no id.

| hour | N0: the feeder's mean per 10-minute bin (30-50) | N1: `written` (225-242, `write_error` 0) | N2: `refused_older` | touched (E2:08 at 80+) |
|---|---|---|---|---|
| 06:00-07:00Z | **38.7** (total 232): as predicted | **240**, `refused_30s` 105, `write_error` 0: as predicted | 0 | no: E2:08's maximum 10 |
| 07:00-08:00Z | **40.0** (total 240): as predicted | **240**, `refused_30s` 120, `write_error` 0: as predicted | 0 | no: E2:08's maximum 10 |

- **The cadence took.** N0 sits on the 40 a 15 s poll predicts, against about 10 for the old 60 s
  night cadence. So the `cfg:fleet` device entry reached the feeder.
- **N1 matches it.** 240 writes an hour is one every 15 s, the feeder's new pace. `refused_30s`
  counts sends refused because the stored row was written less than 10 s before (the name is the
  old 30 s rule's; `proxy/src/sitefeed/bend.ts`). There was no write error.
- **N2, the first night reading of the new counter:** `refused_older` 0 in both hours. No older
  snapshot arrived after a newer one.

## The malformed-flags marker (the owner, 2026-11-25): `dbFlagsBad`, its count, and its reader

**The rulings** (the owner, 2026-11-25 22:38Z): "malformed flags: hide", "stale positions: drop", and "Malformed flags:
count every aircraft hidden for this reason, so a change in the feed's format shows as a jump, not as an empty sky
nobody can explain."

**Why the marker is here.** Addendum 3 refuses a wrong-type `dbFlags` to `null`. readsb also leaves `dbFlags` OUT when
it is 0, and that arrives as `null` too. So downstream of `passThrough`, "no flags" and "malformed" are the same value,
and no consumer can hide one without hiding the other. This feed is the last stage that can tell them apart.

- **`dbFlagsBad: true`** (v2, additive) is set on a row whose upstream record had a `dbFlags` key with a value that is
  not an integer in **0..15**. That covers a string, a negative, a fraction, an explicit `null`, `true`, and anything
  above 15, the four readsb bits. The 0..15 range is fe's ruling on the owner's aim: a new bit in the feed then shows as
  a jump in the count and errs toward hidden. Its `dbFlags` stays `null`. `v` stays 2.
- **One change for an existing reader:** a raw 16 and above passed through as itself before, and is now `null` with
  the marker. A reader that ignores the marker reads `null` as 0, and `16 & 12` is 0 as well, so its class does not move.
- **Consumers hide on the marker, never on `null`.** The screen service does: `classes.ts`, P-MF3. The site's narrowing
  reads `dbFlagsBad === true`.
- **The count:** `dbflags_bad`, one point per STORED write (the DO's 204), including 0, with `doubles [bad, n]`. A
  missing point means "no write", never "nothing malformed". Integers only.
- **The reader:** `/healthz`'s flat `sitefeed` block, printed by `smoke-prod.sh` (`scripts/sitefeed-line.sh`) and by
  `scripts/reconcile-fleet.py`. Until now `/healthz` had no site-feed block at all, so it could not go red for the feed.
- **Stale positions** were already dropped before the write: `normalizeReadsbAc` refuses `seen_pos > 60`. P-MF6 keeps
  that true.

The tests are P-MF1 to P-MF7 and P-MF5s (`test/sitefeed-bend.test.ts`, `test/screen-enrich.test.ts`,
`scripts/sitefeed-line.selftest.sh`, `../scripts/reconcile-fleet.selftest.py`). They were red on main before the
code, and each has a sabotage that turns exactly its own rows red.

## Our own ask (the owner, 2026-12-24)

**Why.** Until now the picture existed only while some Blipscope near Bend happened to fetch an area that covers the
whole circle. **The owner's rule:** our server asks for Bend itself, at most once every 10 seconds, and only while
someone is looking.

**The switch:** `SITE_FEED_BEND_ASK = "on"`. Anything else, or no line, never asks. It also needs `SITE_FEED_BEND`,
adsb.fi switched on, and adsb.fi's Data API with its key (`UPSTREAM_ADSB_FI_DATA_BASE`, `ADSBFI_API_KEY`). Without any one
of them the feed does exactly what it did before. The test server has it first; production has no line until its own change.

**How it works.**
1. **A reader triggers it, nothing else.** There is no timer. `snapshot()` asks the Durable Object with `?ask=1`; nobody
   reading means no request. `/healthz` reads without it, from a cache entry of its own, so a health check never asks.
2. **At most one request per 10 s, for everybody together.** The one Durable Object is the only caller. It stores the
   time of each try **before** the request leaves, so the limit holds across restarts and after a failed try, and it
   counts from the START of a request. Readers at the same moment share one request.
3. **After any 4xx it pauses for 60 s.** The devices have the same rule for adsb.fi, but theirs lives in each isolate's
   memory. The two are separate on purpose: ours can't pause the devices, nor theirs us.
4. **A reader waits 1.5 s at most,** in all. Then they get the stored picture with its age, and the request runs on for
   the next reader. The limit is short because the screen service reads this feed before every plane card, and the website
   gives such a card 3 s. A reader who comes up to 1 s before the next request is due waits for it within the same 1.5 s;
   otherwise readers on a 10 s rhythm of their own would get a new picture only every second time.
5. **The colo cache holds a picture for 2 s** instead of 10 s while the ask is on, and never keeps an old picture that was
   handed out while a request was running.
6. **The request** goes to the devices' own adsb.fi address, by the devices' own code (`adsbFi.pointUrl`, `headers`):
   the circle's centre, 29 nautical miles. Redirects are not followed. It gives up after 8 s.
7. **What counts as an answer:** a list of aircraft and a clock in milliseconds that is not more than 60 s ahead of ours.
   Anything else is a failure and the stored picture stays; it is never read as an empty sky. A proper answer without
   aircraft is an empty sky, and is stored.
8. **The picture is cut by the same code as a device's** (`extractRaw`), so the fields, the circle and the privacy marks
   (`dbFlags`, `dbFlagsBad`) are the same. Devices' fetches keep filling the picture too, and the newest one wins.
9. **On failure nothing new appears to a visitor:** the last picture with its age, and no aircraft past 120 s.

**Counts and logs.** Index `sitefeed`, one point per try: `ask_ok`, `ask_http_<status>`, `ask_shape` (no list or no usable
clock), `ask_timeout`, `ask_error`. Its numbers: `[1, ms, age_s, n, mil, pia, ladd, bad]`, or `[1, ms]` for a failed try. One log line per try, `evt: "sitefeed_ask"`: outcome, duration, age, and how many aircraft
carry which mark. No address, no key, no aircraft. A stored picture still writes its `dbflags_bad` point.

**The reader of those counts:** `/healthz`'s `sitefeed` block gains `ask` (how the last try ended) and `ask_s` (how long
ago), only while the ask is on. `scripts/sitefeed-line.sh` prints them as `ask=<outcome>/<seconds>s`. An old picture there is
normal when nobody is looking; `ask` tells that apart from a request that fails.

**The load:** at most 360 requests an hour.

**The checks** are T1 to T17 in `test/sitefeed-ask.test.ts`, plus cases F to H of `scripts/sitefeed-line.selftest.sh`:

| # | What must hold |
|---|---|
| T1, T2 | the switch missing, or any other word, or any needed setting missing: no request, nothing stored about a try, and the answer and the cache entry are what they were |
| T3, T4 | 50 readers at once: 1 request. A second reader after 8.9 s: none; after 9.2 s: waits, then 1. 20 readers after 9.2 s: 1. Never two starts within 10 s. A stored try from the future never blocks |
| T5-T7 | a failed try counts as a try, also on a new instance; a 4xx pauses for 60 s; the devices' feed is neither held nor broken by it, nor ours by theirs |
| T8 | a slow answer: the reader gets the old picture after 1.5 s, no cache keeps it, the next reader gets the new one |
| T9, T10 | a malformed answer is a failure, never an empty sky; a proper empty answer is one |
| T11 | an older picture never replaces a newer one |
| T12 | the same records, fetched by a device and by us, are stored identically, privacy marks included; a record without a mark key is served as before |
| T13 | `/healthz` never asks, and never fills the visitors' cache |
| T14, T15 | the key is in its one header and nowhere else: no log, count or stored row |
| T16 | a device's write goes in while a request is running |
| T17 | the settings: on for the test server, no line for production |

Each check was seen red once, against a mistake planted for it.

## A mark is kept for an hour

The Durable Object keeps a list beside the picture (`MarkStore`, the storage row `marks`): which aircraft had a LADD or PIA
mark. It applies the mark to every picture it hands out, whichever source sent it, until 60 minutes after the aircraft was
last seen in any picture.

- **Per aircraft: its address, which mark, when last seen.** No callsign, no position. It is in no log and in no answer.
- **No longer used 60 minutes after the aircraft was last seen.** The object's own alarm then takes the entry off the list,
  whether anybody is looking or not. Cloudflare can set this storage back to any point of the last 30 days.
- **Every picture that arrives counts,** a device's or our own ask's, also one that is then refused as too soon or older.
- **It only hides.** It adds the two bits to an aircraft that is in the picture. It never adds or removes an aircraft and
  changes no other field. The stored picture stays as its source sent it.
- **Only a readable mark is remembered.** A damaged one (`dbFlagsBad`) hides its row in its own picture, as before.
- **The marks are stored before the picture.** If that fails, the picture is not stored either and the old one stays.
- **At most 10,000 addresses.** Beyond that the one last seen longest ago goes, and a `marks_full` point is written.
- **The devices' path is untouched:** a board's answer never passes through here.
- **A way back** to a version before this one: the row `marks` stays in storage, and Cloudflare
  reports a failing alarm. The next version that has the list takes off what is due.

**The checks** are M1 to M14 in `test/sitefeed-marks.test.ts`.

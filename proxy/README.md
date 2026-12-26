# Blipscope Proxy

A Cloudflare Worker that sits between the Blipscope device fleet and public ADS-B
data sources. It serves three tiny, device-friendly endpoints — `/v1/blips`
(aircraft near a point), `/v1/enrich/{hex}` (one aircraft's details, pre-joined),
and `/v1/config` (fleet tunables) — so devices make **one** TLS connection to
**one** host, receive fixed-`Content-Length` payloads measured in hundreds of
bytes, and never talk to an upstream directly. Upstreams get a failover chain,
2 s timeouts, circuit breakers, and edge/KV caching so the fleet can't multiply
load onto them.

```
device ──HTTPS keep-alive──> Worker ──> edge cache (blips, 3 s + SWR)
                                   ──> KV (enrich 30 d/24 h, fleet config)
                                   ──> relay-a ─┐ (dedicated-egress nginx cache) ──> adsb.lol
                                   ──> relay-b ─┘ (HA failover; see relay/)
```

The Worker never hits `api.adsb.lol` directly in production: Cloudflare's shared
egress IP gets 429'd, so two dedicated-IP relays (relay-a primary, relay-b
secondary) poll adsb.lol and the Worker consumes from them. See [relay/](../relay/).

## Data sources & licensing

- **Aircraft positions & metadata: [adsb.lol](https://adsb.lol).** Data is
  licensed under the [Open Database License (ODbL) 1.0](https://opendatacommons.org/licenses/odbl/1-0/),
  which permits commercial use with attribution.
  **Attribution: aircraft data © [adsb.lol](https://adsb.lol) contributors, licensed under ODbL 1.0.**
  The device config page carries the same credit line. Every upstream request
  identifies us: `User-Agent: BlipscopeProxy/1.0 (+daniel@valarsystems.com)`.
  The adapter sends an `X-Api-Key` once adsb.lol issues feeder keys
  (`ADSB_LOL_API_KEY` secret; we run a feeder).
- **Routes: adsb.lol's routeset API first, adsbdb.com as fallback.** Routeset
  (their vrs-standing-data database) is queried with a plausibility check fed
  by the aircraft's live position when the device provides one — but as
  observed live on 2026-07-08 it returns `201 Created` with an **empty body**
  even for major scheduled callsigns (its OpenAPI docs promise 200 + JSON), so
  it currently yields no data. adsbdb — the route source the firmware used for
  years — earns its place back for **callsign→route only** (aircraft metadata
  stays on adsb.lol). Empty routeset answers fall through to adsbdb only when
  `ROUTE_ADSBDB_ENABLED` is exactly `"true"`; it is OFF by default and "false" in
  every environment (docs/adsbdb-off-by-default.md). Only definitive answers
  (from either source) are negative-cached.
- **airplanes.live is PROHIBITED by operator** (written refusal, July 2026) and
  ships permanently dark — hardcoded off in `airplanes_live.ts`, not a reserve
  option. **adsb.fi is now the primary** (written redistribution permission,
  2026-07-30) with adsb.lol demoted to licensed fallback — see the table below.
  With adsb.lol reached via the relays, the outage story is: relay-a fails over
  to relay-b; if both are down the circuit breaker → stale-while-revalidate
  serves the last picture (stamped with its original `t`) → devices show their
  stale indicator, then the firmware's stale ladder escalates.

### Upstream licensing posture

**Both position sources are reached via the dedicated-egress relays**
([relay/](../relay/)) — the relays are what ended the Cloudflare shared-egress 429,
and they are also why adsb.fi works at all (its old 403 was that same shared egress).
The state of each upstream:

**Chain order (2026-07-30): adsb.fi → adsb.lol.** Each source leads with relay-a and
fails over to relay-b, so the full point/hex chain is
`adsb_fi` → `adsb_fi_b` → `adsb_lol` → `adsb_lol_b`.

| # | upstream | status | why | notes |
| --- | --- | --- | --- | --- |
| 1–2 | **adsb.fi** (via relay-a / relay-b) | **PRIMARY** — staging 2026-07-30, production pending soak review | **Caching/redistribution permission granted in writing 2026-07-30.** Leads on operational grounds: ~19× the rate headroom (3600 req/h/IP vs the ~190/h where adsb.lol starts 429ing us), ~90 KB/s vs adsb.lol's ~12 KB/s anonymous cap, and an operator who answers email. Measured over a 21.3 h two-relay soak: **0 % 429 across 10,037 position fetches.** | Public limit **1 req/s per IP** — the binding scale constraint; see the rate model below. The old "adsb.fi 403s us" was Cloudflare shared egress, not policy, and the relays solve it. |
| 3–4 | **adsb.lol** (via relay-a / relay-b) | **FALLBACK** (was primary) | **ODbL 1.0 — a right no operator can revoke**, which is worth more as a fallback than as a primary. Demoted, not dropped: the maintainer is unresponsive and has publicly flagged the public API may have to be withdrawn, so the fleet's primary path must not depend on it. Same soak: **68 % 429, with a 720 s unbroken degraded run.** | `adsb_lol_b` is deliberately the **terminal** feed — the breaker may never skip the terminal feed, so the one leg the chain can always reach is the one with the irrevocable licence. |
| — | **airplanes.live** | **PROHIBITED** | Operator sent a **written refusal** ("do not use our data"), dated 2026-07-22. Hardcoded off in `airplanes_live.ts`; no env flip can enable it. **Removed from all reserve/failover options** — off the table, not undecided. | nothing (prohibited) |
| — | **adsbdb** | **OFF** in every environment (corrected 2026-11-24: this row said ENABLED) | Routes + type backfill only, never positions. Both switches are `"false"` in every `[vars]` block of `wrangler.toml`: `ROUTE_ADSBDB_ENABLED` (the route data's rights holder refused commercial use; owner ruling 2026-11-14, docs/route-sources.md section 0a) and `TYPE_ADSBDB_ENABLED` (PlaneBase-derived, personal use only; owner ruling 2026-11-16, docs/adsbdb-off-by-default.md). Routes come from the CC0 `rt:` mirror. | n/a |

**Sponsorship posture — unconditional.** Blipscope sponsors **adsb.lol at $50/month
regardless of chain position**, and that does not change now that it is the fallback.
The sponsorship funds the licensed foundation the whole architecture rests on; it does
not buy a slot in the chain. Treating it as leverage would be the wrong relationship
with a volunteer project and would make every future routing decision look like a
negotiating tactic. If adsb.fi's commercial tier is taken up, the intent is to fund them
on the same terms rather than move money between them.

**One response, one source.** The chain returns the first feed that answers freshly and
never merges aircraft from two sources. Blending would make provenance, attribution and
dedupe a permanent problem; failover keeps every response traceable to exactly one
operator. Both sources are credited on the device and `/credits` at all times regardless
of which served any given response.

**Rollback.** `UPSTREAM_FEED_ORDER` (e.g. `"adsb_lol,adsb_lol_b"`) moves feeds to the
front of both chains without a deploy — the 2 a.m. knob for demoting a misbehaving
primary. It is non-destructive: unlisted feeds keep their default position, so a typo can
reorder the chain but never shorten it.

**Relay IPs are announced to adsb.lol** as a courtesy identification (we run a
feeder; the email goes out once the soak passes). Current relay IPs:
relay-a = DigitalOcean NYC1 `67.205.155.80`; relay-b = Vultr Seattle
`104.238.156.243`. relay-a leads (NYC is closer to adsb.lol's Hetzner-EU
upstream). Keep this current when relays change.

**History, so this isn't re-litigated:** both failovers were switched ON
2026-07-18 (owner-approved) for a *private bench soak*, because adsb.lol's
shared-egress 429s left production with no fallback and the feed went empty. That
was always scoped to the bench. Shipping pilot boards turns it into customer
traffic, so it was reverted **before** the flash rather than after.

**What we do not know yet:** the adsb.lol-only 429 rate has never been measured.
The 2.1% stale rate observed on the bench (2026-07-18 → 21) was *with*
airplanes.live carrying positions — a best case, not this configuration. Measuring
it requires traffic against `/v1/blips`; see "Watching adsb.lol-only" below.

### Enrichment load model (and the non-goal)

The load that pressures adsb.lol is **enrichment (`/v2/hex`), not positions.**
Positions are already tile-collapsed to one fetch per geographic tile per TTL.
Aircraft **metadata is immutable on human timescales** — type/reg/operator change
only on re-registration (months) — so it is cached hard and fetched rarely:

- **KV is the authority.** `enrich.ts` fetches a hex from upstream **only on a
  30-day KV miss** (a never-seen airframe), then stores it. A re-seen hex never
  hits an upstream. The relay caches `/v2/hex` 200s for **24 h** as a second line.
- **Negative caching / hold-down** — *a 429 makes the next attempt LATER, never
  sooner.* Previously a 429'd hex cached nothing, so every device re-fired it every
  poll: a self-amplifying storm (~94 % sustained `/v2/hex` 429 from **one** bench
  board). Now the relay negative-caches the 429 (`proxy_cache_valid 429 60s`) and
  the Worker writes a brief (90 s) empty KV marker on a failed fetch, so the whole
  **fleet** holds a failing hex down instead of hammering. `use_stale` keeps
  shielding any hex already seen.
- **Bounded background enrichment.** The device background-enriches per the fleet
  `enrich` level: `full` (every visible aircraft, when a feature needs metadata),
  `watchlist` (only watchlist matches; everything else is tap-to-enrich), `off`.
  With the caching above, `full` is fetch-bounded to *new* airframes; `watchlist`
  is the tighter setting for a constrained feed (its only visible cost: the List
  screen's Type column shows `--` until a plane is tapped — radar and the
  tap-to-fill card are unchanged).

**Steady state:** once the fleet has seen an area's airframes (cached 30 d),
upstream hex fetches drop to the rate of *newly appearing* airframes — **requests
per hour, not per second.**

**Explicit non-goal: no IP-sharding to evade community rate limits.** The two
relays are a good-citizen **primary + failover** pair carrying gentle, collapsed
traffic — not a load-split to double our per-IP allowance, and never an IP farm.
If honest post-fix volume still needs more headroom, the answer is a **sponsorship
/ paid tier with adsb.lol**, not more egress IPs. Measure the real post-fix rates
with `relay/measure.mjs` (relay-side upstream + 429 rate split by hex/positions,
X-Cache flips, longest degraded run) — those are the numbers for that conversation:

```sh
ssh root@<relay-ip> "cat /var/log/nginx/relay.log" | node relay/measure.mjs --hours 24
```

### Watching adsb.lol-only

`scripts/watch-upstream.sh` polls `/v1/blips` at a device-like cadence and
records what a **customer** experiences, which is not the upstream's raw error
rate — a device never sees a 429, it sees *staleness*:

```sh
export BLIP_KEY='<prod key>'
./scripts/watch-upstream.sh            # 24 h at 30 s, summary + per-poll log
```

It classifies each poll fresh / stale / warm / down and reports the **longest
unbroken degraded run**, because a worst window is what someone notices — a 2%
average spread evenly is invisible, and the same 2% in one 30-minute block is a
support ticket.

> **This needs traffic to exist.** The Worker only calls an upstream when a device
> asks it to. A production with no devices polling (e.g. every board in
> local-receiver mode) generates **zero** upstream calls, so breakers never move
> and a watch measures nothing. Either point a board at cloud mode for the window
> or run the script above as a synthetic device.

**If the adsb.lol feeder key arrives** (requested for station
`valar-systems-bend`): applying it is **one command, no code change** —

```sh
npx wrangler secret put ADSB_LOL_API_KEY --env production   # and --env staging
```

Verified 2026-07-21: all three adsb.lol call sites already attach the key when the
var is present — `headers(env)` covers `pointUrl` and `hexUrl`, `routesetRequest`
covers routes, and `chain.ts` applies both at every fetch site. **One caveat:** the
header name `X-Api-Key` is our assumption; adsb.lol has not published a feeder-key
spec. If they issue a Bearer token or a query parameter instead, that is a one-line
change in [`src/upstreams/adsb_lol.ts`](src/upstreams/adsb_lol.ts). If the key lifts
the rate limit, adsb.lol-only stops being a compromise and the paid-feed question
becomes optional rather than pressing.
- **Why not adsbdb anymore:** the firmware used adsbdb.com for registration /
  type / operator / route. adsb.lol's v2 responses already carry registration
  (`r`), type code (`t`), and — where its DB knows them — a friendly description
  (`desc`) and registered operator (`ownOp`); its routeset API covers callsign →
  route. Staying inside one licensed ecosystem removes a third-party dependency
  and a third TLS host on the device. Friendly names missing upstream fall back
  to a KV table (`tn:<CODE>`, updatable without a deploy) and a baked table of
  ~150 common types. If real gaps show up in the field, adsbdb can return as a
  disabled adapter behind the same interface.
- **Photos: none in v1.** The old firmware hotlinked airport-data.com thumbnails
  via adsbdb — legally shaky for a commercial product and a third TLS host on
  the C3, so cloud mode ships photo-less on all models (changelog: known
  regression vs adsbdb mode). A pre-resized RGB565 photo endpoint stays parked
  until a licensed source exists.

## Endpoints

> **URL convention.** Pages are `/{edition}/{surface}`, APIs are
> `/api/v1/{edition}/...` — see [docs/web-url-convention.md](../docs/web-url-convention.md).
> Blipscope's old unprefixed paths still work: **pages 301**, **APIs alias
> internally and never redirect** (deployed firmware is not guaranteed to follow
> a 301, and following one on the submit POST would mean re-sending the body).
> `/v1/*` is Blipscope-legacy space and must never be reassigned to another
> edition. Legacy hit-rate in `metrics.ts` is the signal for when the aliases can
> be deleted.

All `/v1/*` endpoints require the `X-Blip-Key` header and are rate-limited.
Devices also send `X-Blip-Model` (hardware slug, e.g. `c3-128`, `s3-146`) and
`X-Blip-FW` (firmware version). Responses always carry `Content-Length` (no
chunked encoding), `Cache-Control: no-store, no-transform`, and a schema
version `v` in the body. Errors are `{"v":1,"error":"..."}` with a proper
status; 429/503 include `Retry-After`.

### `GET /api/v1/blipscope/blips?lat=&lon=&r=[&limit=]`

Aircraft near a point. `lat`/`lon` in decimal degrees, `r` in km, `limit`
optional (default 25, max 50).

```json
{"v":1,"t":1751970245,"n":2,"a":[
  ["4b1817","SWR123",473976,85517,37000,451,231,-704,4,2,"1200"],
  ["aaaaaa","",474100,85600,-100000,-1,-1,-100000,0,-1,""]
]}
```

- `t` — unix seconds of the **upstream data snapshot** (not the serve time).
  Devices compute staleness from `t`; a stale-while-revalidate response keeps
  its original `t`, so the device stale indicator is always honest.
- `n` — row count. `a` — one array per aircraft, field order below.
- Diagnostics headers: `X-Cache: HIT|STALE|MISS`, `X-Upstream: adsb_lol|...`.
- **Cold tiles:** a first request for an uncached tile races the upstream
  against a ~3.5 s serve deadline (`BLIPS_SERVE_DEADLINE_MS`). If the upstream
  is slower (busy-basin tiles measured at ~5 s; 429-retry ladders longer), the
  device gets a fast `503 {"error":"warming"}` + `Retry-After: 5` while the
  fetch finishes in the background and caches — the next poll hits a warm
  tile. Devices keep their last picture on any 503.

| # | Field | Type | Unit / encoding | Unknown sentinel |
|---|-------|------|-----------------|------------------|
| 0 | hex | string | ICAO 24-bit address, lowercase (may carry readsb's `~` prefix for TIS-B) | never missing |
| 1 | callsign | string | trimmed | `""` |
| 2 | lat | int | degrees × 1e4 (~11 m) | never missing |
| 3 | lon | int | degrees × 1e4 | never missing |
| 4 | altitude | int | feet, barometric (geometric fallback) | `-100000` |
| 5 | ground speed | int | knots | `-1` |
| 6 | track | int | degrees 0–359 | `-1` |
| 7 | vertical rate | int | ft/min, signed | `-100000` |
| 8 | category | int | OpenSky emitter-category enum (0 = unknown … 8 = rotorcraft) | `0` |
| 9 | position age | int | seconds before `t` the position was measured — feed this to the dead-reckoner | `-1` |
| 10 | squawk | string | transponder code, exactly four octal digits. Sent only when adsb.fi answered; blank for every other source | `""` |

Field 10 was appended on 2026-12-23. Older firmware reads ten fields and ignores it. A row may still have only ten (a tile
cached before the change, or Santa's row), which means the same as `""`.

Semantics (all part of the contract):

- **Airborne only.** Entries readsb reports on the ground are filtered out.
- **Positions older than 60 s are dropped** (a multi-minute dead-reckoning
  extrapolation would teleport blips).
- **Request quantization:** centre snaps to a 0.05° (~5.5 km) tile; `r` snaps
  UP to a bucket {10, 20, 40, 80, 160} km. The response may therefore include
  aircraft slightly outside the requested radius — devices clip when
  projecting. Sorted nearest-first from the **quantized tile centre**, capped
  at `limit`.

### `GET /api/v1/blipscope/enrich/{hex}[?cs=CALLSIGN&lat=&lon=]`

One aircraft's details, pre-joined from the aircraft DB and the route DB —
one request replaces the firmware's old two adsbdb calls. Target < 512 B.

```json
{"v":1,"r":"HB-JMB","t":"A343","tn":"Airbus A340-313","op":"Swiss","o":"ZRH","d":"JFK",
 "p":"/v1/photo/photo:A343-1a2b3c4d","pk":"type"}
```

| Key | Meaning | Unknown |
|-----|---------|---------|
| r | registration | `""` |
| t | ICAO type designator | `""` |
| tn | friendly type name (`desc` upstream, else KV `tn:<CODE>`, else baked table) | `""` |
| op | operator / registered owner | `""` |
| o / d | route origin / destination (IATA preferred, else ICAO; first/last leg of multi-leg) | `""` |
| p | relative path of a licensed stock photo for this aircraft, when the library has one | *(key absent)* |
| pk | `hex` (per-airframe override) \| `type` (generic stock — card labels it "representative photo") | *(key absent)* |

`p`/`pk` are **appended, append-only** (no schema bump): the per-hex override is
resolved first, then the generic type shot; when the library has neither, both
keys are omitted. See the stock-photo section below and `GET /v1/photo/<key>`.

`cs` enables the route lookup. `lat`/`lon` (the aircraft's live position, which
the device already has) enable the plausibility check: an implausible route —
callsigns get reused across legs — comes back blank rather than wrong. Without
a position, codes are returned as-is.

**Cold lookups** race a ~2.5 s serve deadline (`ENRICH_SERVE_DEADLINE_MS`):
fields that didn't resolve in time come back `""` while the lookups finish and
cache in the background — the firmware's detail card re-requests naturally and
gets the warm KV hit. Sub-second responses are therefore the warm-path norm;
only a first-ever tap on an aircraft during upstream throttling comes back
partially empty once.

### `GET /api/v1/blipscope/config`

Fleet tunables, resolved **server-side** for the requesting `X-Blip-Model`.
Devices fetch on boot + daily and apply without reboot.

```json
{"v":1,"rev":1,"minFw":"0.0.0","enrich":"full",
 "pollActiveMs":5000,"pollIdleMs":15000,"pollNightMs":60000,
 "idleAfterMs":600000,"staleFactor":3,"upstreamState":"ok"}
```

| Key | Meaning |
|-----|---------|
| rev | config revision (bump when editing KV, devices log it) |
| minFw | if newer than the running build, the device triggers its normal daily OTA check immediately |
| enrich | `off` \| `watchlist` \| `full` — background-enrichment level (S3 default `full`, C3 default `watchlist`; taps always enrich) |
| pollActiveMs / pollIdleMs | feed cadence; idle after `idleAfterMs` without touch |
| pollNightMs | cadence while the device's solar-dim says night — the fleet's biggest cost lever (see cost model) |
| staleFactor | stale indicator threshold: data age > staleFactor × current interval |
| upstreamState | `ok` \| `degraded` \| `down` (circuit-breaker rollup, informational) |

Baked tiers: default/`c3-128` poll 5/15/60 s (C3 enriches `watchlist`-only);
`s3-146`/`s3-21` poll 2/10/45 s — the S3's near-realtime motion is a pure
server-side knob.

### `GET /api/v1/blipscope/airports?lat&lon&r`

The airport overlay's long tail beyond the firmware's baked ~260 majors
(include/Airports.h stays as the BYO/offline fallback). Backed by the
**OurAirports** dataset (public domain), pre-tiled into KV as 1° `apt:<lat>:<lon>`
tiles by `npm run ingest:airports` (~48k open large/medium/small airports —
heliports, seaplane bases and closed fields dropped). The handler walks the
tiles the radius circle touches (bounded), distance-filters, sorts
large > medium > small then nearest, and caps at **60 rows** so the reply
parses off the socket on a C3-class heap. Devices fetch once the location is
known, then daily; geography is static so responses edge-cache for 24 h on a
~0.1°-rounded key.

```json
{"v":1,"a":[[44.25,-121.15,"RDM","M"],[44.09,-121.2,"BDN","S"]]}
```

Row order is frozen `[lat, lon, code, kind]` (code = IATA, else FAA local,
else ident, ≤4 chars; kind `L`/`M`/`S`); extra trailing fields are the
evolution path, same rule as blips.

### `GET /api/v1/blipscope/photo/<key>`

Serves one immutable, content-addressed stock photo (`key` =
`photo:<TYPE|hex>-<hash8>`, exactly the value returned in the enrich `p` field).
Baseline JPEG, pre-sized to the device sprite at ingest (EXIF stripped),
`Cache-Control: public, max-age=31536000, immutable` — safe because the key is
content-addressed (a re-upload lands on a new key + pointer flip). Same
`X-Blip-Key` auth + rate limiting as the other `/v1/*` routes; a malformed key
is `400`, an absent one `404` (so the firmware falls back to the silhouette).

### `GET /credits`

**Public, unauthenticated** photo-attribution page (HTML), rendered from the
manifest the ingest script publishes to KV — satisfies CC-BY / CC-BY-SA / OGL
attribution in one place and courtesy-credits the PD shots. Linked from the
device config page; a browser follows the link, so no device key.

### `POST /api/v1/blipscope/leaderboard` + public `GET /blipscope/leaderboard[.json]` / `/blipscope/leaderboard/<id>`

The public spotting leaderboard ([src/leaderboard.ts](src/leaderboard.ts)).
**Opt-in, off by default** on the device. The submit is authed (same
`X-Blip-Key` as the rest); the read pages are public like `/credits`.

- `POST /api/v1/blipscope/leaderboard` — hourly submission: `{id, name, radiusKm, counts:{types,
  airlines, countries, airports}, typeCodes:[...]}`. `id` is a salted MAC hash
  (the raw MAC never leaves the device); `typeCodes` is the ONE list sent (rarity
  scoring needs it) — airline/country/airport *lists* stay counts-only because
  they'd hint at location. Server merges monotonically (counts only grow),
  clamps implausible per-day jumps, claims the display name (collisions get a
  numeric suffix), stamps each new type's first-seen month, tracks streaks, and
  claims "First!" ownership of never-before-seen types. Responds with this
  device's `{rank, points, seasonRank, seasonPoints, total}` for the Stats block.
- `GET /blipscope/leaderboard` — the public board. **Static markup**, authored as
  [`pages/leaderboard.html`](pages/leaderboard.html) and embedded by
  `scripts/embed-pages.mjs` into `src/pages.generated.ts` (CI fails if that is
  stale). It renders nothing server-side; it fetches the JSON below itself, so
  the page can be iterated on without touching scoring and vice versa. Serving it
  touches no KV at all.
- `GET /blipscope/leaderboard.json` — **both scopes in one response**, since the board
  computes lifetime and season ranks in the same pass and making the page's tab
  switch a second round trip bought nothing:
  ```jsonc
  { "v": 1, "scoring": "claims-v2",
    "lifetime": { "rows": [...], "leaders": {...} },
    "season":   { "id": "2026-08", "rows": [...], "leaders": {...} } }
  ```
  Each row is `{rank, name, points, verified, badges, claimed, seen, rarestType,
  rarestPct}` where `points` means *that scope's* points and `claimed`/`seen` are
  the two halves of "47 of 156". (`counts` remains as an alias of `claimed` for
  anything still reading the pre-rework name.) Each leader is `{name, count}`.
  `Cache-Control: public, max-age=60` — but note **`BOARD_STALE_MS` is what
  actually governs freshness** (5 min); lower that, not the header.
  `scoring` is the deploy gate's marker — see the reset script's header.
- `GET /blipscope/leaderboard/<id>` — a device's public profile + badge case. Still
  server-rendered; it is a per-device page with no client-side data source.

**Scoring** (server-side, tunable without a firmware change): unique type ×10×
rarity, airline ×5, country ×25, airport ×2, raw contacts ×0. Rarity multiplier
by fleet-wide type frequency (<5% ×5, <25% ×2, else ×1) — the equalizer so a
dense-airspace device can't just out-volume everyone. Seasons are monthly (score
over entries new this month). Board is aggregated lazily on read with a 5-min KV
cache; a cron-built board + D1 is the scale path.

### Per-device keys (additive; [src/deviceauth.ts](src/deviceauth.ts))

The `/v1/*` auth accepts, in addition to the shared `BLIP_KEYS`, **per-device
keys** — HMAC-SHA256(`DEVICE_KEY_SECRET`, deviceId) presented as `X-Blip-Key`
alongside an `X-Blip-Device` id. This is **fully additive**: the device-key path
only activates when `DEVICE_KEY_SECRET` is set AND a request carries
`X-Blip-Device`, so the live fleet (shared key only) is unaffected, and rollout
is gradual. The server holds one secret and recomputes the expected key per
request — no key database. Keys are minted at manufacture **by the Worker**:
`POST /blipscope/provision`, authenticated with the bench's `PROVISION_TOKEN`, returns a
board's key from its MAC ([docs/provisioning-mint.md](../docs/provisioning-mint.md)).
**`DEVICE_KEY_SECRET` is Worker-only by design.** Nobody holds a copy of the production
value, and `derive-device-key` below is only useful with a secret you set yourself (a local
or test Worker).

```sh
DEVICE_KEY_SECRET=… npm run derive-device-key <deviceId>   # a secret YOU hold (local/test only)
npx wrangler secret put PROVISION_TOKEN --env staging       # the bench's token for the mint route
```

Because minting needs the secret (unextractable from open-source firmware,
unlike the shared build key), a device-authed request is trustworthy enough to
back the leaderboard's **verified** tier. Device-authed requests also get their
own rate-limit bucket (`dev:<id>`) instead of sharing the fleet's. **Staged:**
the server foundation + minting tool ship now; the firmware storing/sending a
per-device key and the leaderboard keying "verified" off it are the follow-ups.

### `GET /healthz`

Public, unauthenticated: `{"ok":true,"upstreams":[{id,enabled,state}]}`.

### Bend site feed: the service-binding entrypoint `BendFeed` (not an HTTP route)

Live aircraft over Bend, Oregon, for valarscopes.com. The design and its checks are in [../docs/bend-site-feed.md](../docs/bend-site-feed.md). The code is all in [src/sitefeed/bend.ts](src/sitefeed/bend.ts), behind one switch, `SITE_FEED_BEND = "on"`. A second one, `SITE_FEED_BEND_ASK = "on"`, lets it ask adsb.fi itself while somebody is looking.

**The binding, in the site Worker's config:**
```toml
[[services]]
binding = "BLIPSCOPE_BEND"
service = "blipscope-proxy"
entrypoint = "BendFeed"
```
**The call:** `await env.BLIPSCOPE_BEND.snapshot()`.

**Consumers, each with that same binding:** `valarscopes-site` (valarscopes.com), and since 2026-11-08 `valarscopes-app` (app.valarscopes.com), which reads at most every 10 s in production and every 30 s in previews.
- **The entrypoint keeps no list of consumers and limits none.** Each call reads the 10 s colo cache, and on a miss the snapshot's Durable Object, so a second consumer adds at most about one Durable Object read per 10 s per colo. It adds no device load, and with `SITE_FEED_BEND_ASK` on, all consumers together still cause at most one upstream request per 10 s.
- **Whether adsb.fi's operator's permission for valarscopes.com covers app.valarscopes.com is not recorded here.** It is Daniel's to confirm.

- **It isn't a route.** No public request can reach it, and it takes no device credentials.
- **Its data** is a snapshot cut from fetches devices already made, kept only when a device's fetched area covers a fixed 30 mi circle around downtown (44.06, -121.31).
- **With `SITE_FEED_BEND_ASK = "on"` it also asks adsb.fi's Data API itself** (the owner, 2026-12-24): only while somebody reads it, at most once per 10 s for everybody together, and not for 60 s after a 4xx. A reader waits 1.5 s at most, then gets the stored picture with its age. `/healthz` never asks. Anything else, or no line, = it never fetches an upstream. The rules and checks: "Our own ask" in the doc above.
- **The snapshot carries nothing of the device:** no tile, no radius bucket, no limit.
- **Writes:** at most once per 10 s (30 s until 2026-11-04), globally (`BendSnapshotDO`, one instance), in `waitUntil`, so they can never slow or fail a device.
- **Reads:** cached 10 s per colo; 2 s while `SITE_FEED_BEND_ASK` is on.

**The response:**
```json
{ "available": true, "v": 2, "centre": {"lat": 44.06, "lon": -121.31}, "radius_km": 48.28,
  "t": 1761080000, "age_s": 23, "stale": false, "source": "adsb.fi", "attribution": "aircraft data: adsb.fi", "attribution_url": "https://adsb.fi",
  "aircraft": [{"hex": "a1b2c3", "cs": "ASA123", "lat": 44.1, "lon": -121.2, "alt_ft": 31000, "gs_kt": 452,
                "track_deg": 271, "vrate_fpm": 0, "category": 3, "seen_s": 2,
                "t": "B738", "desc": "BOEING 737-800", "dbFlags": 0}] }
```
- **`t`, `desc`, `dbFlags` (v2)** are passed through from the upstream exactly as received, under its own names: the type code, the type name, and the readsb bitfield (military 1, interesting 2, PIA 4, LADD 8). A value of the wrong type is `null`, never coerced. Registration and operator are not included. **LADD and PIA aircraft are flagged, not removed:** whether the site shows them is the site's decision.
- **`dbFlagsBad` (v2, additive; the owner, 2026-11-25: "malformed flags: hide")** is present, and only ever `true`, when the upstream record had a `dbFlags` key whose value is not an integer in 0..15 (a string, a negative, a fraction, an explicit `null`, a bit above LADD). Its `dbFlags` is then `null`, as before. **Hide on this field, never on `null`:** readsb leaves `dbFlags` out when it is 0, and that also arrives as `null`, so `null` alone means "no flags". This feed is the last stage that can tell the two apart.
- **When there's nothing to serve,** the answer is `{ "available": false, "reason": "empty" }`, or `"disabled"` when the switch is off.
- **Past 120 s of age,** `stale` is `true` and `aircraft` is `[]`. The cutoff is applied here, not left to the site.
- **Attribution:** show `attribution` with the planes, **linked to `attribution_url`**. adsb.lol's ODbL requires the credit; for adsb.fi it is a condition of the permission below.

**Permission and scope:** adsb.fi's operator is OK with valarscopes.com showing live adsb.fi data **for Bend only** (the owner reported it 2026-10-21).
- Every page that shows the data credits adsb.fi with a link to adsb.fi.
- The feed is **Bend only by construction**: one fixed snapshot, and `snapshot()` takes no place (test B12 refuses one).
- Showing any other location needs adsb.fi's OK first. It is a licensing change before it is a code change.

**Counts** go to Analytics Engine, on index `sitefeed`: `written`, `skipped_not_covered`, `refused_30s`, `refused_older` and `write_error`. They are counts only, with no location. `refused_30s` keeps its original name; it counts refusals by the current 10 s rule. `refused_older` counts a snapshot refused because its upstream data is older than the stored one's (keep the newest, 2026-11-05). `dbflags_bad` is one point per STORED write, including 0: `doubles [bad, n]`, the marked aircraft and all aircraft in that snapshot. With the feed's own ask on, one more point per try: `ask_ok`, `ask_http_<status>`, `ask_shape`, `ask_timeout` or `ask_error`.

**The reader of that count** is `/healthz`'s flat `sitefeed` block (`available`, `stale`, `age_s`, `n`, `dbFlagsBad`, or `available: false` with a `reason`; with the feed's own ask on also `ask` and `ask_s`, how the last try ended and how long ago). It is printed as one line by `smoke-prod.sh` (`scripts/sitefeed-line.sh`, information only) and by `scripts/reconcile-fleet.py`, which are where a person already looks.

**Removing it** (one small PR, once the website moves to the worldwide feed):
1. Set `SITE_FEED_BEND` to anything but `"on"`. That stops every read, write and request of its own without a code deploy.
2. Delete `src/sitefeed/bend.ts`, `test/sitefeed-bend.test.ts` and `test/sitefeed-ask.test.ts`; `scripts/sitefeed-line.sh`, its `.selftest.sh`, its workers.yml step and its smoke-prod.sh call; `sitefeed_lines`/`report_sitefeed` in `../scripts/reconcile-fleet.py` and their P-MF7 rows in its selftest; and the screen's P-MF3/P-MF4 (`test/screen-enrich.test.ts`), which take their input from this feed.
3. Delete the hook in `src/blips.ts`: the `import` (`bendWriter`, `OnFetched`); the `onFetched` parameter of `buildFresh` and its one call, and of `revalidate`, which passes it on to `buildFresh`; and `siteFeed`, made once in the handler and passed in three places (two `buildFresh` calls and one `revalidate`).
4. Delete the `export { BendFeed, BendSnapshotDO }` line in `src/index.ts`, its `sitefeedHealth` import and `/healthz`'s `sitefeed` field, and the three `Env` fields in `src/types.ts`.
5. Delete the three `BEND_SNAPSHOT` bindings and the `SITE_FEED_BEND` and `SITE_FEED_BEND_ASK` vars in `wrangler.toml`.
6. **Keep** the `v1-bend-snapshot` migration, because migrations are append-only, and **add** one after it: `tag = "v2-bend-snapshot-removed"`, `deleted_classes = ["BendSnapshotDO"]`. A Durable Object class is removed by a migration, never by deleting lines.
7. Delete this section, and remove every consumer's `[[services]]` binding: `valarscopes-site`'s and `valarscopes-app`'s.

## Schema evolution rule

**v1 is frozen.** Additive changes append fields to the end of the `a` arrays
or add new JSON keys; firmware ignores unknown trailing fields and unknown
keys. Anything breaking — reordering, retyping, re-uniting, sentinel changes —
bumps `v`, and firmware asserts `v` on parse. The cache key includes the schema
version, so a `v` bump can never serve mixed payloads.

## Caching design

- **/v1/blips — edge Cache API**, keyed on quantized tile + radius bucket +
  limit + schema version. Fresh TTL 3 s (`BLIPS_FRESH_TTL_MS`), then
  stale-while-revalidate: stale entries serve immediately (original `t`) while
  one background revalidation per key per isolate refreshes the tile, up to a
  10-minute storage ceiling during upstream outages. Notes: the edge cache is
  **per-colo** (each PoP warms its own copy); caching dedupes upstream load for
  co-located devices but **does not reduce our own billed Worker requests**;
  concurrent first-misses on a cold tile in one colo can briefly race the
  upstream (accepted at our tile occupancy — a Durable Object would serialize
  it if that ever matters).
- **/v1/enrich — KV.** `ac:{hex}` 30 days (24 h for unknown-aircraft negatives),
  `rt:{CALLSIGN}` 24 h (negatives too, so an unknown/implausible callsign isn't
  re-queried all day). `tn:{TYPE}` friendly-name overrides, no TTL.
- **/v1/config — KV** `cfg:fleet`, read per request (KV is edge-cached; config
  traffic is 2/device/day).

## Auth & rate limiting

- `X-Blip-Key` checked against the `BLIP_KEYS` secret — comma-separated so a
  rotation can accept old+new keys simultaneously: add the new key, roll
  firmware, remove the old key. v1 ships one shared per-build key (per-device
  keys are explicitly out of scope for now).
- Workers Rate Limiting bindings (per-colo token buckets, 60 s period):
  `RL_IP` 120/min per client IP (covers ~3 fastest-tier devices behind one NAT,
  checked **before** auth so key-guessing is throttled too) and `RL_KEY`
  6000/min per key as a fleet-wide abuse ceiling. Both return
  `429` + `Retry-After: 10`.

## Fleet config operations

Retune the fleet with one KV write — no deploy, devices pick it up within 24 h:

```sh
# current staging namespace id is in wrangler.toml
npx wrangler kv key put --binding ENRICH_KV --env staging --remote cfg:fleet \
  '{"rev":2,"minFw":"0.0.0","defaults":{"pollActiveMs":6000},"models":{"s3-146":{"pollActiveMs":2500}}}'
```

Precedence (low → high): baked base < baked model tier < KV `defaults` < KV
`models[<slug>]` < KV `devices[<id>]`. The device layer is keyed by the
VERIFIED, lowercased device id from the auth gate, never the raw header. It
exists for one entry, the Bend feeder's day interval at night (2026-11-05; see
docs/bend-site-feed.md). A device id is never written into this repo: the
entry is written to production KV from the token file through `--path`, so it
appears on no command line. Add a friendly type name the same way:
`... put tn:A21N "Airbus A321neo"`.

### Fewer aircraft for a few boards: `cfg:short-list` (until 31 January 2027)

On firmware 20 a few 1.28" boards run short of fast memory, and every aircraft a
board is sent costs it about 1,262 bytes. `src/shortlist.ts` sends the boards on
this list at most the given number of aircraft, the nearest ones:

```json
{ "until": 1801439999, "boards": { "<label>": 25 } }
```

- `<label>` is the first 8 hex of SHA-256 over the device id (`src/devlabel.ts`),
  **never the id**. 1 to 10 boards, 10 to 39 aircraft, `until` in Unix seconds.
- It applies to model `s3-128` on firmware `20` only. A board that leaves firmware
  20 is free again by itself, and the whole list ends at `until`.
- A value that is not exactly this shape is ignored whole, and so is a read that
  fails: nobody is cut by a mistake. The log says which, when it changes:
  `{"evt":"shortlist","state":"none|on|ended|refused|unreadable","boards":<count>}`.
- A change takes about 2 minutes (KV's edge cache and 60 s in the Worker).
- **The way back is deleting the key.** No deploy is needed.
- Remove the file, its call in `blips.ts`, its test and this section after
  31 January 2027. The aircraft count on the rows stays.

## Deploy

Prereqs: Node 20+, a Cloudflare account with Workers Paid (rate limiting +
Analytics Engine), `npx wrangler login`.

```sh
cd proxy
npm install
npm test                 # vitest + workers pool (miniflare)
npm run typecheck

# one-time per environment:
npx wrangler kv namespace create ENRICH_KV --env staging
#   -> paste the id into wrangler.toml under [[env.staging.kv_namespaces]]
npx wrangler secret put BLIP_KEYS --env staging          # the device build key(s)
npx wrangler secret put ADSB_LOL_API_KEY --env staging   # optional, when issued

npm run deploy:staging
```

Staging serves at `https://scopes-staging.valarsystems.com` (custom domain; the
zone must be on the same Cloudflare account).

### The working tree is what ships

`wrangler deploy` bundles the **working tree**, not a commit and not a branch
tip. Two consequences, and the second cost us nothing only because it was caught
by hand one command before a production deploy:

1. **Uncommitted changes ship.** Guarded since 2026-08-07 — `deploy.sh` refuses a
   dirty `proxy/`, because an untracked `.ts` under `src/` is every bit as
   importable as a tracked one.
2. **A branch BEHIND main silently REVERTS whatever main has.** Nothing in the
   output says so: the upload succeeds, `/healthz` reports a real commit, and
   production quietly loses features merged days ago.

On 2026-08-26 the route-mirror branch was three commits behind and a deploy from
it would have reverted the printed-card 302 (#258), the splash change (#251) and
the nautical-miles unit refactor (#259) — all three already live, all three
invisible in the deploy log.

> **"Which branch am I on" is a production question here, not bookkeeping.**

So it is a check in the tool rather than a rule in this file: `deploy.sh` now
refuses when the tree is behind `origin/main` **in `proxy/`**, and prints the
commits it would revert. Commits that touch only firmware are noted and not
blocked — a guard that fires on unrelated work teaches people to bypass it, which
costs more than it saves. Escape hatch is `ALLOW_BEHIND=1`, loud like the others.

Rehearsed in both directions before being trusted: it refuses from a tree behind
in `proxy/`, naming the commit, and stays quiet from a tree behind only in
firmware. The first rehearsal attempt used a commit whose only gap was
firmware-only, so the guard correctly did NOT fire — a reminder that a rehearsal
has to exercise the branch you are claiming works.

### Going to production

The `[env.production]` block already exists in `wrangler.toml` (mirrors staging,
with failover feeds off pending licensing + `head_sampling_rate = 0.05`). Three
account-specific steps remain, then deploy + seed the data:

```sh
cd proxy

# 1. Create the production KV namespace, then paste the printed id into
#    wrangler.toml under [[env.production.kv_namespaces]] (replace REPLACE_ME).
npx wrangler kv namespace create ENRICH_KV --env production

# 2. Secrets.
npx wrangler secret put BLIP_KEYS --env production          # device build key(s)
npx wrangler secret put DEVICE_KEY_SECRET --env production   # if using per-device keys
npx wrangler secret put ADSB_LOL_API_KEY --env production    # once issued (launch to-do)

# 3. Add scopes.valarsystems.com as a custom domain (the route is already in
#    wrangler.toml; the zone must be on this account). Then deploy:
npm run deploy:production

# 4. Seed the KV-backed datasets into the fresh production namespace:
npm run ingest -- --env production            # stock photos: BOOTSTRAP ONLY -- after this,
                                              # production photos change only through CI
                                              # (see "Publishing photos" below)
npm run ingest:mildb -- --env production      # ~17k military airframes
npm run ingest:airports -- --env production   # ~9.4k airport tiles

# 5. Set the repo secret CLOUDFLARE_API_TOKEN so the weekly refresh can write KV.
#    (.github/workflows/refresh-data.yml already refreshes BOTH envs -- see
#    "Weekly data refresh" below; no default to flip any more.)
```

### Revert to adsb.lol-only

The failover feeds are enabled pending commercial permission from their
operators. To pull them at any moment, set **both** of these in
`[env.production.vars]` in `wrangler.toml` and redeploy. It is two vars, not one
line -- do not miss the second:

```toml
UPSTREAM_ADSB_FI_ENABLED        = "false"
UPSTREAM_AIRPLANES_LIVE_ENABLED = "false"
```

```sh
npm run deploy:production
```

Leave `ROUTE_ADSBDB_ENABLED` and `TYPE_ADSBDB_ENABLED` alone -- adsbdb never supplied
aircraft positions, so neither is part of this revert. Both are "false" everywhere: the
route data was replaced by the CC0 mirror, and the type data is PlaneBase-derived,
personal use only, ruled out by the owner (docs/adsbdb-off-by-default.md).

Expect the feed to go empty during adsb.lol's shared-egress 429 windows once the
failovers are off; that is the trade being made, and it is why they were enabled
for the bench soak in the first place.

### Route mirror (`rt:` keys) — and why loading it is a four-step procedure

The callsign→route table is **ours**, mirrored from
[vradarserver/standing-data](https://github.com/vradarserver/standing-data)
(CC0 1.0 Universal — verified by reading `LICENSE`, which names *"a database"*
and *"including without limitation commercial purposes"*). 619,103 routes across
1,575 airline shards, keyed `rt:<CALLSIGN>` → `{"o":"...","d":"..."}`. This is
what replaced adsbdb; see `docs/follow-mode-design.md` §10.

**The procedure is not negotiable, and it is four steps, not one:**

```sh
npm run ingest:routes -- --env production            # 1. write
npm run verify:routes -- --env production            # 2. enumerate + diff, PER SHARD
npm run ingest:routes -- --env production --force-shard <name>   # 3. repair what step 2 named
npm run verify:routes -- --env production            # 4. prove the repair
```

**A load is not finished when the writer exits zero. It is finished when the
verifier says 1575/1575 shards and 619,103/619,103 keys.** Those are different
events, and the reason they are different has a name.

#### The IGO7J story

The 2026-08-25 staging load wrote 619,103 keys in 62 chunks. Every chunk printed
`Success!`. The writer exited 0. `written=619103`. The 12-key sample read back
byte-identical. Five canary callsigns resolved through the live path. By every
check the ingest had, it was clean.

It was missing `rt:IGO7J` — IndiGo, Cochin→Chennai. One key in 619,103.

The forensics are the reason this section exists:

- It sat **mid-chunk**, at write offset 302,495 — chunk 30, position 2,495.
- The one chunk that failed (a Cloudflare **524** on its own KV API) and was
  retried was chunk **45**, at offset 450,000. **A different chunk.** So this was
  not a retry artifact: a bulk put that reported success silently dropped one of
  its ten thousand keys.
- `written` counted it, because that counter increments on a zero exit status —
  it measures what the CLI accepted, never what exists.
- The stride sample had a **1-in-51,592** chance of selecting it.

And the half that would have shipped: **the diff keys off the source hash**, so
the IGO shard read unchanged forever. Every subsequent run would write zero keys
and the hole would never heal. That is why `--force-shard` exists, and why it
refuses when its pattern matches nothing — a repair that repairs nothing while
reporting success is the same failure wearing a different hat.

Two design notes that follow from this and should not be quietly optimised away:

- **`verify:routes` enumerates the entire namespace. No sampling, either side.**
  Globally that one key is 99.9998% present, which is a number comfortable
  enough to wave through. The per-shard report is what made it legible: one
  airline at 7881/7882 against 1,574 shards at 100%.
- **The verifier refuses to judge** if the listing returns under half the
  expected keys. "Everything is missing" is the most likely shape of a *broken
  enumeration* — wrong binding, wrong env, expired token — and it presents as a
  fleet-wide catastrophe rather than as a broken tool. Same anchor control as the
  square-photo probe in `scripts/verify-release.sh`.

Chunk size stays at 10,000 (the API maximum) on the evidence of **1 retry in 62
chunks** on staging and **2 in 62** on production. If that ratio worsens, the
retry counter in the ingest output is the number to argue from.

#### A control must travel the whole pipeline, not just the interesting part

Second story, same file, because it is a different failure and the general form
is worth more than either instance.

Measuring how many routes change at cutover meant querying adsbdb for 467 live
callsigns. Knowing that a probe reporting absence must first prove it can observe
presence, the run was preceded by a control: query `BAW117`, confirm `LHR-JFK`;
query `ZZQQ999`, confirm a stated `"unknown callsign"`. Both passed. Presence and
absence were both demonstrably observable.

**All 467 real queries then returned empty**, and the control had no way to say
so. The callsign list was written by Python on Windows, so it was **CRLF**; every
URL ended in a literal carriage return and curl rejected it before sending. The
control passed because the callsigns in it were *typed as literals* — it
exercised the query path and never touched the input path, which is where the
defect was.

> The general form: **feed the control the actual first line of the actual file.**
> A control assembled by hand tests the code you were thinking about, which is
> never where the bug is.

The failure was invisible for a second reason worth naming: the script used
`curl -s` with no stderr capture, so `curl: (3) URL rejected: Malformed input to
a URL function` was discarded 467 times. That is the standing "never filter the
output of a command you are testing for failure" rule, broken in the one script
whose entire job was detecting a difference. Run it bare, keep stderr in its own
file, add filters only after you have seen both shapes.

### Weekly data refresh

`.github/workflows/refresh-data.yml` runs Mondays 06:17 UTC and refreshes the
military side table + airport tiles for **both** production and staging, as a
matrix with `fail-fast: false` (a staging hiccup must never skip production).
Staging is deliberately kept current: it is the pre-flight rig, and stale
military/airport data there makes it a misleading place to check a change.

Manual run: Actions -> refresh-data -> Run workflow, choosing `production`
(default), `staging`, or `both`.

Then point the shipping firmware env at `https://scopes.valarsystems.com`
(`CLOUD_FEED_BASE`) and bake its key (`CLOUD_FEED_KEY`, ideally per-device via
`npm run derive-device-key`) so a customer device works with nothing to paste.
**Gate:** the overnight-slowdown gate was retired 2026-07-21 (closed, not
reproduced). The remaining gates before cutting a firmware release are a clean
24 h bench soak and the shipping-feature bench pass — see ROADMAP
"Release readiness".

### Bench burn-in against production

The `*-prodburn` envs this section used to name were collapsed on 2026-08-08
(`668818e`): the release env **is** the production image now, so a bench board
burns in against the real backend by flashing it directly:

```sh
pio run -e blipscope-s3-128 -t upload
```

No key is baked (repo key policy): provision the board
(`scripts/provision-device.py` / `provision-batch.py`) or paste a key into the
config page once after flashing. Never add a local `-DCLOUD_FEED_KEY` flag to a
build that will be flashed to more than your own bench board -- customer boards
are flashed from the CI-published factory image, which never carries one.

### Smoke test

`scripts/smoke-prod.sh` runs the full checklist — `/healthz`, `/v1/blips` over
Bend, `/v1/enrich` on a live hex pulled from that response, `/v1/config` for
every `variant::SLUG`, and `/v1/photo` via the enrich pointer — printing
PASS/FAIL per check plus raw bodies. It reads the key from **your** environment
and never prints it:

```sh
export BLIP_KEY='<your key>'          # never committed, never echoed
./scripts/smoke-prod.sh                                  # production
BASE=https://scopes-staging.valarsystems.com ./scripts/smoke-prod.sh
```

## Observability

- **Logs:** one JSON line per request:
  `{"evt":"req","ep":"/v1/blips","status":200,"ms":4,"model":"s3-146","colo":"ZRH","cache":"HIT","upstream":"adsb_lol","upstreamMs":0}`
  plus `evt:upstream` lines per upstream attempt and `evt:error` on 500s.
  Both staging and production currently keep **100%** (`head_sampling_rate = 1`).

  **Request log sampling — revisit around a few hundred devices.** Production ran
  at 1-in-20 (`0.05`) until the pilot. That was the wrong trade for a ~55-board
  fleet: at ~250k req/day an individual customer's requests were statistically
  invisible, so the logs could not answer "what happened on *this* device?" --
  the main reason to have them. Full sampling may tip into billed log volume,
  which is a rounding error against that. Once the fleet is in the hundreds the
  volume, not the debugging value, starts to dominate: drop back toward 1–5%
  (~200 B × requests) and lean on Analytics Engine for aggregates instead.
### Finding enrichment gaps (what to add to the library next)

Every enrich that can't fully resolve emits one `enrich_gap` point — the **root**
gap only, so one unknown airframe is counted once rather than three times:

| gap | meaning | fix |
| --- | --- | --- |
| `type` | no ICAO type resolved at all | per-hex fix (mil side table / hex photo override), or it's simply in no upstream DB |
| `name` | type resolved, no friendly name | add to `TYPE_NAMES`, or a `tn:<CODE>` KV key (no deploy needed) |
| `photo` | type + name resolved, no stock photo | run suggest → harvest → ingest for that code |

This is the point: the backlog stops being guesswork and becomes a list ranked by
what the fleet actually looks at. Rank the photo gaps with:

```sh
export BLIPSCOPE_TOKEN_FILE=~/.config/blipscope/tokens  # once per shell
npm run photo-gaps                                     # 7 days, production
npm run photo-gaps -- --days 30 --gap name --limit 60  # cheapest wins instead
```

The Analytics Engine query uses the file's `analytics-read` line (Account
Analytics: Read); the manifest read goes through your `wrangler login` (Workers KV
Read). Format and rules: `scripts/token-file.ts`. Never `CLOUDFLARE_API_TOKEN` —
see CLAUDE.md.

The token needs **Account Analytics Read** and **Workers KV Read**.

> ### ⚠ Do not rank straight off the SQL — it is wrong in a way that looks right
>
> `recordEnrichGap` fires **at request time**, so this dataset is a log of *past
> states*. A type with no photo on Tuesday is still in it on Friday with a photo
> published in between, and nothing in the row says which.
>
> Measured 2026-08-14, the day the square variants were published: **34% of the raw
> list by lookups was already fixed**, and the raw ranking put **C152 first** — a
> type that had had a photograph the whole time. Sourcing off it starts by
> acquiring a photo we already own.
>
> `npm run photo-gaps` exists because that re-validation cannot be a footnote next
> to the query: it re-checks every candidate against the **published manifest** and
> `TYPE_PHOTO_ALIAS`, drops the ones already covered, and **refuses to print a
> ranking at all** if it cannot read the manifest — an unvalidated list is
> indistinguishable from a valid one, which is exactly how it gets acted on.
>
> It also prints **where to stop**: `N types cover 50% of the remaining gap, M cover
> 90%`. A bare ranked list implies the whole list is work. On 2026-08-14 the entire
> remaining gap was 2.7% of sightings — see
> [docs/photo-coverage-2026-08-14.md](../docs/photo-coverage-2026-08-14.md).

The underlying query, for reference or for a one-off against a different dimension
— note there is deliberately **no `LIMIT`** in the script, because a cumulative
percentage computed against a truncated denominator reads as a far steeper curve
than the real one:

```sql
SELECT blob3 AS type, SUM(_sample_interval) AS lookups
FROM blipscope_proxy
WHERE blob1 = 'enrich_gap' AND blob2 = 'photo'
  AND timestamp > NOW() - INTERVAL '7' DAY
GROUP BY type ORDER BY lookups DESC
```

Swap `blob2` for `'name'` or `'type'` and read `blob4` for the hex. Grepping
Workers Logs for `"evt":"enrich_gap"` works for a live spot-check on one device.

- **Analytics Engine** (`blipscope_proxy[_staging]`): blobs `[route, cache,
  upstream, model, dev, fw]`, doubles `[status, ms, upstreamMs, weight]`, index
  `route`. A radar answer's row (`/v1/blips`, status 200) also says **how many
  aircraft it held**, from December 2026: `blob7 = 'n'` and `double5` = the
  number, without Santa. Always filter on `blob7 = 'n'`: a missing double reads
  as 0, and a refused answer is not an empty sky. The log line does not carry it.
  Successful HIT/STALE points are sampled 1:10 with `weight = 10`
  (bill control); everything else is 1:1 with `weight = 1` — **always
  `SUM(double4)`, never `COUNT(*)`**. A failed request (5xx) also writes an
  `err5xx` point: blobs `["err5xx", route, upstream, colo]`, double `[status]`,
  index `err5xx`, with no device id, firmware or key (docs/colo-on-errors.md).
  Example, cache hit rate over 24 h:

```sql
SELECT blob2 AS cache, SUM(double4) AS requests
FROM blipscope_proxy WHERE timestamp > NOW() - INTERVAL '24' HOUR AND blob1 = '/v1/blips'
GROUP BY cache
```

#### `route` (blob1/index1) is templated, and `dev`/`fw` (blob5/blob6) are new

Two changes landed with the [fleet dashboard](../dashboard/README.md):

- **`blob1`/`index1` is a bounded ROUTE, not the raw path.** `/v1/enrich/<hex>`
  and `/v1/photo/<key>` collapse to `/v1/enrich` and `/v1/photo`; anything
  unrecognised becomes `/other`. Previously index1 was effectively unbounded —
  one value per airframe, plus one per URL any scanner probed — which degrades
  the aggregates Analytics Engine exists to accelerate and made `GROUP BY
  endpoint` meaningless for those two routes. Filtering on a fixed route
  (`blob1 = '/v1/blips'`) behaves exactly as before. The raw path is untouched
  in the request **log** line, which is where per-request debugging happens.
- **`blob5 = dev`, `blob6 = fw`**, populated *only* on the device-key path.
  `X-Blip-Device` is device-supplied on an unauthenticated edge, so recording it
  before the key check would let anyone write arbitrary ids into the dataset;
  shared-key requests aggregate as unattributed rather than being guessed at.

Both are **appends**. Points are queried by blob position and retained three
months, so inserting rather than appending would silently rewrite the meaning of
everything already stored. A query spanning the deploy sees both shapes.

Per-device usage over 24 h:

```sql
SELECT blob5 AS dev, argMax(blob4, timestamp) AS model,
       SUM(double4) AS requests,
       SUM(IF(blob1 = '/v1/photo', double4, 0)) AS cards_opened
FROM blipscope_proxy
WHERE timestamp > NOW() - INTERVAL '24' HOUR AND blob5 != ''
GROUP BY dev ORDER BY requests DESC
```

`cards_opened` is the one unambiguous *interaction* signal on the wire: the
firmware fetches a photo exactly once per aircraft when a detail card is opened,
which only happens on a tap. `requests` measures uptime — a device polls on a
timer whether or not anyone is in the room.

**Do not add behavioural telemetry to close that gap.** Which screen a customer
uses, how often they tap, and how long they watch are all deliberately *not*
collected — a settled product position as of 2026-08-02, published in the main
[README's Privacy & telemetry section](../README.md#privacy--telemetry) and
reasoned through in
[dashboard/README.md](../dashboard/README.md#screen-usage-telemetry-is-a-non-goal-not-a-backlog-item).
`cards_opened` is not an exception: it is a photo fetch the device must make to
draw the card, not a counter we attached.

### OTA memory telemetry (`X-Blip-OTA-Mem`)

A device attaches this header to the **first check-in after a firmware-update
attempt**, once, then forgets it (firmware: `OtaUpdater.h` `TakeOtaMemReport`,
persisted in NVS because a successful update reboots before anything else could
report it). Value:

```
X-Blip-OTA-Mem: <fwFrom>,<fwTo>,<preLargest>,<postLargest>,<result>
X-Blip-OTA-Mem: 4,5,46068,71668,ok
```

`result` is `ok`, `fail-<httpUpdateErr>`, or `incomplete` — the last meaning the
device rebooted mid-update (watchdog/power loss) and left only the pre-armed
record behind, which is the sole trace that case produces.

**Why it exists:** an OTA is easy to prove at a freshly-booted heap; devices
update from a *fragmented* one, and no bench can honestly reproduce weeks of
fragmentation. `preLargest` is the number the bench gate could never obtain — the
contiguous block actually available when a real update ran. Compare it against
the ~24–28 KB a TLS handshake needs.

**Handling** (`metrics.ts` `recordOtaMem`): validated to a fixed shape (device
input — malformed values are dropped silently), recorded past auth + rate
limiting only, and written as an Analytics Engine point with its **own index**
(`ota`) so it queries separately from per-request points. It is deliberately
**not** written to the request logs: log volume is real money at fleet scale
(see the cost model), and this adds zero requests, zero endpoints, zero log
bytes. Blobs `[("ota"), result, model]`, doubles `[fwFrom, fwTo, preLargest,
postLargest]`.

```sql
-- Did updates complete, and at what contiguous heap?
SELECT blob2 AS result, COUNT(*) AS n,
       MIN(double3) AS min_pre_largest, AVG(double3) AS avg_pre_largest
FROM blipscope_proxy WHERE index1 = 'ota' AND timestamp > NOW() - INTERVAL '30' DAY
GROUP BY result
```

Privacy stance (the user-facing wording lives in the root [README](../README.md#privacy--telemetry)):
operational telemetry only — heap numbers, firmware versions, a result code. No
identifiers beyond the headers a device must already send to be served
(`X-Blip-Key`, `X-Blip-Model`), and it rides a request cloud mode requires
anyway.

**Qualified 2026-07-21 — this used to say local-receiver users "never reach this
Worker".** That is no longer unconditionally true. A local-receiver device now
has an *Aircraft details* setting (config key `local-details`) that defaults to
routing detail-card lookups through this Worker, because the alternative
(api.adsbdb.com plus a second host for thumbnails) gave the users running their
own receiver the weakest cards and the heaviest network path. What that sends,
exactly — verified against `RequestCloudEnrich` and `CloudFeed::Headers`:

| sent | not sent |
| --- | --- |
| tapped aircraft's ICAO hex (in the path) | the receiver's address or hostname |
| its callsign, and **its** lat/lon (`cs`, `lat`, `lon`) | the device's configured location |
| `X-Blip-Key`, `X-Blip-Model`, `X-Blip-FW` | anything about other tracked aircraft |
| | **`X-Blip-OTA-Mem` — never on this path** |

The OTA memory report rides only the cloud *feed* and *config* fetches
(`Headers(key, otaMem)`); `fetchCloudEnrich` calls `Headers(key)`, so the
`otaMem` default of `""` applies and the header is simply absent. The photo leg
is leaner still — `fetchPhoto` sends `X-Blip-Key` alone. A local-receiver device
makes neither of the two fetches that carry it, so **heap telemetry never rides a
detail tap.** Both call sites are commented to keep it that way.

Two honest caveats, because "no device position is sent" is true but incomplete:

- **A tapped aircraft is by definition near the receiver.** Its position is not
  the user's position, but across several taps the centroid approximates it.
  Anyone reasoning about this mode's privacy should treat it as coarse location,
  not as no location.
- **The device's IP reaches the Worker**, as with any HTTP request. It is used
  for per-IP rate limiting and appears in request logs (currently sampled at
  100% for the pilot).

**The architectural opt-out still exists, and is now explicit rather than
implied:** *Aircraft details → Off* contacts nothing at all (no background
enrichment, no tap lookup, no photo), and *adsbdb direct* keeps the old
third-party behaviour. Neither reaches this Worker.

**There is no default.** The option renders unselected and the config page
requires a pick before a local-receiver setup saves; firmware treats unset — or
any value it does not recognise — as *Off*. So a device never starts contacting
anything because of an upgrade, a downgrade, or a config it could not parse, and
the setting means the same thing on every device forever.

### Fleet config does not reach local-receiver devices

A local device **never fetches `/v1/config`** — deliberately, since the whole
point of that mode is not depending on us for the feed, and a config round trip
would undercut it. Consequences worth knowing before someone files a bug:

- Fleet retuning (poll cadence, `minFw`, the enrich level, anything published via
  the KV fleet config) **does not apply to them.** Their cadence comes from the
  local receiver loop, and their enrichment runs at the baked default
  (`Enrich::Full`, which still respects `metadataNeeded`).
- So a config change that visibly moves cloud devices will appear to do nothing
  on a local one. That is correct behaviour, not a failed rollout.
- The lever that *does* reach them is a firmware release (OTA), same as any other
  baked default.

## Cost model

**Assumptions** (change them and the arithmetic below is linear): a device's day
is 4 h active + 12 h idle + 8 h night; ~20 enrich taps + 2 config fetches/day
(“misc 22”); 30.44 days/month; Workers Paid plan: $5/mo including 10 M
requests and 30 M CPU-ms, then $0.30 per extra M requests and $0.02 per extra
M CPU-ms at ~2 ms/request; Analytics Engine $0.25 per M points past 10 M
(after the 1:10 hit sampling, points ≈ 0.11 × requests); KV $0.50/M reads past
10 M (enrich is ~40 reads/device/day — negligible even at 5 k devices).

**Requests per device per month:**

| Tier | Active | Idle | Night | /day | /month |
|------|--------|------|-------|------|--------|
| default & `c3-128` (5/15/60 s) | 4·3600/5 = 2880 | 12·3600/15 = 2880 | 8·3600/60 = 480 | 6262 | **190 615 (0.19 M)** |
| `s3-146` / `s3-21` (2/10/45 s) | 4·3600/2 = 7200 | 12·3600/10 = 4320 | 8·3600/45 = 640 | 12 182 | **370 820 (0.37 M)** |

(“/day” includes misc 22.) Fleet rows assume a 50/50 model mix ⇒ **0.281 M
req/device/month**.

| Fleet | Req/mo | Requests $ | CPU $ | Analytics $ | KV $ | **Total/mo** |
|-------|--------|-----------|-------|-------------|------|--------------|
| 100 | 28.1 M | (28.1−10)·0.30 = 5.43 | (56.2−30)·0.02 = 0.52 | 0 (3.1 M pts) | 0 | **$10.95 + $5 base ≈ $11** |
| 1 000 | 281 M | (281−10)·0.30 = 81.30 | (562−30)·0.02 = 10.64 | (30.6−10)·0.25 = 5.15 | ~0 | **≈ $102** |
| 5 000 | 1 405 M | (1405−10)·0.30 = 418.50 | (2810−30)·0.02 = 55.60 | (153−10)·0.25 = 35.78 | ~0 | **≈ $516** |

≈ **$0.10 per device per month** at 1 k+ fleet scale.

**The night-cadence knob is real money:** if night hours polled at the idle rate
instead, the blend rises to 0.337 M req/device/mo and the 5 k fleet lands at
≈ $574/mo — `pollNightMs` saves ≈ $95/mo (~17 %) at 5 k, server-side, any time.

**Upstream honesty:** the edge cache dedupes co-located devices, but a lone
device in its own tile drives ~1 upstream fetch per poll (SWR revalidation), so
adsb.lol sees roughly fleet-poll-rate traffic: ~7 req/s average at 100 devices,
~70 req/s at 1 000. Before 1 k devices, coordinate with adsb.lol (feeder key),
enable the other adapters to spread load, raise `BLIPS_FRESH_TTL_MS`, or
self-host a readsb ingest of their open beast feed. Note also that edge caching
does **not** reduce our own billed Worker requests — only upstream load.

**Shared-egress-IP throttling (observed live, launch-relevant):** Cloudflare
Workers egress IPs are shared per-colo across all Workers customers, and the
free ADS-B APIs rate-limit anonymously by IP — so our requests can be 429'd
because of *other tenants'* traffic, in bursts lasting seconds to minutes,
regardless of our own volume. Observed live from colo SEA against **both**
adsb.lol (`/v2/lat`, `/v2/hex`) and adsbdb (`/v0/callsign`) while the same
queries returned 200 from a residential IP. Mitigations in the Worker:
retry ladders (2 attempts on `/v2/lat`, 3 on `/v2/hex` and the adsbdb route
path, linear backoff), SWR serving stale through bursts, the warming responses
above, and KV meaning any enrichment that lands once is fleet-shared for its TTL.

**The real fix is the dedicated-egress relay** ([relay/](../relay/)): adsb.lol is
now polled from our own stable IPs, not Cloudflare's shared pool, so the
*other-tenant* 429 disappears. (The once-hoped adsb.lol API key turned out not to
exist — it is on their roadmap, not available — so it is **not** the fix; the
relay is.) adsbdb enrichment/route calls still egress from Cloudflare directly, so
they keep the retry/SWR mitigations; if adsbdb throttling becomes launch-relevant
it moves behind a relay too. Routes converge through throttle gaps and stay cached
24 h once landed.

## Testing

`npm test` runs vitest inside workerd (`@cloudflare/vitest-pool-workers`) with
mocked upstreams (`fetchMock` + `disableNetConnect`), covering: cache keying
(tile jitter shares an entry; buckets/limits don't), SWR staleness + background
revalidation, cold-tile warming (503 + background cache fill), 429 retry
ladders on both point and hex paths, upstream failover, circuit-breaker opening
after 3 failures, 503-with-Retry-After, wire serialization (field order,
sentinels, filters, category mapping, quantization), enrich join + KV
positive/negative caching + route plausibility + the routeset-empty → adsbdb
fallback + the enrich serve deadline, per-model config resolution + KV
overrides, auth, rate limiting (stubbed bindings — the real binding isn't
emulatable locally), and routing. Rate-limit *thresholds* and custom-domain
routing are validated on staging, not in unit tests.

Operational tunables (env vars, all optional): `UPSTREAM_TIMEOUT_MS` (8000),
`UPSTREAM_RETRY_DELAY_MS` (400), `BLIPS_FRESH_TTL_MS` (3000),
`BLIPS_SERVE_DEADLINE_MS` (3500), `ENRICH_SERVE_DEADLINE_MS` (2500),
`ROUTE_ADSBDB_ENABLED` and `TYPE_ADSBDB_ENABLED` ("false"; OFF unless exactly "true"), `UPSTREAM_ADSB_FI_ENABLED` /
`UPSTREAM_AIRPLANES_LIVE_ENABLED` ("false" pending permission).

## Work queue

Accepted items, spec'd enough to pick up cold.

### Military enrichment deepening (accepted 2026-07-09)

Driver: military contacts (e.g. a US DoD `AE…`-block hex) routinely render a
near-empty detail card — MILITARY tag, hex-as-title, no type/reg/operator.
The enrich path already resolves metadata from the adsb.lol `/v2/hex` live
return (`r`/`t`/`desc`/`ownOp` in `enrich.ts buildMeta`); the gap is that
adsb.lol's airframe DB has no record for many military hexes, so the live
return carries a position and nothing else. No device firmware change in any
phase — the card already renders `r`/`t`/`tn`/`op` whenever they arrive.

1. **Cache-policy fix (P0)** — ✅ **shipped 2026-07-16:** all-empty metas now
   cache at the negative TTL (1 d) regardless of `found`, so an airframe whose
   DB record appears later is blank for a day, not a month (`resolveMeta`).
2. **Military floor (P1)** — ✅ **shipped 2026-07-16:** [src/military.ts](src/military.ts)
   carries the VRS military-allocation table (kept identical to the firmware's
   `SpecialAircraft.cpp` so the proxy and the on-screen MIL tag can't disagree);
   when the hex is in a mil block and `op` resolved empty, `op` is filled with
   the national label ("US military", …). `dbFlags` bit 0 is recorded at build
   time and labels non-block hexes "Military". Applied at serve time so
   pre-floor cached entries heal without waiting out their TTL. Never guesses
   types or registrations.
3. **Static airframe dataset (P2)** — ✅ **shipped 2026-07-16:** a `mil:<hex>`
   KV side table consulted at serve time only when the live record resolved
   with neither reg nor type (one extra KV read on that path alone; never
   overrides live data; heals negatively-cached entries like the floor). It
   fills `r`/`t`/`tn` — the operator stays the floor's job — and runs before
   the photo join, so a resolved type unlocks the generic type shot.
   Refreshed weekly by CI ([.github/workflows/refresh-data.yml](../.github/workflows/refresh-data.yml),
   Mondays 06:17 UTC — gated on a `CLOUDFLARE_API_TOKEN` secret, skipped until set).
   Loader: `npm run ingest:mildb -- --env staging`
   ([scripts/ingest-mildb.ts](scripts/ingest-mildb.ts)) — downloads the
   [Mictronics/aircraft-database](https://github.com/Mictronics/aircraft-database)
   export, selects mil-flagged (`f[0]==='1'`) or VRS-mil-block hexes (via the
   same `militaryOperator` table as the floor) that carry a reg or type
   (~17.3k rows on the 2026-07-12 export), and bulk-loads KV in ≤10k chunks.
   Idempotent; re-run weekly-ish to track upstream. **License review passed
   2026-07-16:** the exports are **ODC-By 1.0** (attribution-only) — credited
   on the device config page next to the adsb.lol ODbL line. Do **not**
   switch the source to the tar1090-db aggregate: it mixes in the ADSBx
   basic-ac-db, whose terms are nowhere stated. Note the KV write budget:
   ~17k writes per run needs the Workers Paid plan (free tier caps at
   1k/day).
4. **Callsign color (P3, optional):** static prefix table (RCH → Air
   Mobility Command, …) filling `op` when a callsign is broadcast and
   nothing else resolved. Military photos (by-hex photo APIs) are a separate
   licensing/attribution decision — explicitly not part of this item.

Tests per phase in the existing vitest suite: empty-meta TTL, mil-block
floor, KV side-table hit, prefix fill.

### Stock photo library for cloud mode (accepted 2026-07-09; pipeline shipped 2026-07-16)

> **Status: wire + serving + firmware shipped; content population is the
> remaining (post-launch) step.** The pipeline below is live and tested:
> `GET /v1/photo/<key>` serving ([src/photos.ts](src/photos.ts)), the enrich
> `p`/`pk` join ([src/enrich.ts](src/enrich.ts)), the per-layer license gate +
> content-addressed keys + credits render ([src/photolicense.ts](src/photolicense.ts)),
> the `GET /credits` page, the `npm run ingest` tool
> ([scripts/ingest-photos.ts](scripts/ingest-photos.ts)), and the firmware delta
> (cloud enrich reads `p` into `photoUrl`, authenticated photo fetch, the
> "representative photo" caption on `pk:"type"`). **Harvest under way:** the
> Commons harvest tool ([scripts/harvest-commons.ts](scripts/harvest-commons.ts),
> `npm run harvest`) turns a pick sheet of Commons file titles into
> license-gated manifest rows + downloaded sources, and the first real batch —
> **Tier-1 military (C17 F16 F15 F35 A10 B52 C30J K35R E6 H60, all PD service
> photos) + the first civil airliners (B738 A320 A321 B77W B789 A20N)** — was
> ingested to staging 2026-07-16 (21 types live on `/credits`). Same-day
> follow-ups driven by live bench reports: **military batch 2** (H64 TEX2 H47
> C130 T38 V22 P8 F18S — ~65% of the mil side-table fleet now photo-covered)
> and the **civil long tail** (the 737/A320neo families, E-Jets, CRJs, DH8D,
> widebodies, and common GA/bizjet/helo types) — **58 types live on
> `/credits`**. The tool now skips already-held files, paces downloads, and
> backs off on Wikimedia 429s. Remaining: further long tail ranked by
> proxy-log traffic (extend `photos/picksheet.json`, re-run harvest +
> ingest), and production ingest at launch.

#### Publishing photos (from 2026-09-23)

**One click in the photo dashboard reaches devices; nothing else writes
production photos.** `npm run dashboard`, pick, then **Publish to devices**.

1. The dashboard commits the changed rows to **main** -- `proxy/photos/**`
   only, fast-forward only, refusing a malformed row, a dropped row, or a row
   someone else changed since it loaded.
2. [`.github/workflows/photos.yml`](../.github/workflows/photos.yml) runs the
   ingest against production: preflight (can the verifier see KV?), changed
   rows only (blob before pointer), then **every** row and key read back, and
   `photo:manifest` written last and only on PASS. The ingest may write
   `photo:*` and `pptr:*` keys only.
3. The verdict lands on the commit as the `photos-publish` check run, and the
   dashboard shows it: "live on devices at <time>", or the failure with the
   rows live / failed / not reached, and a Retry.

Staging mirrors production after each LIVE run; it is no longer a publish
target. The dashboard needs Daniel's fine-grained GitHub token (this repo:
Contents read/write, Actions read) in
`%USERPROFILE%\.config\blipscope\github-token`; it logs only whether the token
is present. Design, failure table and acceptance: the "Photo publish pipeline:
design" doc.

**Superseded runs are not failures.** A run whose commit is no longer main's
newest photo commit writes nothing (it would put production back) and reports
`SUPERSEDED` with a **neutral** check; the newer commit's run publishes main's
whole manifest, including its rows. The dashboard shows it greyed in the history
and keeps the newest run that did something as the headline. (Runs before
2026-09-23 reported this as `STALE` and went red; the dashboard reads those as
SUPERSEDED too.)

**The ref-update retry cap is exactly enough for three concurrent publishers.**
A dashboard publish moves main fast-forward only; a publish that loses the race
re-reads main, re-plans and tries again -- 3 attempts, 1 s then 3 s apart
([`publish-retry.ts`](scripts/publish-retry.ts)). With three people publishing
at the same moment the last one wins on its third attempt; a fourth concurrent
publisher can exhaust the cap and gets "nothing was committed: gave up after 3
attempts" -- nothing is lost, and clicking Publish again succeeds. Raise
`REF_RETRY_ATTEMPTS` if the curation team grows past three. The cap also bounds
a revoked token, which fails the ref update every time.

**Check runs and repo visibility.** The dashboard reads each publish's verdict
from its `photos-publish` check run (and the drift run's from `photo-drift`).
Its token has **no Checks permission** -- the UI does not offer one -- and those
reads work only because **this repo is public** (measured 2026-09-23: HTTP 200).
If the repo goes private, the status panels go blank with a 403/404. The fix is
then to move the verdict onto something `Actions: read` covers (a run artifact),
**not** to widen the token.

**Render drift ([`photo-drift.yml`](../.github/workflows/photo-drift.yml)) --
daily and after every photos run, read-only.** Two numbers, never summed:

- **(a) render vs published manifest** -- `ingest-photos --dry-run --env
  production`: rows whose fresh render differs from what `photo:manifest` says
  is live.
- **(b) published manifest vs live pointers** -- `verify-photos`: rows whose
  pointers, or the blobs they name, disagree with `photo:manifest`.

Reading (a): **0** = clean. **A few** (up to 10) = the rows are listed; usually
photo commits on main not yet live. **All** = the renderer or sharp/libvips
changed, not the photos -- check `package-lock.json` first and do not publish to
"fix" it. **Anything between**, or **FAILED**, is outside the rule: stop and
look. The same rule prints in the job log, the check run and the dashboard. A
half that cannot read KV is **FAILED** (exit 3), never 0 and never "every row
CHANGED". The job holds one credential, `CLOUDFLARE_KV_READ_TOKEN` (a Cloudflare
token with **Workers KV Storage: Read** only); `scripts/check-drift-workflow.mjs`
fails CI if it ever references the write token. Read-only is a property of the
**workflow**, not the scripts: `readToken()` takes `PHOTO_KV_READ_TOKEN` (which
photos.yml sets from its own secret for the publish's verifier), else the
`kv-read` line of the file `BLIPSCOPE_TOKEN_FILE` names (`scripts/token-file.ts`),
so the same scripts run anywhere with whatever token that environment holds.

**Harvest-phase checklist (when content population begins):**

1. **First-article discipline (like hardware).** Seed **3–5 hand-picked photos
   first** — a C-17, a 737, one GA type — and verify the *whole* chain on a
   bench unit before any bulk ingest: enrich carries `p`/`pk`, the photo rides
   the keep-alive connection, the "representative photo" caption renders on
   `pk:"type"`, and the `/credits` page lists the entries. Only then bulk-ingest.
2. **Photo-fetch outcome telemetry (noted, not built).** If photo-fetch failures
   show up at fleet scale, add fetch outcomes to the existing `[ota-mem]`-style
   one-shot header telemetry family (see `X-Blip-OTA-Mem` / `recordOtaMem`).
   Deferred until there's evidence it's needed.

Driver: cloud mode was deliberately photo-less (`AircraftManager.cpp` blanked
`photoUrl` — "no licensed source"; the BYO builds' adsbdb/planespotters
thumbnails can't be re-hosted). A self-hosted, owner-curated stock library is
the licensing-clean photo path for cloud devices — and for military types the
obvious sources (official DoD imagery) are public domain.

- **Sourcing:** per the playbook in
  [blipscope-military-photo-sourcing.md](../blipscope-military-photo-sourcing.md)
  — two layers, one machinery. **Military tiers (hand-curated):** Wikimedia
  Commons FIRST (its API's `extmetadata` carries machine-readable
  license/author/credit, so the harvest script auto-fills manifest rows),
  DVIDS/.mil manually for gaps; every .mil-hosted photo passes the
  **credit-line test** ("U.S. Air Force photo by …" = PD; "Photo courtesy
  of Lockheed Martin/Boeing/…" = contractor copyright even on a .mil page —
  skip). **Layer 2 (civil long tail, auto-harvested):** every type code
  seen in proxy logs ranked by frequency → Wikidata entity via the ICAO
  type-designator property → **P18** canonical image (Commons search ranked
  by Quality/Featured assessments when P18 is absent/bad); human eyes on
  the top ~100 by traffic, sampling below; **re-harvest quarterly** (the
  immutable-key + pointer-flip storage absorbs this natively). Tier lists,
  sprite-fit selection criteria, and the pick-sheet workflow live in the
  playbook. PD covers copyright only: card display is factual use, but
  keep this imagery out of marketing art (implied-endorsement risk).
- **Manifest + license gate (hard requirement, per-layer):** the upload
  script maintains `proxy/photos/manifest.json` — key → source URL, author,
  credit line, license, **layer** (`mil-tier` / `auto`), **autoPicked**
  flag — and **refuses any upload missing required fields**. License rules:
  military tiers accept `PD-USGov` / `CC-BY` / `OGL` / `own` (**no SA** —
  the flagship library stays maximally clean); Layer 2 additionally accepts
  `CC-BY-SA`, whose entries the credits page must render with attribution
  + license link + a changes-noted line ("resized for device display").
  `NC`, `ND`, and anything ambiguous are rejected in both layers.
  `autoPicked` is manifest-only curation state (drives re-harvest and
  spot-check policy); the wire keeps the `pk` semantics — the card's
  "representative photo" label keys off `pk:"type"`, which honestly covers
  hand-picked and auto-picked type shots alike, **and is suppressed on
  `pk:"hex"`**: a per-airframe override IS that aircraft, and the uncaptioned
  photo is the override system's payoff. Attribution: the
  `photo-credits` page is generated from the manifest (Worker-served or on
  valarsystems.com), linked from the device config page — satisfies CC-BY,
  CC-BY-SA, and OGL in one place, courtesy-credits the PD shots. Never
  planespotters / JetPhotos / airliners.net rips, regardless of quality.
- **Ingest:** resize/re-encode to exactly the device sprite dims
  (`PHOTO_W` = 150; read `PHOTO_H` from the firmware when implementing),
  baseline JPEG only (progressive will not decode on-device), **EXIF
  stripped on ingest** — ~8–15 KB each.
- **Storage, immutable:** content-addressed KV keys
  (`photo:<TYPE|hex>-<hash8>`); a small pointer entry per type/hex records
  the current key. Re-upload = new blob + pointer flip; blobs are never
  mutated in place.
- **Serving:** `GET /v1/photo/<key>`, same `X-Blip-Key` auth as the rest,
  `Cache-Control: public, max-age=31536000, immutable` — safe because keys
  are content-addressed.
- **Enrich join:** resolve the pointer (per-hex first, then type) and add
  `p: "/v1/photo/<key>"` **plus a kind flag distinguishing per-hex from
  generic type stock** (e.g. `pk: "hex" | "type"`), so the card can label a
  type-generic image "representative photo" honestly.
- **Firmware delta (small):** cloud enrich path reads `p` into
  `tracked.photoUrl` (absolute = cloud base + `p`) instead of blanking it —
  the existing RequestPhoto/JPEG-decode path does the rest — and the card
  captions the photo "representative photo" when `pk` says type.
- Tests: photo route auth + content-type + immutable cache headers, enrich
  `p`+`pk` join (hex beats type), pointer flip on re-upload, absent-key →
  no `p` field, upload script rejects manifest-incomplete entries AND
  enforces the per-layer license gate (SA rejected in `mil-tier`, accepted
  in `auto` with credits-page obligations; NC/ND/unrecognized rejected in
  both layers).

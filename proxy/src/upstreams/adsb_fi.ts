import type { Env } from "../types";
import { relayHeaders } from "./adsb_lol";
import { USER_AGENT, type UpstreamAircraftFeed } from "./types";

// adsb.fi -- THE CHAIN PRIMARY for positions and hex since 2026-07-31. Enabled in
// staging and production; see "Upstream licensing posture" in README.md and the
// SHIPPING ORDER block in chain.ts.
//
// PERMITTED IN WRITING (ruled 2026-09-28). The 30 July grant email, and the
// 7 August email, cover the relay-and-cache model -- our stated purpose, a paid
// hardware product, "including the caching system" (per the emails) -- within
// the Open Data API rate limit; the adsb.fi sponsorship is paid (invoice 2737).
// Missileer isn't named; Daniel is sending a one-line confirmation. So the
// operative constraint on this source is the 1 req/s per-IP budget below, not a
// licence question. (FEED-SOURCING.md keeps the older record of these emails,
// with its own dates, as history.)
//
// ENDPOINTS: adsb.fi's README (github.com/adsbfi/opendata) deprecates only the v2
// radius query (/v2/lat/lon/dist); V3 is that radius query alone. So positions use
// /v3/lat/lon/dist and hex uses /v2/hex, which is current (ruled 2026-09-28).
//
// THIS COMMENT SAID THE OPPOSITE TWICE, and both times for the same reason, which
// is why the correction is recorded rather than just applied:
//   1. "adsb.fi 403s us" -- not adsb.fi policy at all. It was Cloudflare's shared
//      per-colo egress. Both relay IPs get HTTP 200 unauthenticated.
//   2. "personal, non-commercial use only ... no redistribution right" -- a
//      reading of their PUBLISHED TERMS while a written grant to us specifically
//      already existed in the thread. The published terms are the default; our
//      correspondence is the licence.
// Both readings were of a public page rather than of our own correspondence. If
// this looks wrong again, read the thread before the terms.
//
// Reached through OUR relays under the /fi prefix (the relay rewrites /fi/* ->
// opendata.adsb.fi/api/*), so adsb.fi sees one stable dedicated IP per relay and
// gets request-collapsing. Their README: "Making excessive invalid HTTP requests
// results in a temporary IP address restriction. Requests returning a 400, 401,
// 403, 404, or 429 status code count toward the limit." So (ruled 2026-09-28: "on
// any 4xx/429 from adsb.fi, back off (no retries inside a minute)"):
//   - the relay caches any 400/401/403/404/429 from adsb.fi for 60 s per key and
//     does not serve stale over a 4xx, so the same request can't reach adsb.fi
//     again inside the minute (relay/setup-relay.sh, the /fi locations);
//   - the chain never retries a 4xx from this feed, and skips the feed entirely
//     for ADSBFI_HOLD_MS after one (holdOn4xxMs; HOLD in chain.ts).
export const ADSBFI_HOLD_MS = 60_000;

// Base URLs are per-env vars, mirroring adsb_lol.ts. Unset -> the primary falls
// back to opendata.adsb.fi DIRECT (dev/test only) and the secondary is disabled.
// Except in an env that names a Data API: that never falls to the open API direct
// (see enabled in makeFeed).
const DIRECT = "https://opendata.adsb.fi/api";
const relayA = (env: Env): string => env.UPSTREAM_ADSB_FI_BASE || "";
const relayB = (env: Env): string => env.UPSTREAM_ADSB_FI_BASE_B || "";
const baseA = (env: Env): string => relayA(env) || DIRECT;
const baseB = relayB;

// ---- THE PAID DATA API (the owner, 2026-12-17) -----------------------------------
// adsb.fi enabled our two lookups (near-a-point and hex) on its paid Data API, under
// the owner's existing key, with no strict rate limit. DATA MODE is on only when BOTH
// halves are present on the Worker: the per-env var UPSTREAM_ADSB_FI_DATA_BASE (the
// address lives in per-env settings, never as a default here) and the secret
// ADSBFI_API_KEY. Either one missing -> relay mode, byte-identical to before
// (test/adsbfi-data.test.ts holds both directions) -- where a relay base is set.
// The address set with no key and no relay base -> adsb_fi is OFF (enabled below).
//
// In data mode:
//   - adsb_fi goes STRAIGHT from the Worker to the Data API, not through the relays,
//     so the key never passes a relay box, and our relay key (X-Relay-Key) is never
//     sent to adsb.fi. The relays existed for the OPEN API's per-address limit.
//   - the key travels in one header, `Authorization: Key <key>`, the same form the
//     snapshot fetch uses (snapshot/core.ts). It is never logged: the chain's log
//     lines carry the feed id and "HTTP <status>", never a URL or a header.
//   - adsb_fi_b is OFF. relay-b only spread the open API's per-IP limit; left on,
//     partitioning would keep about half the tiles on the open API and its 429s.
//   - the 4xx hold is unchanged (ADSBFI_HOLD_MS). A wrong key answers 401, the hold
//     takes the feed out for a minute and the chain falls to adsb.lol through the
//     relays, so a device keeps a picture while the key is put right.
//   - positions use the Data API's /v2 near-a-point path (the address adsb.fi gave
//     us), and that is RIGHT for this API. adsb.fi's operator (2026-12-17): on the paid
//     Data API, /v2 near-a-point answers the same format as /v3 on the open API,
//     `{ac, now: <ms>}`; it is the OPEN API's /v2 that was the odd one, answering the
//     old aircraft.json layout. So the "/v3, NOT /v2" pin at pointUrl below is the
//     OPEN API's rule only: do not "fix" the data-mode route to /v3. The test server's
//     real-answer check is the proof: an empty sky beside production's count is the tell.
const dataBase = (env: Env): string => env.UPSTREAM_ADSB_FI_DATA_BASE || "";
export function adsbFiDataMode(env: Env): boolean {
  return dataBase(env).length > 0 && (env.ADSBFI_API_KEY ?? "").length > 0;
}

// One adapter shape, two instances (relay-a / relay-b) differing only by base URL
// and id -- same pattern as adsb_lol.ts, so each gets its own circuit breaker.
// BOTH gate on UPSTREAM_ADSB_FI_ENABLED: a source is a source regardless of which
// relay carries it, so there is exactly one switch for the whole thing. It stays
// default-OFF (dev/test fall back to the direct URL) -- not because of any licence
// doubt, but because an upstream that reaches a third party should never turn
// itself on from an unset variable.
function makeFeed(
  id: string,
  relay: (env: Env) => string,
  base: (env: Env) => string,
  primary: boolean,
): UpstreamAircraftFeed {
  // Data mode applies to the primary alone; the secondary is simply off in it.
  const data = (env: Env): boolean => primary && adsbFiDataMode(env);
  return {
    id,
    enabled: (env) => {
      if (env.UPSTREAM_ADSB_FI_ENABLED !== "true") return false;
      if (adsbFiDataMode(env)) return primary;
      // An env that names a Data API never falls to the OPEN API direct. With the
      // address set but no key and no relay base, the fallback would be
      // opendata.adsb.fi from Cloudflare's shared addresses, where its 4xx counting
      // (the README quote above) lands on those addresses. So a lost key takes
      // adsb_fi out and the chain answers from adsb.lol. Dev/test (no Data API
      // named) is unchanged. test/relay-key.test.ts T3 holds the four cases.
      if (dataBase(env).length > 0 && relay(env).length === 0) return false;
      return base(env).length > 0;
    },
    // POSITIONS ON THE OPEN API (relay mode): /v3, NOT /v2. THIS PIN IS THE OPEN API'S
    // ONLY. In data mode the paid Data API's /v2 near-a-point is correct and answers the
    // /v3 format (see "THE PAID DATA API" above); leave that route on /v2.
    // On the open API the /v2 failure mode is SILENT, which is why
    // this is pinned by a test (test/upstreams.test.ts). adsb.fi's deprecated OPEN API
    // /v2/lat/lon/dist still returns HTTP 200 and valid JSON, but in the OLD
    // aircraft.json schema: `{now: <epoch SECONDS>, aircraft: [...]}`. Our chain
    // reads `json.ac`, which is simply absent there -- so /v2 yields an empty
    // array and the feed reports ZERO AIRCRAFT with no error anywhere. A 500
    // would have been kinder. /v3 returns the readsb-standard {ac, now} shape
    // (now = epoch ms) that upstreamNowMs() already handles, and caps distance at
    // 250 NM (our largest R_BUCKETS_KM bucket is 160 km ~= 86 NM, never in play).
    pointUrl: (env, lat, lon, distNm) =>
      data(env)
        ? `${dataBase(env)}/v2/lat/${lat}/lon/${lon}/dist/${distNm}`
        : `${base(env)}/v3/lat/${lat}/lon/${lon}/dist/${distNm}`,
    // Hex is unversioned-stable: /v2/hex and /v2/icao are the same endpoint, and
    // adsb.fi documents no v3 hex endpoint. Use /v2/hex so the path matches
    // adsb.lol's and the relay's hex location block. (/v2/icao additionally
    // accepts comma-separated hexes -- a possible batched enrichment win.)
    hexUrl: (env, hex) => `${data(env) ? dataBase(env) : base(env)}/v2/hex/${hex}`,
    headers: (env): Record<string, string> =>
      data(env)
        ? { "User-Agent": USER_AGENT, Authorization: `Key ${env.ADSBFI_API_KEY}` }
        : { "User-Agent": USER_AGENT, ...relayHeaders(env, relay(env).length > 0) },
    holdOn4xxMs: ADSBFI_HOLD_MS,
  };
}

export const adsbFi = makeFeed("adsb_fi", relayA, baseA, true); // the Data API in data mode; else via relay-a (or direct when unset)
export const adsbFiB = makeFeed("adsb_fi_b", relayB, baseB, false); // via relay-b (disabled unless set, and in data mode)

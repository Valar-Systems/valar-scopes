import type { BasemapBranch } from "./basemap/handler";
import { normDeviceId } from "./devlabel";
import type { Env } from "./types";
import { PRODUCTS } from "./wx/products";

export interface RequestMetric {
  ep: string;
  status: number;
  ms: number;
  model: string;
  colo: string;
  // HIT | STALE | MISS (blips); HIT | MISS (enrich KV), SKIP (enrich, a non-ICAO address: no lookup) and SANTA
  // (enrich, his card or the empty one: no lookup; 24-25 Dec 2026). Only HIT and STALE are ever sampled.
  cache?: string;
  upstream?: string;
  upstreamMs?: number;
  // The authenticated device id, or "" -- see setDeviceAttribution() for why
  // this is only ever populated on the device-key path.
  dev?: string;
  /** The device LABEL (src/devlabel.ts): what our console line carries INSTEAD of `dev`, which stays only in the
   *  Analytics Engine point. Set in index.ts right after setDeviceAttribution(); absent when no device is attributed. */
  devl?: string;
  fw?: string; // X-Blip-FW, digits only, same authentication rule as `dev`
  /**
   * Which credential authenticated this request. Undefined when no auth ran.
   *
   * "shared" (the BLIP_KEYS list) was retired 2026-08-13 and the union keeps it
   * only so the value stays self-describing rather than becoming a constant
   * nobody can read. Emitted as the X-Blip-Auth response header rather than only
   * stored, because the question it answered — "is this board on its own key
   * yet?" — had to be answerable at the bench while BOTH credentials worked, and
   * the next credential migration will want the same affordance. It is not
   * written to the dataset: `dev` already carries the distinction there, and
   * adding a blob would shift the positional indices existing queries depend on.
   */
  authPath?: "device" | "shared";
  /** /basemap only: the branch the request took (docs/basemap-branch-log.md). It reaches the log line through
   *  record()'s spread and is NOT written to the dataset point, whose blobs are positional (see record()). */
  bm?: BasemapBranch;
  /** /blips only: how many aircraft the answer held, without Santa. Set only on a 200. It goes to the dataset point and NOT
   *  to the log line, whose exact keys are pinned and published (record()). */
  aircraft?: number;
}

// Device attribution for a metric, applied ONLY once a request has proven it
// holds that device's key.
//
// WHY THE RULE IS "AUTHENTICATED OR NOTHING". X-Blip-Device and X-Blip-FW are
// device-supplied strings on an unauthenticated edge. If we recorded them before
// the key check, anyone could write arbitrary device ids into the dataset --
// which would not break serving, but would quietly make the fleet view a
// fiction, and a fleet view you cannot trust is worse than none.
//
// CALL THIS ONLY PAST AUTHENTICATE. It used to take a `deviceAuthed` flag and
// return early when false, because the shared BLIP_KEYS path proved someone held
// a key but never WHICH device. That path was removed 2026-08-13, so every
// caller reaching here has proven its identity and the flag would be constant --
// exactly the kind of parameter that reads like a switch while being wired to
// nothing. The precondition moved into this comment rather than into a
// permanently-true argument.
//
// Shapes are re-checked here rather than assumed from deviceauth.ts, because
// this is the boundary where the value stops being a credential and becomes
// stored data.
export function setDeviceAttribution(m: RequestMetric, request: Request): void {
  // ONE rule for what a device id is, shared with the label helper (src/devlabel.ts).
  const id = normDeviceId(request.headers.get("X-Blip-Device") ?? "");
  if (id !== null) m.dev = id;
  const fw = (request.headers.get("X-Blip-FW") ?? "").trim();
  if (/^\d{1,6}$/.test(fw)) m.fw = fw;
}

// The endpoint as a bounded ROUTE, for the Analytics Engine blob and index.
//
// WHY. `ep` is the raw pathname, so /v1/enrich/<hex> and /v1/photo/<key> made
// index1 effectively unbounded -- one index value per airframe, plus one per
// path any internet scanner ever probed. That has two costs: Analytics Engine
// samples per index bucket, so unbounded cardinality degrades the aggregates it
// is meant to accelerate; and GROUP BY endpoint could never answer "how many
// enrichments did this device do?" because every row was its own group. This
// collapses it to ~12 values.
//
// The raw path is unaffected in the request LOG line, which is where per-request
// debugging actually happens. This changes what blob1/index1 mean from the
// deploy onward -- retained points from before keep the old shape, so a query
// spanning the boundary sees both. Filtering on the exact string ('/v1/blips')
// still behaves identically, because that route was never templated.
// Namespaced and legacy paths are DELIBERATELY SEPARATE entries, never merged
// into one template. Merging them would lose the only number that says when the
// aliases can go: legacy hit-rate is the deprecation instrument. When /v1/*
// counts sit at zero across a full fleet-update cycle, every device has taken
// the OTA and the alias layer can be deleted -- and until then, the count is
// also how you find the units that have not updated.
// Exported for test/missileer-routes.test.ts, which pins this list against the
// game service's route table in the other repo. Nothing at runtime reads it
// from outside this module.
export const KNOWN_ROUTES = new Set([
  // Cross-edition pages. "/" is the hub, so it belongs to no edition and is not
  // namespaced -- and it needs listing for the same reason as everything else:
  // unlisted paths bucket to "/other", and the root is where a Shopify buyer who
  // trims the path lands, which is traffic worth being able to see.
  "/",
  // Edition-namespaced (current)
  "/api/v1/blipscope/blips",
  "/api/v1/blipscope/config",
  "/api/v1/blipscope/airports",
  // The map under the planes (docs/basemap-route.md): unlisted from #486 (2026-10-29) to docs/route-labels.md, so every
  // /basemap request sat in "/other". test/route-labels.test.ts now reads the router's dispatch, so a route cannot be added
  // without its label again.
  "/api/v1/blipscope/basemap",
  // Weather under the planes, exact paths, never a wildcard: from v19 a board asks every 60 s, which makes this the
  // busiest route, and unlisted it would sit inside "/other". test/metrics.test.ts takes the path from the firmware.
  "/api/v1/blipscope/wx/cref",
  "/api/v1/blipscope/wx/opuk",
  "/api/v1/blipscope/wx/opis",
  "/api/v1/blipscope/wx/opib",
  "/api/v1/blipscope/wx/opmt",
  "/api/v1/blipscope/wx/opwe",
  "/api/v1/blipscope/wx/opce",
  "/api/v1/blipscope/wx/opse",
  "/api/v1/blipscope/wx/opba",
  "/api/v1/blipscope/wx/opsw",
  "/api/v1/blipscope/wx/opsn",
  "/api/v1/blipscope/wx/shsr",   // W4 (docs/weatherscope-stage4.md S4.12.3); Weatherscope's own alias is W7's
  // Weatherscope's feeds (docs/weatherscope-stage4.md S4.11.4): their own labels, or they vanish into /other.
  "/api/v1/weatherscope/alerts",
  "/api/v1/weatherscope/conditions",
  "/api/v1/weatherscope/forecast",
  "/api/v1/blipscope/leaderboard",
  "/blipscope/leaderboard",
  "/blipscope/leaderboard.json",
  "/blipscope/support",
  // Enrollment: the page, its POST (same path), and the short typed URL that
  // 301s to it. Listed for a sharper reason than the others -- enrollment VOLUME
  // is the abuse detection (see enroll.ts), so letting these bucket to "/other"
  // would hide a mint storm inside 404 noise, which is the one thing the design
  // says it is watching for.
  "/blipscope/enroll",
  "/enroll",
  // DEPRECATED aliases + redirects (retire when these read zero -- see above)
  "/v1/blips",
  "/v1/config",
  "/v1/airports",
  "/v1/basemap",
  // The legacy alias of every weather product, from the same list KR2 reads, so it cannot drift from it.
  ...PRODUCTS.map((p) => `/v1/wx/${p.id}`),
  "/v1/leaderboard",
  "/leaderboard",
  "/leaderboard.json",
  // ---------------------------------------------------------------------
  // Missileer -- proxied to valar-eam-feed (see missileer.ts). Listed here for
  // the same reason as everything else: an unlisted path buckets to "/other"
  // and stops being distinguishable in analytics, so a Missileer outage would
  // be invisible in exactly the window we would be looking for it. No legacy
  // family, because this edition never had one.
  //
  // THIS LIST MIRRORS ANOTHER REPO'S ROUTE TABLE, which is a maintenance hazard
  // worth naming: the routes are registered in valar-eam-feed's
  // src/routes/game.ts, and nothing in THIS repo imports them. test/
  // missileer-routes.test.ts pins the two lists against each other so they
  // cannot drift silently -- see its header for what that can and cannot catch.
  //
  // Phase 1 added twelve endpoints and only /config was listed, so eleven paths
  // plus two id-bearing shapes were bucketing to "/other" -- i.e. the metrics
  // were blind across the whole game surface, during bring-up, which is the one
  // window they exist for.
  // ---------------------------------------------------------------------
  // Pages (server-rendered by valar-eam-feed; see its docs/missileer-routing.md)
  "/missileer",
  "/missileer/log",
  "/missileer/leaderboard",
  "/missileer/archive",
  "/missileer/sources",
  // API -- config and health
  "/api/v1/missileer/config",
  "/api/v1/missileer/status",
  // API -- "on watch" count (valar-eam-feed #100): devices that polled /eam/latest in 10 min
  "/api/v1/missileer/watch",
  // API -- placement (§8/§9). The wing-scoped capsule list is TEMPLATED below.
  "/api/v1/missileer/placement/wings",
  "/api/v1/missileer/seats/claim",
  "/api/v1/missileer/seats",
  // API -- identity
  "/api/v1/missileer/me",
  "/api/v1/missileer/me/callsign",
  "/api/v1/missileer/me/grid",
  // API -- votes. The per-vote actions are TEMPLATED below; /votes/live is a
  // literal path and must not be swallowed by that template.
  "/api/v1/missileer/votes",
  "/api/v1/missileer/votes/live",
  // API -- SSE
  "/api/v1/missileer/events",
  // Not edition-scoped: infrastructure, shared across editions
  "/healthz",
  "/credits",
]);

/**
 * Missileer's two id-bearing shapes.
 *
 * Templated for the same reason /v1/enrich/<hex> was: without this, ONE INDEX
 * VALUE PER CAPSULE AND PER VOTE. Analytics Engine samples per index bucket, so
 * unbounded cardinality degrades the aggregates the index exists to accelerate
 * -- and `GROUP BY endpoint` could never answer "how many votes were seconded
 * this week?" because every row would be its own group. Vote ids are a
 * bigserial, so this one grows without limit rather than merely being large.
 *
 * The ACTIONS ARE ENUMERATED rather than matched as a wildcard segment. A
 * wildcard would quietly absorb a typo'd or probed action into a real bucket;
 * enumerating means anything else falls through to "/other", which is the
 * correct home for a request that is not a route. Adding an action to the game
 * service means adding it here, and the drift test says so out loud.
 */
const MISSILEER_VOTE_ACTION = /^\/api\/v1\/missileer\/votes\/\d{1,19}\/(execute|second|inhibit|abort|preempt)$/;
const MISSILEER_WING_CAPSULES = /^\/api\/v1\/missileer\/placement\/wings\/\d{1,9}\/capsules$/;

export function routeTemplate(pathname: string): string {
  if (pathname.startsWith("/api/v1/blipscope/enrich/")) return "/api/v1/blipscope/enrich";
  if (pathname.startsWith("/api/v1/blipscope/photo/")) return "/api/v1/blipscope/photo";
  if (/^\/blipscope\/leaderboard\/[0-9a-f]{8,32}$/.test(pathname)) return "/blipscope/leaderboard/:id";
  if (pathname.startsWith("/v1/enrich/")) return "/v1/enrich";
  if (pathname.startsWith("/v1/photo/")) return "/v1/photo";
  if (/^\/leaderboard\/[0-9a-f]{8,32}$/.test(pathname)) return "/leaderboard/:id";
  // Follow's single airport (index.ts, airport/<code>). The TEMPLATE is stored, never the code: a device's airport is
  // location-adjacent, so it stays out of the dataset by construction (docs/route-labels.md).
  if (/^\/api\/v1\/blipscope\/airport\/[^/]+$/.test(pathname)) return "/api/v1/blipscope/airport/:code";
  if (/^\/v1\/airport\/[^/]+$/.test(pathname)) return "/v1/airport/:code";
  // Checked BEFORE the exact-match set, like every other template. Order is not
  // load-bearing between these two and the literal Missileer paths -- both
  // regexes require a segment the literals do not have, so
  // /api/v1/missileer/votes/live cannot match MISSILEER_VOTE_ACTION (one
  // segment, not two) and /placement/wings cannot match the capsule shape.
  // Stated because "add /votes/:id" as a looser pattern later WOULD swallow
  // /votes/live, and it would look correct.
  if (MISSILEER_VOTE_ACTION.test(pathname)) return "/api/v1/missileer/votes/:id/:action";
  if (MISSILEER_WING_CAPSULES.test(pathname)) return "/api/v1/missileer/placement/wings/:id/capsules";
  // Anything unrecognised is one bucket. A 404 sweep must not be able to mint
  // index values, which is a cardinality attack on our own telemetry.
  return KNOWN_ROUTES.has(pathname) ? pathname : "/other";
}

// Cache hits dominate traffic and each Analytics Engine data point is billed:
// sample the boring class (blips HIT/STALE) 1:10 and carry the weight in a
// double so dashboards multiply it back. Misses, errors, and everything with an
// upstream call stay 1:1 -- those are the points worth full resolution.
const HIT_SAMPLE_RATE = 0.1;

// One structured log line per request, plus an Analytics Engine data point.
// Metrics must never fail a request.
export function record(env: Env, m: RequestMetric): void {
  // The console line carries `devl`, the device LABEL, and NEVER `dev` (the owner's ruling, 2026-11-17;
  // docs/workers-logs-invocation-off.md). `dev` stays in the Analytics Engine point below. test/device-label.test.ts
  // pins the line's EXACT key set, so `dev` coming back, or a new field such as an address, turns it red.
  const { dev: _dev, aircraft, ...line } = m;
  console.log(JSON.stringify({ evt: "req", ...line }));
  try {
    const sampled = m.status < 400 && (m.cache === "HIT" || m.cache === "STALE");
    if (sampled && Math.random() >= HIT_SAMPLE_RATE) return;
    // blob5/blob6 (dev, fw) are APPENDED, never inserted: existing queries index
    // blobs positionally, so anything that shifts blob1..blob4 silently rewrites
    // the meaning of three months of retained points. Append-only is the rule for
    // this dataset -- same reasoning as the schema evolution rule in the README.
    const route = routeTemplate(m.ep);
    //
    // double5 is the number of aircraft in a radar answer, and blob7 = "n" says the row HAS one: Analytics Engine reads a
    // missing double as 0, and a refused answer, another route or a row from before this must never read as an empty sky.
    const counted = aircraft !== undefined;
    env.METRICS?.writeDataPoint({
      blobs: [route, m.cache ?? "", m.upstream ?? "", m.model, m.dev ?? "", m.fw ?? "", ...(counted ? ["n"] : [])],
      doubles: [m.status, m.ms, m.upstreamMs ?? 0, sampled ? 1 / HIT_SAMPLE_RATE : 1, ...(counted ? [aircraft] : [])],
      indexes: [route],
    });
    // A FAILED request (5xx) also records the Cloudflare data centre that served it -- on a point of its own, the
    // err5xx family, carrying the route, the upstream, the colo and the status, and NOTHING that identifies the
    // device: no device id, no firmware, no key (docs/colo-on-errors.md; ruled 2026-10-23). Below 500 nothing changes,
    // and the request point above still carries no colo, so a colo is never stored beside a device id.
    if (m.status >= 500) {
      env.METRICS?.writeDataPoint({
        blobs: ["err5xx", route, m.upstream ?? "", m.colo ?? ""],
        doubles: [m.status],
        indexes: ["err5xx"],
      });
    }
  } catch {
    // never let telemetry break serving
  }
}

// Which part of an enrichment we could NOT resolve. Ordered by how fundamental
// the gap is -- a missing type makes the name and photo unanswerable, so only the
// root gap is reported per request.
//   "type"  -- no ICAO type resolved at all. Needs a per-hex fix (mil side table,
//              a photo override keyed on hex) or simply isn't in any upstream DB.
//   "name"  -- type resolved, no friendly name. A TYPE_NAMES / `tn:<CODE>` gap;
//              cheapest thing on this list to close, and closable without a deploy.
//   "photo" -- type + name resolved, no stock photo. A photo-library gap: run the
//              suggest/harvest/ingest pipeline for that code.
export type EnrichGap = "type" | "name" | "photo";

// Enrichment-gap telemetry. The point is to stop guessing what to add next: this
// makes the name/photo backlog fall out of real fleet demand, ranked by how many
// devices actually looked the thing up. See the README "Finding enrichment gaps"
// for the query that turns these points into a work list.
//
// Written 1:1 (no sampling): gaps should be the minority case now that the named
// type table is ~fully covered, and under-counting the tail is exactly the failure
// mode here -- the rare type nobody has a photo for is the one we want to see. If
// this ever becomes a volume problem, sample it the way record() samples cache
// hits (a rate plus a weight double) rather than dropping points silently.
//
// Deliberately also console.logged: request logs run at 100% during the pilot, so
// a gap is greppable in Workers Logs while debugging one specific device, not just
// aggregable days later.
export function recordEnrichGap(env: Env, gap: EnrichGap, type: string, hex: string): void {
  try {
    console.log(JSON.stringify({ evt: "enrich_gap", gap, t: type, hex }));
    env.METRICS?.writeDataPoint({
      blobs: ["enrich_gap", gap, type, hex],
      doubles: [1],
      indexes: ["enrich_gap"], // own index: gaps query separately from per-request points
    });
  } catch {
    // never let telemetry break serving
  }
}

// X-Blip-OTA-Mem: "<fwFrom>,<fwTo>,<preLargest>,<postLargest>,<result>", sent by
// a device on its first check-in after an update attempt (OtaUpdater.h's
// TakeOtaMemReport) and never again for that attempt.
//
// It answers the one question the bench gate could not: an OTA is easy to prove
// at a freshly-booted heap, but devices update from a *fragmented* one. Only the
// fleet reaches that state honestly, so the numbers ride a request the device was
// already making.
//
// Deliberately NOT console.logged: it lands as an Analytics Engine point only, so
// request logs stay exactly the size they were (they are real money at fleet
// scale -- see the README cost model). And it is device-supplied input, so it is
// validated to a fixed shape before it reaches storage; anything off-shape is
// dropped silently rather than allowed to shape a data point.
export function recordOtaMem(env: Env, raw: string | null, model: string, dev?: string): void {
  if (!raw) return;
  try {
    if (raw.length > 128) return; // nothing legitimate approaches this
    const parts = raw.split(",");
    // FIVE OR SIX. Firmware before 2026-09-03 sends five; the reboot-then-fetch
    // build appends a reset reason. Both are recorded, because refusing the old
    // arity would silently drop every row from every device that has not updated
    // yet -- and this parser exists to observe exactly those devices.
    if (parts.length !== 5 && parts.length !== 6) return;
    const nums = parts.slice(0, 4).map((p) => Number(p.trim()));
    // Reject NaN/Infinity/negatives and anything past a u32: these are a version
    // int and two heap sizes, all small and non-negative by construction.
    if (nums.some((n) => !Number.isFinite(n) || n < 0 || n > 0xffffffff)) return;
    const result = (parts[4] ?? "").trim().slice(0, 24).replace(/[^\w.-]/g, "");
    // Same sanitising as `result`, and same reason: device-supplied input never
    // reaches storage unshaped. Absent on five-field reports, which is not an
    // error -- it is an older device, and "" is the honest value for it.
    const reset = (parts[5] ?? "").trim().slice(0, 16).replace(/[^\w.-]/g, "");
    if (!result) return;
    const [fwFrom, fwTo, preLargest, postLargest] = nums as [number, number, number, number];
    // blob4 = the device, so a failed update names the unit to go and look at
    // instead of just a model. Appended, for the same reason as record()'s.
    env.METRICS?.writeDataPoint({
      // blob5 = why the device booted, so a fleet-wide answer to "did it reboot,
      // and was it ours" no longer needs a serial cable.
      blobs: ["ota", result, model, dev ?? "", reset],
      doubles: [fwFrom, fwTo, preLargest, postLargest],
      indexes: ["ota"], // own index: OTA points query separately from per-request ones
    });
  } catch {
    // never let telemetry break serving
  }
}

// X-Blip-Boot: "<resetReason>", sent by a device on its FIRST authenticated
// check-in after a boot and never again for that boot.
//
// WHY THIS EXISTS AS A SEPARATE PATH, when recordOtaMem already carries a reset
// reason: because that one only exists when an update was ATTEMPTED.
// NoteOtaAttempt() runs inside the "newer firmware available" branch, so a board
// already on the latest firmware writes no record, sends no report, and reports
// no reason. Ever.
//
// That was tolerable while reboots were rare. It stops being tolerable in v11,
// where the quiet-hour reboot makes a reboot a DAILY event on EVERY board and
// almost none of those boots have an update to fetch -- so the fleet would
// reboot itself nightly and be unable to say why. It is already wrong today for
// the reachability watchdog, whose whole purpose is to answer "how often does
// this fire in real homes".
//
// The OTA-report suffix is deliberately NOT removed alongside this. One
// migration at a time: this path has to be deployed, soaked and seen working
// before any firmware depends on it, and until then the suffix is the only
// reason field that exists in the field. The two overlap on updating boots,
// which is a rounding error against the volume this adds, and the overlap is a
// useful cross-check while both are live.
//
// Same discipline as its neighbours: device-supplied, so validated to a fixed
// shape before storage, dropped silently when off-shape, and never
// console.logged so request-log cost is unchanged.
export function recordBoot(env: Env, raw: string | null, model: string, fw: string, dev?: string): void {
  if (!raw) return; // absent = firmware that predates this path. Not an error.
  try {
    if (raw.length > 32) return; // a reset reason is a short token by construction
    // ONE FIELD, NOT A CSV. A single value cannot acquire an arity bug, and the
    // adjacent facts a reader wants -- which device, which model, which firmware
    // -- are already on the authenticated request and need no re-sending. Adding
    // a second field later is a deliberate change with its own tests, not
    // something a device can do to us by sending a comma.
    const reason = raw.trim().replace(/[^\w.-]/g, "");
    // REJECTED, NOT TRUNCATED, and the distinction matters. Every reason the
    // firmware can emit is short -- the longest is "UNKNOWN_16" at ten
    // characters -- so nothing legitimate approaches 16. Slicing an over-long
    // value would store a PREFIX that reads exactly like a real reason,
    // inventing a category out of something that was never one of ours. A
    // dropped row is a gap; a truncated row is a lie with a plausible shape, and
    // only one of those is detectable later.
    if (!reason || reason.length > 16) return;
    env.METRICS?.writeDataPoint({
      blobs: ["boot", reason, model, fw, dev ?? ""],
      doubles: [],
      indexes: ["boot"], // own index: boot points query separately from everything else
    });
  } catch {
    // never let telemetry break serving
  }
}

// X-Blip-Usage: "<cardOpens>,<radar>,<list>,<stats>,<follow>,<claims>,<followEnabled>,<uptimeHours>"
// sent by a device at most once an hour on a check-in it was making anyway
// (include/UsageReport.h). COUNTS of feature use, kept against the device's identifier.
//
// WHAT IT CARRIES AND WHAT IT CANNOT. Counts of how often features are used --
// never what the use was about. No aircraft, no callsign, no tail number, no
// follow target, no per-event timestamp. `followEnabled` is a boolean, not a
// name. The device-side builder cannot carry text at all: its parameters are
// integers, asserted in test/host/test_usage_report.cpp, so an identity cannot
// reach this parser even by accident.
//
// The published statement this has to stay true to is on the support page and in
// README "Telemetry": *usage counts yes, subjects of usage never*.
//
// FIELD COUNT IS PINNED AT 8 AND MUST TRACK usage::FIELD_COUNT. A parser that
// accepts a different arity than the device emits is the silent-drift shape this
// repo keeps meeting -- so the constant is named, and the firmware's own header
// is the other side of that contract. Arity changes are visible on both sides.
//
// Deliberately NOT console.logged, exactly like recordOtaMem: request logs are
// real money at fleet scale (see the README cost model), and this rides every
// active device hourly. It lands as an Analytics Engine point or not at all.
//
// Device-supplied input, so it is validated to a fixed shape before it reaches
// storage; anything off-shape is dropped silently rather than allowed to shape a
// data point.
//
// TWO ARITIES, ON PURPOSE (docs/starved-seconds-counter.md). 8 is every device shipped through firmware 18;
// 9 appends the starved-seconds delta. Both are accepted, so the fleet's reports keep landing while the new
// firmware rolls out -- and each row says which arity it was, because Analytics Engine reads a missing double
// as 0: an 8-field row must never be read as "0 seconds starved" when it means "not measured".
// The firmware's host test reads this list from this file (SC4): keep it a literal array.
export const USAGE_FIELD_COUNTS = [8, 9] as const;

export function recordUsage(env: Env, raw: string | null, model: string, fw: string, dev?: string): void {
  if (!raw) return;
  try {
    if (raw.length > 128) return; // nothing legitimate approaches this
    // Digits and commas only. The device cannot emit anything else, so a value
    // containing anything else did not come from a device we ship -- and this is
    // the same assertion the firmware's host test makes, from the other side.
    if (!/^[0-9]+(,[0-9]+){7,8}$/.test(raw)) return;
    const nums = raw.split(",").map((p) => Number(p));
    if (!(USAGE_FIELD_COUNTS as readonly number[]).includes(nums.length)) return;
    // Reject NaN/Infinity/negatives and anything past a u32: every field is a
    // counter delta, a boolean, or an hour count, all small and non-negative.
    if (nums.some((n) => !Number.isFinite(n) || n < 0 || n > 0xffffffff)) return;
    const [cardOpens, radar, list, stats, follow, claims, followEnabled, uptimeHours, starvedSeconds] =
      nums as [number, number, number, number, number, number, number, number, number | undefined];
    // followEnabled is a flag; anything but 0/1 means a device we do not
    // understand, and a "2" summed into an adoption ratio is worse than a drop.
    if (followEnabled !== 0 && followEnabled !== 1) return;

    // ONE POINT PER REPORT, with the device on it: per-device was the ask
    // ("this unit opens cards daily, that one never has"), and fleet totals are
    // the same rows without the GROUP BY.
    //
    // Analytics Engine allows 20 doubles and 20 blobs per point, so all eight
    // fields fit on one row -- which matters, because splitting them across
    // points would make "devices that opened a card" require a join.
    env.METRICS?.writeDataPoint({
      // blob5 is the arity, so a reader can select rows that MEASURE starvation ("u9") and never infer a 0
      // from an older device's "u8" row. Appended last: existing readers' blob positions are unchanged.
      blobs: ["usage", model, fw, dev ?? "", `u${nums.length}`],
      doubles: starvedSeconds === undefined
        ? [cardOpens, radar, list, stats, follow, claims, followEnabled, uptimeHours]
        : [cardOpens, radar, list, stats, follow, claims, followEnabled, uptimeHours, starvedSeconds],
      indexes: ["usage"], // own index: usage queries separately from per-request points
    });
  } catch {
    // never let telemetry break serving
  }
}

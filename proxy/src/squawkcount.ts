import type { Env } from "./types";
import { MAX_POS_AGE_S, normalizeReadsbAc, upstreamDistNm } from "./schema";
import { adsbFi } from "./upstreams/adsb_fi";
import { adsbLol } from "./upstreams/adsb_lol";
import { feedHeld, holdFeed, type UpstreamAircraftFeed } from "./upstreams/types";
import { errorResponse, intEnv, jsonResponse } from "./util";

// STAGING ONLY, NEVER MERGED: does each position feed send the transponder code (`squawk`)?
//
//   GET /api/v1/blipscope/squawkcount?feed=adsb_fi|adsb_lol&tile=<name>
//
// It asks ONE named feed for ONE of three fixed tiles, once, and answers with COUNTS. No code, no aircraft, no
// address and no upstream text leaves this function, in the answer or in a log line. Each feed is asked directly
// rather than through the chain, because the chain stops at the first feed that answers, so the second would never be
// counted. /blips is untouched. Off unless SQUAWK_COUNT is exactly "on", which only [env.staging.vars] sets.

const FEEDS: Record<string, UpstreamAircraftFeed> = { adsb_fi: adsbFi, adsb_lol: adsbLol };

// Three busy airports, so no caller chooses a place.
const TILES: Record<string, [string, string]> = {
  lax: ["33.95", "-118.40"],
  jfk: ["40.65", "-73.80"],
  fra: ["50.05", "8.55"],
};
const BUCKET_KM = 160;

export interface SquawkCounts {
  total: number;        // entries in the feed's `ac`
  hex: number;          // CONTROL: entries with a well-formed address. Must equal total.
  alt: number;          // CONTROL: entries carrying alt_baro
  squawk: number;       // entries carrying a squawk that is not null
  wellformed: number;   // ... that is a string of exactly four octal digits
  emergency: number;    // entries carrying the separate `emergency` status field
  wire: number;         // entries a board would be sent (normalizeReadsbAc keeps them)
  wireSquawk: number;   // ... of which carry a well-formed squawk: the number the feature depends on
}

export function countSquawks(ac: unknown[]): SquawkCounts {
  const c: SquawkCounts = { total: ac.length, hex: 0, alt: 0, squawk: 0, wellformed: 0, emergency: 0, wire: 0, wireSquawk: 0 };
  for (const raw of ac) {
    if (raw === null || typeof raw !== "object") continue;
    const r = raw as Record<string, unknown>;
    if (typeof r.hex === "string" && /^~?[0-9a-f]{6}$/i.test(r.hex)) c.hex++;
    if (r.alt_baro !== undefined && r.alt_baro !== null) c.alt++;
    if (r.emergency !== undefined && r.emergency !== null) c.emergency++;
    const ok = typeof r.squawk === "string" && /^[0-7]{4}$/.test(r.squawk);
    if (r.squawk !== undefined && r.squawk !== null) c.squawk++;
    if (ok) c.wellformed++;
    if (normalizeReadsbAc(raw) !== null) {
      c.wire++;
      if (ok) c.wireSquawk++;
    }
  }
  return c;
}

export async function handleSquawkCount(request: Request, env: Env): Promise<Response> {
  if (env.SQUAWK_COUNT !== "on") return errorResponse(404, "not_found");
  const q = new URL(request.url).searchParams;
  const feedId = q.get("feed") ?? "";
  const tileId = q.get("tile") ?? "";
  const feed = Object.hasOwn(FEEDS, feedId) ? FEEDS[feedId] : undefined;
  const tile = Object.hasOwn(TILES, tileId) ? TILES[tileId] : undefined;
  if (!feed) return errorResponse(400, "bad_feed");
  if (!tile) return errorResponse(400, "bad_tile");
  if (!feed.enabled(env)) return errorResponse(503, "feed_disabled");
  // The chain's own 4xx hold (chain.ts, HOLD) is honoured and set here too: adsb.fi counts 4xx answers against us.
  if (feed.holdOn4xxMs && feedHeld(feed.id)) return errorResponse(503, "feed_held");

  // One attempt, no retry. Every way of failing answers a non-200, so a failure can never read as "no codes".
  let json: Record<string, unknown> | null;
  try {
    const res = await fetch(feed.pointUrl(env, tile[0], tile[1], upstreamDistNm(BUCKET_KM)), {
      headers: feed.headers(env),
      signal: AbortSignal.timeout(intEnv(env.UPSTREAM_TIMEOUT_MS, 10_000)),
    });
    if (!res.ok) {
      if (feed.holdOn4xxMs && res.status >= 400 && res.status < 500) holdFeed(feed.id, feed.holdOn4xxMs);
      await res.body?.cancel();
      return jsonResponse({ feed: feedId, tile: tileId, error: "feed_status", status: res.status }, 502);
    }
    json = (await res.json()) as Record<string, unknown> | null;
  } catch {
    return jsonResponse({ feed: feedId, tile: tileId, error: "feed_failed" }, 502);
  }
  if (!Array.isArray(json?.ac)) return jsonResponse({ feed: feedId, tile: tileId, error: "no_ac_array" }, 502);
  return jsonResponse({ feed: feedId, tile: tileId, maxPosAgeS: MAX_POS_AGE_S, ...countSquawks(json.ac as unknown[]) });
}

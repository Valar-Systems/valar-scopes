// The age ceiling on what /v1/blips serves (ghosts; the owner, 2026-12-08): never a picture older than the limit.
//
// WHY. On 2026-12-07 at 21:04Z one /v1/blips answer carried a picture ~27 minutes old. The board merged it with the
// current one and drew ~35 contacts that were not there, for 30-45 s. Two server paths can hand out an old picture:
//   - the edge serves a stored body STALE (up to its s-maxage) when an in-band rebuild loses its deadline or one is
//     already in flight (blips.ts);
//   - the chain returns a relay's last-good picture of ANY age when every feed is degraded, and blips.ts stores it
//     with a FRESH fetch time (upstreams/chain.ts, fetchPointChain's bestStale).
// Both are caught by measuring the picture's OWN time -- `t` in the body -- which is the subtraction the board makes
// (dataLagAtMergeMs in src/AircraftManager.cpp), and not how long the edge has held the body.
//
// THE ANSWER when nothing fresh enough exists is a 503 (blips.ts): every board keeps its current picture on any
// non-2xx. A 200 with an empty list would be merged as a fresh, empty sky.

/** The oldest picture /v1/blips serves, in whole seconds: 120, the owner's number (2026-12-08), the limit for what
 *  the server hands out and what the board merges. The board carries the same name and value (kMaxPictureAgeS).
 *  It sits above the chain's own freshness threshold (BLIPS_FEED_MAX_AGE_MS, 85 s in both envs) plus the 12 s a
 *  stored picture is served STALE before an in-band refresh, so no picture the chain counts as fresh is refused.
 *  The var BLIPS_MAX_PICTURE_AGE_S overrides it (the staging test; a rollback knob). */
export const MAX_PICTURE_AGE_S = 120;

/** The picture's own time in ms (`t` x 1000), or null when the body carries no readable `t`. */
export function pictureTimeMs(body: string): number | null {
  let t: unknown;
  try {
    t = (JSON.parse(body) as { t?: unknown }).t;
  } catch {
    return null;
  }
  return typeof t === "number" && Number.isSafeInteger(t) && t > 0 ? t * 1000 : null;
}

/** True when the picture must not be served: older than `limitS`, or its time cannot be read. An unreadable time
 *  refuses rather than serves -- a body whose age cannot be established is not one we can vouch for. */
export function pictureTooOld(body: string, nowMs: number, limitS: number): boolean {
  const tMs = pictureTimeMs(body);
  return tMs === null || nowMs - tMs > limitS * 1000;
}

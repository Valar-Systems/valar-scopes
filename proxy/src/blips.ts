import type { Env } from "./types";
import type { RequestMetric } from "./metrics";
import {
  blipsBody,
  bucketForRadiusKm,
  normalizeReadsbAc,
  quantizeTile,
  upstreamDistNm,
  SCHEMA_V,
  type NormalizedAircraft,
} from "./schema";
import { MAX_PICTURE_AGE_S, pictureTooOld } from "./pictureage";
import { fetchPointChain } from "./upstreams/chain";
import { errorResponse, intEnv, jsonResponse } from "./util";
import { bendWriter, type OnFetched } from "./sitefeed/bend"; // Bend site feed -- removable (README)
import { addSanta } from "./santa/santa"; // Santa, 24-25 Dec 2026 -- dormant all year (src/santa/santa.ts)
import { boardLimit } from "./shortlist"; // fewer aircraft for a few listed boards, until 31 Jan 2027

// Freshness window: a cached tile younger than this is served as-is (HIT).
// Older entries serve immediately as STALE while one background revalidation
// refreshes the tile (classic stale-while-revalidate) -- but only while the
// PICTURE is within the age ceiling (see served() and src/pictureage.ts).
const DEFAULT_FRESH_TTL_MS = 3000;

// Storage ceiling: how long a stale tile stays in the cache while the upstream
// chain is down. It is NOT how old a served picture may be: that is the age
// ceiling, MAX_PICTURE_AGE_S, measured on the picture's own `t` (served()). Past
// the ceiling devices get 503 "no_fresh_picture"; past this the entry evicts and
// they get the cold path's 503s. Either way they keep their last picture and show
// the stale indicator.
const SWR_MAX_AGE_S = 600;

const DEFAULT_LIMIT = 25;
// Raised 60 to match the firmware's MAX_AIRCRAFT tracked cap: a device on a wide
// radius over a busy basin asks for up to 60 so the whole scope fills instead of
// the nearest 25 clustering in the centre. Still a compact reply (~5 KB).
const MAX_LIMIT = 60;

// Cold-miss serve deadline. The firmware's HTTP client aborts reads after ~5 s,
// and busy-basin tiles can take ~5 s upstream -- so a cold tile must not make
// the device wait for the upstream. Past this deadline the device gets a fast
// 503 ("warming", it keeps its last picture) while the fetch finishes in the
// background and caches, so the next poll a few seconds later hits a warm tile.
const DEFAULT_SERVE_DEADLINE_MS = 3500;

// Staleness cap. A cached tile older than this is refreshed IN the request path
// (bounded by the serve deadline) instead of relying purely on a background
// waitUntil revalidation. Under low traffic Cloudflare recycles the isolate between
// polls and can cut a waitUntil before it writes cache, so a purely-background
// refresh lets staleness run away (observed: a tile climbing past 4 min with one
// board polling). The in-band path writes cache inline when the build lands in time,
// which is not subject to isolate recycling -- so served staleness stays bounded at
// any traffic level. Kept above the fresh TTL so the common moderately-stale poll
// still takes the cheap background path.
const DEFAULT_STALE_SERVE_MS = 12000;

// One background revalidation per cache key per isolate; a poll storm on a
// popular tile must not fan out into a poll storm on the upstream.
const inflightRevalidations = new Set<string>();

// The sources whose transponder codes go out to boards. An allow-list on purpose: adsb.lol's codes are never sent, and a
// source added later sends none until its id is written here. Every other source's planes go out with a blank code.
const SQUAWK_SOURCES: ReadonlySet<string> = new Set(["adsb_fi", "adsb_fi_b"]);

interface BuiltTile {
  body: string;
  stored: Response; // the cacheable copy (internal headers; never sent to a device)
}

function sq(x: number): number {
  return x * x;
}

/** How many aircraft a stored body holds: blipsBody's own `n`. Undefined if the body does not read as one of ours. */
function aircraftIn(body: string): number | undefined {
  const m = /^\{"v":\d+,"t":-?\d+,"n":(\d+),/.exec(body);
  return m ? Number(m[1]) : undefined;
}

async function buildFresh(
  env: Env,
  latQ: string,
  lonQ: string,
  bucketKm: number,
  limit: number,
  meta?: RequestMetric,
  onFetched?: OnFetched,
): Promise<BuiltTile | null> {
  const started = Date.now();
  const result = await fetchPointChain(env, latQ, lonQ, upstreamDistNm(bucketKm));
  if (meta) {
    meta.upstreamMs = Date.now() - started;
    if (result) meta.upstream = result.upstream;
  }
  if (!result) return null;

  // Normalize, then keep the `limit` nearest to the tile centre. Distance is the
  // same cheap planar metric the firmware uses (lon scaled by cos lat); we only
  // need to RANK neighbours, not measure them.
  const normalized = result.ac.map(normalizeReadsbAc).filter((a): a is NormalizedAircraft => a !== null);
  // Bend site feed (removable): handed the upstream's FULL raw list, before the `limit` cut. Never throws, never awaited.
  onFetched?.(result.ac, result.upstream, result.nowMs);
  const latC = parseFloat(latQ);
  const lonC = parseFloat(lonQ);
  const cosLat = Math.cos((latC * Math.PI) / 180);
  const list = normalized
    .map((a) => ({ a, d2: sq((a.lon - lonC) * cosLat) + sq(a.lat - latC) }))
    .sort((x, y) => x.d2 - y.d2)
    .slice(0, limit)
    .map((x) => (SQUAWK_SOURCES.has(result.upstream) ? x.a : { ...x.a, squawk: "" }));

  const t = Math.floor(result.nowMs / 1000);
  const body = blipsBody(t, list);
  const bytes = new TextEncoder().encode(body);
  const stored = new Response(bytes, {
    headers: {
      "Content-Type": "application/json",
      "Content-Length": String(bytes.byteLength),
      "Cache-Control": `s-maxage=${SWR_MAX_AGE_S}`,
      "X-Fetched-At": String(Date.now()),
      "X-Upstream": result.upstream,
    },
  });
  return { body, stored };
}

// What actually goes to the device: the cached wire body re-wrapped with
// device-facing headers (the stored copy's headers are internal bookkeeping).
//
// THE AGE CEILING LIVES HERE, and only here, because every 200 this endpoint sends
// leaves through this function: a path cannot go round it. A picture older than
// `maxAgeS` -- measured on the body's own `t`, the subtraction the board makes, so a
// relay's stale picture stored with a FRESH fetch time is caught as surely as a
// stored body that aged at the edge -- is answered 503 "no_fresh_picture". Every
// board keeps its current picture on any non-2xx (AircraftManager.cpp's fetch
// result branch); a 200 with an empty list would be merged as a fresh, empty sky.
// What is fetched, stored and revalidated is unchanged: only what is SERVED is.
//
// `addTo` runs second, on a body that has passed: what it adds (Santa's row) can feed no age decision, and a refused
// body never reaches it.
async function served(
  body: string,
  cacheState: "HIT" | "STALE" | "MISS",
  upstream: string,
  maxAgeS: number,
  addTo: (body: string) => Promise<string>,
): Promise<Response> {
  if (pictureTooOld(body, Date.now(), maxAgeS)) return errorResponse(503, "no_fresh_picture", { "Retry-After": "5" });
  return jsonResponse(await addTo(body), 200, { "X-Cache": cacheState, "X-Upstream": upstream });
}

async function revalidate(
  env: Env,
  cacheKey: Request,
  latQ: string,
  lonQ: string,
  bucketKm: number,
  limit: number,
  onFetched?: OnFetched,
): Promise<void> {
  try {
    const built = await buildFresh(env, latQ, lonQ, bucketKm, limit, undefined, onFetched);
    if (built) await caches.default.put(cacheKey, built.stored);
    // On failure the stale entry stays until SWR_MAX_AGE_S, and is served only while
    // its picture is inside the age ceiling (served()).
  } finally {
    inflightRevalidations.delete(cacheKey.url);
  }
}

export async function handleBlips(
  request: Request,
  env: Env,
  ctx: ExecutionContext,
  meta: RequestMetric,
): Promise<Response> {
  const url = new URL(request.url);
  const lat = parseFloat(url.searchParams.get("lat") ?? "");
  const lon = parseFloat(url.searchParams.get("lon") ?? "");
  const r = parseFloat(url.searchParams.get("r") ?? "");
  if (!Number.isFinite(lat) || Math.abs(lat) > 90) return errorResponse(400, "bad_lat");
  if (!Number.isFinite(lon) || Math.abs(lon) > 180) return errorResponse(400, "bad_lon");
  if (!Number.isFinite(r) || r <= 0) return errorResponse(400, "bad_r");
  const limitRaw = parseInt(url.searchParams.get("limit") ?? "", 10);
  const asked = Number.isFinite(limitRaw) ? Math.min(Math.max(limitRaw, 1), MAX_LIMIT) : DEFAULT_LIMIT;
  // Applied HERE, before the cache key is built, so a shortened answer is stored under its own limit and can never reach a
  // board that is not listed.
  const limit = await boardLimit(env, meta, asked, Date.now());

  const latQ = quantizeTile(lat);
  const lonQ = quantizeTile(lon);
  const bucketKm = bucketForRadiusKm(r);
  const siteFeed = bendWriter(env, ctx, latQ, lonQ, bucketKm); // Bend site feed -- undefined when off

  // Cache key = quantized tile + radius bucket + limit + schema version, on a
  // synthetic host. Every device in the same tile/bucket shares one entry (and
  // one upstream fetch per TTL window). NB: the edge cache is per-colo.
  const cacheKey = new Request(
    `https://blips-cache.internal/v1/blips?lat=${latQ}&lon=${lonQ}&r=${bucketKm}&limit=${limit}&sv=${SCHEMA_V}`,
  );
  const freshTtlMs = intEnv(env.BLIPS_FRESH_TTL_MS, DEFAULT_FRESH_TTL_MS);
  const staleServeMs = intEnv(env.BLIPS_STALE_SERVE_MS, DEFAULT_STALE_SERVE_MS);
  const deadlineMs = intEnv(env.BLIPS_SERVE_DEADLINE_MS, DEFAULT_SERVE_DEADLINE_MS);
  const maxAgeS = intEnv(env.BLIPS_MAX_PICTURE_AGE_S, MAX_PICTURE_AGE_S);

  // Every 200 body leaves through here. Santa is added at SERVE time, with this request's own position and range, and
  // never in buildFresh: no cached tile, site-feed handoff or other reuse of a stored body can contain him. Outside
  // his envelope the body goes out as the same string (src/santa/santa.ts).
  //
  // The row's aircraft count is taken here for the same reason, from the body BEFORE Santa and only when it is served: a
  // refused answer has no count, which is not the same as a count of 0 (metrics.ts).
  const serve = async (body: string, cacheState: "HIT" | "STALE" | "MISS", upstream: string): Promise<Response> => {
    const res = await served(body, cacheState, upstream, maxAgeS, (b) => addSanta(b, env, lat, lon, r));
    if (res.status === 200) meta.aircraft = aircraftIn(body);
    return res;
  };

  const stored = await caches.default.match(cacheKey);
  if (stored) {
    const fetchedAt = Number(stored.headers.get("X-Fetched-At") ?? 0);
    const upstream = stored.headers.get("X-Upstream") ?? "";
    const body = await stored.text();
    const age = Date.now() - fetchedAt;
    if (age <= freshTtlMs) {
      meta.cache = "HIT";
      return serve(body, "HIT", upstream);
    }

    // Very stale: the background path isn't keeping up (see DEFAULT_STALE_SERVE_MS).
    // Refresh IN the request path, bounded by the serve deadline: start the build,
    // race the deadline, and if it lands write cache INLINE (guaranteed to run, unlike
    // a recycled waitUntil) and serve the fresh body. If the deadline wins, serve the
    // stale body and let the already in-flight build finish under waitUntil.
    if (age > staleServeMs && !inflightRevalidations.has(cacheKey.url)) {
      inflightRevalidations.add(cacheKey.url);
      const buildPromise = buildFresh(env, latQ, lonQ, bucketKm, limit, meta, siteFeed);
      const winner = await Promise.race([
        buildPromise,
        new Promise<"deadline">((resolve) => setTimeout(() => resolve("deadline"), deadlineMs)),
      ]);
      if (winner && winner !== "deadline") {
        await caches.default.put(cacheKey, winner.stored);
        inflightRevalidations.delete(cacheKey.url);
        meta.cache = "MISS";
        return serve(winner.body, "MISS", winner.stored.headers.get("X-Upstream") ?? upstream);
      }
      ctx.waitUntil(
        buildPromise
          .then(async (built) => {
            if (built) await caches.default.put(cacheKey, built.stored);
          })
          .catch(() => {})
          .finally(() => inflightRevalidations.delete(cacheKey.url)),
      );
      meta.cache = "STALE";
      return serve(body, "STALE", upstream);
    }

    // Moderately stale: answer immediately with the old picture -- its body still
    // carries the ORIGINAL `t`, so the device's stale indicator stays honest, and
    // served() refuses it once that `t` is past the age ceiling -- and refresh in
    // the background.
    if (!inflightRevalidations.has(cacheKey.url)) {
      inflightRevalidations.add(cacheKey.url);
      ctx.waitUntil(revalidate(env, cacheKey, latQ, lonQ, bucketKm, limit, siteFeed));
    }
    meta.cache = "STALE";
    return serve(body, "STALE", upstream);
  }

  meta.cache = "MISS";
  const buildPromise = buildFresh(env, latQ, lonQ, bucketKm, limit, meta, siteFeed);
  const winner = await Promise.race([
    buildPromise,
    new Promise<"deadline">((resolve) => setTimeout(() => resolve("deadline"), deadlineMs)),
  ]);

  if (winner === "deadline") {
    // Cold tile + slow upstream: answer fast and warm the cache in the
    // background for the next poll (see DEFAULT_SERVE_DEADLINE_MS above).
    ctx.waitUntil(
      buildPromise
        .then(async (built) => {
          if (built) await caches.default.put(cacheKey, built.stored);
        })
        .catch(() => {}),
    );
    return errorResponse(503, "warming", { "Retry-After": "5" });
  }

  if (!winner) return errorResponse(503, "upstream_unavailable", { "Retry-After": "10" });
  await caches.default.put(cacheKey, winner.stored);
  return serve(winner.body, "MISS", meta.upstream ?? "");
}

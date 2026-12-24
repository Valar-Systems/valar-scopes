// The Bend site feed (docs/bend-site-feed.md): B1-B9. Each check has a sabotage in the doc that turns it red.
import { env, fetchMock } from "cloudflare:test";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { SCHEMA_V, normalizeReadsbAc } from "../src/schema";
import {
  BEND,
  BendFeed,
  BendStore,
  RADIUS_KM,
  WRITE_MIN_INTERVAL_MS,
  __resetSiteFeedForTests,
  covers,
  extract,
  extractRaw,
  fetchedKm,
  haversineKm,
  readSnapshot,
  type SiteFeedResponse,
  type Snapshot,
  type SnapStorage,
} from "../src/sitefeed/bend";
import { __resetBreakersForTests } from "../src/upstreams/types";
import { apiRequest, call, makeAc, pointBody } from "./helpers";

const LOL = "https://api.adsb.lol";
const R_EARTH_KM = 6371.0088;

beforeAll(() => {
  fetchMock.activate();
  fetchMock.disableNetConnect();
});
beforeEach(() => {
  __resetBreakersForTests();
  __resetSiteFeedForTests();
});
afterEach(() => fetchMock.assertNoPendingInterceptors());

/** A point `km` due north of downtown: along a meridian, haversine is exactly R * dPhi. */
function northOf(km: number): { lat: number; lon: number } {
  return { lat: BEND.lat + (km / R_EARTH_KM) * (180 / Math.PI), lon: BEND.lon };
}

/** A fake Durable Object namespace that records every request and answers with `handler`. */
function fakeNs(handler: (req: Request) => Promise<Response>) {
  const calls: { method: string; path: string; body: string }[] = [];
  const ns = {
    idFromName: (n: string) => ({ name: n }),
    get: () => ({
      fetch: async (input: RequestInfo, init?: RequestInit) => {
        const req = new Request(input, init);
        calls.push({ method: req.method, path: new URL(req.url).pathname, body: req.method === "PUT" ? await req.clone().text() : "" });
        return handler(req);
      },
    }),
  };
  return { ns: ns as unknown as DurableObjectNamespace, calls };
}

/** A fake colo cache (Map-backed), so each test owns its cache. */
function fakeCache() {
  const m = new Map<string, string>();
  return {
    match: async (k: Request) => (m.has(k.url) ? new Response(m.get(k.url)) : undefined),
    put: async (k: Request, r: Response) => void m.set(k.url, await r.text()),
  } as unknown as Cache;
}

function metricsSpy() {
  const points: { blobs?: string[] }[] = [];
  return { m: { writeDataPoint: (p: { blobs?: string[] }) => points.push(p) } as unknown as AnalyticsEngineDataset, points };
}

const sitefeedEvents = (points: { blobs?: string[] }[]) =>
  points.filter((p) => p.blobs?.[0] === "sitefeed").map((p) => p.blobs?.[1]);

// A device tile AWAY from downtown (6.9 km off), radius bucket 160 -> the upstream is asked for 89 NM.
const TILE = { lat: "44.10", lon: "-121.25" };
const UPSTREAM_PATH = `/v2/lat/${TILE.lat}/lon/${TILE.lon}/dist/89`;
const deviceReq = (limit: number) => apiRequest(`/v1/blips?lat=44.1&lon=-121.25&r=160&limit=${limit}`);
const tileCacheKey = (limit: number) =>
  new Request(`https://blips-cache.internal/v1/blips?lat=${TILE.lat}&lon=${TILE.lon}&r=160&limit=${limit}&sv=${SCHEMA_V}`);

/** 20 aircraft inside the downtown circle (none of their coordinates contain the tile's strings) + 3 outside it. */
function bendSky() {
  const inside = Array.from({ length: 20 }, (_, i) =>
    makeAc({ hex: `b${String(i).padStart(5, "0")}`, flight: `BND${i} `, lat: 44.03 + i * 0.003, lon: -121.33 + i * 0.002 }),
  );
  const outside = [
    makeAc({ hex: "f00001", lat: 45.0, lon: -121.31 }), // ~105 km north: fetched, but not in the circle
    makeAc({ hex: "f00002", lat: 44.06, lon: -122.3 }), // ~79 km west
    makeAc({ hex: "f00003", lat: 43.4, lon: -121.31 }), // ~73 km south
  ];
  return [...inside, ...outside];
}

describe("B1 geometry", () => {
  it("covers() is true at the boundary and false 1 m past it; only planes within R are kept", () => {
    const boundary = fetchedKm(80) - RADIUS_KM; // the furthest a bucket-80 tile can be from downtown
    const inside = northOf(boundary - 0.001);
    const outside = northOf(boundary + 0.001);
    expect(covers(inside.lat, inside.lon, 80)).toBe(true);
    expect(covers(outside.lat, outside.lon, 80)).toBe(false);
    expect(covers(BEND.lat, BEND.lon, 40)).toBe(false); // a 40 km bucket can never hold a 48 km circle

    const near = northOf(RADIUS_KM - 0.01);
    const far = northOf(RADIUS_KM + 0.01);
    const kept = extract([
      { hex: "aaaaaa", cs: "", lat: near.lat, lon: near.lon, altFt: 1000, gsKt: 100, trackDeg: 0, vrateFpm: 0, category: 1, ageS: 1, squawk: "" },
      { hex: "bbbbbb", cs: "", lat: far.lat, lon: far.lon, altFt: 1000, gsKt: 100, trackDeg: 0, vrateFpm: 0, category: 1, ageS: 1, squawk: "" },
    ]);
    expect(kept.map((a) => a.hex)).toEqual(["aaaaaa"]);
    expect(haversineKm(BEND.lat, BEND.lon, near.lat, near.lon)).toBeLessThan(RADIUS_KM);
  });
});

describe("the writer, on the device path", () => {
  it("B2 privacy + B3 completeness: a snapshot from a tile away from downtown carries nothing of the tile, and all 20 planes", async () => {
    fetchMock.get(LOL).intercept({ path: UPSTREAM_PATH }).reply(200, pointBody(bendSky()));
    const { ns, calls } = fakeNs(async () => new Response(null, { status: 204 }));
    const res = await call(deviceReq(5), { SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns });

    expect(res.status).toBe(200);
    expect((await res.json() as { n: number }).n).toBe(5); // the device got its own `limit`
    expect(calls).toHaveLength(1);
    expect(calls[0]!.method).toBe("PUT");
    const stored = JSON.parse(calls[0]!.body) as Snapshot & Record<string, unknown>;
    // B2: nothing but these keys, and none of the tile's text anywhere.
    expect(Object.keys(stored).sort()).toEqual(["aircraft", "source", "t"]);
    expect(calls[0]!.body).not.toContain(TILE.lat);
    expect(calls[0]!.body).not.toContain("44.1,");
    expect(calls[0]!.body).not.toContain(TILE.lon);
    expect(stored.source).toBe("adsb.lol");
    // B3: complete inside the circle, regardless of the device's limit=5; nothing from outside it.
    expect(stored.aircraft).toHaveLength(20);
    expect(stored.aircraft.every((a) => haversineKm(a.lat, a.lon, BEND.lat, BEND.lon) <= RADIUS_KM)).toBe(true);
    expect(stored.aircraft.some((a) => a.hex.startsWith("f0000"))).toBe(false);
  });

  it("B4 a Durable Object that rejects never slows or fails the device, and is counted once", async () => {
    // The switch-off response for this tile, then the same request with the feed on and its write rejecting.
    fetchMock.get(LOL).intercept({ path: UPSTREAM_PATH }).reply(200, pointBody(bendSky()));
    const off = await call(deviceReq(7), { SITE_FEED_BEND: "off" });
    const offBody = await off.text();
    await caches.default.delete(tileCacheKey(7));

    fetchMock.get(LOL).intercept({ path: UPSTREAM_PATH }).reply(200, pointBody(bendSky()));
    const { ns, calls } = fakeNs(async () => Promise.reject(new Error("durable object down")));
    const { m, points } = metricsSpy();
    const on = await call(deviceReq(7), { SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns, METRICS: m });

    expect(off.status).toBe(200);
    expect(on.status).toBe(200);
    // The bodies differ only in `t` if the clock ticked between them; compare everything else.
    const strip = (s: string) => ({ ...JSON.parse(s), t: 0 });
    expect(strip(await on.text())).toEqual(strip(offBody));
    expect(calls).toHaveLength(1);
    expect(sitefeedEvents(points)).toEqual(["write_error"]);
  });

  it("B9 the switch: off makes no Durable Object call at all; on writes", async () => {
    fetchMock.get(LOL).intercept({ path: UPSTREAM_PATH }).reply(200, pointBody(bendSky()));
    const off = fakeNs(async () => new Response(null, { status: 204 }));
    await call(deviceReq(9), { SITE_FEED_BEND: undefined, BEND_SNAPSHOT: off.ns });
    expect(off.calls).toHaveLength(0);
    expect(await readSnapshot({ ...env, SITE_FEED_BEND: undefined, BEND_SNAPSHOT: off.ns }, Date.now(), fakeCache())).toEqual({
      available: false,
      reason: "disabled",
    });

    // On, against the REAL Durable Object binding: the device's fetch writes, and the reader sees it.
    await caches.default.delete(tileCacheKey(9));
    fetchMock.get(LOL).intercept({ path: UPSTREAM_PATH }).reply(200, pointBody(bendSky()));
    await call(deviceReq(9), { SITE_FEED_BEND: "on" });
    const got = await readSnapshot({ ...env, SITE_FEED_BEND: "on" }, Date.now(), fakeCache());
    expect(got.available).toBe(true);
    if (got.available) {
      expect(got.centre).toEqual({ lat: BEND.lat, lon: BEND.lon });
      expect(got.aircraft).toHaveLength(20);
      expect(got.source).toBe("adsb.lol");
    }
  });
});

// The rule's VALUE is pinned here as a literal (10 s since 2026-11-04, Daniel; docs/bend-site-feed.md, "The 10 s
// writer throttle"), never read back from the constant -- a test that followed the constant could not fail.
describe("B5 the 10 s rule lives in storage", () => {
  it("is 10 s: a write 9.999 s later on a NEW instance is refused; 10 s later it is accepted", async () => {
    expect(WRITE_MIN_INTERVAL_MS).toBe(10_000);
    const map = new Map<string, unknown>();
    const storage: SnapStorage = {
      get: async <T>(k: string) => map.get(k) as T | undefined,
      put: async <T>(k: string, v: T) => void map.set(k, structuredClone(v)),
    };
    const snap: Snapshot = { t: 100, source: "adsb.fi", aircraft: [] };
    let now = 1_000_000;
    expect(await new BendStore(storage, () => now).write(snap)).toBe("written");
    now += 9_999;
    expect(await new BendStore(storage, () => now).write(snap)).toBe("refused_30s");
    now += 1;
    expect(await new BendStore(storage, () => now).write(snap)).toBe("written");
  });
});

// Keep the newest (Daniel, 2026-11-05; docs/bend-site-feed.md, "The feeder's night cadence, and keeping the newest"):
// a snapshot whose upstream time is strictly older than the stored one's never replaces it, on any instance.
describe("N1-N5 keep the newest snapshot", () => {
  const store = () => {
    const map = new Map<string, unknown>();
    const storage: SnapStorage = {
      get: async <T>(k: string) => map.get(k) as T | undefined,
      put: async <T>(k: string, v: T) => void map.set(k, structuredClone(v)),
    };
    return storage;
  };
  const snap = (t: number): Snapshot => ({ t, source: "adsb.fi", aircraft: [] });

  it("N1 an older t, 10 s later on a NEW instance, is refused_older, and the store still holds the newer", async () => {
    const storage = store();
    let now = 1_000_000;
    expect(await new BendStore(storage, () => now).write(snap(100))).toBe("written");
    now += 10_000;
    expect(await new BendStore(storage, () => now).write(snap(99))).toBe("refused_older");
    expect((await new BendStore(storage, () => now).read())?.t).toBe(100);
  });

  it("N2 an equal t, 10 s later, is written", async () => {
    const storage = store();
    let now = 1_000_000;
    expect(await new BendStore(storage, () => now).write(snap(100))).toBe("written");
    now += 10_000;
    expect(await new BendStore(storage, () => now).write(snap(100))).toBe("written");
  });

  it("N3 a newer t, 10 s later, is written", async () => {
    const storage = store();
    let now = 1_000_000;
    expect(await new BendStore(storage, () => now).write(snap(100))).toBe("written");
    now += 10_000;
    expect(await new BendStore(storage, () => now).write(snap(101))).toBe("written");
    expect((await new BendStore(storage, () => now).read())?.t).toBe(101);
  });

  it("N4 older AND within 10 s is refused_30s: the interval is checked first", async () => {
    const storage = store();
    let now = 1_000_000;
    expect(await new BendStore(storage, () => now).write(snap(100))).toBe("written");
    now += 5_000;
    expect(await new BendStore(storage, () => now).write(snap(99))).toBe("refused_30s");
  });

  it("N5 on the device path, a Durable Object answering 412 is counted refused_older once, never write_error", async () => {
    fetchMock.get(LOL).intercept({ path: UPSTREAM_PATH }).reply(200, pointBody(bendSky()));
    const { ns, calls } = fakeNs(async () => new Response(null, { status: 412 }));
    const { m, points } = metricsSpy();
    const res = await call(deviceReq(11), { SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns, METRICS: m });
    expect(res.status).toBe(200);
    expect(calls).toHaveLength(1);
    expect(sitefeedEvents(points)).toEqual(["refused_older"]);
  });
});

describe("the reader, BendFeed.snapshot()", () => {
  const on = (ns: DurableObjectNamespace) => ({ ...env, SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns });
  const stored = (t: number): Snapshot => ({
    t,
    source: "adsb.fi",
    aircraft: [{ hex: "abc123", cs: "X", lat: 44.06, lon: -121.3, alt_ft: 1, gs_kt: 1, track_deg: 1, vrate_fpm: 0, category: 1, seen_s: 1 }],
  });

  it("B6 no planes once the snapshot is more than 120 s old", async () => {
    const nowMs = 2_000_000_000;
    const t = Math.floor(nowMs / 1000);
    const old = fakeNs(async () => Response.json(stored(t - 121)));
    const r1 = await readSnapshot(on(old.ns), nowMs, fakeCache());
    expect(r1).toMatchObject({ available: true, age_s: 121, stale: true, aircraft: [] });
    const young = fakeNs(async () => Response.json(stored(t - 119)));
    const r2 = await readSnapshot(on(young.ns), nowMs, fakeCache());
    expect(r2).toMatchObject({ available: true, age_s: 119, stale: false });
    if (r2.available) expect(r2.aircraft).toHaveLength(1);
  });

  it("B7 reads are cached 10 s in the colo: one DO read for two calls 5 s apart, a second at 11 s", async () => {
    const nowMs = 2_000_000_000;
    const { ns, calls } = fakeNs(async () => Response.json(stored(Math.floor(nowMs / 1000))));
    const cache = fakeCache();
    await readSnapshot(on(ns), nowMs, cache);
    await readSnapshot(on(ns), nowMs + 5_000, cache);
    expect(calls.filter((c) => c.method === "GET")).toHaveLength(1);
    await readSnapshot(on(ns), nowMs + 11_000, cache);
    expect(calls.filter((c) => c.method === "GET")).toHaveLength(2);
  });

  it("B8 an empty snapshot is 'empty', and nothing is fetched from anywhere", async () => {
    const fetchSpy = vi.spyOn(globalThis, "fetch");
    const { ns, calls } = fakeNs(async () => new Response(null, { status: 404 }));
    const r = await readSnapshot(on(ns), Date.now(), fakeCache());
    expect(r).toEqual({ available: false, reason: "empty" });
    expect(calls.map((c) => `${c.method} ${c.path}`)).toEqual(["GET /get"]);
    expect(fetchSpy).not.toHaveBeenCalled();
    fetchSpy.mockRestore();
  });
});

describe("B12/B13 Bend only, credited with a link (adsb.fi's OK, Daniel 2026-10-21)", () => {
  const snapAt = (source: string): Snapshot => ({
    t: Math.floor(Date.now() / 1000),
    source,
    aircraft: [{ hex: "abc123", cs: "X", lat: 44.06, lon: -121.3, alt_ft: 1, gs_kt: 1, track_deg: 1, vrate_fpm: 0, category: 1, seen_s: 1 }],
  });

  it("B12 snapshot() takes no place, and a place passed anyway changes nothing", async () => {
    expect(BendFeed.prototype.snapshot.length).toBe(0);
    const names: string[] = [];
    const ns = {
      idFromName: (n: string) => (names.push(n), { name: n }),
      get: () => ({ fetch: async () => Response.json(snapAt("adsb.fi")) }),
    } as unknown as DurableObjectNamespace;
    const self = { env: { ...env, SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns } };
    // Portland, passed as if the method accepted a place.
    const r = await (BendFeed.prototype.snapshot as (...a: unknown[]) => Promise<SiteFeedResponse>).call(self, 45.52, -122.68);
    expect(r.available).toBe(true);
    if (r.available) {
      expect(r.centre).toEqual({ lat: BEND.lat, lon: BEND.lon });
      expect(r.radius_km).toBe(RADIUS_KM);
    }
    expect(new Set(names)).toEqual(new Set(["bend"]));
  });

  it("B13 every available answer carries the source's link", async () => {
    for (const [source, url] of [["adsb.fi", "https://adsb.fi"], ["adsb.lol", "https://adsb.lol"]] as const) {
      const { ns } = fakeNs(async () => Response.json(snapAt(source)));
      const r = await readSnapshot({ ...env, SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns }, Date.now(), fakeCache());
      expect(r).toMatchObject({ available: true, source, attribution_url: url });
    }
  });
});

describe("B14-B17 v2: t / desc / dbFlags passed through as received (Daniel, 2026-10-21)", () => {
  const V1_KEYS = ["alt_ft", "category", "cs", "gs_kt", "hex", "lat", "lon", "seen_s", "track_deg", "vrate_fpm"];

  async function storedFrom(acs: Record<string, unknown>[], limit: number) {
    fetchMock.get(LOL).intercept({ path: UPSTREAM_PATH }).reply(200, pointBody(acs));
    const { ns, calls } = fakeNs(async () => new Response(null, { status: 204 }));
    await call(deviceReq(limit), { SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns });
    expect(calls).toHaveLength(1);
    return (JSON.parse(calls[0]!.body) as Snapshot).aircraft;
  }

  it("B14 the three fields arrive exactly as the upstream sent them, null when absent, and v is 2", async () => {
    const got = await storedFrom(
      [
        makeAc({ hex: "c14001", lat: 44.06, lon: -121.31, t: "B738", desc: "BOEING 737-800", dbFlags: 1 }),
        makeAc({ hex: "c14002", lat: 44.07, lon: -121.32, t: undefined, desc: undefined, dbFlags: undefined }),
      ],
      14,
    );
    const by = Object.fromEntries(got.map((a) => [a.hex, a]));
    expect(by["c14001"]).toMatchObject({ t: "B738", desc: "BOEING 737-800", dbFlags: 1 });
    expect(by["c14002"]).toMatchObject({ t: null, desc: null, dbFlags: null });
    const { ns } = fakeNs(async () => Response.json({ t: Math.floor(Date.now() / 1000), source: "adsb.fi", aircraft: got }));
    const r = await readSnapshot({ ...env, SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns }, Date.now(), fakeCache());
    expect(r).toMatchObject({ available: true, v: 2 });
  });

  it("B15 a value of the wrong type is refused (null), never coerced", async () => {
    const got = await storedFrom([makeAc({ hex: "c15001", lat: 44.06, lon: -121.31, t: 738, desc: {}, dbFlags: "1" })], 15);
    expect(got[0]).toMatchObject({ t: null, desc: null, dbFlags: null });
  });

  it("B16 nothing unwanted: exactly the v1 keys plus t, desc, dbFlags -- no registration, no operator", async () => {
    const got = await storedFrom(
      [makeAc({ hex: "c16001", lat: 44.06, lon: -121.31, r: "N12345", ownOp: "SOMEONE LLC", t: "C172", desc: "CESSNA 172", dbFlags: 8 })],
      16,
    );
    expect(Object.keys(got[0]!).sort()).toEqual([...V1_KEYS, "dbFlags", "desc", "t"].sort());
    expect(JSON.stringify(got)).not.toContain("N12345");
    expect(JSON.stringify(got)).not.toContain("SOMEONE LLC");
  });

  it("B17 a row stored by v1 code is served with the three fields null, as v 2", async () => {
    const v1row = { t: Math.floor(Date.now() / 1000), source: "adsb.fi",
      aircraft: [{ hex: "c17001", cs: "X", lat: 44.06, lon: -121.3, alt_ft: 1, gs_kt: 1, track_deg: 1, vrate_fpm: 0, category: 1, seen_s: 1 }] };
    const { ns } = fakeNs(async () => Response.json(v1row));
    const r = await readSnapshot({ ...env, SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns }, Date.now(), fakeCache());
    expect(r).toMatchObject({ available: true, v: 2 });
    if (r.available) expect(r.aircraft[0]).toMatchObject({ t: null, desc: null, dbFlags: null });
  });
});

describe("B19 one circle test (addendum 4)", () => {
  it("extractRaw emits only complete aircraft, and agrees with extract on membership at the boundary", () => {
    const at = (km: number, hex: string) => {
      const p = northOf(km);
      return makeAc({ hex, lat: p.lat, lon: p.lon });
    };
    const raw = [at(RADIUS_KM - 0.001, "b19001"), at(RADIUS_KM - 0.00001, "b19002"), at(RADIUS_KM + 0.001, "b19003")];
    const viaRaw = extractRaw(raw);
    for (const a of viaRaw) {
      expect(typeof a.hex).toBe("string");
      expect(Number.isFinite(a.lat) && Number.isFinite(a.lon)).toBe(true);
    }
    const norm = raw.map(normalizeReadsbAc).filter((a): a is NonNullable<typeof a> => a !== null);
    expect(viaRaw.map((a) => a.hex)).toEqual(extract(norm).map((a) => a.hex));
    expect(viaRaw.map((a) => a.hex)).toEqual(["b19001", "b19002"]);
  });
});

describe("B20 LADD aircraft are shown, flags intact (Daniel's decision, 2026-10-21; addendum 5)", () => {
  it("a LADD (8) and a LADD + PIA (12) aircraft are stored and served with dbFlags unchanged", async () => {
    fetchMock.get(LOL).intercept({ path: UPSTREAM_PATH }).reply(
      200,
      pointBody([
        makeAc({ hex: "c20001", lat: 44.06, lon: -121.31, dbFlags: 8 }),
        makeAc({ hex: "c20002", lat: 44.07, lon: -121.32, dbFlags: 12 }),
      ]),
    );
    const { ns, calls } = fakeNs(async () => new Response(null, { status: 204 }));
    await call(deviceReq(20), { SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns });
    expect(calls).toHaveLength(1);
    const stored = (JSON.parse(calls[0]!.body) as Snapshot).aircraft;
    const storedBy = Object.fromEntries(stored.map((a) => [a.hex, a]));
    expect(storedBy["c20001"]?.dbFlags).toBe(8);
    expect(storedBy["c20002"]?.dbFlags).toBe(12);

    const { ns: reader } = fakeNs(async () => Response.json({ t: Math.floor(Date.now() / 1000), source: "adsb.fi", aircraft: stored }));
    const r = (await readSnapshot({ ...env, SITE_FEED_BEND: "on", BEND_SNAPSHOT: reader }, Date.now(), fakeCache())) as SiteFeedResponse;
    expect(r).toMatchObject({ available: true });
    const servedBy = Object.fromEntries((r as Extract<SiteFeedResponse, { available: true }>).aircraft.map((a) => [a.hex, a]));
    expect(servedBy["c20001"]?.dbFlags).toBe(8);
    expect(servedBy["c20002"]?.dbFlags).toBe(12);
  });
});

// P-MF1, P-MF2a/b, P-MF5, P-MF5b, P-MF6: the malformed-flags marker (the malformed-flags registration, with
// Addenda 1 and 2; the owner's rulings of 2026-11-25 22:38Z). The Worker is the last stage that can tell
// "readsb left dbFlags out" (0) from "it sent a value that is not one of the four bits": passThrough turns both into
// null, so a malformed value carries `dbFlagsBad: true` beside its null. Positions are computed at runtime.
describe("P-MF the malformed-flags marker, its per-write count and its /healthz reader", () => {
  const V1_KEYS = ["alt_ft", "category", "cs", "gs_kt", "hex", "lat", "lon", "seen_s", "track_deg", "vrate_fpm"];
  // F1-F13: [cell, the raw record's dbFlags part, the served dbFlags]. F1 has NO dbFlags key at all.
  const CELLS: Array<[string, Record<string, unknown>, number | null]> = [
    ["F1", {}, null], ["F2", { dbFlags: 0 }, 0], ["F3", { dbFlags: 4 }, 4], ["F4", { dbFlags: 8 }, 8],
    ["F5", { dbFlags: 15 }, 15], ["F6", { dbFlags: 2 }, 2], ["F7", { dbFlags: -1 }, null], ["F8", { dbFlags: "8" }, null],
    ["F9", { dbFlags: 4.5 }, null], ["F10", { dbFlags: null }, null], ["F11", { dbFlags: 16 }, null],
    ["F12", { dbFlags: true }, null], ["F13", { dbFlags: 2147483648 }, null],
  ];
  const MARKED = ["F7", "F8", "F9", "F10", "F11", "F12", "F13"];
  const hexOf = (cell: string) => `b2a1${cell.slice(1).padStart(2, "0")}`;
  const cellOf = Object.fromEntries(CELLS.map(([c]) => [hexOf(c), c]));
  const rawCells = () =>
    CELLS.map(([c, part], i) => {
      const p = northOf(1 + i);
      const { dbFlags: _none, ...base } = makeAc({ hex: hexOf(c), flight: `TST${150 + i} `, lat: p.lat, lon: p.lon });
      return { ...base, ...part };
    });

  it("P-MF1 the writer: exactly F7-F13 marked; served dbFlags as the table; a marked row is B16's keys + dbFlagsBad", () => {
    const raw = rawCells();
    expect("dbFlags" in raw[0]!).toBe(false); // the plant: F1 really has no key
    const got = extractRaw(raw) as unknown as Array<Record<string, unknown>>;
    expect(got.map((a) => cellOf[a.hex as string])).toEqual(CELLS.map(([c]) => c));
    expect(got.filter((a) => a.dbFlagsBad === true).map((a) => cellOf[a.hex as string])).toEqual(MARKED);
    expect(got.filter((a) => "dbFlagsBad" in a && a.dbFlagsBad !== true)).toEqual([]); // written only when true
    expect(Object.fromEntries(got.map((a) => [cellOf[a.hex as string], a.dbFlags]))).toEqual(
      Object.fromEntries(CELLS.map(([c, , served]) => [c, served])),
    );
    for (const a of got) {
      const cell = cellOf[a.hex as string]!;
      expect(Object.keys(a).sort(), cell).toEqual(
        [...V1_KEYS, "dbFlags", "desc", "t", ...(MARKED.includes(cell) ? ["dbFlagsBad"] : [])].sort(),
      );
    }
  });

  // Three well-formed rows (keys present: 0, 4, 8) and one more, through the real device path to a DO answering 204.
  const fourth = (part: Record<string, unknown>) => {
    const rows = [0, 4, 8].map((f, i) => {
      const p = northOf(2 + i);
      return makeAc({ hex: `b2a20${i}`, flight: `TST16${i} `, lat: p.lat, lon: p.lon, dbFlags: f });
    });
    const p = northOf(6);
    const { dbFlags: _none, ...base } = makeAc({ hex: "b2a2a9", flight: "TST169 ", lat: p.lat, lon: p.lon });
    return [...rows, { ...base, ...part }];
  };
  async function written(acs: Record<string, unknown>[], limit: number) {
    fetchMock.get(LOL).intercept({ path: UPSTREAM_PATH }).reply(200, pointBody(acs));
    const { ns, calls } = fakeNs(async () => new Response(null, { status: 204 }));
    const { m, points } = metricsSpy();
    await call(deviceReq(limit), { SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns, METRICS: m });
    expect(calls).toHaveLength(1);
    const stored = (JSON.parse(calls[0]!.body) as Snapshot).aircraft as unknown as Array<Record<string, unknown>>;
    const flags = (points as Array<{ blobs?: string[]; doubles?: number[] }>)
      .filter((p) => p.blobs?.[0] === "sitefeed" && p.blobs?.[1] === "dbflags_bad")
      .map((p) => p.doubles);
    return { stored, flags };
  }

  it("P-MF2a the registered red: a raw dbFlags \"8\" -> marker true, and the write's point is [bad 1, n 4]", async () => {
    const acs = fourth({ dbFlags: "8" });
    const { stored, flags } = await written(acs, 41);
    expect(stored.find((a) => a.hex === "b2a2a9")?.dbFlagsBad).toBe(true);
    expect(flags).toEqual([[1, 4]]);
  });

  it("P-MF2b CONTROL: the same record with its dbFlags key REMOVED -> no marker, and the point is still written: [0, 4]", async () => {
    const acs = fourth({});
    expect("dbFlags" in acs[3]!).toBe(false); // the plant applied
    const { stored, flags } = await written(acs, 42);
    const row = stored.find((a) => a.hex === "b2a2a9");
    expect(row).toBeDefined();
    expect("dbFlagsBad" in row!).toBe(false);
    expect(flags).toEqual([[0, 4]]);
  });

  // The reader. /healthz's `sitefeed` block, from a stored snapshot planted DIRECTLY in the DO stub: it never goes
  // through the writer, so this grades the reader alone. The colo cache key is cleared so no other test's read leaks in.
  const COLO_KEY = "https://sitefeed.internal/bend/v1";
  const healthz = async (ns: DurableObjectNamespace) => {
    await caches.default.delete(new Request(COLO_KEY));
    const res = await call(new Request("https://proxy.test/healthz"), { SITE_FEED_BEND: "on", BEND_SNAPSHOT: ns });
    await caches.default.delete(new Request(COLO_KEY));
    return { status: res.status, body: (await res.json()) as { sitefeed?: Record<string, unknown> } };
  };

  it("P-MF5 /healthz's sitefeed block over a planted snapshot of four rows, one marked: n 4, dbFlagsBad 1, flat", async () => {
    const rows = [0, 4, 8, null].map((f, i) => {
      const p = northOf(3 + i);
      return {
        hex: `b2a50${i}`, cs: `TST17${i}`, lat: p.lat, lon: p.lon, alt_ft: 1000, gs_kt: 100, track_deg: 0, vrate_fpm: 0,
        category: 1, seen_s: 1, t: "C172", desc: "CESSNA 172", dbFlags: f, ...(f === null ? { dbFlagsBad: true } : {}),
      };
    });
    const { ns } = fakeNs(async () => Response.json({ t: Math.floor(Date.now() / 1000) - 3, source: "adsb.fi", aircraft: rows }));
    const { status, body } = await healthz(ns);
    expect(status).toBe(200);
    expect(body.sitefeed).toMatchObject({ available: true, stale: false, n: 4, dbFlagsBad: 1 });
    expect(Object.keys(body.sitefeed ?? {}).sort()).toEqual(["age_s", "available", "dbFlagsBad", "n", "stale"]);
    expect(body.sitefeed?.age_s as number).toBeGreaterThanOrEqual(3);
    expect(body.sitefeed?.age_s as number).toBeLessThan(10);
    expect(JSON.stringify(body.sitefeed)).not.toMatch(/\[|"commit"/); // flat, for index.ts's two readers
  });

  it("P-MF5b a DO that throws never fails /healthz: 200, and sitefeed reads read_error", async () => {
    const { ns } = fakeNs(async () => Promise.reject(new Error("durable object down")));
    const { status, body } = await healthz(ns);
    expect(status).toBe(200);
    expect(body.sitefeed).toEqual({ available: false, reason: "read_error" });
  });

  it("P-MF6 M5 stays true: a position 90 s old never reaches the snapshot (schema.ts drops it before the write)", () => {
    const p = northOf(5);
    const fresh = makeAc({ hex: "b2a601", lat: p.lat, lon: p.lon, seen_pos: 2 });
    const stale = makeAc({ hex: "b2a602", lat: p.lat, lon: p.lon, seen_pos: 90 });
    expect(extractRaw([fresh, stale]).map((a) => a.hex)).toEqual(["b2a601"]);
  });
});

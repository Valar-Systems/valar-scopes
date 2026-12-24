// The site feed's own ask (src/sitefeed/bend.ts, docs/bend-site-feed.md "Our own ask"): T1-T17. Every row was seen red
// once, against a planted mistake or against the code before the ask existed; the doc names each one.
import { env, runInDurableObject } from "cloudflare:test";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import toml from "../wrangler.toml?raw";
import {
  ASK_MIN_INTERVAL_MS, ASK_PAUSE_4XX_MS, BEND, BendAsker, BendStore, READER_WAIT_MS, __resetSiteFeedForTests, askEnabled,
  bendWriter, extractRaw, readSnapshot, sitefeedHealth, type AskRow, type Snapshot, type SnapStorage,
} from "../src/sitefeed/bend";
import type { Env } from "../src/types";
import { feedHealth } from "../src/upstreams/chain";
import { __resetBreakersForTests, breakerRecord, feedHeld, holdFeed } from "../src/upstreams/types";
import { makeAc } from "./helpers";

const KEY = "made-up-key-for-tests";
const RELAY = "made-up-relay-key";
const BASE = "https://data.example.test/api";
const URL_WANTED = `${BASE}/v2/lat/44.06/lon/-121.31/dist/29`;
const T0 = 1_800_000_000_000;

/** Everything the ask needs, and the switch on. */
const on = (over: Record<string, unknown> = {}): Env =>
  ({
    ...env, SITE_FEED_BEND: "on", SITE_FEED_BEND_ASK: "on", UPSTREAM_ADSB_FI_ENABLED: "true",
    UPSTREAM_ADSB_FI_DATA_BASE: BASE, ADSBFI_API_KEY: KEY, RELAY_KEY: RELAY, METRICS: undefined, ...over,
  }) as unknown as Env;

const plane = (over: Record<string, unknown> = {}) => makeAc({ hex: "b2a001", flight: "TST1 ", lat: 44.1, lon: -121.3, ...over });
const body = (nowMs: number, ac: unknown[] = [plane()]) => Response.json({ ac, msg: "No error", now: nowMs, total: ac.length });

function mapStorage(): SnapStorage & { m: Map<string, unknown> } {
  const m = new Map<string, unknown>();
  return { m, get: async <T>(k: string) => structuredClone(m.get(k)) as T | undefined, put: async (k, v) => void m.set(k, structuredClone(v)) };
}
function fakeCache() {
  const m = new Map<string, string>();
  return {
    m,
    match: async (k: Request) => (m.has(k.url) ? new Response(m.get(k.url)) : undefined),
    put: async (k: Request, r: Response) => void m.set(k.url, await r.text()),
  } as unknown as Cache & { m: Map<string, string> };
}

let fetched: { url: string; init: RequestInit; at: number }[] = [];
const clock = { t: T0 };
/** Every request leaves through here; `answer` is what adsb.fi says. */
function upstream(answer: (n: number, init: RequestInit) => Response | Promise<Response>) {
  vi.spyOn(globalThis, "fetch").mockImplementation(async (input: RequestInfo | URL, init: RequestInit = {}) => {
    fetched.push({ url: String(input instanceof Request ? input.url : input), init, at: clock.t });
    return answer(fetched.length, init);
  });
}
const asker = (storage: SnapStorage, e: Env = on()) =>
  new BendAsker(e, storage, () => clock.t, async (ms) => void (clock.t += ms));
const stored = (s: SnapStorage) => new BendStore(s).read();

/** The holder's own logic behind the reader's real path: colo cache -> namespace -> asker -> store, on the made-up clock. */
function wired(e: Env, storage: SnapStorage) {
  const urls: string[] = [];
  const a = asker(storage, e);
  const ns = {
    idFromName: (n: string) => ({ name: n }),
    get: () => ({
      fetch: async (u: string) => {
        urls.push(u);
        if (u.includes("ask")) await a.ask();
        const s = await stored(storage);
        return s ? Response.json(s) : new Response(null, { status: 404 });
      },
    }),
  };
  return { e: { ...e, BEND_SNAPSHOT: ns } as unknown as Env, urls };
}

beforeEach(() => {
  fetched = [];
  clock.t = T0;
  __resetSiteFeedForTests();
  __resetBreakersForTests();
});
afterEach(() => vi.restoreAllMocks());

/** The real Durable Object, real storage, with settings of our choosing. */
const inDO = <R>(name: string, e: Env, f: (o: { fetch(r: Request): Promise<Response> }, s: SnapStorage) => Promise<R>): Promise<R> => {
  const ns = env.BEND_SNAPSHOT as DurableObjectNamespace;
  return runInDurableObject(ns.get(ns.idFromName(name)), async (instance, state) => {
    (instance as unknown as { env: Env }).env = e;
    return f(instance as unknown as { fetch(r: Request): Promise<Response> }, state.storage as unknown as SnapStorage);
  });
};
const GET = (q = "") => new Request(`https://bend-snapshot.internal/get${q}`);

describe("T1/T2 the switch, and everything it needs", () => {
  const offs: [string, Record<string, unknown>][] = [
    ["missing", { SITE_FEED_BEND_ASK: undefined }], ["off", { SITE_FEED_BEND_ASK: "off" }], ["true", { SITE_FEED_BEND_ASK: "true" }],
    ["ON", { SITE_FEED_BEND_ASK: "ON" }], ["the feed itself off", { SITE_FEED_BEND: "off" }],
    ["no key", { ADSBFI_API_KEY: undefined }], ["an empty key", { ADSBFI_API_KEY: "" }],
    ["no data address", { UPSTREAM_ADSB_FI_DATA_BASE: undefined }], ["adsb.fi off", { UPSTREAM_ADSB_FI_ENABLED: "false" }],
  ];
  it("CONTROL: with all of it, one request", async () => {
    upstream(() => body(T0));
    expect(askEnabled(on())).toBe(true);
    await asker(mapStorage()).ask();
    expect(fetched).toHaveLength(1);
  });
  it.each(offs)("%s: nobody is asked, by the asker and by the real Durable Object, and nothing is stored about a try", async (label, over) => {
    upstream(() => body(T0));
    const e = on(over);
    expect(askEnabled(e)).toBe(false);
    const s = mapStorage();
    await asker(s, e).ask();
    expect(s.m.size).toBe(0);
    const r = await inDO(`t1-${label}`, e, async (o, st) => {
      const res = await o.fetch(GET("?ask=1"));
      return { status: res.status, ask: res.headers.get("X-Ask"), row: await st.get("ask") };
    });
    expect(r).toEqual({ status: 404, ask: null, row: undefined });
    expect(fetched).toHaveLength(0);
  });
  it("off: the reader's request, its cache entry and its answer are exactly main's", async () => {
    const snap: Snapshot = { t: T0 / 1000 - 5, source: "adsb.fi", aircraft: extractRaw([plane()]) };
    const s = mapStorage();
    await new BendStore(s, () => clock.t).write(snap);
    const w = wired(on({ SITE_FEED_BEND_ASK: undefined }), s);
    const cache = fakeCache();
    const r = await readSnapshot(w.e, T0, cache);
    expect(w.urls).toEqual(["https://bend-snapshot.internal/get"]);
    expect([...cache.m]).toEqual([["https://sitefeed.internal/bend/v1", JSON.stringify({ cachedAt: T0, snap })]]);
    expect(r).toMatchObject({ available: true, v: 2, t: snap.t, age_s: 5, source: "adsb.fi", radius_km: 48.28, centre: BEND });
    await readSnapshot(w.e, T0 + 9_999, cache);
    expect(w.urls).toHaveLength(1); // still the 10 s cache
    await sitefeedHealth(w.e, T0 + 9_999, cache);
    expect(w.urls).toHaveLength(1); // and still one entry for both kinds of read
  });
});

describe("T3/T4 one request per 10 s, for all readers together", () => {
  it("T3 fifty readers at once: one request, fifty equal answers", async () => {
    upstream(async () => (await new Promise((r) => setTimeout(r, 20)), body(T0)));
    const w = wired(on(), mapStorage());
    const all = await Promise.all(Array.from({ length: 50 }, () => readSnapshot(w.e, T0, fakeCache()))); // fifty colos
    expect(w.urls).toHaveLength(50);
    expect(fetched).toHaveLength(1);
    expect(new Set(all.map((x) => JSON.stringify(x))).size).toBe(1);
    expect(all[0]).toMatchObject({ available: true, stale: false });
  });
  it.each([[8_900, 1, T0 + 8_900], [9_200, 2, T0 + 10_000], [10_000, 2, T0 + 10_000]])(
    "T4 a second reader after %i ms, through the colo cache: %i requests in all", async (ms, n, atEnd) => {
      upstream(() => body(clock.t));
      const w = wired(on(), mapStorage());
      const cache = fakeCache();
      await readSnapshot(w.e, clock.t, cache);
      clock.t = T0 + ms;
      const r = await readSnapshot(w.e, clock.t, cache);
      expect(fetched).toHaveLength(n);
      expect(clock.t).toBe(atEnd);
      if (n === 2) expect(r).toMatchObject({ t: (T0 + 10_000) / 1000 });
      if (n === 2) expect(fetched[1].at - fetched[0].at).toBeGreaterThanOrEqual(ASK_MIN_INTERVAL_MS);
    });
  it("T4b twenty readers after 9.2 s: one more request", async () => {
    upstream(() => body(clock.t));
    const w = wired(on(), mapStorage());
    await readSnapshot(w.e, clock.t, fakeCache());
    clock.t = T0 + 9_200;
    await Promise.all(Array.from({ length: 20 }, () => readSnapshot(w.e, clock.t, fakeCache())));
    expect(fetched).toHaveLength(2);
  });
  // The rhythm only: this reader has no 1.5 s limit (T8 is that rule's). With it, a request that takes longer hands this
  // read the picture of one round before, which is new to the reader too.
  it("T4c a reader every 10.0 s, each request taking 2.5 s: a new picture on every read, never two starts within 10 s", async () => {
    upstream(() => {
      const t = clock.t;
      clock.t += 2_500;
      return body(t);
    });
    const w = wired(on(), mapStorage());
    const cache = fakeCache();
    const ts: number[] = [];
    for (let i = 0; i < 30; i++) {
      clock.t = Math.max(clock.t, T0 + i * 10_000);
      const r = await readSnapshot(w.e, T0 + i * 10_000, cache);
      if (r.available) ts.push(r.t);
    }
    expect(new Set(ts).size).toBe(30);
    for (let i = 1; i < fetched.length; i++) expect(fetched[i].at - fetched[i - 1].at).toBeGreaterThanOrEqual(ASK_MIN_INTERVAL_MS);
  });
  it("T4d a last try or a pause stored as later than now never blocks", async () => {
    upstream(() => body(clock.t));
    const s = mapStorage();
    await s.put<AskRow>("ask", { at: T0 + 3_600_000, pausedUntil: T0 + 3_660_000, outcome: "http_429" });
    await asker(s).ask();
    expect(fetched).toHaveLength(1);
  });
});

describe("T5-T7 a failed try counts as a try", () => {
  const kinds: [string, () => Response | Promise<Response>, string][] = [
    ["500", () => new Response("no", { status: 500 }), "http_500"],
    ["a network error", () => Promise.reject(new TypeError("made up")), "error"],
  ];
  it.each(kinds)("T5/T7 %s: no second try, none on a NEW instance 5 s later, one after 10 s; the old picture stays", async (_l, bad, outcome) => {
    const s = mapStorage();
    const old: Snapshot = { t: T0 / 1000 - 30, source: "adsb.fi", aircraft: extractRaw([plane()]) };
    await new BendStore(s, () => T0 - 30_000).write(old);
    upstream(bad);
    await asker(s).ask();
    expect(fetched).toHaveLength(1);
    expect(await s.get<AskRow>("ask")).toEqual({ at: T0, pausedUntil: 0, outcome });
    expect(await stored(s)).toEqual(old);
    clock.t = T0 + 5_000;
    await asker(s).ask();
    expect(fetched).toHaveLength(1);
    clock.t = T0 + 10_000;
    await asker(s).ask();
    expect(fetched).toHaveLength(2);
  });
  it("T5b the try is stored BEFORE the request leaves", async () => {
    const s = mapStorage();
    let seen: unknown;
    upstream(async () => ((seen = await s.get("ask")), body(T0)));
    await asker(s).ask();
    expect(seen).toEqual({ at: T0, pausedUntil: 0, outcome: "started" });
  });
  it.each([400, 401, 403, 404, 429])("T6 %i: no second try, none for 60 s, then one; the devices' feed is neither held nor broken", async (status) => {
    const s = mapStorage();
    upstream(() => new Response("no", { status }));
    await asker(s).ask();
    expect(fetched).toHaveLength(1);
    expect(feedHeld("adsb_fi")).toBe(false);
    expect(feedHealth(on()).find((f) => f.id === "adsb_fi")).toMatchObject({ enabled: true, state: "closed" });
    clock.t = T0 + ASK_PAUSE_4XX_MS - 1_001;
    await asker(s).ask();
    expect(fetched).toHaveLength(1);
    clock.t = T0 + ASK_PAUSE_4XX_MS;
    await asker(s).ask();
    expect(fetched).toHaveLength(2);
  });
  it("T6b nor the other way round: the devices' feed held and its breaker open, and a reader still gets a picture", async () => {
    holdFeed("adsb_fi", 60_000);
    for (let i = 0; i < 3; i++) breakerRecord("adsb_fi", false);
    upstream(() => body(T0));
    const s = mapStorage();
    await asker(s).ask();
    expect(await stored(s)).toMatchObject({ t: T0 / 1000 });
  });
});

describe("T8 a slow answer (the real Durable Object, real time)", () => {
  it("the reader waits 1.5 s at most and gets the old picture, which no cache keeps; the next one gets the new one", async () => {
    const t = Date.now();
    let end!: () => void;
    const answered = new Promise<void>((r) => (end = r));
    upstream(async () => (await new Promise((r) => setTimeout(r, 2_600)), end(), body(t)));
    await inDO("t8", on(), async (o, s) => {
      await new BendStore(s).write({ t: Math.floor(t / 1000) - 40, source: "adsb.fi", aircraft: [] });
      const ns = { idFromName: (n: string) => n, get: () => ({ fetch: (u: string) => o.fetch(new Request(u)) }) };
      const e = on({ BEND_SNAPSHOT: ns });
      const cache = fakeCache();
      const r1 = await readSnapshot(e, Date.now(), cache);
      const took = Date.now() - t;
      expect(r1).toMatchObject({ available: true, t: Math.floor(t / 1000) - 40 });
      expect(took).toBeGreaterThanOrEqual(READER_WAIT_MS - 50);
      expect(took).toBeLessThan(READER_WAIT_MS + 700);
      expect(cache.m.size).toBe(0);
      await answered;
      await new Promise((r) => setTimeout(r, 50));
      const r2 = await readSnapshot(e, Date.now(), cache);
      expect(r2).toMatchObject({ available: true, t: Math.floor(t / 1000), stale: false });
      expect(cache.m.size).toBe(1);
      expect(fetched).toHaveLength(1);
    });
  });
  it("both waits together: a reader 0.9 s early, then a hanging request, still at most 1.5 s", async () => {
    upstream(() => new Promise((r) => setTimeout(() => r(body(Date.now())), 2_000)));
    await inDO("t8b", on(), async (o, s) => {
      await s.put<AskRow>("ask", { at: Date.now() - 9_100, pausedUntil: 0, outcome: "ok" });
      const t = Date.now();
      await o.fetch(GET("?ask=1"));
      expect(Date.now() - t).toBeLessThan(READER_WAIT_MS + 700);
      await new Promise((r) => setTimeout(r, 1_800));
      expect(fetched).toHaveLength(1);
    });
  });
  it("T16 a device's write, sent while a request hangs, is stored at once", async () => {
    let go!: () => void;
    const gate = new Promise<void>((r) => (go = r));
    upstream(async () => (await gate, body(Date.now())));
    await inDO("t16", on(), async (o, s) => {
      const reader = o.fetch(GET("?ask=1"));
      while (!fetched.length) await new Promise((r) => setTimeout(r, 5));
      const t = Date.now();
      const put = await o.fetch(new Request("https://bend-snapshot.internal/put", {
        method: "PUT", body: JSON.stringify({ t: Math.floor(t / 1000), source: "adsb.lol", aircraft: [] }),
      }));
      expect(put.status).toBe(204);
      expect(Date.now() - t).toBeLessThan(300);
      expect(await stored(s)).toMatchObject({ source: "adsb.lol" });
      go();
      await reader;
    });
  });
});

describe("T9-T11 what is stored", () => {
  const old: Snapshot = { t: T0 / 1000 - 30, source: "adsb.fi", aircraft: extractRaw([plane()]) };
  const bad: [string, () => Response, string][] = [
    ["no list", () => Response.json({ now: T0 }), "shape"],
    ["the open API's old layout", () => Response.json({ now: T0 / 1000, aircraft: [plane()] }), "shape"],
    ["a clock in seconds", () => body(T0 / 1000), "shape"],
    ["no clock", () => Response.json({ ac: [plane()] }), "shape"],
    ["a clock 61 s ahead", () => body(T0 + 61_000), "shape"],
    ["null", () => Response.json(null), "shape"],
    ["a page instead of JSON", () => new Response("<html>", { headers: { "Content-Type": "text/html" } }), "error"],
    ["a redirect", () => new Response(null, { status: 302, headers: { Location: "https://elsewhere.example.test/" } }), "http_302"],
  ];
  it.each(bad)("T9 %s: a failure, never an empty sky; the stored picture is unchanged", async (_l, res, outcome) => {
    const s = mapStorage();
    await new BendStore(s, () => T0 - 30_000).write(old);
    upstream(res);
    await asker(s).ask();
    expect(await s.get<AskRow>("ask")).toMatchObject({ outcome });
    expect(await stored(s)).toEqual(old);
    expect(fetched[0].init.redirect).toBe("manual");
  });
  it("T9b a clock 50 s ahead is taken", async () => {
    const s = mapStorage();
    upstream(() => body(T0 + 50_000));
    await asker(s).ask();
    expect(await stored(s)).toMatchObject({ t: T0 / 1000 + 50 });
  });
  it("T10 a proper answer with no aircraft is stored as that", async () => {
    const s = mapStorage();
    await new BendStore(s, () => T0 - 30_000).write(old);
    upstream(() => body(T0, []));
    await asker(s).ask();
    expect(await stored(s)).toEqual({ t: T0 / 1000, source: "adsb.fi", aircraft: [] });
  });
  it.each([[-1, false], [0, true], [1, true]])("T11 a picture %i s newer than one a device stored 2 s ago: taken %s", async (d, taken) => {
    const s = mapStorage();
    const theirs: Snapshot = { t: T0 / 1000 - 2, source: "adsb.lol", aircraft: [] };
    await new BendStore(s, () => T0 - 2_000).write(theirs);
    upstream(() => body((theirs.t + d) * 1000));
    await asker(s).ask();
    expect((await stored(s))?.source).toBe(taken ? "adsb.fi" : "adsb.lol");
  });
});

describe("T12 the privacy marks", () => {
  const p = (i: number, over: Record<string, unknown>) => plane({ hex: `b2a10${i}`, lat: 44.0 + i * 0.01, ...over });
  const sky = [
    p(0, { dbFlags: 0 }), p(1, { dbFlags: 1 }), p(2, { dbFlags: 4 }), p(3, { dbFlags: 8 }), p(4, { dbFlags: 12 }), p(5, {}),
    p(6, { dbFlags: "8" }), p(7, { dbFlags: 16 }), p(8, { t: "C172", desc: "CESSNA 172", r: "N00000", ownOp: "NOBODY" }),
    plane({ hex: "b2a1ff", lat: 45.2 }), // outside the circle
  ];
  it("the same records, by a device and by our own ask, are stored identically", async () => {
    const dev = mapStorage();
    const waits: Promise<unknown>[] = [];
    const ns = {
      idFromName: (n: string) => n,
      get: () => ({ fetch: async (_u: string, i: RequestInit) => (await new BendStore(dev).write(JSON.parse(String(i.body))), new Response(null, { status: 204 })) }),
    };
    const ctx = { waitUntil: (x: Promise<unknown>) => void waits.push(x) } as unknown as ExecutionContext;
    bendWriter(on({ BEND_SNAPSHOT: ns }), ctx, "44.10", "-121.25", 160)!(sky, "adsb_fi", T0);
    await Promise.all(waits);
    const own = mapStorage();
    upstream(() => body(T0, sky));
    await asker(own).ask();
    const a = await stored(own);
    expect(a?.aircraft).toHaveLength(9); // control: something was compared
    expect(a).toEqual(await stored(dev));
    expect(a?.aircraft.map((x) => [x.dbFlags, x.dbFlagsBad])).toEqual([
      [0, undefined], [1, undefined], [4, undefined], [8, undefined], [12, undefined], [null, undefined], [null, true], [null, true], [null, undefined],
    ]);
  });
  it("a record without any mark key is served exactly as today: dbFlags null, and no damaged mark", async () => {
    upstream(() => body(T0, [plane()]));
    const w = wired(on(), mapStorage());
    const r = await readSnapshot(w.e, T0, fakeCache());
    expect(r.available && r.aircraft).toEqual(extractRaw([plane()]));
    const row = (r.available && r.aircraft[0]) as unknown as Record<string, unknown>;
    expect(row.dbFlags).toBeNull();
    expect(Object.keys(row).sort()).toEqual(
      ["alt_ft", "category", "cs", "dbFlags", "desc", "gs_kt", "hex", "lat", "lon", "seen_s", "t", "track_deg", "vrate_fpm"]);
  });
  it("what the consumers check stays: source, link, radius, centre, v", async () => {
    upstream(() => body(T0));
    const r = await readSnapshot(wired(on(), mapStorage()).e, T0, fakeCache());
    expect(r).toMatchObject({ v: 2, source: "adsb.fi", attribution_url: "https://adsb.fi", radius_km: 48.28, centre: { lat: 44.06, lon: -121.31 } });
  });
});

describe("T13 /healthz never asks", () => {
  it("twenty health checks: no request, and none of them fills the visitors' cache", async () => {
    upstream(() => body(clock.t));
    const w = wired(on(), mapStorage());
    const cache = fakeCache();
    for (let i = 0; i < 20; i++) expect(await sitefeedHealth(w.e, T0 + i * 11_000, cache)).toEqual({ available: false, reason: "empty" });
    expect(fetched).toHaveLength(0);
    clock.t = T0 + 19 * 11_000 + 1;
    expect(await readSnapshot(w.e, clock.t, cache)).toMatchObject({ available: true, stale: false }); // right after one
    expect(fetched).toHaveLength(1);
  });
  it("it says how the last try ended and how long ago, flat, and only with the ask on", async () => {
    upstream(() => new Response("no", { status: 429 }));
    const t = Date.now();
    await inDO("t13", on(), async (o) => {
      await o.fetch(GET("?ask=1"));
      const ns = { idFromName: (n: string) => n, get: () => ({ fetch: (u: string) => o.fetch(new Request(u)) }) };
      const h = await sitefeedHealth(on({ BEND_SNAPSHOT: ns }), t + 7_900, fakeCache());
      expect(h).toMatchObject({ available: false, reason: "empty", ask: "http_429" });
      expect(h.ask_s).toBeGreaterThanOrEqual(6);
      expect(h.ask_s).toBeLessThanOrEqual(7);
      const off = await sitefeedHealth(on({ BEND_SNAPSHOT: ns, SITE_FEED_BEND_ASK: "off" }), t, fakeCache());
      expect(Object.keys(off).sort()).not.toContain("ask_s");
    });
  });
});

describe("T14/T15 the key, the address, the counts", () => {
  it("the devices' own address and headers; the relay key is not sent; the key is in that one header and nowhere else", async () => {
    const said: string[] = [];
    for (const m of ["log", "warn", "error", "info", "debug"] as const) vi.spyOn(console, m).mockImplementation((...a) => void said.push(a.map(String).join(" ")));
    const points: unknown[] = [];
    const s = mapStorage();
    const answers = [
      () => body(clock.t, [plane({ dbFlags: 1 }), plane({ hex: "b2a002", dbFlags: 8 }), plane({ hex: "b2a003", dbFlags: "8" }), plane({ hex: "b2a004" })]),
      () => new Response(`refused ${KEY}`, { status: 401 }), () => new Response(KEY), () => Promise.reject(new Error(`Key ${KEY} ${URL_WANTED}`)),
    ];
    upstream((n) => answers[n - 1]());
    const e = on({ METRICS: { writeDataPoint: (p: unknown) => points.push(p) } });
    for (let i = 0; i < 4; i++) {
      await asker(s, e).ask();
      clock.t += 60_000;
    }
    expect(fetched.map((f) => f.url)).toEqual(Array(4).fill(URL_WANTED));
    for (const f of fetched) {
      const h = f.init.headers as Record<string, string>;
      expect(Object.keys(h).sort()).toEqual(["Authorization", "User-Agent"]);
      expect(h.Authorization).toBe(`Key ${KEY}`); // control: it really is there
    }
    expect(said).toHaveLength(4);
    expect(points).toHaveLength(5); // four tries, one stored picture
    for (const text of [...said, JSON.stringify(points), JSON.stringify([...s.m])]) {
      expect(text).not.toContain(KEY);
      expect(text).not.toContain(RELAY);
      expect(text).not.toContain("data.example.test");
    }
    expect(said.map((x) => JSON.parse(x).evt)).toEqual(Array(4).fill("sitefeed_ask")); // never "upstream", the devices' own
    expect(JSON.parse(said[0])).toEqual({ evt: "sitefeed_ask", outcome: "ok", ms: 0, age_s: 0, n: 4, marked: 2, mil: 1, pia: 0, ladd: 1, bad: 1 });
    expect((points as { blobs: string[] }[]).map((x) => x.blobs)).toEqual([
      ["sitefeed", "dbflags_bad"], ["sitefeed", "ask_ok"], ["sitefeed", "ask_http_401"], ["sitefeed", "ask_error"], ["sitefeed", "ask_error"],
    ]);
  });
  it("T14b each try's row carries its numbers, so nobody needs a live log: [1, ms, age_s, n, mil, pia, ladd, bad]; a failed one [1, ms]", async () => {
    const points: { blobs: string[]; doubles: number[]; indexes: string[] }[] = [];
    const e = on({ METRICS: { writeDataPoint: (p: (typeof points)[0]) => points.push(p) } });
    const sky = [1, 4, 8, 8, 12, "8", undefined].map((dbFlags, i) => plane({ hex: `b2a20${i}`, ...(dbFlags === undefined ? {} : { dbFlags }) }));
    upstream((n) => {
      clock.t += 700;
      return n === 1 ? body(clock.t - 3_000, sky) : new Response("no", { status: 503 });
    });
    const s = mapStorage();
    await asker(s, e).ask();
    clock.t += 20_000;
    await asker(s, e).ask();
    expect(points.filter((p) => p.blobs[1].startsWith("ask_"))).toEqual([
      { blobs: ["sitefeed", "ask_ok"], doubles: [1, 700, 3, 7, 1, 2, 3, 1], indexes: ["sitefeed"] },
      { blobs: ["sitefeed", "ask_http_503"], doubles: [1, 700], indexes: ["sitefeed"] },
    ]);
  });
  it("T14c a refusal's text is not read: its body is ended", async () => {
    let ended = false;
    upstream(() => new Response(new ReadableStream({ cancel: () => void (ended = true) }), { status: 500 }));
    const s = mapStorage();
    await asker(s).ask();
    expect(ended).toBe(true);
    expect(await s.get<AskRow>("ask")).toMatchObject({ outcome: "http_500" });
  });
});

describe("T17 the settings", () => {
  const block = (name: string): string[] => {
    const lines = toml.split(/\r?\n/);
    const at = lines.findIndex((l) => l.trim() === `[${name}]`);
    const end = lines.findIndex((l, i) => i > at && /^\s*\[/.test(l));
    return at < 0 ? [] : lines.slice(at + 1, end < 0 ? undefined : end);
  };
  const values = (name: string, key: string) =>
    block(name).map((l) => l.match(new RegExp(`^${key}\\s*=\\s*"([^"]*)"`))?.[1]).filter((v) => v !== undefined);
  it("the test server asks; production doesn't, until its own one-line change", () => {
    expect(values("env.production.vars", "SITE_FEED_BEND")).toEqual(["on"]); // control: the block is really read
    expect(values("env.staging.vars", "SITE_FEED_BEND_ASK")).toEqual(["on"]);
    expect(values("env.production.vars", "SITE_FEED_BEND_ASK")).toEqual([]);
    expect(values("vars", "SITE_FEED_BEND_ASK")).toEqual([]);
  });
});

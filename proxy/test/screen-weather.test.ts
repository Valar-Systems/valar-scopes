// The screen's weather method (_handoffs/uk-data/screen-weather-registration-20261217.md, amendments 1 and 2): W1-W12.
// EVERY EXPECTED CROP, ETAG, FRAME AND AGE IS DERIVED FROM THE OTHER SIDE: the boards' own handleWx is called on the same
// in-memory radar bucket for the same place, and its 200/304 body and headers are the expectation. Nothing here states a
// byte the boards did not produce. Reads are counted on both sides through a wrapped bucket.
import { env, fetchMock } from "cloudflare:test";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { CTX_TIERS, isCtxTier, tierAllows } from "../src/screen/gate";
import { RELEASE_URL } from "../src/screen/map";
import { __resetReleaseMemoForTests } from "../src/screen/release";
import { ScreenApp, ScreenWebsite, __setHandlerForTests } from "../src/screen/worker";
import { CAP_BYTES } from "../src/wx/crop";
import { FrameBuilder, type GridGeom, frameMeta } from "../src/wx/grid";
import { type LatestRecord, handleWx } from "../src/wx/handler";
import { OPUK_FIXTURE_GRID, PRODUCTS, type Product, frameKey, latestKey } from "../src/wx/products";
import airportsUk from "./fixtures/wx-airports-uk.txt";

const cref = PRODUCTS.find((p) => p.id === "cref")!;
const opuk = PRODUCTS.find((p) => p.id === "opuk")!;
const SMALL: GridGeom = { ni: 600, nj: 400, la1: 40.0, lo1: -100.0, di: 0.01, dj: 0.01 };   // as test/wx-opera.test.ts: KMCI inside
const AP = new Map(airportsUk.split(/\r?\n/).filter((l) => l.trim() && !l.startsWith("#")).map((l) => {
  const [id, lat, lon] = l.trim().split(/\s+/);
  return [id!, { lat: Number(lat), lon: Number(lon) }] as const;
}));
AP.set("KMCI", { lat: 39.30, lon: -94.71 });       // as in test/wx-endpoint.test.ts and test/wx-opera.test.ts
const at = (id: string) => { const a = AP.get(id); if (!a) throw new Error(`no airport ${id}`); return a; };
const now = () => Math.floor(Date.now() / 1000);
const R = 161;
const SLOW = 180_000;

/** A frame and its `latest` record, written straight to the in-memory bucket (as test/wx-opera.test.ts's storeFrame). */
async function storeFrame(p: Product, g: GridGeom, epoch: number, o: { coveredShare?: number; dropFrame?: boolean } = {}) {
  const m = frameMeta(p.id, epoch, g);
  const fb = new FrameBuilder(m);
  const row = new Uint8Array(g.ni);
  for (let r = 0; r < g.nj; r++) { for (let c = 0; c < g.ni; c++) row[c] = (r * 7 + c * 3) % 14; fb.setRow(r, row); }
  if (!o.dropFrame) await env.WX!.put(frameKey(p, epoch), fb.bytes);
  const rec: LatestRecord = { product: p.id, epoch, key: frameKey(p, epoch), ingestedAt: Date.now(), ...g, tile: m.tile,
                              ...(o.coveredShare === undefined ? {} : { coveredShare: o.coveredShare }) };
  await env.WX!.put(latestKey(p), JSON.stringify(rec));
}
const both = async (epoch = now() - 120) => { await storeFrame(cref, SMALL, epoch); await storeFrame(opuk, OPUK_FIXTURE_GRID, epoch, { coveredShare: 0.5 }); };

/** The bucket with every `get` counted. */
function counted(b: R2Bucket) {
  let n = 0;
  const wx = new Proxy(b, {
    get(t, k) {
      const v = Reflect.get(t, k);
      if (k === "get") return (...a: unknown[]) => { n++; return (v as (...x: unknown[]) => unknown).apply(t, a); };
      return typeof v === "function" ? (v as (...x: unknown[]) => unknown).bind(t) : v;
    },
  }) as R2Bucket;
  return { wx, reads: () => n };
}

/** The boards' answer for the same place: handleWx, as a device's GET reaches it. */
async function boards(a: { lat: number; lon: number }, r = R, ifNoneMatch?: string) {
  const c = counted(env.WX!);
  const res = await handleWx(new Request(`https://proxy.test/api/v1/blipscope/wx/cref?lat=${a.lat}&lon=${a.lon}&r=${r}`,
    { headers: ifNoneMatch ? { "If-None-Match": ifNoneMatch } : {} }), { ...env, WX: c.wx } as never, "cref");
  return { status: res.status, etag: res.headers.get("ETag"), frame: res.headers.get("X-Wx-Frame"),
           maxAge: res.headers.get("X-Wx-Max-Age"), body: new Uint8Array(await res.arrayBuffer()), reads: c.reads() };
}

type Ans = { ok: true; value: Record<string, unknown> } | { ok: false; reason: string };
function recorder() {
  const points: AnalyticsEngineDataPoint[] = [];
  return { points, binding: { writeDataPoint: (p: AnalyticsEngineDataPoint) => { points.push(p); } } as unknown as AnalyticsEngineDataset };
}
/** The screen's answer, through the website class as the site calls it, with the bucket counted. */
async function screen(args: unknown, o: { wx?: R2Bucket | null; rec?: ReturnType<typeof recorder> } = {}) {
  const c = counted(env.WX!);
  const e = { ...env, WX: o.wx === null ? undefined : (o.wx ?? c.wx), ...(o.rec ? { SCREEN_METRICS: o.rec.binding } : {}) };
  const ans = await (ScreenWebsite.prototype as unknown as { weather(a: unknown): Promise<Ans> }).weather.call({ env: e }, args);
  return { ans, reads: c.reads() };
}
const place = (id: string, r = R) => ({ ...at(id), r });
const value = (a: Ans) => { if (!a.ok) throw new Error(`refused: ${a.reason}`); return a.value; };

const RELEASE = new URL(RELEASE_URL);
const releaseAnswers = (body: string) => fetchMock.get(RELEASE.origin).intercept({ path: RELEASE.pathname }).reply(200, body);

beforeAll(() => { fetchMock.activate(); fetchMock.disableNetConnect(); });
beforeEach(() => __resetReleaseMemoForTests());
afterEach(() => fetchMock.assertNoPendingInterceptors());

describe("the weather method answers the boards' crop, byte for byte", () => {
  it("W1 a UK place: opuk; crop, etag, frame and age equal the boards'; the same reads, 1 + at most 4", async () => {
    await both(); releaseAnswers("20");
    const b = await boards(at("LHR"));
    const s = await screen({ place: place("LHR") });
    const v = value(s.ans);
    expect(b.status).toBe(200);
    expect([v.product, v.etag, String(v.frame), v.maxAgeS === undefined ? null : String(v.maxAgeS)]).toEqual(["opuk", b.etag, b.frame, b.maxAge]);
    expect(new Uint8Array(v.crop as Uint8Array)).toEqual(b.body);
    expect(s.reads).toBe(b.reads);
    expect(s.reads).toBeGreaterThanOrEqual(2);
    expect(s.reads).toBeLessThanOrEqual(5);
  }, SLOW);

  it("W2 a place outside the region: cref; byte-identical; no age, as the boards send none", async () => {
    await both(); releaseAnswers("20");
    const b = await boards(at("KMCI"));
    const v = value((await screen({ place: place("KMCI") })).ans);
    expect([v.product, v.etag, String(v.frame), "maxAgeS" in v, b.maxAge]).toEqual(["cref", b.etag, b.frame, false, null]);
    expect(new Uint8Array(v.crop as Uint8Array)).toEqual(b.body);
  }, SLOW);

  it("W3 the etag passed back: not modified, its frame and age equal the boards' 304, exactly 1 read (opuk and cref)", async () => {
    await both(); releaseAnswers("20");
    for (const id of ["LHR", "KMCI"]) {
      const first = value((await screen({ place: place(id) })).ans);
      const b = await boards(at(id), R, String(first.etag));
      const s = await screen({ place: place(id), etag: first.etag });
      const v = value(s.ans);
      expect(b.status, id).toBe(304);
      expect([v.notModified, v.etag, String(v.frame), v.maxAgeS === undefined ? null : String(v.maxAgeS), "crop" in v], id)
        .toEqual([true, b.etag, b.frame, b.maxAge, false]);
      expect(s.reads, id).toBe(1);
    }
  }, SLOW);

  it("W4 a place off the grid: the boards' all-no-coverage crop, byte-identical, 1 read", async () => {
    await both(); releaseAnswers("20");
    const b = await boards(at("PHNL"));
    const s = await screen({ place: place("PHNL") });
    expect(new Uint8Array(value(s.ans).crop as Uint8Array)).toEqual(b.body);
    expect([s.reads, b.reads]).toEqual([1, 1]);
  }, SLOW);

  it("W5 stale: no picture / a picture past its age / the frame missing -- 'stale', where the boards answer 503 wx_stale", async () => {
    releaseAnswers("20");
    const a = await screen({ place: place("KMCI") });
    const ba = await boards(at("KMCI"));
    expect([a.ans, a.reads, ba.status]).toEqual([{ ok: false, reason: "stale" }, 1, 503]);
    await storeFrame(cref, SMALL, now() - cref.maxAgeS - 60);
    const b = await screen({ place: place("KMCI") });
    expect([b.ans, b.reads, (await boards(at("KMCI"))).status]).toEqual([{ ok: false, reason: "stale" }, 1, 503]);
    await storeFrame(cref, SMALL, now() - 120, { dropFrame: true });
    const c = await screen({ place: place("KMCI") });
    const bc = await boards(at("KMCI"));
    expect([c.ans, bc.status, c.reads]).toEqual([{ ok: false, reason: "stale" }, 503, bc.reads]);
  }, SLOW);

  it("W6 a place that can never be answered: place_not_allowed, 0 reads, each", async () => {
    releaseAnswers("20");
    const bad: unknown[] = [
      { place: { lat: Number.NaN, lon: 0, r: 40 } }, { place: { lat: 90.5, lon: 0, r: 40 } }, { place: { lat: 0, lon: 180.5, r: 40 } },
      { place: { lat: 0, lon: 0, r: 0 } }, { place: { lat: 0, lon: 0, r: -1 } }, {}, "not an object", { place: { lat: "51", lon: 0, r: 40 } },
    ];
    for (const args of bad) {
      const s = await screen(args);
      expect([s.ans, s.reads], JSON.stringify(args)).toEqual([{ ok: false, reason: "place_not_allowed" }, 0]);
    }
  });

  it("W7 a radius far past the view is clamped: byte-identical to the boards', at or under the cap (amendment 2)", async () => {
    await both(); releaseAnswers("20");
    const b = await boards(at("KMCI"), 100_000);
    const v = value((await screen({ place: place("KMCI", 100_000) })).ans);
    expect(b.status).toBe(200);
    expect(new Uint8Array(v.crop as Uint8Array)).toEqual(b.body);
    expect((v.crop as Uint8Array).length).toBeLessThanOrEqual(CAP_BYTES);
  }, SLOW);

  it("W8 the bucket not bound: 'error', counted as error, with no throw and no console line", async () => {
    releaseAnswers("20");
    const rec = recorder();
    const spy = vi.spyOn(console, "error");
    const s = await screen({ place: place("KMCI") }, { wx: null, rec });
    expect(s.ans).toEqual({ ok: false, reason: "error" });
    expect(rec.points.map((p) => p.blobs)).toEqual([["weather", "website", "error"]]);
    expect(spy).not.toHaveBeenCalled();
    spy.mockRestore();
  });

  // Amendment 3: the expectation comes from gate.ts itself. "free" is not an app ctx tier (CTX_TIERS), so it is bad_ctx,
  // and every ctx tier allows a cloud row, so `tier` is unreachable for weather.
  it("W9 the gates, unchanged, as gate.ts decides them: bad ctx tiers -> bad_ctx, 0 reads, no release read; `tier` unreachable", async () => {
    const c = counted(env.WX!);
    const call = (ctx: unknown) => (ScreenApp.prototype as unknown as { weather(c: unknown, a: unknown): Promise<Ans> })
      .weather.call({ env: { ...env, WX: c.wx } }, ctx, { place: place("KMCI") });
    const gateSays = (ctx: unknown): string | "pass" => {
      const t = ctx && typeof ctx === "object" ? (ctx as { tier?: unknown }).tier : undefined;
      return !isCtxTier(t) ? "bad_ctx" : tierAllows(t, "cloud") ? "pass" : "tier";
    };
    for (const ctx of [{ tier: "free" }, undefined, { tier: "Plus" }]) {
      const want = gateSays(ctx);
      expect(want, JSON.stringify(ctx)).not.toBe("pass");
      expect(await call(ctx), JSON.stringify(ctx)).toEqual({ ok: false, reason: want });
    }
    expect(c.reads()).toBe(0);
    expect(CTX_TIERS.map((t) => tierAllows(t, "cloud"))).toEqual(CTX_TIERS.map(() => true));
  });

  it("W10 the release: 19 -> not_released with 0 reads; 20 -> built", async () => {
    await both(); releaseAnswers("19");
    const s19 = await screen({ place: place("KMCI") });
    expect([s19.ans, s19.reads]).toEqual([{ ok: false, reason: "not_released" }, 0]);
    __resetReleaseMemoForTests(); releaseAnswers("20");
    expect((await screen({ place: place("KMCI") })).ans.ok).toBe(true);
  }, SLOW);
});

describe("nothing logged, every call counted once", () => {
  const spies = () => (["log", "info", "warn", "error", "debug"] as const).map((m) => vi.spyOn(console, m));
  const calls = (ss: ReturnType<typeof spies>) => ss.reduce((n, s) => n + s.mock.calls.length, 0);

  it("W11 CONTROL first: a planted throwing handler's screen_error line IS seen by the capture", async () => {
    releaseAnswers("20");
    const ss = spies();
    __setHandlerForTests("basemap", async () => { throw new Error("planted"); });
    try {
      await (ScreenWebsite.prototype as unknown as { basemap(): Promise<Ans> }).basemap.call({ env });
    } finally { __setHandlerForTests("basemap", undefined); }
    expect(calls(ss)).toBe(1);
    ss.forEach((s) => s.mockRestore());
  });

  it("W11 the weather path writes no console line: ok, not modified, stale, refused, error", async () => {
    await both(); releaseAnswers("20");
    const ss = spies();
    const first = value((await screen({ place: place("LHR") })).ans);
    await screen({ place: place("LHR"), etag: first.etag });
    await screen({ place: place("PHNL") });
    await screen({ place: { lat: 91, lon: 0, r: 40 } });
    await screen({ place: place("KMCI") }, { wx: null });
    expect(calls(ss)).toBe(0);
    ss.forEach((s) => s.mockRestore());
  }, SLOW);

  it("W12 each call is counted exactly once, as [weather, caller, outcome], outcome = the answer", async () => {
    await both(); releaseAnswers("20");
    const rec = recorder();
    const answers: Ans[] = [];
    answers.push((await screen({ place: place("LHR") }, { rec })).ans);
    answers.push((await screen({ place: { lat: 0, lon: 0, r: 0 } }, { rec })).ans);
    answers.push((await screen({ place: place("KMCI") }, { wx: null, rec })).ans);
    expect(rec.points.map((p) => p.blobs)).toEqual(answers.map((a) => ["weather", "website", a.ok ? "ok" : a.reason]));
    expect(rec.points.map((p) => p.blobs?.[2])).toEqual(["ok", "place_not_allowed", "error"]);
  }, SLOW);
});

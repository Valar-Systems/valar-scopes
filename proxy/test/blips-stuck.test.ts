import { createExecutionContext, fetchMock, waitOnExecutionContext } from "cloudflare:test";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import worker from "../src/index";
import type { Env } from "../src/types";
import { __resetBreakersForTests } from "../src/upstreams/types";
import { apiRequest, call, makeAc, pointBody, testEnv } from "./helpers";

// A STUCK PICTURE. A refresh is marked as running so that a poll storm makes one fetch. If Cloudflare ends the request
// that carries the refresh, nothing takes the mark away, and until 2026-12 the tile then answered 503
// "no_fresh_picture" until its entry evicted (blips.ts, MARK_MAX_MS). An unmatched request would only throw, and the
// chain would swallow it, so "not asked" is proven by an interceptor that is still pending (adsbfi-hold.test.ts).

const LOL = "https://api.adsb.lol";
const FI = "https://opendata.adsb.fi";
const T0 = Date.now();

beforeAll(() => {
  fetchMock.activate();
  fetchMock.disableNetConnect();
});
beforeEach(() => __resetBreakersForTests());
// fetchMock is cleared once per FILE. A reply left over by a red test is used up here, so that it does not turn the
// tests after it red too; the test that left it still fails.
afterEach(async () => {
  vi.restoreAllMocks();
  const left = fetchMock.pendingInterceptors().map((p) => `${p.origin}${p.path}`);
  for (let i = 0; i < 20 && fetchMock.pendingInterceptors().length > 0; i++) {
    const [p] = fetchMock.pendingInterceptors();
    await fetch(`${p.origin}${p.path}`);
  }
  fetchMock.assertNoPendingInterceptors();
  expect(left).toEqual([]);
});

const lolTile = (lat: number) => `/v2/lat/${lat}.00/lon/100.00/dist/24`;
const blips = (lat: number) => apiRequest(`/v1/blips?lat=${lat}&lon=100&r=40`);
const planes = (lat: number, n: number) => Array.from({ length: n }, (_, i) => makeAc({ hex: `e${lat}00${i}`, lat, lon: 100 }));
const at = (s: number) => vi.spyOn(Date, "now").mockReturnValue(T0 + s * 1000);
/** One reply from the feed with `n` planes, taken `s` seconds after T0. */
const feed = (lat: number, n: number, s: number) =>
  fetchMock.get(LOL).intercept({ path: lolTile(lat) }).reply(200, pointBody(planes(lat, n), T0 + s * 1000));
const wait = (ms: number) => new Promise((r) => setTimeout(r, ms));
const pending = () => fetchMock.pendingInterceptors().length;
const planesIn = async (res: Response) => ((await res.json()) as { n: number }).n;
const SLOW = { BLIPS_SERVE_DEADLINE_MS: "50", UPSTREAM_TIMEOUT_MS: "8000" }; // the ask loses its deadline
const FAST = { BLIPS_SERVE_DEADLINE_MS: "5000", UPSTREAM_TIMEOUT_MS: "8000" };

/** An ask whose background work nobody waits for: its refresh is still running when the answer is out. */
async function askAndLeave(lat: number, env: Partial<Env>) {
  const ctx = createExecutionContext();
  const res = await worker.fetch(blips(lat) as unknown as Parameters<typeof worker.fetch>[0], testEnv(env), ctx);
  return { res, ended: () => waitOnExecutionContext(ctx) };
}

async function firstPicture(lat: number): Promise<void> {
  at(0);
  feed(lat, 1, 0);
  const r = await call(blips(lat), FAST);
  expect(r.headers.get("X-Cache")).toBe("MISS");
  expect(await planesIn(r)).toBe(1);
}

describe("/v1/blips: a refresh that never ended does not hold its tile", () => {
  it("STUCK1: its mark counts for 40 s, then the next ask refreshes; the late one stores nothing", async () => {
    const L = 41;
    await firstPicture(L);
    at(20);
    feed(L, 2, 20).delay(1_500);
    const first = await askAndLeave(L, SLOW);
    expect(first.res.headers.get("X-Cache")).toBe("STALE");

    feed(L, 3, 60);
    at(59); // 39 s after the mark: it still counts
    const early = await call(blips(L), SLOW);
    expect(early.headers.get("X-Cache")).toBe("STALE");
    expect(pending()).toBe(1);

    at(61); // 41 s: taken over
    const r = await call(blips(L), FAST);
    expect(r.headers.get("X-Cache")).toBe("MISS");
    expect(await planesIn(r)).toBe(3);

    await first.ended(); // the first refresh lands now, with the older picture
    at(62);
    const after = await call(blips(L), FAST);
    expect(after.headers.get("X-Cache")).toBe("HIT");
    expect(await planesIn(after)).toBe(3);
  });

  it("STUCK2: the late first refresh leaves the second one's mark alone", async () => {
    const L = 42;
    await firstPicture(L);
    at(20);
    feed(L, 2, 20).delay(700);
    const first = await askAndLeave(L, SLOW);
    at(61);
    feed(L, 3, 61).delay(2_500);
    const second = await askAndLeave(L, SLOW);
    expect(second.res.headers.get("X-Cache")).toBe("STALE");
    expect(pending()).toBe(0); // it did ask

    await first.ended();
    feed(L, 4, 62);
    at(62);
    const third = await call(blips(L), SLOW);
    expect(third.headers.get("X-Cache")).toBe("STALE");
    expect(pending()).toBe(1); // the second refresh is still running: no third one beside it
    await fetch(`${LOL}${lolTile(L)}`);

    await second.ended();
    const after = await call(blips(L), FAST);
    expect(after.headers.get("X-Cache")).toBe("HIT");
    expect(await planesIn(after)).toBe(3);
  });

  it("STUCK3: the refresh is handed to waitUntil before the answer, so a board that hangs up does not end it", async () => {
    const L = 43;
    await firstPicture(L);
    const kept: Promise<unknown>[] = [];
    const ctx = { waitUntil: (p: Promise<unknown>) => void kept.push(p), passThroughOnException: () => {}, props: {} } as unknown as ExecutionContext;
    const ask = () => worker.fetch(blips(L) as unknown as Parameters<typeof worker.fetch>[0], testEnv(FAST), ctx);
    expect((await ask()).headers.get("X-Cache")).toBe("HIT");
    expect(kept.length).toBe(0); // CONTROL: nothing else on this path uses waitUntil

    at(20);
    feed(L, 2, 20).delay(600);
    let answered = false;
    const answer = ask().then((r) => ((answered = true), r));
    await wait(200);
    expect(answered).toBe(false);
    expect(kept.length).toBe(1);
    await Promise.all(kept); // what Cloudflare still runs after a hang-up: it stores the picture
    const next = await call(blips(L), FAST);
    expect(next.headers.get("X-Cache")).toBe("HIT");
    expect(await planesIn(next)).toBe(2);
    await answer;
  });

  it("STUCK4: a store that fails does not leave the mark behind", async () => {
    const L = 44;
    await firstPicture(L);
    at(20);
    feed(L, 2, 20);
    vi.spyOn(caches.default, "put").mockRejectedValueOnce(new Error("store down"));
    await call(blips(L), FAST);
    expect(pending()).toBe(0);
    feed(L, 3, 21);
    at(21);
    const r = await call(blips(L), FAST);
    expect(r.headers.get("X-Cache")).toBe("MISS");
    expect(await planesIn(r)).toBe(3);
  });

  it("STUCK5 CONTROL: two asks at the same moment make one fetch", async () => {
    const L = 45;
    await firstPicture(L);
    at(20);
    fetchMock.get(LOL).intercept({ path: lolTile(L) }).reply(200, pointBody(planes(L, 2), T0 + 20_000)).delay(300).times(2);
    const [a, b] = await Promise.all([call(blips(L), FAST), call(blips(L), FAST)]);
    expect([a.headers.get("X-Cache"), b.headers.get("X-Cache")].sort()).toEqual(["MISS", "STALE"]);
    expect(pending()).toBe(1);
    await fetch(`${LOL}${lolTile(L)}`);
  });

  it("STUCK6 CONTROL: after a 4xx, adsb.fi is not asked for a minute, however often the tile refreshes", async () => {
    const L = 46;
    const on = { ...FAST, UPSTREAM_ADSB_FI_ENABLED: "true" };
    const fi = `/api/v3/lat/${L}.00/lon/100.00/dist/24`;
    await firstPicture(L);
    at(20);
    fetchMock.get(FI).intercept({ path: fi }).reply(429, "");
    feed(L, 2, 20);
    expect((await call(blips(L), on)).headers.get("X-Upstream")).toBe("adsb_lol");
    expect(pending()).toBe(0);

    fetchMock.get(FI).intercept({ path: fi }).reply(200, pointBody(planes(L, 4), T0 + 93_000));
    for (const s of [35, 50, 65, 79]) {
      at(s);
      feed(L, 3, s);
      const r = await call(blips(L), on);
      expect(r.headers.get("X-Cache")).toBe("MISS");
      expect(r.headers.get("X-Upstream")).toBe("adsb_lol");
      expect(pending()).toBe(1);
    }
    at(93); // the minute is over: adsb.fi answers, and the reply below is not used
    feed(L, 5, 93);
    const r = await call(blips(L), on);
    expect(r.headers.get("X-Upstream")).toBe("adsb_fi");
    expect(pending()).toBe(1);
    await fetch(`${LOL}${lolTile(L)}`);
  });
});

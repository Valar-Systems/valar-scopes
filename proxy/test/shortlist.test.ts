// T1-T13 of the short-list registration (_handoffs/map-server/short-list/sl-registration.md, section 5): fewer aircraft for
// a few listed boards on one model and one firmware (src/shortlist.ts), and the number of aircraft on each answered radar
// request's analytics row. Everything goes through the Worker's own dispatch, headers and device key included.
// EXAMPLE ids only: TEST_DEVICE is the suite's own fake id, and BOARD_B is made up here. Neither is a device.
import { env, fetchMock } from "cloudflare:test";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { deriveDeviceKey } from "../src/deviceauth";
import { deviceLabel } from "../src/devlabel";
import { __resetSantaForTests, passCentre, passPlan, type Plan } from "../src/santa/santa";
import { __resetShortListForTests } from "../src/shortlist";
import { TEST_DEVICE, TEST_DEVICE_SECRET, call, makeAc, pointBody } from "./helpers";

const LOL = "https://api.adsb.lol";
const KEY = "cfg:short-list";
const BOARD_A = TEST_DEVICE; // EXAMPLE id
const BOARD_B = "beefbeefbeefbeef"; // EXAMPLE id
const FAR = 4102444800; // 2100-01-01, so no test depends on the day it runs
let A = "", B = "";

beforeAll(async () => {
  fetchMock.activate();
  fetchMock.disableNetConnect();
  [A, B] = [await deviceLabel(BOARD_A), await deviceLabel(BOARD_B)];
});
beforeEach(async () => {
  __resetShortListForTests();
  await env.ENRICH_KV.delete(KEY);
});
afterEach(() => vi.restoreAllMocks());

type Point = { blobs: string[]; doubles: number[]; indexes: string[] };
/** An Analytics Engine stand-in that keeps the request rows only. */
function metrics() {
  const rows: Point[] = [];
  const binding = { writeDataPoint: (p: Point) => { if (p.blobs[0]?.startsWith("/")) rows.push(p); } };
  return { rows, binding: binding as unknown as AnalyticsEngineDataset };
}
/** A store that counts the reads of the setting, and can fail them. */
function spyKv(fail = false): { kv: KVNamespace; reads: () => number } {
  let n = 0;
  const base = env.ENRICH_KV;
  const kv = new Proxy(base, {
    get(t, p) {
      if (p === "get") {
        return (key: string, ...a: unknown[]) => {
          if (key === KEY) { n++; if (fail) return Promise.reject(new Error("seamed KV read error")); }
          return (base.get as (k: string, ...x: unknown[]) => unknown).call(base, key, ...a);
        };
      }
      const v = Reflect.get(t, p) as unknown;
      return typeof v === "function" ? (v as (...x: unknown[]) => unknown).bind(base) : v;
    },
  });
  return { kv, reads: () => n };
}
let cell = 0;
/** A fresh tile with `n` aircraft at strictly growing distance from its centre; the feed lists them farthest first. */
function sky(n: number, times = 1): { q: string; hexes: string[] } {
  const lat = (10 + 0.5 * cell++).toFixed(2);
  const planes = Array.from({ length: n }, (_, i) => makeAc({ hex: (0x700000 + i).toString(16), lat: Number(lat) + 0.001 * (i + 1), lon: 20 }));
  fetchMock.get(LOL).intercept({ path: `/v2/lat/${lat}/lon/20.00/dist/24` })
    .reply(200, () => pointBody([...planes].reverse(), Date.now())).times(times);
  return { q: `lat=${lat}&lon=20.00&r=40`, hexes: planes.map((p) => String(p.hex)) };
}
interface Ask { board?: string; model?: string; fw?: string; limit?: number }
async function radar(q: string, ask: Ask = {}, overrides: Record<string, unknown> = {}) {
  const board = ask.board ?? BOARD_A;
  const res = await call(new Request(`https://proxy.test/api/v1/blipscope/blips?${q}&limit=${ask.limit ?? 40}`, {
    headers: {
      "X-Blip-Device": board, "X-Blip-Key": await deriveDeviceKey(TEST_DEVICE_SECRET, board),
      "X-Blip-Model": ask.model ?? "s3-128", "X-Blip-FW": ask.fw ?? "20",
    },
  }), overrides);
  const text = await res.text();
  const body = (res.status === 200 ? JSON.parse(text) : { n: -1, a: [] }) as { n: number; a: unknown[][] };
  return { status: res.status, cache: res.headers.get("X-Cache"), n: body.n, rows: body.a, hexes: body.a.map((r) => String(r[0])) };
}
const list = (boards: Record<string, unknown>, until: unknown = FAR) => env.ENRICH_KV.put(KEY, JSON.stringify({ until, boards }));

describe("the short list", () => {
  it("T1 a listed board on v20 with 40 in view gets 25 rows: the nearest 25, in order", async () => {
    await list({ [A]: 25 });
    const { q, hexes } = sky(45);
    const r = await radar(q);
    expect([r.status, r.n, r.rows.length]).toEqual([200, 25, 25]);
    expect(r.hexes).toEqual(hexes.slice(0, 25));
  });

  it("T2 the same board on firmware 19, 21, 200, or with no readable firmware: 40", async () => {
    await list({ [A]: 25 });
    const { q } = sky(45, 2); // two fetches: the cut answer is stored apart from the full one
    const got: number[] = [];
    for (const fw of ["19", "21", "200", "v20", ""]) got.push((await radar(q, { fw })).n);
    got.push((await radar(q)).n); // the control: 20 is cut
    expect(got).toEqual([40, 40, 40, 40, 40, 25]);
  });

  it("T3 the same board as another model: 40", async () => {
    await list({ [A]: 25 });
    const { q } = sky(45, 2);
    const got: number[] = [];
    for (const model of ["s3-21", "s3-28c", "p4-40", "s3-146", "S3-128", ""]) got.push((await radar(q, { model })).n);
    got.push((await radar(q)).n);
    expect(got).toEqual([40, 40, 40, 40, 40, 40, 25]);
  });

  it("T4 a listed and an unlisted board in one tile: each its own, whichever asks first", async () => {
    await list({ [A]: 25 });
    const one = sky(45, 2), two = sky(45, 2);
    expect([(await radar(one.q)).n, (await radar(one.q, { board: BOARD_B })).n, (await radar(one.q)).n]).toEqual([25, 40, 25]);
    expect([(await radar(two.q, { board: BOARD_B })).n, (await radar(two.q)).n, (await radar(two.q, { board: BOARD_B })).n]).toEqual([40, 25, 40]);
  });

  it("T5 two boards with 25 and 20: each its own number", async () => {
    await list({ [A]: 25, [B]: 20 });
    const { q } = sky(45, 2);
    expect([(await radar(q)).n, (await radar(q, { board: BOARD_B })).n]).toEqual([25, 20]);
  });

  it("T6 a board that asks for fewer than its number keeps what it asked for", async () => {
    await list({ [A]: 25 });
    const { q } = sky(45, 3);
    expect([(await radar(q, { limit: 15 })).n, (await radar(q, { limit: 25 })).n, (await radar(q, { limit: 26 })).n]).toEqual([15, 25, 25]);
  });

  it("T7 the list ends at its own time, also inside the minute it is remembered; a list without an end is refused", async () => {
    const nowS = Math.floor(Date.now() / 1000);
    const { q } = sky(45, 6);
    await list({ [A]: 25 }, nowS + 30);
    expect((await radar(q)).n).toBe(25);
    vi.spyOn(Date, "now").mockReturnValue((nowS + 31) * 1000); // the same remembered setting, one second past its end
    expect((await radar(q)).n).toBe(40);
    vi.restoreAllMocks();
    for (const raw of [{ until: nowS - 1, boards: { [A]: 25 } }, { until: null, boards: { [A]: 25 } }, { boards: { [A]: 25 } }]) {
      __resetShortListForTests();
      await env.ENRICH_KV.put(KEY, JSON.stringify(raw));
      expect([raw.until, (await radar(q)).n]).toEqual([raw.until, 40]);
    }
  });

  it("T8 a setting with any one fault is ignored whole", async () => {
    const ok = { until: FAR, boards: { [A]: 25 } };
    const eleven = Object.fromEntries(Array.from({ length: 10 }, (_, i) => [`0000000${i.toString(16)}`, 25]));
    const cases: Array<[string, string, number]> = [
      ["well formed", JSON.stringify(ok), 25],
      ["well formed, ten boards", JSON.stringify({ until: FAR, boards: { ...eleven, "00000009": undefined, [A]: 25 } }), 25],
      ["not JSON", "{", 40],
      ["an array", JSON.stringify([ok]), 40],
      ["null", "null", 40],
      ["until a string", JSON.stringify({ ...ok, until: String(FAR) }), 40],
      ["until a fraction", JSON.stringify({ ...ok, until: FAR + 0.5 }), 40],
      ["boards an array", JSON.stringify({ ...ok, boards: [A] }), 40],
      ["boards empty", JSON.stringify({ ...ok, boards: {} }), 40],
      ["eleven boards", JSON.stringify({ until: FAR, boards: { ...eleven, [A]: 25 } }), 40],
      ["one key is a whole id", JSON.stringify({ until: FAR, boards: { [A]: 25, "0123456789abcdef": 25 } }), 40],
      ["one key in capitals", JSON.stringify({ until: FAR, boards: { [A]: 25, "ABCDEF01": 25 } }), 40],
      ["one number a string", JSON.stringify({ until: FAR, boards: { [A]: 25, "0000000a": "25" } }), 40],
      ["one number a fraction", JSON.stringify({ until: FAR, boards: { [A]: 25, "0000000a": 25.5 } }), 40],
      ["one number under 10", JSON.stringify({ until: FAR, boards: { [A]: 25, "0000000a": 9 } }), 40],
      ["one number over 39", JSON.stringify({ until: FAR, boards: { [A]: 25, "0000000a": 40 } }), 40],
    ];
    const { q } = sky(45, 2);
    for (const [name, raw, want] of cases) {
      __resetShortListForTests();
      await env.ENRICH_KV.put(KEY, raw);
      expect([name, (await radar(q)).n]).toEqual([name, want]);
    }
  });

  it("T9 a read that fails: no cut, the request is answered, and the next read is a minute later", async () => {
    await list({ [A]: 25 });
    const { kv, reads } = spyKv(true);
    const { q } = sky(45, 2);
    const r = await radar(q, {}, { ENRICH_KV: kv });
    expect([r.status, r.n, reads()]).toEqual([200, 40, 1]);
    expect([(await radar(q, {}, { ENRICH_KV: kv })).n, reads()]).toEqual([40, 1]);
    __resetShortListForTests(); // the minute is over: the same list now cuts
    expect((await radar(q)).n).toBe(25);
  });

  it("T10 read at most once a minute, and only for the model and firmware it is for", async () => {
    await list({ [A]: 25 });
    const { kv, reads } = spyKv();
    const { q } = sky(45, 4);
    for (const ask of [{ fw: "19" }, { fw: "21" }, { model: "s3-21" }, { model: "p4-40" }]) await radar(q, ask, { ENRICH_KV: kv });
    expect(reads()).toBe(0);
    for (let i = 0; i < 3; i++) await radar(q, {}, { ENRICH_KV: kv });
    await radar(q, { board: BOARD_B }, { ENRICH_KV: kv });
    expect(reads()).toBe(1);
    const later = Date.now() + 61_000;
    vi.spyOn(Date, "now").mockReturnValue(later);
    await radar(q, {}, { ENRICH_KV: kv });
    expect(reads()).toBe(2);
  });

  it("T10b deleting the list puts the board back to 40 when the minute is over, and not before", async () => {
    await list({ [A]: 25 });
    const { q } = sky(45, 4);
    const t0 = Date.now();
    const clock = vi.spyOn(Date, "now").mockReturnValue(t0);
    expect((await radar(q)).n).toBe(25);
    await env.ENRICH_KV.delete(KEY);
    clock.mockReturnValue(t0 + 59_000);
    expect((await radar(q)).n).toBe(25);
    clock.mockReturnValue(t0 + 60_000);
    expect((await radar(q)).n).toBe(40);
  });
});

describe("the aircraft count on the request row", () => {
  it("T11 every answered radar request carries it, MISS, HIT and STALE alike, and no other row does", async () => {
    vi.spyOn(Math, "random").mockReturnValue(0); // HIT and STALE rows are stored 1 in 10: store them all here
    const { rows, binding } = metrics();
    const { q } = sky(7, 3), empty = sky(0);
    const got: string[] = [];
    for (const over of [{}, {}, { BLIPS_FRESH_TTL_MS: "1" }]) got.push((await radar(q, {}, { METRICS: binding, ...over })).cache ?? "");
    await radar(empty.q, {}, { METRICS: binding });
    expect(got).toEqual(["MISS", "HIT", "STALE"]);
    // refused: too old a picture (the feed's own time is old)
    const old = "lat=70.00&lon=20.00&r=40";
    fetchMock.get(LOL).intercept({ path: "/v2/lat/70.00/lon/20.00/dist/24" }).reply(200, pointBody([makeAc({ lat: 70, lon: 20 })], Date.now() - 600_000));
    expect((await radar(old, {}, { METRICS: binding, BLIPS_FEED_MAX_AGE_MS: "99999999" })).status).toBe(503);
    await call(new Request("https://proxy.test/api/v1/blipscope/config", {
      headers: { "X-Blip-Device": BOARD_A, "X-Blip-Key": await deriveDeviceKey(TEST_DEVICE_SECRET, BOARD_A), "X-Blip-Model": "s3-128", "X-Blip-FW": "20" },
    }), { METRICS: binding });
    const route = "/api/v1/blipscope/blips";
    const req = rows.filter((r) => r.blobs[0] !== "err5xx");
    // blobs 1 to 6 and doubles 1 to 4 keep their places; the count is double 5, marked by blob 7
    expect(req.map((r) => [r.blobs[0], r.blobs[1], ...r.blobs.slice(3), r.doubles[0], r.doubles[3], ...r.doubles.slice(4)])).toEqual([
      [route, "MISS", "s3-128", BOARD_A, "20", "n", 200, 1, 7],
      [route, "HIT", "s3-128", BOARD_A, "20", "n", 200, 10, 7],
      [route, "STALE", "s3-128", BOARD_A, "20", "n", 200, 10, 7],
      [route, "MISS", "s3-128", BOARD_A, "20", "n", 200, 1, 0],
      [route, "MISS", "s3-128", BOARD_A, "20", 503, 1],
      ["/api/v1/blipscope/config", "", "s3-128", BOARD_A, "20", 200, 1],
    ]);
  });

  it("T12 with Santa awake: the board gets its 25 and him, and the row says 25", async () => {
    __resetSantaForTests();
    await list({ [A]: 25 });
    const { rows, binding } = metrics();
    const { q, hexes } = sky(45);
    const lat = Number(/lat=([\d.]+)/.exec(q)![1]);
    const plan = passPlan(lat, 20, 40) as Plan;
    let k = 0;
    while (passCentre(plan, k) < 1798156800) k++; // the first pass after 2026-12-25T00:00Z, inside his window
    const r = await radar(q, {}, { METRICS: binding, SANTA_CLOCK_OFFSET_S: String(passCentre(plan, k) - Math.floor(Date.now() / 1000)) });
    expect([r.n, r.rows.length, r.rows[25]?.[1]]).toEqual([26, 26, "SANTA"]);
    expect(r.hexes.slice(0, 25)).toEqual(hexes.slice(0, 25));
    expect([rows[0]?.blobs[6], rows[0]?.doubles[4]]).toEqual(["n", 25]);
  });

  it("T13 the request's log line has no new key, and the list's own line says its state and no label", async () => {
    const lines: string[] = [];
    vi.spyOn(console, "log").mockImplementation((...a: unknown[]) => { lines.push(a.map(String).join(" ")); });
    await list({ [A]: 25, [B]: 20 });
    const { q } = sky(45, 3);
    await radar(q);
    await radar(q); // remembered: no second line
    const next = async (raw: string | null, kv: KVNamespace = env.ENRICH_KV) => {
      __resetShortListForTests({ keepState: true }); // the minute is over
      if (raw === null) await env.ENRICH_KV.delete(KEY);
      else await env.ENRICH_KV.put(KEY, raw);
      await radar(q, {}, { ENRICH_KV: kv });
    };
    await next(JSON.stringify({ until: FAR, boards: { [A]: 25, [B]: 20 } })); // read again, the same: still no second line
    await next("{");
    await next(null);
    await next(JSON.stringify({ until: FAR, boards: {} })); // a list of nobody is a mistake, not a list
    await next(JSON.stringify({ until: 1, boards: { [A]: 25 } }));
    await next(JSON.stringify({ until: FAR, boards: { [A]: 25 } }), spyKv(true).kv);
    const parsed = lines.map((l) => JSON.parse(l) as Record<string, unknown>);
    const req = parsed.filter((l) => l.evt === "req");
    expect(req.length).toBe(8);
    for (const l of req) {
      expect(Object.keys(l).filter((k) => k !== "upstream" && k !== "upstreamMs").sort())
        .toEqual(["authPath", "cache", "colo", "devl", "ep", "evt", "fw", "model", "ms", "status"]);
    }
    expect(parsed.filter((l) => l.evt === "shortlist")).toEqual([
      { evt: "shortlist", state: "on", boards: 2 },
      { evt: "shortlist", state: "refused", boards: 0 },
      { evt: "shortlist", state: "none", boards: 0 },
      { evt: "shortlist", state: "refused", boards: 0 },
      { evt: "shortlist", state: "ended", boards: 1 },
      { evt: "shortlist", state: "unreadable", boards: 0 },
    ]);
    for (const l of lines.filter((x) => x.includes("shortlist"))) expect([l.includes(A), l.includes(B)]).toEqual([false, false]);
  });
});

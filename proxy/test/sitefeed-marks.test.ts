// The site feed's list of privacy marks (src/sitefeed/bend.ts, MarkStore; docs/bend-site-feed.md "A mark is kept for an
// hour"): M1-M14. Every row was seen red once.
import { env, fetchMock, runInDurableObject } from "cloudflare:test";
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { classify } from "../src/screen/classes";
import { DetailsCore } from "../src/screen/details";
import { __resetSiteFeedForTests, extractRaw, readSnapshot, type SiteAircraft, type Snapshot } from "../src/sitefeed/bend";
import type { Env } from "../src/types";
import { __resetBreakersForTests } from "../src/upstreams/types";
import { SCHEMA_V } from "../src/schema";
import { apiRequest, call, makeAc, pointBody } from "./helpers";

const T0 = 1_800_000_000_000;
const MIN = 60_000;
const ONE = "b2a001";
type Obj = { fetch(r: Request): Promise<Response>; alarm?(): Promise<void> };

const clock = { t: T0 };
const rec = (hex: string, mark?: unknown, over: Record<string, unknown> = {}) =>
  makeAc({ hex, flight: `T${hex.slice(-3).toUpperCase()} `, lat: 44.1, lon: -121.3, t: "C172", desc: "CESSNA 172", ...(mark === undefined ? {} : { dbFlags: mark }), ...over });
const pic = (raw: unknown[], source = "adsb.fi", atMs = clock.t): Snapshot => ({ t: Math.floor(atMs / 1000), source, aircraft: extractRaw(raw) });
const DO = "https://bend-snapshot.internal";

/** The real Durable Object with real storage, on the made-up clock. `restart` = a new object over the same storage. */
async function inDO<R>(name: string, f: (d: ReturnType<typeof drive>) => Promise<R>, over: Record<string, unknown> = {}): Promise<R> {
  const ns = env.BEND_SNAPSHOT as DurableObjectNamespace;
  const e = { ...env, SITE_FEED_BEND: "on", SITE_FEED_BEND_ASK: undefined, METRICS: undefined, ...over } as unknown as Env;
  return runInDurableObject(ns.get(ns.idFromName(name)), async (instance, state) => {
    const make = () => new (instance.constructor as new (c: DurableObjectState, e: Env) => Obj)(state, e);
    return f(drive(make, state));
  });
}
function drive(make: () => Obj, state: DurableObjectState) {
  const d = {
    o: make(),
    state,
    restart: () => void (d.o = make()),
    put: async (s: Snapshot) => (await d.o.fetch(new Request(`${DO}/put`, { method: "PUT", body: JSON.stringify(s) }))).status,
    raw: (q = "") => d.o.fetch(new Request(`${DO}/get${q}`)),
    get: async (q = "") => ((await (await d.raw(q)).json()) as Snapshot).aircraft as SiteAircraft[],
    /** The list as it lies in storage, and the alarm in ms from now. */
    list: () => state.storage.get<Map<string, { bits: number; seen: number }>>("marks"),
    alarmIn: async () => { const a = await state.storage.getAlarm(); return a === null ? null : a - clock.t; },
    /** What a reader sees of one aircraft, by the details service's own rule. */
    cls: async (hex = ONE, q = "") => {
      const a = (await d.get(q)).find((x) => x.hex === hex);
      return a ? classify(a) : "absent";
    },
  };
  return d;
}

beforeEach(() => {
  clock.t = T0;
  vi.spyOn(Date, "now").mockImplementation(() => clock.t);
  __resetSiteFeedForTests();
  __resetBreakersForTests();
});
afterEach(() => vi.restoreAllMocks());

describe("M1 one source marks it, the other doesn't: hidden", () => {
  it.each([["PIA", 4], ["LADD", 8], ["both", 12]] as const)("M1 %s", async (name, mark) => {
    await inDO(`m1-${name}`, async (d) => {
      expect(await d.put(pic([rec(ONE, mark)], "adsb.fi"))).toBe(204);
      expect(await d.cls()).toBe("private");
      clock.t += 10_000;
      expect(await d.put(pic([rec(ONE)], "adsb.lol"))).toBe(204);
      expect(await d.cls()).toBe("private");
    });
  });
});

describe("M2 nothing marked", () => {
  it("M2 absent, 0, 1, 2, 3: shown, and the answer is byte for byte the stored picture", async () => {
    await inDO("m2", async (d) => {
      const s = pic([undefined, 0, 1, 2, 3].map((m, i) => rec(`b2a00${i}`, m)));
      await d.put(s);
      clock.t += 10_000;
      const s2 = pic([undefined, 0, 1, 2, 3].map((m, i) => rec(`b2a00${i}`, m)));
      await d.put(s2);
      expect(await (await d.raw()).text()).toBe(JSON.stringify(s2));
      expect([await d.list(), await d.alarmIn()]).toEqual([undefined, null]);
      for (const a of await d.get()) expect(classify(a)).toBe("public");
    });
  });
});

const ASK = {
  SITE_FEED_BEND_ASK: "on", UPSTREAM_ADSB_FI_ENABLED: "true", UPSTREAM_ADSB_FI_DATA_BASE: "https://data.example.test/api",
  ADSBFI_API_KEY: "made-up-key-for-tests",
};
const answers = (f: () => Response) => vi.spyOn(globalThis, "fetch").mockImplementation(async () => f());
const ok = (raw: unknown[], atMs = clock.t) => Response.json({ ac: raw, now: atMs, total: raw.length });

describe("M3/M8 our own question", () => {
  it.each([500, 403])("M3 marked, then our question fails with %s, then a board's picture without the mark: hidden", async (status) => {
    await inDO(`m3-${status}`, async (d) => {
      const f = answers(() => ok([rec(ONE, 8)]));
      expect(await d.cls(ONE, "?ask=1")).toBe("private");
      clock.t += 11_000;
      f.mockImplementation(async () => new Response("no", { status }));
      await d.raw("?ask=1");
      expect(await d.put(pic([rec(ONE)], "adsb.lol"))).toBe(204);
      expect(await d.cls()).toBe("private");
    }, ASK);
  });
  it("M8 our question's marked answer counts, also when it is refused as older than the stored picture", async () => {
    await inDO("m8", async (d) => {
      expect(await d.put(pic([rec(ONE)], "adsb.lol"))).toBe(204);
      expect(await d.cls()).toBe("public");
      answers(() => ok([rec(ONE, 4)], clock.t - 5_000));
      expect(await d.cls(ONE, "?ask=1")).toBe("private");
      expect(((await d.state.storage.get("snap")) as Snapshot).source).toBe("adsb.lol"); // the older one was not stored
    }, ASK);
  });
});

describe("M4 unmarked first, then marked", () => {
  it("M4 shown, then hidden from that picture on, for the reader and for the details service", async () => {
    await inDO("m4", async (d) => {
      const ns = { idFromName: (n: string) => n, get: () => ({ fetch: (u: string) => d.o.fetch(new Request(u)) }) };
      const e = { ...env, SITE_FEED_BEND: "on", SITE_FEED_BEND_ASK: undefined, BEND_SNAPSHOT: ns } as unknown as Env;
      const noCache = { match: async () => undefined, put: async () => undefined } as unknown as Cache;
      await env.ENRICH_KV.put("cfg:screen-blocked", "[]");
      // No look-up is allowed (0 a minute), so "limited" = it passed the class rule and would have been looked up.
      const core = new DetailsCore(
        { SITE_FEED: { snapshot: () => readSnapshot(e, clock.t, noCache) }, ENRICH_KV: env.ENRICH_KV, SCREEN_LIMIT_WEBSITE_PER_MIN: "99", SCREEN_RESOLVE_PER_MIN: "0" },
        () => undefined,
      );
      const ask = async () => (await core.serve({ method: "enrich", caller: "website", model: "s3-128", hex: ONE })).answer;
      await d.put(pic([rec(ONE)], "adsb.lol"));
      expect([await d.cls(), await ask()]).toEqual(["public", { ok: false, reason: "limited" }]);
      clock.t += 10_000;
      await d.put(pic([rec(ONE, 4)], "adsb.fi"));
      expect([await d.cls(), await ask()]).toEqual(["private", { ok: false, reason: "private" }]);
      clock.t += 10_000;
      await d.put(pic([rec(ONE)], "adsb.lol"));
      expect([await d.cls(), await ask()]).toEqual(["private", { ok: false, reason: "private" }]);
    });
  });
});

describe("M5 60 minutes", () => {
  it("M5 hidden until 60 min after it was last SEEN, marked or not; then as the picture says", async () => {
    await inDO("m5", async (d) => {
      await d.put(pic([rec(ONE, 8)]));
      for (const m of [50, 100]) {
        clock.t = T0 + m * MIN;
        await d.put(pic([rec(ONE)]));
        expect(await d.cls()).toBe("private");
      }
      clock.t = T0 + 160 * MIN - 1;
      expect(await d.cls()).toBe("private");
      clock.t = T0 + 160 * MIN;
      expect(await d.cls()).toBe("public"); // before any alarm: what is due does not count
      await d.put(pic([rec(ONE)]));
      expect(await d.cls()).toBe("public"); // and being seen again does not bring it back
    });
  });
});

describe("M6 a restart, or an object that was asleep", () => {
  it.each([["marked", 8], ["not marked", undefined]] as const)("M6 the last picture was %s: still hidden", async (name, mark) => {
    await inDO(`m6-${name}`, async (d) => {
      await d.put(pic([rec(ONE, 8)]));
      clock.t += 10_000;
      await d.put(pic([rec(ONE, mark)], "adsb.lol"));
      d.restart();
      expect(await d.cls()).toBe("private");
      clock.t += 40 * MIN;
      d.restart();
      await d.put(pic([rec(ONE)], "adsb.lol"));
      expect(await d.cls()).toBe("private");
    });
  });
  it("M6c a picture counts from its own time, not from when it came", async () => {
    await inDO("m6c", async (d) => {
      await d.put(pic([rec(ONE), rec("b2a002")]));
      expect(await d.put(pic([rec(ONE, 8)], "adsb.fi", T0 - 60 * MIN + 1_000))).toBe(409);
      expect(await d.put(pic([rec("b2a002", 8)], "adsb.fi", T0 - 60 * MIN))).toBe(409);
      expect([await d.cls(), await d.cls("b2a002")]).toEqual(["private", "public"]);
      clock.t += 1_000;
      expect(await d.cls()).toBe("public");
    });
  });
});

describe("M7 a refused picture", () => {
  it("M7 its marks count, whether it came too soon or was too old", async () => {
    await inDO("m7", async (d) => {
      await d.put(pic([rec(ONE), rec("b2a002")]));
      clock.t += 5_000;
      expect(await d.put(pic([rec(ONE, 8)]))).toBe(409);
      expect(await d.cls()).toBe("private");
      clock.t += 10_000;
      expect(await d.put(pic([rec("b2a002", 4)], "adsb.lol", T0 - 5_000))).toBe(412);
      expect(await d.cls("b2a002")).toBe("private");
    });
  });
});

describe("M9 it only hides", () => {
  it("M9 the same aircraft in the same order, everything else unchanged, nobody shown because of it", async () => {
    await inDO("m9", async (d) => {
      const kinds = [undefined, 0, 1, 2, 4, 5, 8, 12, "8", 16];
      const at = (i: number) => `b3${String(i).padStart(4, "0")}`;
      const first = [...Array.from({ length: 40 }, (_, i) => rec(at(i), kinds[i % 10])), rec("", 8), rec("b3ffff", 8)];
      const second = [...Array.from({ length: 40 }, (_, i) => rec(at(i), kinds[Math.floor(i / 4)])), rec("")];
      await d.put(pic(first));
      clock.t += 10_000;
      const s = pic(second);
      await d.put(s);
      const got = await d.get();
      expect(got.map((a) => a.hex)).toEqual(s.aircraft.map((a) => a.hex));
      let hiddenByMemory = 0;
      for (const [i, a] of got.entries()) {
        const src = s.aircraft[i]! as SiteAircraft;
        const { dbFlags: f, dbFlagsBad: b, ...rest } = a;
        const { dbFlags: f0, dbFlagsBad: b0, ...rest0 } = src;
        expect(rest).toEqual(rest0);
        expect((f ?? 0) & (f0 ?? 0)).toBe(f0 ?? 0); // no bit of the picture's own is lost
        expect((f ?? 0) & 3).toBe((f0 ?? 0) & 3); // military and interesting: exactly the picture's
        if (b0) expect(b).toBe(true);
        const before = classify(src), marked = i < 40 && [4, 5, 8, 12].includes(kinds[i % 10] as never);
        expect(classify(a)).toBe(before === "private" || marked ? "private" : "public");
        if (before === "public" && marked) hiddenByMemory++;
      }
      expect(hiddenByMemory).toBeGreaterThan(5); // CONTROL: the memory did something here
      expect(classify(got[40]!)).toBe("public"); // no address: it was never remembered
    });
  });
});

describe("M10 what lies on disk, and nothing in a log or an answer", () => {
  it("M10 two rows: the picture as its source sent it, and address, mark, last seen; no log line, no count, no header", async () => {
    const lines: unknown[] = [], points: unknown[] = [];
    for (const k of ["log", "warn", "error", "info", "debug"] as const) vi.spyOn(console, k).mockImplementation((...a) => void lines.push(a));
    await inDO("m10", async (d) => {
      await d.put(pic([rec(ONE, 8)]));
      clock.t += 10_000;
      const s = pic([rec(ONE)], "adsb.lol");
      await d.put(s);
      const r = await d.raw();
      expect(Object.keys((await r.clone().json()) as object)).toEqual(["t", "source", "aircraft"]);
      expect([...r.headers.keys()]).toEqual(["content-type"]);
      expect([...(await d.state.storage.list()).keys()]).toEqual(["marks", "snap"]);
      expect([...(await d.list())!]).toEqual([[ONE, { bits: 8, seen: clock.t }]]);
      expect(await d.state.storage.get("snap")).toEqual({ ...JSON.parse(JSON.stringify(s)), writtenAt: clock.t });
      for (const p of ["/marks", "/list", "/", "/get/marks"]) expect((await d.o.fetch(new Request(`${DO}${p}`))).status).toBe(405);
    }, { METRICS: { writeDataPoint: (p: unknown) => void points.push(p) } });
    expect(lines).toEqual([]);
    expect(points).toEqual([]);
  });
});

describe("M12 what is never remembered", () => {
  it.each([["8"], [16]])("M12a a damaged mark (%s) hides in its own picture only", async (mark) => {
    await inDO(`m12a-${mark}`, async (d) => {
      await d.put(pic([rec(ONE, mark)]));
      expect(await d.cls()).toBe("private");
      clock.t += 10_000;
      await d.put(pic([rec(ONE)], "adsb.lol"));
      expect(await d.cls()).toBe("public");
      expect(await d.list()).toBeUndefined();
    });
  });
  it("M12b a readable mark, then a damaged one, then none: hidden all three times", async () => {
    await inDO("m12b", async (d) => {
      const seen = [];
      for (const m of [8, "8", undefined]) {
        await d.put(pic([rec(ONE, m)]));
        seen.push(await d.cls());
        clock.t += 10_000;
      }
      expect(seen).toEqual(["private", "private", "private"]);
    });
  });
  it("M12c an aircraft from abroad without a mark: shown, and not in the memory", async () => {
    await inDO("m12c", async (d) => {
      const abroad = ["400001", "3c0001", "c00001", "7c0001"];
      for (let n = 0; n < 2; n++) {
        await d.put(pic(abroad.map((h) => rec(h))));
        for (const h of abroad) expect(await d.cls(h)).toBe("public");
        clock.t += 10_000;
      }
      expect(await d.list()).toBeUndefined();
    });
  });
});

describe("M13 the list is full", () => {
  it("M13 the one last seen longest ago goes, and it is counted", async () => {
    const events: string[] = [];
    await inDO("m13", async (d) => {
      const many = (from: number, n: number) => Array.from({ length: n }, (_, i) => rec((0xb40000 + from + i).toString(16), 8));
      await d.put(pic(many(0, 5_000)));
      clock.t += 10_000;
      await d.put(pic(many(5_000, 5_000)));
      clock.t += 10_000;
      await d.put(pic(many(0, 1))); // seen again: no longer the oldest
      expect([(await d.list())!.size, events.length]).toEqual([10_000, 0]);
      clock.t += 10_000;
      await d.put(pic(many(10_000, 1)));
      const list = (await d.list())!;
      expect([list.size, events]).toEqual([10_000, ["marks_full"]]);
      expect(list.has("b40000")).toBe(true);
      expect([list.has("b40001"), list.has("b4270f"), list.has("b42710")]).toEqual([false, true, true]);
    }, { METRICS: { writeDataPoint: (p: { blobs: string[] }) => void events.push(p.blobs[1]!) } });
  });
});

describe("M14 off the list without anybody looking", () => {
  /** What Cloudflare does when it is due: the alarm is taken away, then the object, here a fresh one, is called. */
  const ring = async (d: ReturnType<typeof drive>) => {
    clock.t = (await d.state.storage.getAlarm())!;
    await d.state.storage.deleteAlarm();
    d.restart();
    await d.o.alarm!();
  };
  it("M14a the alarm takes each one off the list on time, then the list itself, and stops", async () => {
    await inDO("m14a", async (d) => {
      await d.put(pic([rec(ONE, 8), rec("b2a002", 4)]));
      expect(await d.alarmIn()).toBe(60 * MIN);
      clock.t += 20 * MIN;
      await d.put(pic([rec(ONE)]));
      expect(await d.alarmIn()).toBe(40 * MIN);
      await ring(d);
      expect([[...(await d.list())!.keys()], await d.alarmIn()]).toEqual([[ONE], 20 * MIN]);
      await ring(d);
      expect([await d.list(), await d.alarmIn()]).toEqual([undefined, null]);
      expect([...(await d.state.storage.list()).keys()]).toEqual(["snap"]);
      expect(clock.t).toBe(T0 + 80 * MIN);
    });
  });
  it.each(["put", "setAlarm"] as const)("M14b storage refuses the marks (%s): the picture is not stored either", async (what) => {
    await inDO(`m14b-${what}`, async (d) => {
      await d.put(pic([rec(ONE, 8)]));
      await d.state.storage.deleteAlarm();
      clock.t += 10_000;
      const real = d.state.storage.put.bind(d.state.storage) as (k: string, v: unknown) => Promise<void>;
      if (what === "setAlarm") vi.spyOn(d.state.storage, "setAlarm").mockRejectedValue(new Error("no"));
      else vi.spyOn(d.state.storage, "put").mockImplementation((async (k: string, v: unknown) => { if (k === "marks") throw new Error("no"); return real(k, v); }) as never);
      await expect(d.put(pic([rec(ONE)], "adsb.lol"))).rejects.toThrow("no");
      expect(((await d.state.storage.get("snap")) as Snapshot).source).toBe("adsb.fi");
      expect(await d.cls()).toBe("private");
    });
  });
});

describe("M11 the boards", () => {
  it("M11 a board's answer is the same bytes with the feed off, and with it on and this very aircraft remembered as marked", async () => {
    vi.restoreAllMocks(); // the real clock: the boards' path has its own
    fetchMock.activate();
    fetchMock.disableNetConnect();
    const path = "/v2/lat/44.10/lon/-121.25/dist/89";
    const sky = pointBody([rec(ONE), rec("b2a002", 8), rec("b2a003", 1)]);
    const req = () => apiRequest("/v1/blips?lat=44.1&lon=-121.25&r=160&limit=9");
    const key = new Request(`https://blips-cache.internal/v1/blips?lat=44.10&lon=-121.25&r=160&limit=9&sv=${SCHEMA_V}`);
    const once = async (over: Record<string, unknown>) => {
      await caches.default.delete(key);
      __resetSiteFeedForTests();
      fetchMock.get("https://api.adsb.lol").intercept({ path }).reply(200, sky);
      const r = await call(req(), over);
      return { status: r.status, type: r.headers.get("Content-Type"), body: await r.text() };
    };
    const off = await once({ SITE_FEED_BEND: undefined });
    const ns = env.BEND_SNAPSHOT as DurableObjectNamespace;
    const stub = ns.get(ns.idFromName("bend"));
    await stub.fetch(`${DO}/put`, { method: "PUT", body: JSON.stringify({ t: Math.floor(Date.now() / 1000) - 60, source: "adsb.fi", aircraft: extractRaw([rec(ONE, 8)]) }) });
    const points: string[] = [];
    const on = await once({ SITE_FEED_BEND: "on", METRICS: { writeDataPoint: (p: { blobs: string[] }) => void points.push(p.blobs[1]!) } });
    expect(off.status).toBe(200);
    expect(off.body).toContain(ONE);
    expect(on).toEqual(off);
    // CONTROLS: this very request reached the storage object (refused, 10 s aren't over), and there the aircraft is marked.
    expect(points).toContain("refused_30s");
    const held = (((await (await stub.fetch(`${DO}/get`)).json()) as Snapshot).aircraft as SiteAircraft[]).find((a) => a.hex === ONE);
    expect(held && classify(held)).toBe("private");
    fetchMock.assertNoPendingInterceptors();
  });
});

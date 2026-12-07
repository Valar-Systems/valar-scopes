// W01-W14 of the Santa registration (_handoffs/map-server/santa/santa-registration-20261207.md, 3760f9c914ae,
// section 7): the Worker, through its own dispatch. Each test is named by its id. Time is moved into the window by
// the staging seam SANTA_CLOCK_OFFSET_S, passed as an env override exactly as staging would set it.
//
// CONTROLS (W01, W08, W12, W13, W14) touch no santa function that the stub makes throw, so they are green against the
// stub as section 7 predicts; every other test is red against it.
import { fetchMock } from "cloudflare:test";
import { env } from "cloudflare:test";
import { afterEach, beforeAll, describe, expect, it, vi } from "vitest";
import src from "virtual:santa-sources";
import {
  SANTA,
  STOPS,
  __expireSantaMemoForTests,
  __resetSantaForTests,
  hexFor,
  passCentre,
  passPlan,
  type Plan,
} from "../src/santa/santa";
import { apiRequest, call, makeAc, pointBody } from "./helpers";

beforeAll(() => {
  fetchMock.activate();
  fetchMock.disableNetConnect();
});
afterEach(() => vi.restoreAllMocks());

const LOL = "https://api.adsb.lol";
const ENV_LO = 1798027200;
const ENV_HI = 1798286400;
const MID = 1798156800; // 2026-12-25T00:00Z, inside the envelope

/** Reset santa's per-isolate memo when the module is built; a no-op against the stub (controls only). */
function resetIfBuilt(): void {
  try {
    __resetSantaForTests();
  } catch (e) {
    if (!(e instanceof Error) || e.message !== "santa: not built") throw e;
  }
}
/** A KV that records every key read and can fail one key's read (the seamed read error). */
function spyKv(failKey?: string): { kv: KVNamespace; reads: string[] } {
  const base = env.ENRICH_KV;
  const reads: string[] = [];
  const kv = {
    get: (key: string, ...a: unknown[]) => {
      reads.push(key);
      if (key === failKey) return Promise.reject(new Error("seamed KV read error"));
      return (base.get as (k: string, ...x: unknown[]) => unknown)(key, ...a);
    },
    getWithMetadata: (key: string, ...a: unknown[]) => {
      reads.push(key);
      return (base.getWithMetadata as (k: string, ...x: unknown[]) => unknown)(key, ...a);
    },
    put: base.put.bind(base),
    list: base.list.bind(base),
    delete: base.delete.bind(base),
  } as unknown as KVNamespace;
  return { kv, reads };
}
const offsetTo = (tEff: number, tNow: number) => String(tEff - tNow);
function firstAlertCentre(lat: number, lon: number, r: number): number {
  const plan = passPlan(lat, lon, r) as Plan;
  for (let k = 0; ; k++) {
    const t = passCentre(plan, k);
    const local = t + Math.round(lon * 240);
    if (k % 4 === 0 && local >= 1798070400 && t >= ENV_LO) return t;
  }
}
async function blips(lat: string, lon: string, r: number, limit: number, overrides: Record<string, unknown> = {}) {
  const res = await call(apiRequest(`/v1/blips?lat=${lat}&lon=${lon}&r=${r}&limit=${limit}`), overrides);
  expect(res.status).toBe(200);
  return { res, text: await res.text() };
}
const santaRows = (body: { a: unknown[][] }) => body.a.filter((row) => row[1] === "SANTA");
const isSantaLog = (line: string) => {
  try {
    return (JSON.parse(line) as { evt?: string }).evt === "santa";
  } catch {
    return false;
  }
};

describe("Santa on the wire (registration section 7)", () => {
  it("W14 CONTROL: outside the envelope a /blips request reads no cfg:santa", async () => {
    resetIfBuilt();
    const { kv, reads } = spyKv();
    fetchMock.get(LOL).intercept({ path: "/v2/lat/-23.55/lon/-46.65/dist/24" }).reply(200, pointBody([makeAc({ lat: -23.55, lon: -46.65 })], Date.now()));
    await blips("-23.55", "-46.65", 40, 40, { ENRICH_KV: kv });
    // The spy is wired into the Worker: it saw the auth layer's revocation read. That read is memoised per isolate for
    // 60 s (revocation.ts), so this test runs FIRST in the file, where the memo is cold; moved, it fails loudly.
    expect(reads).toContain("cfg:revoked");
    expect(reads).not.toContain("cfg:santa");
  });

  it("W01 CONTROL: outside the envelope the /blips body is byte-identical to today's", async () => {
    resetIfBuilt();
    const nowMs = Date.now();
    fetchMock.get(LOL).intercept({ path: "/v2/lat/35.00/lon/139.00/dist/24" }).reply(200, pointBody([makeAc({ lat: 35.0, lon: 139.0 })], nowMs));
    const { text } = await blips("35.00", "139.00", 40, 40);
    const row = ["4b1817", "SWR123", 350000, 1390000, 37000, 451, 231, -704, 4, 2];
    expect(text).toBe(JSON.stringify({ v: 1, t: Math.floor(nowMs / 1000), n: 1, a: [row] }));
  });

  it("W02 one SANTA row at the hand-computed alert pass (47.40, 8.55, r 40: MXP, k 72)", async () => {
    __resetSantaForTests();
    // By hand from section 2, not from the module: stop 183 (MXP) is the nearest with a lower latitude; v = 450 kt,
    // T = 345.6 s, P = 1200, phase = 183 * 420 mod 1200 = 60, c_72 = 1798070400 + 60 + 72 * 1200 = 1798156860.
    const nowMs = Date.now();
    fetchMock.get(LOL).intercept({ path: "/v2/lat/47.40/lon/8.55/dist/24" }).reply(200, pointBody([makeAc()], nowMs));
    const { text } = await blips("47.40", "8.55", 40, 40, { SANTA_CLOCK_OFFSET_S: offsetTo(1798156860, Math.floor(nowMs / 1000)) });
    const body = JSON.parse(text);
    expect(body.n).toBe(2);
    expect(santaRows(body)).toEqual([["b1216e", "SANTA", 474000, 85500, 2500, 450, 180, 0, 0, 0]]);
    expect(body.a[0][0]).toBe("4b1817");
  });

  it("W03 during a pass the served body has him and the cached tile does not", async () => {
    __resetSantaForTests();
    const t = firstAlertCentre(51.5, -0.1, 25);
    const nowMs = Date.now();
    fetchMock.get(LOL).intercept({ path: "/v2/lat/51.50/lon/-0.10/dist/24" }).reply(200, pointBody([makeAc({ lat: 51.5, lon: -0.1 })], nowMs));
    const { text } = await blips("51.50", "-0.10", 25, 40, { SANTA_CLOCK_OFFSET_S: offsetTo(t, Math.floor(nowMs / 1000)) });
    expect(santaRows(JSON.parse(text)).length).toBe(1);
    const stored = await caches.default.match(new Request("https://blips-cache.internal/v1/blips?lat=51.50&lon=-0.10&r=40&limit=40&sv=1"));
    expect(stored).toBeDefined();
    const cached = JSON.parse(await (stored as Response).text());
    expect(santaRows(cached)).toEqual([]);
    expect(cached.n).toBe(1);
  });

  it("W04 for limit 1..60, n = a.length <= limit, and with a full list he replaces the last row", async () => {
    __resetSantaForTests();
    const t = firstAlertCentre(30.0, 31.2, 40);
    // 60 aircraft at strictly increasing distance from the tile centre, so the order is known.
    const fleet = Array.from({ length: 60 }, (_, i) =>
      makeAc({ hex: (0x700000 + i).toString(16), lat: 30.0 + 0.001 * (i + 1), lon: 31.2 }),
    );
    for (let limit = 1; limit <= 60; limit++) {
      const nowMs = Date.now();
      fetchMock.get(LOL).intercept({ path: "/v2/lat/30.00/lon/31.20/dist/24" }).reply(200, pointBody(fleet, nowMs));
      const { text } = await blips("30.00", "31.20", 40, limit, { SANTA_CLOCK_OFFSET_S: offsetTo(t, Math.floor(nowMs / 1000)) });
      const body = JSON.parse(text);
      expect(body.n).toBe(body.a.length);
      expect(body.n).toBe(limit);
      expect(body.a[limit - 1][1]).toBe("SANTA");
      expect(body.a.slice(0, limit - 1).map((row: unknown[]) => row[0])).toEqual(
        fleet.slice(0, limit - 1).map((a) => a.hex),
      );
    }
  }, 120_000);

  it("W05 kill: absent and 'on' run; 'off', 'x', empty and a failed read kill", async () => {
    const t = firstAlertCentre(40.0, -3.7, 40);
    const cases: Array<[string, string | null, boolean, boolean]> = [
      ["absent", null, false, true],
      ["on", "on", false, true],
      ["off", "off", false, false],
      ["x", "x", false, false],
      ["empty", "", false, false],
      ["read error", null, true, false],
    ];
    let limit = 40;
    for (const [name, value, fail, rows] of cases) {
      __resetSantaForTests();
      if (value === null) await env.ENRICH_KV.delete("cfg:santa");
      else await env.ENRICH_KV.put("cfg:santa", value);
      const { kv } = spyKv(fail ? "cfg:santa" : undefined);
      const nowMs = Date.now();
      fetchMock.get(LOL).intercept({ path: "/v2/lat/40.00/lon/-3.70/dist/24" }).reply(200, pointBody([makeAc({ lat: 40.0, lon: -3.7 })], nowMs));
      const { text } = await blips("40.00", "-3.70", 40, limit--, { SANTA_CLOCK_OFFSET_S: offsetTo(t, Math.floor(nowMs / 1000)), ENRICH_KV: kv });
      expect([name, santaRows(JSON.parse(text)).length]).toEqual([name, rows ? 1 : 0]);
    }
    await env.ENRICH_KV.delete("cfg:santa");
  });

  const MXP = STOPS.findIndex((s) => s.code === "MXP");
  async function enrich(hex: string, cs: string, offset: number, kv?: KVNamespace) {
    const res = await call(apiRequest(`/v1/enrich/${hex}?cs=${cs}&lat=47.40&lon=8.55&trk=180`), {
      SANTA_CLOCK_OFFSET_S: String(offset),
      ...(kv ? { ENRICH_KV: kv } : {}),
    });
    expect(res.status).toBe(200);
    return res.json() as Promise<Record<string, unknown>>;
  }
  const midOffset = () => MID - Math.floor(Date.now() / 1000);
  const EMPTY = { v: 1, r: "", t: "", tn: "", op: "", o: "", d: "" };

  it("W06 his card, both directions", async () => {
    __resetSantaForTests();
    expect(MXP).toBeGreaterThanOrEqual(0);
    expect(await enrich(hexFor(MXP, 0), "SANTA", midOffset())).toEqual({ v: 1, r: "", t: "", tn: "Reindeer sleigh", op: "", o: "NPOL", d: "MXP" });
    expect(await enrich(hexFor(MXP, 1), "SANTA", midOffset())).toEqual({ v: 1, r: "", t: "", tn: "Reindeer sleigh", op: "", o: "MXP", d: "NPOL" });
  });

  it("W07 cs SANTA outside the envelope, killed, or on an unassigned hex: the empty body and no fetch", async () => {
    __resetSantaForTests();
    const spy = vi.spyOn(globalThis, "fetch");
    expect(await enrich(hexFor(MXP, 0), "SANTA", 0)).toEqual(EMPTY); // Dec 7: outside
    expect(await enrich(hexFor(MXP, 0), "SANTA", ENV_HI - Math.floor(Date.now() / 1000) + 60)).toEqual(EMPTY); // after
    const unassigned = (SANTA.BLOCK_LO + 2 * STOPS.length).toString(16);
    expect(await enrich(unassigned, "SANTA", midOffset())).toEqual(EMPTY);
    await env.ENRICH_KV.put("cfg:santa", "off");
    __resetSantaForTests();
    expect(await enrich(hexFor(MXP, 1), "SANTA", midOffset())).toEqual(EMPTY);
    await env.ENRICH_KV.delete("cfg:santa");
    expect(spy).not.toHaveBeenCalled();
  });

  it("W08 CONTROL: an in-block hex with another callsign takes the normal path", async () => {
    resetIfBuilt();
    const { kv, reads } = spyKv();
    // b12001 is typed, not derived: the control must not touch a stub function.
    await call(apiRequest("/v1/enrich/b12001?cs=UAL1&lat=47.40&lon=8.55&trk=180"), { SANTA_CLOCK_OFFSET_S: String(MID - Math.floor(Date.now() / 1000)), ENRICH_KV: kv });
    expect(reads).toContain("ac:b12001");
  });

  it("W09 the Santa enrich branch reads no KV key but cfg:santa, and fetches nothing", async () => {
    __resetSantaForTests();
    // The auth layer's own reads, from a request the handler answers without KV (a non-ICAO address).
    const base = spyKv();
    await call(apiRequest("/v1/enrich/2b0001?cs=SANTA"), { ENRICH_KV: base.kv });
    const spy = vi.spyOn(globalThis, "fetch");
    for (const [hex, offset] of [[hexFor(MXP, 0), midOffset()], [hexFor(MXP, 1), 0]] as const) {
      const s = spyKv();
      await enrich(hex, "SANTA", offset, s.kv);
      const extra = s.reads.filter((k) => k !== "cfg:santa" && !base.reads.includes(k));
      expect(extra).toEqual([]);
    }
    expect(spy).not.toHaveBeenCalled();
  });

  it("W10 /healthz carries santa {state, kill, offsetS}", async () => {
    const health = async (offset: number) => {
      __resetSantaForTests();
      const res = await call(new Request("https://proxy.test/healthz"), { SANTA_CLOCK_OFFSET_S: String(offset) });
      return ((await res.json()) as { santa: unknown }).santa;
    };
    const now = () => Math.floor(Date.now() / 1000);
    expect(await health(0)).toEqual({ state: "before", kill: "unread", offsetS: 0 });
    let off = MID - now();
    expect(await health(off)).toEqual({ state: "open", kill: "run", offsetS: off });
    await env.ENRICH_KV.put("cfg:santa", "off");
    off = MID - now();
    expect(await health(off)).toEqual({ state: "open", kill: "killed", offsetS: off });
    await env.ENRICH_KV.delete("cfg:santa");
    off = ENV_HI + 3600 - now();
    expect(await health(off)).toEqual({ state: "after", kill: "unread", offsetS: off });
  });

  it("W11 evt santa logs once per transition", async () => {
    __resetSantaForTests();
    const lines: string[] = [];
    vi.spyOn(console, "log").mockImplementation((...a: unknown[]) => void lines.push(String(a[0])));
    const t = firstAlertCentre(-33.9, 151.2, 40);
    const nowMs = Date.now();
    const offset = { SANTA_CLOCK_OFFSET_S: offsetTo(t, Math.floor(nowMs / 1000)) };
    fetchMock.get(LOL).intercept({ path: "/v2/lat/-33.90/lon/151.20/dist/24" }).reply(200, pointBody([makeAc({ lat: -33.9, lon: 151.2 })], nowMs));
    for (let i = 0; i < 4; i++) await blips("-33.90", "151.20", 40, 40, offset);
    const first = lines.filter(isSantaLog).map((l) => (JSON.parse(l) as { what: string }).what);
    expect(first).toEqual(["envelope_open", "kill_run"]);
    await env.ENRICH_KV.put("cfg:santa", "off");
    __expireSantaMemoForTests();
    await blips("-33.90", "151.20", 40, 40, offset);
    await env.ENRICH_KV.delete("cfg:santa");
    const all = lines.filter(isSantaLog).map((l) => (JSON.parse(l) as { what: string }).what);
    expect(all).toEqual(["envelope_open", "kill_run", "kill_killed"]);
  });

  it("W12 GUARD: SANTA_CLOCK_OFFSET_S is set in no environment but staging", () => {
    let section = "(top level)";
    const offenders: string[] = [];
    for (const line of src.wranglerToml.split("\n")) {
      const header = line.match(/^\s*\[+([^\]]+)\]+/);
      if (header) section = header[1] as string;
      if (/^\s*SANTA_CLOCK_OFFSET_S\s*=/.test(line) && !section.startsWith("env.staging")) offenders.push(section);
    }
    expect(src.wranglerToml).toContain("[env.production"); // the parse saw the production section
    expect(offenders).toEqual([]);
  });

  it("W13 GUARD: nothing under src/screen/ or src/sitefeed/ imports src/santa/", () => {
    const files = Object.keys(src.guarded);
    expect(files.some((f) => f.endsWith("src/screen/answer.ts"))).toBe(true); // the guarded set is the real one
    expect(files.some((f) => f.includes("src/sitefeed/"))).toBe(true);
    // `from "..."`, `import("...")` AND a bare side-effect `import "..."` (X9 found the last one missing).
    const importers = files.filter((f) =>
      /(?:\bfrom\s*|\bimport\s*\(?\s*)["'][^"']*santa[^"']*["']/.test(src.guarded[f] as string),
    );
    expect(importers).toEqual([]);
  });

});

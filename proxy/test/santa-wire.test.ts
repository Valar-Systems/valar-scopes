// W01-W17 of the Santa registration (_handoffs/map-server/santa/santa-registration-20261207.md, section 7 and
// correction 13): the Worker, through its own dispatch. Each test is named by its id. Time is moved by the staging seam
// SANTA_CLOCK_OFFSET_S, passed as an env override exactly as staging would set it: into the window, and also OUT of it,
// so no test depends on the day it runs. (Until 2026-12-11 "outside" was simply today's clock, which would have turned
// every server PR red from 23 Dec, and W10 until the removal in January.) Every other suite runs a year back, by the
// pool's default (vitest.config.mts).
//
// CONTROLS (W01, W08, W12, W13, W14) touch no santa function that the stub makes throw, so they are green against the
// stub as section 7 predicts; every other test is red against it.
import { fetchMock } from "cloudflare:test";
import { env } from "cloudflare:test";
import { afterEach, beforeAll, describe, expect, it, vi } from "vitest";
import src from "virtual:santa-sources";
import { DetailsCore, __tapEnrichRequest, type CoreEnv } from "../src/screen/details";
import { SANTA_PICTURE_KEYS } from "../src/santa/picture-keys.generated";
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
import { apiRequest, call, hexBody, makeAc, pointBody, testEnv } from "./helpers";

beforeAll(() => {
  fetchMock.activate();
  fetchMock.disableNetConnect();
});
afterEach(() => vi.restoreAllMocks());

const LOL = "https://api.adsb.lol";
const ENV_LO = 1798027200;
const ENV_HI = 1798286400;
const MID = 1798156800; // 2026-12-25T00:00Z, inside the envelope
const BEFORE = ENV_LO - 14 * 86400; // 2026-12-09T12:00Z, two weeks before it opens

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
const nowS = () => Math.floor(Date.now() / 1000);
/** The override that puts a request two weeks before his window, whatever the day. */
const outside = () => ({ SANTA_CLOCK_OFFSET_S: offsetTo(BEFORE, nowS()) });
/** The first alert pass by DAY (correction 17): k mod 4 = 0, and both ends of its span in 08:00-21:00 by the sun. */
function firstAlertCentre(lat: number, lon: number, r: number): number {
  const plan = passPlan(lat, lon, r) as Plan;
  const quietAt = (t: number) => {
    const s = (((t + Math.round(lon * 240)) % 86400) + 86400) % 86400;
    return s >= 75600 || s < 28800;
  };
  for (let k = 0; ; k++) {
    const t = passCentre(plan, k);
    const local = t + Math.round(lon * 240);
    const day = !quietAt(t - plan.tPassS / 2) && !quietAt(t + plan.tPassS / 2);
    if (k % 4 === 0 && day && local >= 1798070400 && t >= ENV_LO) return t;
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
    await blips("-23.55", "-46.65", 40, 40, { ENRICH_KV: kv, ...outside() });
    // The spy is wired into the Worker: it saw the auth layer's revocation read. That read is memoised per isolate for
    // 60 s (revocation.ts), so this test runs FIRST in the file, where the memo is cold; moved, it fails loudly.
    expect(reads).toContain("cfg:revoked");
    expect(reads).not.toContain("cfg:santa");
  });

  it("W01 CONTROL: outside the envelope the /blips body is byte-identical to today's", async () => {
    resetIfBuilt();
    const nowMs = Date.now();
    fetchMock.get(LOL).intercept({ path: "/v2/lat/35.00/lon/139.00/dist/24" }).reply(200, pointBody([makeAc({ lat: 35.0, lon: 139.0 })], nowMs));
    const { text } = await blips("35.00", "139.00", 40, 40, outside());
    const row = ["4b1817", "SWR123", 350000, 1390000, 37000, 451, 231, -704, 4, 2, ""];
    expect(text).toBe(JSON.stringify({ v: 1, t: Math.floor(nowMs / 1000), n: 1, a: [row] }));
  });

  it("W02 one SANTA row at the hand-computed alert pass (47.40, 8.55, r 40: MXP, k 28)", async () => {
    __resetSantaForTests();
    // By hand from section 2, not from the module: stop 183 (MXP) is the nearest with a lower latitude; v = 450 kt,
    // T = 345.6 s, P = 1200, phase = 183 * 420 mod 1200 = 60, c_28 = 1798070400 + 60 + 28 * 1200 = 1798104060.
    // 09:55:12 by the sun at 8.55 E, a day pass by the board's hour and by UTC's alike (correction 17's note: k 72 is
    // now a quiet pass, and k 24 starts at 07:58Z).
    const nowMs = Date.now();
    fetchMock.get(LOL).intercept({ path: "/v2/lat/47.40/lon/8.55/dist/24" }).reply(200, pointBody([makeAc()], nowMs));
    const { text } = await blips("47.40", "8.55", 40, 40, { SANTA_CLOCK_OFFSET_S: offsetTo(1798104060, Math.floor(nowMs / 1000)) });
    const body = JSON.parse(text);
    expect(body.n).toBe(2);
    expect(santaRows(body)).toEqual([["b1216e", "SANTA", 474000, 85500, 2500, 450, 180, 0, 10, 0]]);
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

  it("W04 he is one row more, also when the list is full: for limit 1..60 every aircraft keeps its row", async () => {
    __resetSantaForTests();
    // Aircraft at strictly increasing distance from the tile centre, so the order is known.
    const fleet = (n: number, lat: number, lon: number) =>
      Array.from({ length: n }, (_, i) => makeAc({ hex: (0x700000 + i).toString(16), lat: lat + 0.001 * (i + 1), lon }));
    /** The same stored picture twice: as the board would have had it without him, then with him. */
    const both = async (lat: string, lon: string, planes: Record<string, unknown>[], limit: number) => {
      const nowMs = Date.now();
      fetchMock.get(LOL).intercept({ path: `/v2/lat/${lat}/lon/${lon}/dist/24` }).reply(200, pointBody(planes, nowMs));
      const without = JSON.parse((await blips(lat, lon, 40, limit, outside())).text);
      const t = firstAlertCentre(Number(lat), Number(lon), 40);
      const withHim = JSON.parse(
        (await blips(lat, lon, 40, limit, { SANTA_CLOCK_OFFSET_S: offsetTo(t, Math.floor(nowMs / 1000)), BLIPS_FRESH_TTL_MS: "60000" })).text,
      );
      return { without, withHim };
    };
    const planes = fleet(60, 30.0, 31.2);
    for (let limit = 1; limit <= 60; limit++) {
      const { without, withHim } = await both("30.00", "31.20", planes, limit);
      expect(without.a.map((row: unknown[]) => row[0])).toEqual(planes.slice(0, limit).map((a) => a.hex)); // full
      expect([limit, withHim.n, withHim.a.length]).toEqual([limit, limit + 1, limit + 1]);
      expect(withHim.a.slice(0, limit)).toEqual(without.a); // every aircraft, unchanged and in its place
      expect(withHim.a[limit][1]).toBe("SANTA");
    }
    // And a list with room to spare: the same rule.
    const { without, withHim } = await both("30.50", "31.20", fleet(7, 30.5, 31.2), 40);
    expect([without.n, withHim.n, withHim.a.length]).toEqual([7, 8, 8]);
    expect(withHim.a.slice(0, 7)).toEqual(without.a);
    expect(withHim.a[7][1]).toBe("SANTA");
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
  const midOffset = () => MID - nowS();
  const EMPTY = { v: 1, r: "", t: "", tn: "", op: "", o: "", d: "" };

  it("W06 his card, both directions", async () => {
    __resetSantaForTests();
    expect(MXP).toBeGreaterThanOrEqual(0);
    // enrich() sends no firmware header, so the picture is the rectangle (correction 8); P02 does the other sizes.
    const picture = { p: "/api/v1/blipscope/photo/" + SANTA_PICTURE_KEYS.legacy, pk: "hex" };
    expect(SANTA_PICTURE_KEYS.legacy).toMatch(/^photo:SANTA-[0-9a-f]{8}$/);
    expect(await enrich(hexFor(MXP, 0), "SANTA", midOffset())).toEqual({ v: 1, r: "", t: "", tn: "Reindeer sleigh", op: "", o: "NPOL", d: "MXP", ...picture });
    expect(await enrich(hexFor(MXP, 1), "SANTA", midOffset())).toEqual({ v: 1, r: "", t: "", tn: "Reindeer sleigh", op: "", o: "MXP", d: "NPOL", ...picture });
  });

  it("W07 cs SANTA outside the envelope, killed, or on an unassigned hex: the empty body and no fetch", async () => {
    __resetSantaForTests();
    const spy = vi.spyOn(globalThis, "fetch");
    expect(await enrich(hexFor(MXP, 0), "SANTA", BEFORE - nowS())).toEqual(EMPTY); // before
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
    for (const [hex, offset] of [[hexFor(MXP, 0), midOffset()], [hexFor(MXP, 1), BEFORE - nowS()]] as const) {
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
    // With no offset, as production runs: the state is today's own, worked out here from the clock.
    const t = nowS();
    const state = t < ENV_LO ? "before" : t >= ENV_HI ? "after" : "open";
    expect(await health(0)).toEqual({ state, kill: state === "open" ? "run" : "unread", offsetS: 0 });
    let off = BEFORE - nowS();
    expect(await health(off)).toEqual({ state: "before", kill: "unread", offsetS: off });
    off = MID - nowS();
    expect(await health(off)).toEqual({ state: "open", kill: "run", offsetS: off });
    await env.ENRICH_KV.put("cfg:santa", "off");
    off = MID - nowS();
    expect(await health(off)).toEqual({ state: "open", kill: "killed", offsetS: off });
    await env.ENRICH_KV.delete("cfg:santa");
    off = ENV_HI + 3600 - nowS();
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

  it("W13 GUARD: no import path leads from the screen or the site feed to src/santa/, and only index.ts passes him in", () => {
    /** Every file reachable at run time from `roots`, and every import of our own the walk could not follow. */
    const walk = (roots: string[]) => {
      const seen = new Set<string>();
      const lost: string[] = [];
      const todo = [...roots];
      while (todo.length > 0) {
        const f = todo.pop() as string;
        if (seen.has(f)) continue;
        seen.add(f);
        for (const spec of src.imports[f] ?? []) {
          if (!spec.startsWith(".")) {
            if (spec === "<computed>") lost.push(`${f}: ${spec}`);
            continue; // a package or cloudflare:* -- not our source
          }
          const base = new URL(spec, `file:///${f}`).pathname.slice(1);
          const hit = [`${base}.ts`, `${base}/index.ts`, base].find((p) => p in src.imports);
          if (hit) todo.push(hit);
          else lost.push(`${f}: ${spec}`);
        }
      }
      return { seen, lost };
    };
    const under = (dir: string) => Object.keys(src.imports).filter((f) => f.startsWith(dir));
    const santa = (seen: Set<string>) => [...seen].filter((f) => f.startsWith("src/santa/")).sort();

    const screen = walk(under("src/screen/"));
    const siteFeed = walk(under("src/sitefeed/"));
    expect(under("src/sitefeed/").length).toBeGreaterThan(0);
    expect([...screen.lost, ...siteFeed.lost]).toEqual([]);
    expect([santa(screen.seen), santa(siteFeed.seen)]).toEqual([[], []]);
    // CONTROLS: the walk from the screen does go through enrich.ts, and the same walk from the boards' entry finds him.
    expect(screen.seen.has("src/enrich.ts")).toBe(true);
    expect(walk(["src/index.ts"]).seen.has("src/santa/santa.ts")).toBe(true);

    const naming = Object.keys(src.srcTs).filter((f) => !f.startsWith("src/santa/") && (src.srcTs[f] as string).includes("santaEnrich"));
    expect(naming).toEqual(["src/index.ts"]);
  });

  it("W15 the screen's details for his hex and callsign are the normal answer, never his card", async () => {
    __resetSantaForTests();
    const hex = hexFor(MXP, 0); // b1216e, the one W02 pins
    const clock = { SANTA_CLOCK_OFFSET_S: String(midOffset()) }; // inside the envelope; cfg:santa absent = run
    await env.ENRICH_KV.put("cfg:screen-blocked", "[]");
    // The screen hands a callsign on only when the route mirror holds it (details.ts, P-R1). This row makes it hold
    // SANTA, so the callsign does reach handleEnrich and the function argument is all that keeps him out (X12).
    await env.ENRICH_KV.put("rt:SANTA", JSON.stringify({ o: "ZRH", d: "MXP" }));
    fetchMock.get(LOL).intercept({ path: `/v2/hex/${hex}` }).reply(200, hexBody([makeAc({ hex, flight: "SANTA   ", r: "X-SYNTH", t: "A320" })]));
    const row = { hex, cs: "SANTA", lat: 47.4, lon: 8.55, alt_ft: 2500, gs_kt: 450, track_deg: 180, vrate_fpm: 0, category: 0, seen_s: 0, t: "A320", desc: null, dbFlags: null };
    const feed = {
      available: true, v: 2, centre: { lat: 47.45, lon: 8.55 }, radius_km: 40, t: nowS(), age_s: 1, stale: false,
      source: "adsb.lol", attribution: "fixture", attribution_url: "https://example.test/", aircraft: [row],
    };
    const background: Promise<unknown>[] = [];
    const askedFor: Array<string | null> = [];
    __tapEnrichRequest((r) => void askedFor.push(new URL(r.url).searchParams.get("cs")));
    let out;
    try {
      const core = new DetailsCore(
        { ...testEnv(clock), SITE_FEED: { snapshot: async () => feed }, SCREEN_LIMIT_WEBSITE_PER_MIN: "10", SCREEN_RESOLVE_PER_MIN: "10" } as unknown as CoreEnv,
        (p) => void background.push(p),
      );
      out = await core.serve({ method: "enrich", caller: "website", model: "s3-128", hex });
      await Promise.allSettled(background);
    } finally {
      __tapEnrichRequest(undefined);
    }
    expect(askedFor).toEqual(["SANTA"]);
    const text = JSON.stringify(out);
    expect(text).toContain('"r":"X-SYNTH"'); // the normal answer, from the aircraft record
    for (const his of ["Reindeer sleigh", "NPOL", "photo:SANTA"]) expect(text).not.toContain(his);
    // CONTROL: the same hex, callsign and clock on the boards' own path is his card.
    expect((await enrich(hex, "SANTA", midOffset())).tn).toBe("Reindeer sleigh");
  });

  it("W16 a picture past the age limit is refused before he is considered: the plain refusal, and cfg:santa is never read", async () => {
    const nowMs = Date.now() - 2000; // the picture is already two seconds old, so a limit of 0 refuses it
    fetchMock.get(LOL).intercept({ path: "/v2/lat/48.85/lon/2.35/dist/24" }).reply(200, pointBody([makeAc({ lat: 48.85, lon: 2.35 })], nowMs));
    await blips("48.85", "2.35", 40, 40, outside()); // stores the picture
    const clock = offsetTo(firstAlertCentre(48.85, 2.35, 40), Math.floor(nowMs / 1000)); // he is overhead
    const ask = async (limitS: string) => {
      __resetSantaForTests();
      const { kv, reads } = spyKv();
      const res = await call(apiRequest("/v1/blips?lat=48.85&lon=2.35&r=40&limit=40"), {
        SANTA_CLOCK_OFFSET_S: clock, BLIPS_MAX_PICTURE_AGE_S: limitS, BLIPS_FRESH_TTL_MS: "60000", ENRICH_KV: kv,
      });
      return { status: res.status, retryAfter: res.headers.get("Retry-After"), text: await res.text(), santaReads: reads.filter((k) => k === "cfg:santa").length };
    };
    expect(await ask("0")).toEqual({ status: 503, retryAfter: "5", text: '{"v":1,"error":"no_fresh_picture"}', santaReads: 0 });
    // CONTROL: the same stored picture under the real limit is served, with him in it, after one read of the switch.
    const ok = await ask("120");
    expect([ok.status, ok.santaReads, santaRows(JSON.parse(ok.text)).length]).toEqual([200, 1, 1]);
  });

  it("W17 his row leaves the picture's time alone: the served t is the stored t", async () => {
    __resetSantaForTests();
    const nowMs = Date.now() - 5000; // five seconds old, so "now" written into t would show
    const t = Math.floor(nowMs / 1000);
    fetchMock.get(LOL).intercept({ path: "/v2/lat/52.50/lon/13.40/dist/24" }).reply(200, pointBody([makeAc({ lat: 52.5, lon: 13.4 })], nowMs));
    const { text } = await blips("52.50", "13.40", 40, 40, { SANTA_CLOCK_OFFSET_S: offsetTo(firstAlertCentre(52.5, 13.4, 40), t) });
    const stored = await caches.default.match(new Request("https://blips-cache.internal/v1/blips?lat=52.50&lon=13.40&r=40&limit=40&sv=1"));
    expect(stored).toBeDefined();
    const servedBody = JSON.parse(text);
    expect(santaRows(servedBody).length).toBe(1);
    expect([servedBody.t, JSON.parse(await (stored as Response).text()).t]).toEqual([t, t]);
  });

});

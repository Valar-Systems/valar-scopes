import { fetchMock } from "cloudflare:test";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { adsbFi, adsbFiB, adsbFiDataMode } from "../src/upstreams/adsb_fi";
import { feedHealth } from "../src/upstreams/chain";
import { __resetBreakersForTests } from "../src/upstreams/types";
import type { Env } from "../src/types";
import { call, apiRequest, makeAc, pointBody } from "./helpers";
import toml from "../wrangler.toml?raw";

// adsb.fi's PAID DATA API (the owner, 2026-12-17; adsb_fi.ts "THE PAID DATA API").
// DATA MODE needs BOTH the per-env base and the secret key. These cases hold:
//   - the exact URLs and the one auth header in data mode, and that our relay key never goes to adsb.fi;
//   - adsb_fi_b off in data mode;
//   - with EITHER half missing, relay mode byte-identical to before (the way a missing key must look);
//   - a 401 (a wrong key) held like any 4xx, the chain answering from adsb.lol;
//   - /healthz naming data mode, and saying nothing new in relay mode.
// The base here is a made-up host: the real address lives in per-env settings, never in code or tests.

const DATA = "https://data.fi.test";
const DATA_BASE = `${DATA}/api`;
const KEY = "k-test-not-a-key";
const RELAYS = {
  UPSTREAM_ADSB_FI_BASE: "https://relay-a.valarsystems.com/fi",
  UPSTREAM_ADSB_FI_BASE_B: "https://relay-b.valarsystems.com/fi",
  RELAY_KEY: "relay-test",
};
const ON = { UPSTREAM_ADSB_FI_ENABLED: "true" };
const env = (over: Partial<Env> = {}): Env => ({ ...over }) as Env;
const DATA_ENV = env({ ...ON, ...RELAYS, UPSTREAM_ADSB_FI_DATA_BASE: DATA_BASE, ADSBFI_API_KEY: KEY });

describe("adsb.fi data mode: the adapter", () => {
  it("(a) positions: the Data API's /v2 near-a-point path, under the per-env base", () => {
    expect(adsbFiDataMode(DATA_ENV)).toBe(true);
    expect(adsbFi.pointUrl(DATA_ENV, "44.10", "-121.30", 86)).toBe(`${DATA_BASE}/v2/lat/44.10/lon/-121.30/dist/86`);
  });

  it("(b) hex: /v2/hex under the same base", () => {
    expect(adsbFi.hexUrl(DATA_ENV, "a835af")).toBe(`${DATA_BASE}/v2/hex/a835af`);
  });

  it("(c) the key travels as `Authorization: Key <key>`, and the relay key is never sent to adsb.fi", () => {
    const h = adsbFi.headers(DATA_ENV);
    expect(h.Authorization).toBe(`Key ${KEY}`);
    expect(h["X-Relay-Key"]).toBeUndefined();
    expect(Object.keys(h).sort()).toEqual(["Authorization", "User-Agent"]);
    expect(h["User-Agent"]).toContain("Blipscope");
  });

  it("(d) adsb_fi_b is off in data mode, even with relay-b configured", () => {
    expect(adsbFi.enabled(DATA_ENV)).toBe(true);
    expect(adsbFiB.enabled(DATA_ENV)).toBe(false);
    // CONTROL: the same env without the key has relay-b on, so (d) is about data mode and nothing else.
    expect(adsbFiB.enabled(env({ ...ON, ...RELAYS, UPSTREAM_ADSB_FI_DATA_BASE: DATA_BASE }))).toBe(true);
  });

  // (e) and (f): the way a missing half must look. Compared against the env with NO data settings at all, so a
  // change to relay mode itself shows here as well.
  const RELAY_ONLY = env({ ...ON, ...RELAYS });
  const same = (e: Env) => {
    expect(adsbFiDataMode(e)).toBe(false);
    for (const f of [adsbFi, adsbFiB]) {
      expect(f.enabled(e)).toBe(f.enabled(RELAY_ONLY));
      expect(f.pointUrl(e, "44.10", "-121.30", 86)).toBe(f.pointUrl(RELAY_ONLY, "44.10", "-121.30", 86));
      expect(f.hexUrl(e, "a835af")).toBe(f.hexUrl(RELAY_ONLY, "a835af"));
      expect(f.headers(e)).toEqual(f.headers(RELAY_ONLY));
    }
    expect(adsbFi.headers(e).Authorization).toBeUndefined();
    expect(adsbFi.headers(e)["X-Relay-Key"]).toBe("relay-test");
    expect(adsbFi.pointUrl(e, "44.10", "-121.30", 86)).toBe("https://relay-a.valarsystems.com/fi/v3/lat/44.10/lon/-121.30/dist/86");
  };

  it("(e) the key missing: relay mode, identical to an env with no data settings", () => {
    same(env({ ...ON, ...RELAYS, UPSTREAM_ADSB_FI_DATA_BASE: DATA_BASE }));
    same(env({ ...ON, ...RELAYS, UPSTREAM_ADSB_FI_DATA_BASE: DATA_BASE, ADSBFI_API_KEY: "" }));
  });

  it("(f) the base missing: relay mode, identical to an env with no data settings", () => {
    same(env({ ...ON, ...RELAYS, ADSBFI_API_KEY: KEY }));
    same(env({ ...ON, ...RELAYS, UPSTREAM_ADSB_FI_DATA_BASE: "", ADSBFI_API_KEY: KEY }));
  });
});

describe("adsb.fi data mode: through the Worker", () => {
  beforeAll(() => {
    fetchMock.activate();
    fetchMock.disableNetConnect();
  });
  beforeEach(() => __resetBreakersForTests());
  afterEach(() => {
    vi.restoreAllMocks();
    fetchMock.assertNoPendingInterceptors();
  });

  const LOL = "https://api.adsb.lol";
  const OVER = { ...ON, UPSTREAM_ADSB_FI_DATA_BASE: DATA_BASE, ADSBFI_API_KEY: KEY };
  const dataTile = (lat: number) => `/api/v2/lat/${lat}.00/lon/20.00/dist/24`;
  const lolTile = (lat: number) => `/v2/lat/${lat}.00/lon/20.00/dist/24`;
  const blips = (lat: number) => apiRequest(`/v1/blips?lat=${lat}&lon=20&r=40`);

  it("a Data API answer is read: the aircraft arrive, from adsb_fi, with the key on the request", async () => {
    // The interceptor matches only a request carrying the key: one without it would be unmatched, fail as a network
    // error and fall over to adsb.lol, which this test would see in X-Upstream.
    fetchMock
      .get(DATA)
      .intercept({ path: dataTile(61), headers: { authorization: `Key ${KEY}` } })
      .reply(200, pointBody([makeAc({ hex: "d10001", lat: 61, lon: 20 }), makeAc({ hex: "d10002", lat: 61.01, lon: 20 })]));
    const r = await call(blips(61), OVER);
    expect(r.status).toBe(200);
    expect(r.headers.get("X-Upstream")).toBe("adsb_fi");
    expect(((await r.json()) as { n: number }).n).toBe(2);
  });

  it("(g) a 401 (a wrong key) is not retried, holds adsb.fi, and adsb.lol answers", async () => {
    fetchMock.get(DATA).intercept({ path: dataTile(62) }).reply(401, "").times(2);
    fetchMock.get(LOL).intercept({ path: lolTile(62) }).reply(200, pointBody([makeAc({ hex: "d20001", lat: 62, lon: 20 })]));
    const r1 = await call(blips(62), OVER);
    expect(r1.headers.get("X-Upstream")).toBe("adsb_lol");
    expect(fetchMock.pendingInterceptors().length).toBe(1); // no retry
    await fetch(`${DATA}${dataTile(62)}`);

    // The next tile, at once: the Data API is registered and healthy, and still not asked.
    fetchMock.get(DATA).intercept({ path: dataTile(63) }).reply(200, pointBody([]));
    fetchMock.get(LOL).intercept({ path: lolTile(63) }).reply(200, pointBody([]));
    const r2 = await call(blips(63), OVER);
    expect(r2.headers.get("X-Upstream")).toBe("adsb_lol");
    expect(fetchMock.pendingInterceptors().length).toBe(1);
    await fetch(`${DATA}${dataTile(63)}`);
  });
});

describe("adsb.fi data mode: /healthz", () => {
  beforeEach(() => __resetBreakersForTests());

  it("(h) the adsb_fi row says via:data in data mode, and adsb_fi_b reads disabled", () => {
    const rows = feedHealth(DATA_ENV);
    expect(rows.find((r) => r.id === "adsb_fi")).toEqual({ id: "adsb_fi", enabled: true, state: "closed", via: "data" });
    expect(rows.find((r) => r.id === "adsb_fi_b")).toEqual({ id: "adsb_fi_b", enabled: false, state: "closed" });
  });

  it("(h) relay mode adds nothing: no row carries `via`", () => {
    for (const e of [env({ ...ON, ...RELAYS }), env({ ...ON, ...RELAYS, UPSTREAM_ADSB_FI_DATA_BASE: DATA_BASE })]) {
      const rows = feedHealth(e);
      expect(rows.some((r) => "via" in r)).toBe(false);
      expect(rows.find((r) => r.id === "adsb_fi")).toEqual({ id: "adsb_fi", enabled: true, state: "closed" });
    }
  });
});

// (i) THE SETTING, per environment (the owner's choice, 2026-12-17). Data mode needs the base in each env's vars;
// production without it would ship the code and silently stay on the relays. The address itself is not written here
// (above): the case holds staging and production EQUAL and well-formed, with no trailing slash (the code appends
// "/v2/..."). CONTROL: production's UPSTREAM_ADSB_FI_ENABLED reads "true", so the block really is being read.
describe("adsb.fi data mode: the per-env setting", () => {
  const block = (name: string): string[] => {
    const lines = toml.split(/\r?\n/);
    const at = lines.findIndex((l) => l.trim() === `[${name}]`);
    if (at < 0) return [];
    const end = lines.findIndex((l, i) => i > at && /^\s*\[/.test(l));
    return lines.slice(at + 1, end < 0 ? undefined : end);
  };
  const values = (name: string, key: string): string[] =>
    block(name)
      .map((l) => l.match(new RegExp(`^${key}\\s*=\\s*"([^"]*)"`))?.[1])
      .filter((v): v is string => v !== undefined);

  it("(i) staging and production each set UPSTREAM_ADSB_FI_DATA_BASE once, to the same https value", () => {
    expect(values("env.production.vars", "UPSTREAM_ADSB_FI_ENABLED")).toEqual(["true"]);
    const stg = values("env.staging.vars", "UPSTREAM_ADSB_FI_DATA_BASE");
    const prd = values("env.production.vars", "UPSTREAM_ADSB_FI_DATA_BASE");
    expect(stg).toHaveLength(1);
    expect(prd).toHaveLength(1);
    expect(prd).toEqual(stg);
    expect(prd[0]).toMatch(/^https:\/\/[a-z0-9.-]+\/[a-z0-9/]*[a-z0-9]$/);
  });
});

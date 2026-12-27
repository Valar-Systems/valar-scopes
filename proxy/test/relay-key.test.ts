import { describe, expect, it } from "vitest";
import { adsbFi, adsbFiB } from "../src/upstreams/adsb_fi";
import { adsbLol, adsbLolB, routesetRequest } from "../src/upstreams/adsb_lol";
import type { Env } from "../src/types";

// X-Relay-Key goes to a RELAY only (relay plan, PR-1 (a)).
//
// The relay key authenticates the Worker to our relay boxes' nginx, which strips it before forwarding. That
// stripping is a property of the relay, so it protects nothing once a request goes DIRECT: with the relay
// base settings removed and RELAY_KEY still set, the key would travel to api.adsb.lol or opendata.adsb.fi
// itself. T1 holds the direct paths; T2 holds today's relay behaviour, which must not change.
//
// The hosts below are made-up test values; the real relay addresses live in per-env settings.

const KEY = "relay-test";
const RELAYS = {
  UPSTREAM_ADSB_LOL_BASE: "https://relay-a.test",
  UPSTREAM_ADSB_LOL_BASE_B: "https://relay-b.test",
  UPSTREAM_ADSB_FI_BASE: "https://relay-a.test/fi",
  UPSTREAM_ADSB_FI_BASE_B: "https://relay-b.test/fi",
};
const env = (over: Partial<Env> = {}): Env => ({ ...over }) as Env;
// No relay base anywhere, the key still set: the state between removing the settings and deleting the secret.
const DIRECT_ENV = env({ RELAY_KEY: KEY, UPSTREAM_ADSB_FI_ENABLED: "true" });
const RELAY_ENV = env({ RELAY_KEY: KEY, UPSTREAM_ADSB_FI_ENABLED: "true", ...RELAYS });
const headersOf = (init: RequestInit): Record<string, string> => init.headers as Record<string, string>;

describe("T1: no X-Relay-Key toward a DIRECT base", () => {
  it("T1a adsb_lol positions and hex, direct", () => {
    // CONTROL: the base really is direct, so a failure below is about the header and nothing else.
    expect(adsbLol.pointUrl(DIRECT_ENV, "44.10", "-121.30", 86)).toMatch(/^https:\/\/api\.adsb\.lol\//);
    expect(adsbLol.headers(DIRECT_ENV)["X-Relay-Key"]).toBeUndefined();
  });

  it("T1b the routeset, direct", () => {
    const r = routesetRequest(DIRECT_ENV, "UAL1", 40.64, -73.78);
    expect(r.url).toMatch(/^https:\/\/api\.adsb\.lol\//);
    expect(headersOf(r.init)["X-Relay-Key"]).toBeUndefined();
  });

  it("T1c adsb_fi in relay mode with no relay base (opendata.adsb.fi direct)", () => {
    expect(adsbFi.pointUrl(DIRECT_ENV, "44.10", "-121.30", 86)).toMatch(/^https:\/\/opendata\.adsb\.fi\//);
    expect(adsbFi.headers(DIRECT_ENV)["X-Relay-Key"]).toBeUndefined();
  });

  it("T1d adsb_fi in data mode (already right today: a control)", () => {
    const e = env({ ...DIRECT_ENV, UPSTREAM_ADSB_FI_DATA_BASE: "https://data.fi.test/api", ADSBFI_API_KEY: "k-test" });
    expect(adsbFi.headers(e)["X-Relay-Key"]).toBeUndefined();
  });

  it("T1e the secondaries send nothing at all without their bases", () => {
    expect(adsbLolB.enabled(DIRECT_ENV)).toBe(false);
    expect(adsbFiB.enabled(DIRECT_ENV)).toBe(false);
  });
});

// adsb.fi never falls to the OPEN API direct in an env that names a Data API (relay plan, PR-1 (b)).
// With the relay bases removed, a missing key would otherwise send adsb_fi to opendata.adsb.fi from Cloudflare's shared
// addresses, where its 4xx counting lands on everyone. The chain answers from adsb.lol instead. Dev/test, which names
// no Data API, keeps its direct path.
describe("T3: a named Data API with no key and no relay base takes adsb_fi out", () => {
  const ON = { UPSTREAM_ADSB_FI_ENABLED: "true" };
  const DATA_BASE = "https://data.fi.test/api";

  it("T3a Data API named, no key, no relay base: adsb_fi is off", () => {
    expect(adsbFi.enabled(env({ ...ON, UPSTREAM_ADSB_FI_DATA_BASE: DATA_BASE }))).toBe(false);
  });

  it("T3b the same with the key: data mode, on (unchanged)", () => {
    const e = env({ ...ON, UPSTREAM_ADSB_FI_DATA_BASE: DATA_BASE, ADSBFI_API_KEY: "k-test" });
    expect(adsbFi.enabled(e)).toBe(true);
    expect(adsbFi.pointUrl(e, "44.10", "-121.30", 86)).toBe(`${DATA_BASE}/v2/lat/44.10/lon/-121.30/dist/86`);
  });

  it("T3c dev/test, no Data API named: the direct open API, on (unchanged)", () => {
    const e = env({ ...ON });
    expect(adsbFi.enabled(e)).toBe(true);
    expect(adsbFi.pointUrl(e, "44.10", "-121.30", 86)).toMatch(/^https:\/\/opendata\.adsb\.fi\//);
  });

  it("T3d Data API named, no key, a relay base set: relay mode via relay-a, on (unchanged)", () => {
    const e = env({ ...ON, UPSTREAM_ADSB_FI_DATA_BASE: DATA_BASE, UPSTREAM_ADSB_FI_BASE: RELAYS.UPSTREAM_ADSB_FI_BASE });
    expect(adsbFi.enabled(e)).toBe(true);
    expect(adsbFi.pointUrl(e, "44.10", "-121.30", 86)).toMatch(/^https:\/\/relay-a\.test\/fi\/v3\//);
  });
});

describe("T2: with a relay base, the key is sent (today's behaviour, unchanged)", () => {
  it("T2a adsb_lol via relay-a", () => {
    expect(adsbLol.pointUrl(RELAY_ENV, "44.10", "-121.30", 86)).toMatch(/^https:\/\/relay-a\.test\//);
    expect(adsbLol.headers(RELAY_ENV)["X-Relay-Key"]).toBe(KEY);
  });

  it("T2b adsb_lol_b via relay-b", () => {
    expect(adsbLolB.enabled(RELAY_ENV)).toBe(true);
    expect(adsbLolB.headers(RELAY_ENV)["X-Relay-Key"]).toBe(KEY);
  });

  it("T2c the routeset via relay-a", () => {
    const r = routesetRequest(RELAY_ENV, "UAL1", 40.64, -73.78);
    expect(r.url).toMatch(/^https:\/\/relay-a\.test\//);
    expect(headersOf(r.init)["X-Relay-Key"]).toBe(KEY);
  });

  it("T2d adsb_fi relay mode via relay-a, and adsb_fi_b via relay-b", () => {
    expect(adsbFi.headers(RELAY_ENV)["X-Relay-Key"]).toBe(KEY);
    expect(adsbFiB.enabled(RELAY_ENV)).toBe(true);
    expect(adsbFiB.headers(RELAY_ENV)["X-Relay-Key"]).toBe(KEY);
  });
});

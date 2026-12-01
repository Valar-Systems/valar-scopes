import { env, fetchMock } from "cloudflare:test";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { routeCacheKey } from "../src/enrich";
import { __resetBreakersForTests } from "../src/upstreams/types";
import { apiRequest, call } from "./helpers";

/* O2 (_handoffs/uk-data/o2-no-bare-key-put-registration-20261201.md; the TTL'd rt: puts decision, 2026-12-01).
 *
 * TWO POPULATIONS SHARE `rt:`: the CC0 mirror (rt:<CALLSIGN>, no TTL, written by scripts/ingest-routes.ts) and the
 * Worker's runtime route cache (TTL 24 h). A caller with no direction of travel used to cache an upstream answer under
 * rt:<CALLSIGN> -- the MIRROR's own key. Landing inside KV's propagation window after a weekly run ADDED that key, it
 * overwrote the mirror row, and 24 h later the row expired: a hole no weekly run puts back. The bare key now gets no
 * runtime put. A caller WITH a direction still caches, under rt:<CALLSIGN>:<bucket>, which never matches the mirror's
 * shape (^rt:[A-Z0-9]{2,8}$). */

beforeAll(() => {
  fetchMock.activate();
  fetchMock.disableNetConnect();
});
beforeEach(() => __resetBreakersForTests());
afterEach(() => fetchMock.assertNoPendingInterceptors());

const PROD_ROUTES = { ROUTE_ADSBDB_ENABLED: "false" } as const; // production's: the mirror plus adsb.lol, no adsbdb
const LOL = "https://api.adsb.lol";
const HEX = "a1c2e3";
const CS = "QZR123"; // in no mirror: there is no rt:QZR123 seeded, so every lookup misses KV

async function seedMeta(): Promise<void> {
  await env.ENRICH_KV.put(`ac:${HEX}`, JSON.stringify({ found: true, r: "N123QZ", t: "B738", tn: "Boeing 737-800", op: "Test", v: 99 }));
}
function routesetOnce(): void {
  fetchMock.get(LOL).intercept({ path: "/api/0/routeset", method: "POST" })
    .reply(200, JSON.stringify([{ callsign: CS, _airport_codes_iata: "SEA-BUR", plausible: true }]));
}

describe("O2: the runtime route cache never writes the mirror's own key", () => {
  it("RP1: a caller with no direction is served the route, and rt:<cs> stays empty", async () => {
    await seedMeta(); routesetOnce();
    const res = await call(apiRequest(`/v1/enrich/${HEX}?cs=${CS}&lat=47.0&lon=-122.3`), PROD_ROUTES);
    const body = (await res.json()) as Record<string, string>;
    expect([body.o, body.d]).toEqual(["SEA", "BUR"]);
    expect(await env.ENRICH_KV.get(`rt:${CS}`)).toBeNull();
  });

  it("RP2 (control): a caller WITH a direction still caches, under the bucketed key", async () => {
    await seedMeta(); routesetOnce();
    const res = await call(apiRequest(`/v1/enrich/${HEX}?cs=${CS}&lat=47.0&lon=-122.3&trk=160`), PROD_ROUTES);
    const body = (await res.json()) as Record<string, string>;
    expect([body.o, body.d]).toEqual(["SEA", "BUR"]);
    const key = routeCacheKey(CS, 160); // the code's own function, never retyped
    expect(key).not.toBe(`rt:${CS}`);
    expect(await env.ENRICH_KV.get(key)).not.toBeNull();
  });

  it("RP3: a second no-direction tap asks the upstream again (nothing was cached for it)", async () => {
    await seedMeta(); routesetOnce(); routesetOnce();
    for (let i = 0; i < 2; i++) {
      const res = await call(apiRequest(`/v1/enrich/${HEX}?cs=${CS}&lat=47.0&lon=-122.3`), PROD_ROUTES);
      const body = (await res.json()) as Record<string, string>;
      expect([body.o, body.d]).toEqual(["SEA", "BUR"]);
    }
    // The grade, inside the test so it is this row's own: both routeset answers must have been asked for.
    fetchMock.assertNoPendingInterceptors();
  });
});

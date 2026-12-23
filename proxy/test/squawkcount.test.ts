import { fetchMock } from "cloudflare:test";
import { afterEach, beforeAll, beforeEach, describe, expect, it, vi } from "vitest";
import { countSquawks } from "../src/squawkcount";
import { __resetBreakersForTests } from "../src/upstreams/types";
import { apiRequest, call, makeAc, pointBody } from "./helpers";
import toml from "../wrangler.toml?raw";

// Staging only, never merged (src/squawkcount.ts). The base below is a made-up host.
const DATA = "https://data.fi.test";
const LOL = "https://relay-a.valarsystems.com";
const ON = {
  SQUAWK_COUNT: "on",
  UPSTREAM_ADSB_FI_ENABLED: "true",
  UPSTREAM_ADSB_FI_DATA_BASE: `${DATA}/api`,
  ADSBFI_API_KEY: "k-test-not-a-key",
  UPSTREAM_ADSB_LOL_BASE: LOL,
};
const PATH = { adsb_fi: "/api/v2/lat/33.95/lon/-118.40/dist/89", adsb_lol: "/v2/lat/33.95/lon/-118.40/dist/89" };
const ask = (feed: string, tile = "lax", over: Record<string, string> = ON) =>
  call(apiRequest(`/api/v1/blipscope/squawkcount?feed=${feed}&tile=${tile}`), over);

describe("squawkcount", () => {
  beforeAll(() => {
    fetchMock.activate();
    fetchMock.disableNetConnect();
  });
  beforeEach(() => __resetBreakersForTests());
  afterEach(() => fetchMock.assertNoPendingInterceptors());

  it("counts present, well-formed and board-visible codes apart", () => {
    const got = countSquawks([
      makeAc({ squawk: "1200", emergency: "none" }),
      makeAc({ squawk: "7700" }),
      makeAc({ squawk: "77000" }), // five digits
      makeAc({ squawk: "8000" }), // not octal
      makeAc({ squawk: 7700 }), // a number
      makeAc({ squawk: null }),
      makeAc({}), // absent
      makeAc({ squawk: "2000", alt_baro: "ground" }), // well-formed, and never sent to a board
      makeAc({ hex: "~2a3b4c" }), // a non-ICAO address is still a well-formed one
      { hex: "nope" }, // malformed address, no altitude
      null,
    ]);
    expect(got).toEqual({ total: 11, hex: 9, alt: 9, squawk: 6, wellformed: 3, emergency: 1, wire: 8, wireSquawk: 2 });
  });

  it("CONTROL: the same aircraft without codes count zero, with the other counts unchanged", () => {
    expect(countSquawks([makeAc(), makeAc()])).toEqual(
      { total: 2, hex: 2, alt: 2, squawk: 0, wellformed: 0, emergency: 0, wire: 2, wireSquawk: 0 });
  });

  it.each([["adsb_fi", DATA], ["adsb_lol", LOL]] as const)("%s is asked alone, once, and only counts come back", async (feed, host) => {
    const log = vi.spyOn(console, "log");
    // The other feed has no interceptor, so asking it would throw (disableNetConnect).
    fetchMock.get(host).intercept({ path: PATH[feed] }).reply(200, pointBody([makeAc({ hex: "abc123", squawk: "7654" }), makeAc({ hex: "abc124" })]));
    const res = await ask(feed);
    expect(res.status).toBe(200);
    const text = await res.text();
    expect(JSON.parse(text)).toEqual(
      { feed, tile: "lax", maxPosAgeS: 60, total: 2, hex: 2, alt: 2, squawk: 1, wellformed: 1, emergency: 0, wire: 2, wireSquawk: 1 });
    const seen = text + JSON.stringify([...res.headers]) + JSON.stringify(log.mock.calls);
    for (const secret of ["7654", "abc123", "abc124", "SWR123", "HB-JMB", "k-test-not-a-key"]) expect(seen).not.toContain(secret);
    log.mockRestore();
  });

  it("a feed that fails answers 502, never a count of zero, and adsb.fi's 4xx hold is kept", async () => {
    fetchMock.get(DATA).intercept({ path: PATH.adsb_fi }).reply(401, "no");
    const r1 = await ask("adsb_fi");
    expect(r1.status).toBe(502);
    expect(await r1.json()).toEqual({ feed: "adsb_fi", tile: "lax", error: "feed_status", status: 401 });
    const r2 = await ask("adsb_fi"); // held: no interceptor is registered, so a request would throw
    expect(r2.status).toBe(503);
    fetchMock.get(LOL).intercept({ path: PATH.adsb_lol }).reply(200, "{}");
    expect((await ask("adsb_lol")).status).toBe(502); // a 200 with no `ac` is a failure too
  });

  it("is off unless SQUAWK_COUNT is exactly on, and takes only the named feeds and tiles", async () => {
    expect((await ask("adsb_fi", "lax", { ...ON, SQUAWK_COUNT: "true" })).status).toBe(404);
    expect((await ask("airplanes_live")).status).toBe(400);
    expect((await ask("adsb_fi", "constructor")).status).toBe(400);
    // Set once, in staging's vars and nowhere else.
    const lines = toml.split(/\r?\n/);
    const at = lines.flatMap((l, i) => (/^\s*SQUAWK_COUNT\s*=/.test(l) ? [i] : []));
    expect(at.length).toBe(1);
    expect(lines.slice(0, at[0]).filter((l) => l.startsWith("[")).pop()).toBe("[env.staging.vars]");
  });

  it("needs a device key like every other route", async () => {
    const res = await call(new Request("https://proxy.test/api/v1/blipscope/squawkcount?feed=adsb_fi&tile=lax"), ON);
    expect(res.status).toBe(401);
  });
});

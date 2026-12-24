// The transponder code on /v1/blips: the row's 11th field.
//
// It is sent only for a picture that adsb.fi answered, and is "" for every other source. The rule is an allow-list, so a
// source added later sends no code until someone decides that it may.
import { fetchMock } from "cloudflare:test";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { normalizeReadsbAc } from "../src/schema";
import { __resetBreakersForTests } from "../src/upstreams/types";
import { apiRequest, call, makeAc, pointBody } from "./helpers";

beforeAll(() => {
  fetchMock.activate();
  fetchMock.disableNetConnect();
});
beforeEach(() => __resetBreakersForTests());
afterEach(() => fetchMock.assertNoPendingInterceptors());

const LOL = "https://api.adsb.lol";
const FI = "https://opendata.adsb.fi";
const FI_ON = { UPSTREAM_ADSB_FI_ENABLED: "true" };

type Body = { v: number; n: number; a: unknown[][] };
const plane = (lat: number, hex: string, squawk?: unknown) => makeAc({ hex, lat, lon: 50, ...(squawk === undefined ? {} : { squawk }) });
const codes = (b: Body) => Object.fromEntries(b.a.map((r) => [r[0], r[10]]));

describe("which codes are well-formed", () => {
  it("SQ1: exactly four octal digits pass, unchanged", () => {
    for (const c of ["7700", "7600", "7500", "1200", "0000", "0021"]) {
      expect(normalizeReadsbAc(makeAc({ squawk: c }))!.squawk).toBe(c);
    }
  });

  it("SQ2: anything else is \"\", never trimmed or padded into a code", () => {
    for (const c of ["77000", "770", "8000", "7709", " 7700", "7700 ", "77.0", "", 7700, null, undefined, ["7700"], true]) {
      expect(normalizeReadsbAc(makeAc({ squawk: c })), String(c)).not.toBeNull(); // the aircraft itself is kept
      expect(normalizeReadsbAc(makeAc({ squawk: c }))!.squawk, String(c)).toBe("");
    }
  });
});

describe("which pictures carry codes", () => {
  it("SQ3: adsb.fi answers: every plane's well-formed code is sent, not only the emergency ones", async () => {
    fetchMock.get(FI).intercept({ path: "/api/v3/lat/50.00/lon/50.00/dist/24" })
      .reply(200, pointBody([plane(50, "aa0001", "7700"), plane(50.01, "aa0002", "1200"), plane(50.02, "aa0003"), plane(50.03, "aa0004", "77000")]));
    const res = await call(apiRequest("/v1/blips?lat=50&lon=50&r=40"), FI_ON);
    expect(res.headers.get("X-Upstream")).toBe("adsb_fi");
    expect(codes((await res.json()) as Body)).toEqual({ aa0001: "7700", aa0002: "1200", aa0003: "", aa0004: "" });
  });

  it("SQ4: adsb.lol answers after adsb.fi fails: every code is blank, and every plane is still there", async () => {
    fetchMock.get(FI).intercept({ path: "/api/v3/lat/51.00/lon/50.00/dist/24" }).replyWithError(new Error("down"));
    fetchMock.get(LOL).intercept({ path: "/v2/lat/51.00/lon/50.00/dist/24" })
      .reply(200, pointBody([plane(51, "bb0001", "7700"), plane(51.01, "bb0002", "1200")]));
    const res = await call(apiRequest("/v1/blips?lat=51&lon=50&r=40"), FI_ON);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
    const body = (await res.json()) as Body;
    expect(codes(body)).toEqual({ bb0001: "", bb0002: "" });

    // The stored copy of that picture is blank too.
    const again = await call(apiRequest("/v1/blips?lat=51&lon=50&r=40"), FI_ON);
    expect(again.headers.get("X-Cache")).toBe("HIT");
    expect(await again.json()).toEqual(body);
  });

  it("SQ5: adsb.lol first in the order: blank as well", async () => {
    fetchMock.get(LOL).intercept({ path: "/v2/lat/52.00/lon/50.00/dist/24" }).reply(200, pointBody([plane(52, "cc0001", "7600")]));
    const res = await call(apiRequest("/v1/blips?lat=52&lon=50&r=40"), { ...FI_ON, UPSTREAM_FEED_ORDER: "adsb_lol,adsb_lol_b" });
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
    expect(codes((await res.json()) as Body)).toEqual({ cc0001: "" });
  });

  // The second route of each source has its own label, so the rule has to name it too.
  it("SQ7: adsb.lol's second route answers: blank as well, and every plane is still there", async () => {
    fetchMock.get(LOL).intercept({ path: "/v2/lat/54.00/lon/50.00/dist/24" }).replyWithError(new Error("down"));
    fetchMock.get("https://route-b.test").intercept({ path: "/v2/lat/54.00/lon/50.00/dist/24" })
      .reply(200, pointBody([plane(54, "ee0001", "7700"), plane(54.01, "ee0002", "1200")]));
    const res = await call(apiRequest("/v1/blips?lat=54&lon=50&r=40"),
      { ...FI_ON, UPSTREAM_ADSB_LOL_BASE_B: "https://route-b.test", UPSTREAM_FEED_ORDER: "adsb_lol,adsb_lol_b" });
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol_b");
    expect(codes((await res.json()) as Body)).toEqual({ ee0001: "", ee0002: "" });
  });

  it("SQ8: adsb.fi's second route answers: its codes are sent", async () => {
    fetchMock.get(FI).intercept({ path: "/api/v3/lat/55.00/lon/50.00/dist/24" }).replyWithError(new Error("down"));
    fetchMock.get("https://route-b.test").intercept({ path: "/fi/v3/lat/55.00/lon/50.00/dist/24" })
      .reply(200, pointBody([plane(55, "ff0001", "7700"), plane(55.01, "ff0002", "1200")]));
    const res = await call(apiRequest("/v1/blips?lat=55&lon=50&r=40"),
      { ...FI_ON, UPSTREAM_ADSB_FI_BASE_B: "https://route-b.test/fi", UPSTREAM_FEED_ORDER: "adsb_fi,adsb_fi_b" });
    expect(res.headers.get("X-Upstream")).toBe("adsb_fi_b");
    expect(codes((await res.json()) as Body)).toEqual({ ff0001: "7700", ff0002: "1200" });
  });
});

describe("boards that read ten fields", () => {
  it("SQ6: fields 0 to 9 are exactly what they were, and the code comes after them", async () => {
    fetchMock.get(FI).intercept({ path: "/api/v3/lat/53.00/lon/50.00/dist/24" }).reply(200, pointBody([plane(53, "dd0001", "7500")]));
    const res = await call(apiRequest("/v1/blips?lat=53&lon=50&r=40"), FI_ON);
    const body = (await res.json()) as Body;
    expect(body.v).toBe(1);
    expect(body.a).toHaveLength(1);
    expect(body.a[0]!.slice(0, 10)).toEqual(["dd0001", "SWR123", 530000, 500000, 37000, 451, 231, -704, 4, 2]);
    expect(body.a[0]!.slice(10)).toEqual(["7500"]);
  });
});

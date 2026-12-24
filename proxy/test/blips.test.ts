import { fetchMock } from "cloudflare:test";
import { afterEach, beforeAll, beforeEach, describe, expect, it } from "vitest";
import { MAX_PICTURE_AGE_S } from "../src/pictureage";
import { __resetBreakersForTests } from "../src/upstreams/types";
import { apiRequest, call, makeAc, pointBody, FIXTURE_NOW_MS } from "./helpers";

beforeAll(() => {
  fetchMock.activate();
  fetchMock.disableNetConnect();
});

beforeEach(() => __resetBreakersForTests());

// Every registered interceptor must be consumed: proves both that expected
// upstream calls happened AND that cache hits made no extra ones.
afterEach(() => fetchMock.assertNoPendingInterceptors());

const LOL = "https://api.adsb.lol";
const FI = "https://opendata.adsb.fi";

describe("/v1/blips", () => {
  it("normalizes, filters, sorts and caches per tile", async () => {
    fetchMock
      .get(LOL)
      .intercept({ path: "/v2/lat/47.40/lon/8.55/dist/24" })
      .reply(
        200,
        pointBody([
          makeAc(), // full entry at the tile centre
          makeAc({ hex: "aaaaaa", lat: 47.41, lon: 8.56, flight: undefined, alt_baro: undefined, gs: undefined, track: undefined, baro_rate: undefined, category: undefined, seen_pos: undefined, r: undefined, t: undefined }),
          makeAc({ hex: "666666", alt_baro: "ground" }), // filtered: airborne-only
          makeAc({ hex: "777777", seen_pos: 120 }), // filtered: stale position
        ]),
      );

    const res = await call(apiRequest("/v1/blips?lat=47.399&lon=8.5501&r=40"));
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Cache")).toBe("MISS");
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
    const text = await res.text();
    expect(res.headers.get("Content-Length")).toBe(String(text.length));

    const body = JSON.parse(text);
    expect(body.v).toBe(1);
    expect(body.t).toBe(Math.floor(FIXTURE_NOW_MS / 1000));
    expect(body.n).toBe(2);
    // Nearest-first: the full entry sits on the tile centre.
    expect(body.a[0]).toEqual(["4b1817", "SWR123", 474000, 85500, 37000, 451, 231, -704, 4, 2, ""]);
    expect(body.a[1][0]).toBe("aaaaaa");

    // Jittered coordinates in the same 0.05 deg tile + same bucket: served from
    // cache -- no second interceptor exists, so a real fetch would fail.
    const res2 = await call(apiRequest("/v1/blips?lat=47.401&lon=8.549&r=35"));
    expect(res2.status).toBe(200);
    expect(res2.headers.get("X-Cache")).toBe("HIT");
    expect(await res2.json()).toEqual(body);
  });

  it("keys the cache by radius bucket", async () => {
    fetchMock.get(LOL).intercept({ path: "/v2/lat/10.00/lon/10.00/dist/13" }).reply(200, pointBody([]));
    fetchMock.get(LOL).intercept({ path: "/v2/lat/10.00/lon/10.00/dist/46" }).reply(200, pointBody([]));

    const r1 = await call(apiRequest("/v1/blips?lat=10&lon=10&r=15")); // bucket 20 -> 13 NM
    const r2 = await call(apiRequest("/v1/blips?lat=10&lon=10&r=45")); // bucket 80 -> 46 NM
    expect(r1.headers.get("X-Cache")).toBe("MISS");
    expect(r2.headers.get("X-Cache")).toBe("MISS"); // different bucket = different entry
  });

  it("caps the response at limit, keeping the nearest", async () => {
    fetchMock
      .get(LOL)
      .intercept({ path: "/v2/lat/20.00/lon/20.00/dist/8" })
      .reply(
        200,
        pointBody([
          makeAc({ hex: "c00003", lat: 20.3, lon: 20 }),
          makeAc({ hex: "c00001", lat: 20.01, lon: 20 }),
          makeAc({ hex: "c00002", lat: 20.1, lon: 20 }),
        ]),
      );

    const res = await call(apiRequest("/v1/blips?lat=20&lon=20&r=10&limit=2"));
    const body = (await res.json()) as { n: number; a: [string, ...unknown[]][] };
    expect(body.n).toBe(2);
    expect(body.a.map((row) => row[0])).toEqual(["c00001", "c00002"]);
  });

  it("serves stale immediately and revalidates in the background (SWR)", async () => {
    const swrEnv = { BLIPS_FRESH_TTL_MS: "0" }; // everything cached is instantly stale
    const tile = "/v2/lat/30.00/lon/30.00/dist/24";

    fetchMock.get(LOL).intercept({ path: tile }).reply(200, pointBody([makeAc({ hex: "d00001", lat: 30, lon: 30 })]));
    const r1 = await call(apiRequest("/v1/blips?lat=30&lon=30&r=40"), swrEnv);
    expect(r1.headers.get("X-Cache")).toBe("MISS");
    expect(((await r1.json()) as { n: number }).n).toBe(1);

    // Stale hit: served from cache (old picture) while the background
    // revalidation consumes this second interceptor.
    fetchMock
      .get(LOL)
      .intercept({ path: tile })
      .reply(200, pointBody([makeAc({ hex: "d00001", lat: 30, lon: 30 }), makeAc({ hex: "d00002", lat: 30.01, lon: 30 })]));
    const r2 = await call(apiRequest("/v1/blips?lat=30&lon=30&r=40"), swrEnv);
    expect(r2.headers.get("X-Cache")).toBe("STALE");
    expect(((await r2.json()) as { n: number }).n).toBe(1); // still the old picture

    // Next request sees the revalidated picture (and triggers the next cycle).
    fetchMock.get(LOL).intercept({ path: tile }).reply(200, pointBody([]));
    const r3 = await call(apiRequest("/v1/blips?lat=30&lon=30&r=40"), swrEnv);
    expect(r3.headers.get("X-Cache")).toBe("STALE");
    expect(((await r3.json()) as { n: number }).n).toBe(2); // the revalidated data
  });

  it("refreshes in-band (not just background) once a tile is past the stale-serve cap", async () => {
    // Fresh window 0 => instantly stale; stale-serve cap 0 => any stale tile refreshes
    // in the request path; deadline generous so the in-band build wins the race. This
    // is the low-traffic guard: a recycled waitUntil can drop a background refresh, so
    // past the cap the fresh picture must land in THIS response, not a later poll.
    const capEnv = { BLIPS_FRESH_TTL_MS: "0", BLIPS_STALE_SERVE_MS: "0", BLIPS_SERVE_DEADLINE_MS: "5000" };
    const tile = "/v2/lat/50.00/lon/50.00/dist/24";

    fetchMock.get(LOL).intercept({ path: tile }).reply(200, pointBody([makeAc({ hex: "e00001", lat: 50, lon: 50 })]));
    const r1 = await call(apiRequest("/v1/blips?lat=50&lon=50&r=40"), capEnv);
    expect(r1.headers.get("X-Cache")).toBe("MISS");
    expect(((await r1.json()) as { n: number }).n).toBe(1);

    // Stale + past the cap: the SAME response carries the freshly-built picture (n=2),
    // NOT the old one -- proving the refresh happened in-band, not deferred.
    fetchMock
      .get(LOL)
      .intercept({ path: tile })
      .reply(200, pointBody([makeAc({ hex: "e00001", lat: 50, lon: 50 }), makeAc({ hex: "e00002", lat: 50.01, lon: 50 })]));
    const r2 = await call(apiRequest("/v1/blips?lat=50&lon=50&r=40"), capEnv);
    expect(r2.headers.get("X-Cache")).toBe("MISS"); // fresh this very response
    expect(((await r2.json()) as { n: number }).n).toBe(2); // the NEW picture, immediately
  });

  it("503s fast on a cold slow tile, then serves the warmed cache", async () => {
    const warmEnv = { BLIPS_SERVE_DEADLINE_MS: "50", UPSTREAM_TIMEOUT_MS: "5000" };
    fetchMock
      .get(LOL)
      .intercept({ path: "/v2/lat/70.00/lon/10.00/dist/24" })
      .reply(200, pointBody([makeAc({ hex: "f00001", lat: 70, lon: 10 })]))
      .delay(250); // slower than the 50 ms serve deadline

    const r1 = await call(apiRequest("/v1/blips?lat=70&lon=10&r=40"), warmEnv);
    expect(r1.status).toBe(503);
    expect(((await r1.json()) as { error: string }).error).toBe("warming");
    expect(r1.headers.get("Retry-After")).toBe("5");

    // call() waited on the execution context, so the background warm-up has
    // landed: the next poll is an instant cache hit.
    const r2 = await call(apiRequest("/v1/blips?lat=70&lon=10&r=40"), warmEnv);
    expect(r2.status).toBe(200);
    expect(r2.headers.get("X-Cache")).toBe("HIT");
    expect(((await r2.json()) as { n: number }).n).toBe(1);
  });

  it("returns 503 with Retry-After when upstreams fail and nothing is cached", async () => {
    fetchMock.get(LOL).intercept({ path: /\/v2\/lat\/40\.00.*/ }).replyWithError(new Error("boom"));

    const res = await call(apiRequest("/v1/blips?lat=40&lon=40&r=40"));
    expect(res.status).toBe(503);
    expect(res.headers.get("Retry-After")).toBe("10");
    expect(((await res.json()) as { error: string }).error).toBe("upstream_unavailable");
  });

  it("retries once through a transient 429 (shared-egress-IP throttle)", async () => {
    const tile = "/v2/lat/45.00/lon/45.00/dist/24";
    fetchMock.get(LOL).intercept({ path: tile }).reply(429, "slow down");
    fetchMock.get(LOL).intercept({ path: tile }).reply(200, pointBody([makeAc({ hex: "e10001", lat: 45, lon: 45 })]));

    const res = await call(apiRequest("/v1/blips?lat=45&lon=45&r=40"));
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
    expect(((await res.json()) as { n: number }).n).toBe(1);
  });

  it("leads with adsb.fi and falls back to adsb.lol when the primary errors", async () => {
    // Shipping order since 2026-07-30: adsb.fi primary (written redistribution
    // permission, ~19x rate headroom), adsb.lol the licensed ODbL fallback whose
    // grant no operator can revoke. This asserts the DIRECTION of that failover.
    const failoverEnv = { UPSTREAM_ADSB_FI_ENABLED: "true" };
    fetchMock.get(FI).intercept({ path: "/api/v3/lat/50.00/lon/50.00/dist/24" }).replyWithError(new Error("down"));
    fetchMock.get(LOL).intercept({ path: "/v2/lat/50.00/lon/50.00/dist/24" }).reply(200, pointBody([makeAc({ hex: "e00001", lat: 50, lon: 50 })]));

    const res = await call(apiRequest("/v1/blips?lat=50&lon=50&r=40"), failoverEnv);
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
    expect(((await res.json()) as { n: number }).n).toBe(1);
  });

  it("serves from adsb.fi alone when it is healthy -- adsb.lol is never called", async () => {
    // One response, one source. No adsb.lol interceptor is registered, so
    // disableNetConnect proves the chain stopped at the first healthy feed rather
    // than merging two sources (explicitly not approved).
    const failoverEnv = { UPSTREAM_ADSB_FI_ENABLED: "true" };
    fetchMock.get(FI).intercept({ path: "/api/v3/lat/51.00/lon/50.00/dist/24" }).reply(200, pointBody([makeAc({ hex: "e00002", lat: 51, lon: 50 })]));

    const res = await call(apiRequest("/v1/blips?lat=51&lon=50&r=40"), failoverEnv);
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_fi");
    expect(((await res.json()) as { n: number }).n).toBe(1);
  });

  it("UPSTREAM_FEED_ORDER demotes a misbehaving primary without a deploy", async () => {
    // The 2 a.m. rollback knob: put adsb.lol back in front by editing one var.
    const rollbackEnv = { UPSTREAM_ADSB_FI_ENABLED: "true", UPSTREAM_FEED_ORDER: "adsb_lol,adsb_lol_b" };
    fetchMock.get(LOL).intercept({ path: "/v2/lat/52.00/lon/50.00/dist/24" }).reply(200, pointBody([makeAc({ hex: "e00003", lat: 52, lon: 50 })]));

    const res = await call(apiRequest("/v1/blips?lat=52&lon=50&r=40"), rollbackEnv);
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
  });

  // ---- stale-200 failover (the relay-a/relay-b 70:1 split) -------------------
  // Our relays answer 200 with last-good data when the upstream 429s, so transport
  // success alone never revealed that relay-a was serving a 12-minute-old picture --
  // and relay-b, a whole dedicated egress IP, went unused. The chain now judges the
  // feed's own `now` stamp.
  const RELAY = { UPSTREAM_ADSB_LOL_BASE: "https://relay-a.test", UPSTREAM_ADSB_LOL_BASE_B: "https://relay-b.test" };
  const A = "https://relay-a.test";
  const B = "https://relay-b.test";
  const tile = (lat: number) => `/v2/lat/${lat}.00/lon/50.00/dist/24`;

  // TILE CHOICE IS LOAD-BEARING IN THIS BLOCK. Which relay LEADS is now decided per
  // cache key (see partitionOrder in chain.ts), so a test about freshness has to pick
  // a tile whose leader it means to talk about, or it silently starts testing the
  // other direction. Every tile below hashes to relay-a leading, which keeps these
  // reading as "primary -> secondary" exactly as they did before partitioning; the
  // relay-b-leads direction gets its own tests in the partitioning block.
  it("stops at the primary when its picture is fresh -- the secondary is never called", async () => {
    // No relay-b interceptor is registered, so assertNoPendingInterceptors is not
    // what proves this; disableNetConnect is -- any call to B would throw.
    fetchMock.get(A).intercept({ path: tile(70) }).reply(200, pointBody([makeAc({ hex: "aa0001", lat: 70, lon: 50 })]));

    const res = await call(apiRequest("/v1/blips?lat=70&lon=50&r=40"), RELAY);
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
  });

  it("fails over to relay-b when the primary answers 200 with a stale picture", async () => {
    // relay-a: HTTP 200, but the picture is 5 minutes old (upstream has been 429ing
    // and nginx is serving use_stale). Pre-fix this returned immediately.
    fetchMock.get(A).intercept({ path: tile(71) }).reply(200, pointBody([makeAc({ hex: "aa0002", lat: 71, lon: 50 })], FIXTURE_NOW_MS - 300_000));
    fetchMock.get(B).intercept({ path: tile(71) }).reply(200, pointBody([makeAc({ hex: "bb0002", lat: 71, lon: 50 })]));

    const res = await call(apiRequest("/v1/blips?lat=71&lon=50&r=40"), RELAY);
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol_b");
    expect(((await res.json()) as { a: unknown[][] }).a[0]?.[0]).toBe("bb0002");
  });

  it("serves the FRESHEST stale picture when every feed is degraded", async () => {
    // The CHAIN never discards a degraded feed, only deprioritizes it: it returns the
    // freshest picture anyone had. Whether that picture is SERVED is the age ceiling's
    // decision (MAX_PICTURE_AGE_S; "ceiling G1"), so the ceiling is lifted here and this
    // test keeps testing the chain alone.
    fetchMock.get(A).intercept({ path: tile(68) }).reply(200, pointBody([makeAc({ hex: "aa0003", lat: 68, lon: 50 })], FIXTURE_NOW_MS - 600_000));
    fetchMock.get(B).intercept({ path: tile(68) }).reply(200, pointBody([makeAc({ hex: "bb0003", lat: 68, lon: 50 })], FIXTURE_NOW_MS - 120_000));

    const res = await call(apiRequest("/v1/blips?lat=68&lon=50&r=40"), { ...RELAY, BLIPS_MAX_PICTURE_AGE_S: "3600" });
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol_b"); // 2 min beats 10 min
    expect(((await res.json()) as { a: unknown[][] }).a[0]?.[0]).toBe("bb0003");
  });

  it("does not fail over for staleness within the threshold", async () => {
    // 20 s old is normal (relay TTL + a slow throttled upstream fetch), not degraded.
    // Failing over here would flap on every busy tile and double our upstream load.
    fetchMock.get(A).intercept({ path: tile(72) }).reply(200, pointBody([makeAc({ hex: "aa0004", lat: 72, lon: 50 })], FIXTURE_NOW_MS - 20_000));

    const res = await call(apiRequest("/v1/blips?lat=72&lon=50&r=40"), RELAY);
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
  });

  it("honours BLIPS_FEED_MAX_AGE_MS -- the threshold must track the relay TTL", async () => {
    // Raising the relay CACHE_TTL (as the adsb.fi 1 req/s budget requires) makes
    // legitimately-old pictures normal, so N has to move with it or the chain walks
    // every feed on every request. (The age ceiling is lifted: this tests the chain's
    // threshold, not what may be served -- see "ceiling G1".)
    fetchMock.get(A).intercept({ path: tile(69) }).reply(200, pointBody([makeAc({ hex: "aa0005", lat: 69, lon: 50 })], FIXTURE_NOW_MS - 90_000));

    const res = await call(apiRequest("/v1/blips?lat=69&lon=50&r=40"), {
      ...RELAY,
      BLIPS_FEED_MAX_AGE_MS: "120000",
      BLIPS_MAX_PICTURE_AGE_S: "3600",
    });
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol"); // 90 s < 120 s -> fresh enough
  });

  it("opens the circuit breaker after 3 consecutive failures", async () => {
    const failoverEnv = { UPSTREAM_ADSB_FI_ENABLED: "true" };
    // Exactly 3 adsb.fi interceptors: adsb.fi is the PRIMARY now, so it is the feed
    // that trips, and the 4th request must NOT reach it (breaker open) --
    // assertNoPendingInterceptors + disableNetConnect prove it.
    fetchMock.get(FI).intercept({ path: /\/api\/v3\/lat\/.*/ }).replyWithError(new Error("down")).times(3);
    fetchMock.get(LOL).intercept({ path: /\/v2\/lat\/.*/ }).reply(200, pointBody([])).times(4);

    for (const lat of [60, 61, 62, 63]) {
      const res = await call(apiRequest(`/v1/blips?lat=${lat}&lon=10&r=40`), failoverEnv);
      expect(res.status).toBe(200);
      expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
    }
  });

  it("never lets the breaker skip the sole enabled feed (adsb.lol terminal)", async () => {
    // Default env: both failovers off, so adsb.lol is the ONLY enabled feed and
    // therefore terminal. An open breaker on a terminal feed has nothing to fall
    // over to -- fast-failing it just manufactures a 30 s all-503 window -- so it
    // must be tried on EVERY request regardless of breaker state. Trip the 3-strike
    // breaker on three cold tiles, then prove request #4 STILL reaches adsb.lol.
    // (Pre-fix, #4 was skipped and returned 503 upstream_unavailable.)
    fetchMock.get(LOL).intercept({ path: /\/v2\/lat\/8[012]\.00\/lon\/10\.00\/dist\/24/ }).replyWithError(new Error("down")).times(3);
    fetchMock.get(LOL).intercept({ path: "/v2/lat/83.00/lon/10.00/dist/24" }).reply(200, pointBody([makeAc({ hex: "f80001", lat: 83, lon: 10 })]));

    for (const lat of [80, 81, 82]) {
      const res = await call(apiRequest(`/v1/blips?lat=${lat}&lon=10&r=40`));
      expect(res.status).toBe(503); // cold tile + adsb.lol down, nothing cached
    }
    // Breaker is now "open" after 3 strikes -- but adsb.lol is terminal, so the
    // 4th request still tries it and succeeds instead of self-inflicting a 503.
    const recovered = await call(apiRequest("/v1/blips?lat=83&lon=10&r=40"));
    expect(recovered.status).toBe(200);
    expect(recovered.headers.get("X-Upstream")).toBe("adsb_lol");
  });

  it("routes through relay-a, sends X-Relay-Key, fails over to relay-b", async () => {
    // Production shape: adsb.lol reached via two dedicated-egress relays. relay-a
    // is primary; when it errors the chain fails over to relay-b (terminal, so the
    // breaker never skips it). Both must carry the X-Relay-Key that the relay's
    // nginx checks -- asserted here via the header matcher on relay-b.
    const RA = "https://relay-a.valarsystems.com";
    const RB = "https://relay-b.valarsystems.com";
    const relayEnv = {
      UPSTREAM_ADSB_LOL_BASE: RA,
      UPSTREAM_ADSB_LOL_BASE_B: RB,
      RELAY_KEY: "test-relay-key",
    };
    // 55/55 is a tile that partitions to relay-a leading, so this stays a test of
    // "primary errors -> secondary answers" rather than accidentally starting at B.
    fetchMock.get(RA).intercept({ path: "/v2/lat/55.00/lon/55.00/dist/24" }).replyWithError(new Error("relay-a down"));
    fetchMock
      .get(RB)
      .intercept({ path: "/v2/lat/55.00/lon/55.00/dist/24", headers: { "x-relay-key": "test-relay-key" } })
      .reply(200, pointBody([makeAc({ hex: "e20001", lat: 55, lon: 55 })]));

    const res = await call(apiRequest("/v1/blips?lat=55&lon=55&r=40"), relayEnv);
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Upstream")).toBe("adsb_lol_b");
    expect(((await res.json()) as { n: number }).n).toBe(1);
  });

  it("rejects bad parameters", async () => {
    expect((await call(apiRequest("/v1/blips?lat=999&lon=8&r=40"))).status).toBe(400);
    expect((await call(apiRequest("/v1/blips?lat=47&lon=8&r=nope"))).status).toBe(400);
    expect((await call(apiRequest("/v1/blips?lon=8&r=40"))).status).toBe(400);
  });

  // ---- tile partitioning across the relay pair -------------------------------
  // The point of these is the SECOND relay being in the NORMAL path, not just the
  // failure path. Under pure failover relay-b was only ever exercised when something
  // was already wrong, which is the worst time to discover it is broken.
  describe("relay partitioning", () => {
    it("leads with relay-b on a tile that partitions to it, with relay-a healthy", async () => {
      // 74/50 hashes to relay-b leading.
      //
      // RELAY-A IS DELIBERATELY HEALTHY HERE. The obvious version of this test omits
      // the relay-a interceptor and asserts X-Upstream is adsb_lol_b -- and it passes
      // whether or not partitioning works, because with partitioning off the chain
      // tries relay-a, fails to match, and FAILS OVER to relay-b anyway. It asserts
      // the destination while the failover quietly supplies it. Verified by disabling
      // partitionOrder: that version still passed.
      // Giving relay-a a good answer removes the escape route -- if the chain ever
      // consults relay-a first it will stop there, X-Upstream becomes adsb_lol and
      // the picture is aa1001.
      fetchMock.get(A).intercept({ path: tile(74) }).reply(200, pointBody([makeAc({ hex: "aa1001", lat: 74, lon: 50 })]));
      fetchMock.get(B).intercept({ path: tile(74) }).reply(200, pointBody([makeAc({ hex: "bb1001", lat: 74, lon: 50 })]));

      const res = await call(apiRequest("/v1/blips?lat=74&lon=50&r=40"), RELAY);
      expect(res.status).toBe(200);
      expect(res.headers.get("X-Upstream")).toBe("adsb_lol_b");
      expect(((await res.json()) as { a: unknown[][] }).a[0]?.[0]).toBe("bb1001");

      // relay-a's interceptor being UNCONSUMED is the result under test, so assert it
      // directly rather than leaving it to be inferred. Checked before the retiring
      // fetch below so a regression fails here, cleanly, instead of as a confusing
      // net-connect error in this test and a cascade through the rest of the file.
      expect(fetchMock.pendingInterceptors().length).toBe(1);
      // Retire it, so the global assertNoPendingInterceptors stays a real check for
      // every other test rather than tripping on this one's evidence.
      await fetch(`${A}${tile(74)}`);
    });

    it("fails over B -> A, so the partition never costs availability", async () => {
      // A B-leading tile whose leader is down. The failover has to work in BOTH
      // directions now; before partitioning only A -> B was ever exercised.
      fetchMock.get(B).intercept({ path: tile(75) }).replyWithError(new Error("relay-b down"));
      fetchMock.get(A).intercept({ path: tile(75) }).reply(200, pointBody([makeAc({ hex: "aa1002", lat: 75, lon: 50 })]));

      const res = await call(apiRequest("/v1/blips?lat=75&lon=50&r=40"), RELAY);
      expect(res.status).toBe(200);
      expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
    });

    it("sends the same key to the same relay every time", async () => {
      // STABILITY IS THE WHOLE POINT. If the choice varied by colo, isolate or clock,
      // the key would end up resident in both relay caches and we would pay the
      // upstream fetch twice -- the duplication this design exists to avoid. Two
      // requests, one interceptor: the second must be a cache HIT on the same relay,
      // and assertNoPendingInterceptors proves no second upstream call happened.
      fetchMock.get(B).intercept({ path: tile(76) }).reply(200, pointBody([makeAc({ hex: "bb1003", lat: 76, lon: 50 })]));

      const first = await call(apiRequest("/v1/blips?lat=76&lon=50&r=40"), RELAY);
      expect(first.headers.get("X-Upstream")).toBe("adsb_lol_b");
      const second = await call(apiRequest("/v1/blips?lat=76.01&lon=50.01&r=40"), RELAY);
      expect(second.headers.get("X-Cache")).toBe("HIT");
      expect(second.headers.get("X-Upstream")).toBe("adsb_lol_b");
    });

    it("splits the two radius buckets of one tile independently", async () => {
      // The partition key is the RELAY's cache key (lat/lon/dist), not the tile alone,
      // so two buckets of the same tile are separate cache entries and may land on
      // different relays. This is also the case that caught a broken hash: with bare
      // FNV-1a and `% 2`, "...,24" and "...,46" could never disagree, because the low
      // bit only saw a XOR of the input characters' low bits. If this test ever starts
      // passing trivially, check partitionHash still has its finalizer.
      const bucket40 = "/v2/lat/62.00/lon/50.00/dist/24"; // r=40 -> dist 24 -> relay-a
      const bucket80 = "/v2/lat/62.00/lon/50.00/dist/46"; // r=80 -> dist 46 -> relay-b
      fetchMock.get(A).intercept({ path: bucket40 }).reply(200, pointBody([]));
      fetchMock.get(B).intercept({ path: bucket80 }).reply(200, pointBody([]));

      expect((await call(apiRequest("/v1/blips?lat=62&lon=50&r=40"), RELAY)).headers.get("X-Upstream")).toBe("adsb_lol");
      expect((await call(apiRequest("/v1/blips?lat=62&lon=50&r=80"), RELAY)).headers.get("X-Upstream")).toBe("adsb_lol_b");
    });

    it("UPSTREAM_FEED_ORDER still overrides the partition -- the rollback knob", async () => {
      // 77/50 leads with relay-b. Pinning adsb_lol hoists relay-a to the front for
      // every key, which is how partitioning gets switched off at 2 a.m. from the
      // dashboard with no deploy.
      fetchMock.get(A).intercept({ path: tile(77) }).reply(200, pointBody([makeAc({ hex: "aa1004", lat: 77, lon: 50 })]));

      const res = await call(apiRequest("/v1/blips?lat=77&lon=50&r=40"), {
        ...RELAY,
        UPSTREAM_FEED_ORDER: "adsb_lol",
      });
      expect(res.status).toBe(200);
      expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
    });

    it("is inert when only one relay is configured", async () => {
      // Dev/test and any single-relay env: the B feed is disabled, so the swap is
      // filtered away and the chain collapses to the legacy single-feed order. 78/50
      // would lead with relay-b if a relay-b were configured.
      fetchMock.get(LOL).intercept({ path: tile(78) }).reply(200, pointBody([makeAc({ hex: "cc1005", lat: 78, lon: 50 })]));

      const res = await call(apiRequest("/v1/blips?lat=78&lon=50&r=40"));
      expect(res.status).toBe(200);
      expect(res.headers.get("X-Upstream")).toBe("adsb_lol");
    });
  });
});

// THE AGE CEILING (ghosts; the owner, 2026-12-08): /v1/blips never serves a picture older than
// MAX_PICTURE_AGE_S, measured on the body's own `t` (src/pictureage.ts). Every 200 leaves through one
// gate, and each test below reaches it through a DIFFERENT site in blips.ts, so a site that skips the
// gate turns exactly one of them red (registration e0d94dbc435c, sabotages S2-S6). The answer when
// nothing fresh enough exists is 503 "no_fresh_picture": every board keeps its picture on a non-2xx.
describe("/v1/blips age ceiling (MAX_PICTURE_AGE_S)", () => {
  const L = MAX_PICTURE_AGE_S;
  const tilePath = (lat: number) => `/v2/lat/${lat}.00/lon/120.00/dist/24`;
  const blips = (lat: number) => apiRequest(`/v1/blips?lat=${lat}&lon=120&r=40`);
  const wait = (ms: number) => new Promise((resolve) => setTimeout(resolve, ms));

  async function expectNoFreshPicture(res: Response): Promise<void> {
    expect(res.status).toBe(503);
    expect(res.headers.get("Retry-After")).toBe("5");
    expect(((await res.json()) as { error: string }).error).toBe("no_fresh_picture");
  }

  it("ceiling G1: the cold path refuses a picture older than the limit", async () => {
    // The only feed is degraded past the limit, so the chain hands back its stale picture.
    fetchMock.get(LOL).intercept({ path: tilePath(21) }).reply(200, pointBody([makeAc({ hex: "c10001", lat: 21, lon: 120 })], Date.now() - (L + 60) * 1000));
    await expectNoFreshPicture(await call(blips(21)));
  });

  it("ceiling G2: the HIT path refuses a cached picture older than the limit", async () => {
    // Stored with a FRESH fetch time (the ceiling lifted for this one request), so the next poll is a HIT.
    fetchMock.get(LOL).intercept({ path: tilePath(22) }).reply(200, pointBody([makeAc({ hex: "c20001", lat: 22, lon: 120 })], Date.now() - (L + 60) * 1000));
    const r1 = await call(blips(22), { BLIPS_MAX_PICTURE_AGE_S: "3600" });
    expect(r1.status).toBe(200);
    expect(r1.headers.get("X-Cache")).toBe("MISS");
    // No interceptor: an upstream call here would throw, and answer "upstream_unavailable", not this.
    await expectNoFreshPicture(await call(blips(22)));
  });

  it("ceiling G3: the background-refresh path refuses a stored picture that aged past the limit", async () => {
    const env = { BLIPS_MAX_PICTURE_AGE_S: "2", BLIPS_FRESH_TTL_MS: "0", BLIPS_STALE_SERVE_MS: "60000" };
    fetchMock.get(LOL).intercept({ path: tilePath(23) }).reply(200, pointBody([makeAc({ hex: "c30001", lat: 23, lon: 120 })], Date.now()));
    const r1 = await call(blips(23), env);
    expect(r1.status).toBe(200);
    expect(r1.headers.get("X-Cache")).toBe("MISS");
    await wait(3_100);
    // The background refresh this poll starts answers an hour-old picture; the response is the STORED body's.
    fetchMock.get(LOL).intercept({ path: tilePath(23) }).reply(200, pointBody([makeAc({ hex: "c30002", lat: 23, lon: 120 })], Date.now() - 3_600_000));
    await expectNoFreshPicture(await call(blips(23), env));
  });

  it("ceiling G4: the deadline-lost path refuses a stored picture past the limit", async () => {
    const base = { BLIPS_MAX_PICTURE_AGE_S: "2", BLIPS_FRESH_TTL_MS: "0", BLIPS_STALE_SERVE_MS: "0" };
    fetchMock.get(LOL).intercept({ path: tilePath(24) }).reply(200, pointBody([makeAc({ hex: "c40001", lat: 24, lon: 120 })], Date.now()));
    const r1 = await call(blips(24), { ...base, BLIPS_SERVE_DEADLINE_MS: "5000" });
    expect(r1.status).toBe(200);
    expect(r1.headers.get("X-Cache")).toBe("MISS");
    await wait(3_100);
    // The in-band rebuild is slower than its 50 ms deadline, so the stored body is what would be served.
    fetchMock.get(LOL).intercept({ path: tilePath(24) }).reply(200, pointBody([makeAc({ hex: "c40002", lat: 24, lon: 120 })], Date.now())).delay(250);
    await expectNoFreshPicture(await call(blips(24), { ...base, BLIPS_SERVE_DEADLINE_MS: "50", UPSTREAM_TIMEOUT_MS: "5000" }));
  });

  it("ceiling G5 CONTROL: a picture inside the limit is still served, MISS then HIT", async () => {
    // Without this, a gate that refuses everything would pass G1-G4 and G6.
    fetchMock.get(LOL).intercept({ path: tilePath(25) }).reply(200, pointBody([makeAc({ hex: "c50001", lat: 25, lon: 120 })], Date.now() - (L - 10) * 1000));
    const r1 = await call(blips(25));
    expect(r1.status).toBe(200);
    expect(r1.headers.get("X-Cache")).toBe("MISS");
    const b1 = (await r1.json()) as { t: number; n: number };
    expect(b1.n).toBe(1);
    const r2 = await call(blips(25));
    expect(r2.status).toBe(200);
    expect(r2.headers.get("X-Cache")).toBe("HIT");
    expect(((await r2.json()) as { t: number }).t).toBe(b1.t);
  });

  it("ceiling G6: the in-band winner refuses a rebuilt picture older than the limit", async () => {
    const env = { BLIPS_FRESH_TTL_MS: "0", BLIPS_STALE_SERVE_MS: "0", BLIPS_SERVE_DEADLINE_MS: "5000" };
    fetchMock.get(LOL).intercept({ path: tilePath(26) }).reply(200, pointBody([makeAc({ hex: "c60001", lat: 26, lon: 120 })], Date.now()));
    const r1 = await call(blips(26), env);
    expect(r1.status).toBe(200);
    expect(r1.headers.get("X-Cache")).toBe("MISS");
    // The rebuild wins its deadline -- with a picture past the limit.
    fetchMock.get(LOL).intercept({ path: tilePath(26) }).reply(200, pointBody([makeAc({ hex: "c60002", lat: 26, lon: 120 })], Date.now() - (L + 60) * 1000));
    await expectNoFreshPicture(await call(blips(26), env));
  });
});

// EVERY BODY THE CEILING CAN SEE COMES FROM ONE PRODUCER: buildFresh (blips.ts), whose `t` is
// floor(upstreamNowMs(json.now) / 1000). pictureTooOld REFUSES a body without a readable `t`, so a
// branch of upstreamNowMs that ever yielded one would 503 every board on that path -- an outage caused
// by the ceiling. One test per branch, each at age 0 (registration correction 1; sabotages S8, S9).
describe("/v1/blips: every producer's picture passes the ceiling at age 0", () => {
  const tilePath = (lat: number) => `/v2/lat/${lat}.00/lon/120.00/dist/24`;
  const blips = (lat: number) => apiRequest(`/v1/blips?lat=${lat}&lon=120&r=40`);
  const ac = (lat: number) => [makeAc({ hex: `d${lat}001`, lat, lon: 120 })];

  async function expectServed(res: Response): Promise<number> {
    expect(res.status).toBe(200);
    expect(res.headers.get("X-Cache")).toBe("MISS");
    return ((await res.json()) as { t: number }).t;
  }

  it("PR1: an upstream `now` in epoch ms", async () => {
    const nowMs = Date.now();
    fetchMock.get(LOL).intercept({ path: tilePath(27) }).reply(200, pointBody(ac(27), nowMs));
    expect(await expectServed(await call(blips(27)))).toBe(Math.floor(nowMs / 1000));
  });

  it("PR2: an upstream `now` in epoch SECONDS", async () => {
    const nowS = Math.floor(Date.now() / 1000);
    fetchMock.get(LOL).intercept({ path: tilePath(28) }).reply(200, pointBody(ac(28), nowS));
    expect(await expectServed(await call(blips(28)))).toBe(nowS);
  });

  it("PR3: an upstream body with NO `now` (the clock fallback)", async () => {
    fetchMock.get(LOL).intercept({ path: tilePath(29) }).reply(200, JSON.stringify({ ac: ac(29), msg: "No error", total: 1 }));
    const t = await expectServed(await call(blips(29)));
    expect(Math.abs(t * 1000 - Date.now())).toBeLessThan(2_000);
  });

  it("PR4: an upstream `now` that is not a number (the clock fallback)", async () => {
    fetchMock.get(LOL).intercept({ path: tilePath(30) }).reply(200, JSON.stringify({ ac: ac(30), msg: "No error", now: "soon", total: 1 }));
    const t = await expectServed(await call(blips(30)));
    expect(Math.abs(t * 1000 - Date.now())).toBeLessThan(2_000);
  });
});

// The website's reader (snapshot plan, site first; src/snapshot/site.ts). Synthetic places only.
//
// S1  the contract's answer, whole: nearest first, `dst` in nautical miles, the picture's own `now`, its ms instant,
//     its age when asked, and total. Only aircraft within the fixed radius.
// S2  the same place asked through the proxies' point query gives the same aircraft in the same order, so the page and
//     a device can't be shown different pictures from one holder.
// S3  a finer place than 2 decimals is refused, never rounded; so is anything that is not a place. CONTROL: the
//     neighbouring 2-decimal places are accepted, including ones whose binary value is not exact.
// S4  no picture yet, and a holder that throws, are both `no_snapshot`. Nothing throws.
// S5  asking writes no log line and makes no fetch, so no visitor's place can reach a log and no visitor can add a
//     fetch. CONTROL: the same capture did record the one fetch that filled the holder.

import { describe, expect, it } from "vitest";
import { SnapshotCore, TRACE_URL } from "../src/snapshot/core";
import { SITE_DIST_NM, type SiteAnswer, askHolder, isPlace } from "../src/snapshot/site";

const NOW = 1765000000;

function harness(aircraft: Record<string, unknown>[]) {
  let clock = NOW * 1000 + 1000;
  const lines: Record<string, unknown>[] = [];
  const urls: string[] = [];
  const core = new SnapshotCore({
    now: () => clock,
    log: (l) => lines.push(l),
    userAgent: "test-agent",
    fetch: async (url) => {
      urls.push(url);
      if (url === TRACE_URL) return new Response("colo=HEL\n");
      return new Response(JSON.stringify({ now: NOW, aircraft }));
    },
  });
  return {
    core,
    lines,
    urls,
    fill: () => core.tick({ url: "https://snapshot.example.invalid/x", key: "PLANTED", intervalMs: 5000 }),
    advance: (ms: number) => (clock += ms),
  };
}

// On the equator one degree of longitude is 60.04 NM, so these sit at about 6, 18, 26.9 and 27.1 NM from (0, 10).
const AIRCRAFT = [
  { hex: "AAA002", lat: 0, lon: 10.3, gs: 100, t: "B738" },
  { hex: "AAA004", lat: 0, lon: 10.4514, gs: 100 },
  { hex: "AAA001", lat: 0, lon: 10.1, gs: 100 },
  { hex: "AAA003", lat: 0, lon: 9.552, gs: 100 },
  { hex: "AAA005", gs: 100 },
];

describe("the website's reader", () => {
  it("S1: the contract's answer, whole", async () => {
    const h = harness(AIRCRAFT);
    expect((await h.fill()).outcome).toBe("fetched");
    h.advance(2500);
    const a = h.core.answerSite(0, 10);
    expect(a).toEqual({
      ok: true,
      ac: [
        { hex: "AAA001", lat: 0, lon: 10.1, gs: 100, dst: 6.004 },
        { hex: "AAA002", lat: 0, lon: 10.3, gs: 100, t: "B738", dst: 18.012 },
        { hex: "AAA003", lat: 0, lon: 9.552, gs: 100, dst: 26.898 },
      ],
      now: NOW,
      nowMs: NOW * 1000,
      ageMs: 3500,
      total: 3,
    } satisfies SiteAnswer);
  });

  it("S2: the same aircraft, in the same order, as the proxies' point query", async () => {
    const h = harness(AIRCRAFT);
    await h.fill();
    const site = h.core.answerSite(0, 10);
    const point = (await h.core.answerPoint(0, 10, SITE_DIST_NM).json()) as { ac: unknown[]; now: number; total: number };
    if (!site.ok) throw new Error(site.error);
    expect(site.total).toBe(3);
    expect({ ac: site.ac, now: site.now, total: site.total }).toEqual(point);
  });

  it("S3: a finer place is refused, not rounded; 2-decimal places are accepted", () => {
    const bad: [unknown, unknown][] = [
      [0.001, 10], [0, 10.123], [90.01, 0], [0, -180.01], [NaN, 0], [0, Infinity], ["0", "10"], [null, 0], [undefined, undefined],
    ];
    for (const [la, lo] of bad) expect(isPlace(la, lo), `${String(la)},${String(lo)}`).toBe(false);
    let accepted = 0;
    for (let i = -9000; i <= 9000; i++) if (isPlace(i / 100, (i * 2) / 100)) accepted++;
    console.log(`S3 refused ${bad.length}, accepted ${accepted} of 18001`);
    expect(accepted).toBe(18001);
  });

  it("S4: no picture, and a holder that throws, are both no_snapshot; a bad place never reaches the holder", async () => {
    const h = harness(AIRCRAFT);
    expect(h.core.answerSite(0, 10)).toEqual({ ok: false, error: "no_snapshot" });
    let asked = 0;
    const broken = {
      nearby: async (): Promise<SiteAnswer> => {
        asked++;
        throw new Error("Durable Object is overloaded.");
      },
    };
    expect(await askHolder(broken, 0, 10)).toEqual({ ok: false, error: "no_snapshot" });
    expect(asked).toBe(1);
    expect(await askHolder(broken, 0.001, 10)).toEqual({ ok: false, error: "bad_place" });
    expect(asked).toBe(1);
  });

  it("S5: asking logs nothing and fetches nothing", async () => {
    const h = harness(AIRCRAFT);
    await h.fill();
    expect(h.lines.length).toBe(2); // the trace and the fetch: the capture works
    expect(h.urls.length).toBe(2);
    for (let i = 0; i < 50; i++) h.core.answerSite(i / 100, 10);
    h.core.answerSite(0.001, 10);
    expect(h.lines.length).toBe(2);
    expect(h.urls.length).toBe(2);
  });
});

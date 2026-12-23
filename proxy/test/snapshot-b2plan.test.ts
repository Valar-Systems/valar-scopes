// B2, the first staging fetch's script (snapshot build plan sections 2-3; src/snapshot/b2plan.ts).
//
// B1  the script is exactly what the plan says: 20 alternating EU / control steps asking gzip (10 each, EU first),
//     6 EU encoding steps (gzip, gzip, "br, gzip", "br, gzip", none, none), then the 2 anchors. 26 adsb.fi fetches.
// B2  the agreed rate holds with margin: steps are at least 6,000 ms apart across both holders, and no holder fetches
//     adsb.fi twice within MIN_INTERVAL_MS.
// B3  an anchor carries no key, reads encoding and length before the body, and logs them.

import { describe, expect, it } from "vitest";
import { ANCHOR_URLS, B2_PLAN, B2_SPACING_MS } from "../src/snapshot/b2plan";
import { MIN_INTERVAL_MS, SnapshotCore } from "../src/snapshot/core";

describe("B2 script", () => {
  it("B1: the script is the plan's, step for step", () => {
    expect(B2_PLAN.length).toBe(28);
    const first20 = B2_PLAN.slice(0, 20);
    expect(first20.map((s) => s.role)).toEqual(Array.from({ length: 20 }, (_, k) => (k % 2 === 0 ? "eu" : "ctl")));
    expect(first20.every((s) => s.role !== "anchor" && s.encoding === "gzip")).toBe(true);
    const enc = B2_PLAN.slice(20, 26);
    expect(enc.map((s) => (s.role === "eu" ? s.encoding : `not-eu:${s.role}`))).toEqual(["gzip", "gzip", "br, gzip", "br, gzip", "none", "none"]);
    expect(B2_PLAN.slice(26).map((s) => (s.role === "anchor" ? s.url : s.role))).toEqual([...ANCHOR_URLS]);
    const adsbfi = B2_PLAN.filter((s) => s.role !== "anchor").length;
    const ctl = B2_PLAN.filter((s) => s.role === "ctl").length;
    console.log(`B1 steps ${B2_PLAN.length}, adsb.fi fetches ${adsbfi} (control ${ctl}), anchors ${B2_PLAN.length - adsbfi}`);
    expect(adsbfi).toBe(26);
    expect(ctl).toBe(10);
  });

  it("B2: at least 6,000 ms between steps; each holder's own fetches at least MIN_INTERVAL_MS apart", () => {
    expect(B2_SPACING_MS).toBeGreaterThanOrEqual(MIN_INTERVAL_MS + 1000);
    for (const role of ["eu", "ctl"] as const) {
      const at = B2_PLAN.flatMap((s, k) => (s.role === role ? [k * B2_SPACING_MS] : []));
      const gaps = at.slice(1).map((t, i) => t - at[i]);
      expect(Math.min(...gaps)).toBeGreaterThanOrEqual(MIN_INTERVAL_MS);
    }
  });

  it("B3: an anchor carries no key and logs encoding, length and decoded size", async () => {
    const seen: Record<string, string>[] = [];
    const lines: Record<string, unknown>[] = [];
    const core = new SnapshotCore({
      now: () => 0,
      log: (l) => lines.push(l),
      userAgent: "test-agent",
      fetch: async (_url, init) => {
        seen.push({ ...(init.headers as Record<string, string>) });
        return new Response("x".repeat(1000), { headers: { "content-encoding": "gzip", "content-length": "40" } });
      },
    });
    await core.anchor(ANCHOR_URLS[0], { run: "b2", step: 26, role: "anchor" });
    expect(seen.length).toBe(1);
    expect("Authorization" in seen[0]).toBe(false);
    expect(seen[0]["Accept-Encoding"]).toBe("gzip");
    expect(lines.length).toBe(1);
    expect(lines[0]).toMatchObject({ evt: "snap_anchor", step: 26, enc: "gzip", clen: "40", bytes: 1000, status: 200 });
  });
});

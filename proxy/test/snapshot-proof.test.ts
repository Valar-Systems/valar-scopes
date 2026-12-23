// B3, the every-place check on a held picture (snapshot build plan; geo.ts checkEveryPlace, core.ts proof). Synthetic
// positions only, from a seeded generator.
//
// X1  over a picture the size of the real one (12,300 positions), every one of the 2,592 places answers exactly what
//     brute force answers, and the per-cell counts sum to the positions count.
// X1c CONTROLS, in the same result: the double-counting cell rule exceeds the count, and asking 1 NM short is seen.
// X2  PLANT: an index that has lost one aircraft is reported (mismatched > 0), so a 0 on the live run means something.
// X3  the log line is counts only: exactly the expected fields, every number a whole number, so no position can be in
//     it. CONTROL: the same test refuses a line that carries one coordinate.
// X4  with no picture held, the line says so and claims nothing.
// X5  the check runs after the last EU fetch, so the picture it reads is the one just taken.
// X6  type codes and type names are counted over the positions; blank ones are not counted; both kept.

import { describe, expect, it } from "vitest";
import { B2_PLAN, PROOF_AFTER_STEP, PROOF_DIST_NM, PROOF_STEP_DEG } from "../src/snapshot/b2plan";
import { SnapshotCore, TRACE_URL } from "../src/snapshot/core";
import { PointIndex, checkEveryPlace } from "../src/snapshot/geo";
import { parseSnapshot } from "../src/snapshot/parse";

function rng(seed: number): () => number {
  let a = seed >>> 0;
  return () => {
    a = (a + 0x6d2b79f5) >>> 0;
    let t = a;
    t = Math.imul(t ^ (t >>> 15), t | 1);
    t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

/** Half spread over the sphere, half in dense clusters (where a real picture has most of its aircraft). */
function picture(seed: number, n: number): { lat: number; lon: number }[] {
  const r = rng(seed);
  const centres = Array.from({ length: 40 }, () => [r() * 120 - 60, r() * 360 - 180] as const);
  return Array.from({ length: n }, (_, i) => {
    if (i % 2 === 0) return { lat: (Math.asin(2 * r() - 1) * 180) / Math.PI, lon: r() * 360 - 180 };
    const [la, lo] = centres[i % centres.length];
    const lon = lo + r() * 6 - 3;
    return { lat: la + r() * 6 - 3, lon: lon > 180 ? lon - 360 : lon < -180 ? lon + 360 : lon };
  });
}

const FIELDS = [
  "evt", "run", "ok", "step_deg", "dist_nm", "age_ms", "places", "occupied", "positions", "sum", "ctl_overlap_sum",
  "hits", "mismatched", "ctl_short_mismatched", "with_type", "with_type_name",
];

/** True when a line is exactly FIELDS and every number in it is whole (a 2-decimal place never is, by its own rule). */
function countsOnly(line: Record<string, unknown>): boolean {
  const keys = Object.keys(line);
  return (
    keys.length === FIELDS.length &&
    keys.every((k, i) => k === FIELDS[i]) &&
    Object.values(line).every((v) => typeof v !== "object" && (typeof v !== "number" || Number.isInteger(v)))
  );
}

async function held(aircraft: Record<string, unknown>[], lines: Record<string, unknown>[]): Promise<SnapshotCore> {
  let clock = 1765000002000;
  const core = new SnapshotCore({
    now: () => clock,
    log: (l) => lines.push(l),
    userAgent: "test-agent",
    fetch: async (url) => {
      clock += 100;
      if (url === TRACE_URL) return new Response("colo=HEL\n");
      return new Response(JSON.stringify({ now: 1765000000000, aircraft }));
    },
  });
  const r = await core.tick({ url: "https://snapshot.example.invalid/x", key: "PLANTED", intervalMs: 5000 });
  expect(r.outcome).toBe("fetched");
  return core;
}

describe("B3 every-place check", () => {
  it("X1 + X1c: every place answers what brute force answers; both controls fire", () => {
    const items = picture(1211, 12300);
    const index = new PointIndex(items);
    const p = checkEveryPlace(items, (a, o, d) => index.within(a, o, d), PROOF_STEP_DEG, PROOF_DIST_NM);
    console.log(`X1 ${JSON.stringify(p)}`);
    expect(p.places).toBe(2592);
    expect(p.positions).toBe(12300);
    expect(p.sum).toBe(p.positions);
    expect(p.mismatched).toBe(0);
    expect(p.hits).toBeGreaterThan(p.occupied - 1);
    expect(p.overlapSum).toBeGreaterThan(p.positions);
    expect(p.shortMismatched).toBeGreaterThan(0);
  });

  it("X2 PLANT: an index that lost one aircraft is reported", () => {
    const items = picture(1211, 3000);
    const index = new PointIndex(items.slice(1));
    const p = checkEveryPlace(items, (a, o, d) => index.within(a, o, d), PROOF_STEP_DEG, PROOF_DIST_NM);
    console.log(`X2 mismatched ${p.mismatched}`);
    expect(p.mismatched).toBeGreaterThan(0);
  });

  it("X3: the line is counts only, and the test can see a coordinate", async () => {
    const lines: Record<string, unknown>[] = [];
    const core = await held(picture(7, 500), lines);
    lines.length = 0;
    core.proof(PROOF_STEP_DEG, PROOF_DIST_NM, { run: "b2" });
    expect(lines.length).toBe(1);
    expect(lines[0]).toMatchObject({ evt: "snap_proof", run: "b2", ok: true, positions: 500, sum: 500, mismatched: 0, age_ms: 2200 });
    expect(countsOnly(lines[0])).toBe(true);
    expect(countsOnly({ ...lines[0], hits: 12.34 })).toBe(false);
    expect(countsOnly({ ...lines[0], lat: 12 })).toBe(false);
  });

  it("X4: no picture held, no claim", () => {
    const lines: Record<string, unknown>[] = [];
    const core = new SnapshotCore({ now: () => 0, log: (l) => lines.push(l), userAgent: "t", fetch: async () => new Response("") });
    core.proof(PROOF_STEP_DEG, PROOF_DIST_NM, { run: "b2" });
    expect(lines).toEqual([{ evt: "snap_proof", run: "b2", ok: false, reason: "no_snapshot" }]);
  });

  it("X5: it runs after the last EU fetch, and only the anchors follow", () => {
    expect(PROOF_AFTER_STEP).toBe(25);
    expect(B2_PLAN[PROOF_AFTER_STEP].role).toBe("eu");
    expect(B2_PLAN.slice(PROOF_AFTER_STEP + 1).map((s) => s.role)).toEqual(["anchor", "anchor"]);
  });

  it("X6: type codes and names are counted over the positions, blanks excluded, both kept", () => {
    const at = { lat: 1, lon: 2 };
    const got = parseSnapshot({
      now: 1765000000000,
      aircraft: [{ ...at, t: "B738", desc: "X" }, { ...at, t: "  ", desc: "" }, { ...at, t: "A320" }, { t: "B738", desc: "no position" }, at],
    });
    if ("refused" in got) throw new Error(got.refused);
    expect([got.aircraftTotal, got.positions.length, got.withType, got.withTypeName]).toEqual([5, 4, 2, 1]);
    expect(got.positions.slice(0, 1).every((p) => "t" in p && "desc" in p)).toBe(true);
  });
});

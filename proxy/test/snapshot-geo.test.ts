// The snapshot holder's geometry against brute force (snapshot build plan, B0). Every position here is synthetic, drawn
// from a seeded generator: no real place is named or stored.
//
// G1  the index answers EXACTLY the brute-force great-circle set, over a population built to break a grid: the poles,
//     the antimeridian, the largest radius. Printed as compared / found / mismatched, never only PASS.
// G1c CONTROL: the comparison can tell great-circle from planar. A planar radius disagrees with great-circle membership
//     on the same queries, so a G1 that compared the wrong distances would fail.
// G2  a known distance: one degree of longitude on the equator.
// E1  the every-location proof: per-cell counts on a 5-degree world grid sum to the positions count, including
//     positions exactly on cell edges, the poles and longitude +-180.
// E1c CONTROL: a cell function that puts an edge position in two cells makes the sum exceed the count, so E1 can fail.

import { describe, expect, it } from "vitest";
import { EARTH_RADIUS_NM, PointIndex, greatCircleNm, worldCell, worldCellCounts } from "../src/snapshot/geo";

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

interface P {
  id: number;
  lat: number;
  lon: number;
}

/** Uniform on the sphere, plus clusters at both poles and on both sides of the antimeridian. */
function population(seed: number, n: number): P[] {
  const r = rng(seed);
  const out: P[] = [];
  for (let i = 0; i < n; i++) {
    const kind = i % 4;
    let lat: number;
    let lon: number;
    if (kind === 0 || kind === 1) {
      lat = (Math.asin(2 * r() - 1) * 180) / Math.PI;
      lon = r() * 360 - 180;
    } else if (kind === 2) {
      lat = (r() < 0.5 ? -1 : 1) * (84 + r() * 6);
      lon = r() * 360 - 180;
    } else {
      lat = (Math.asin(2 * r() - 1) * 180) / Math.PI;
      lon = (r() < 0.5 ? -1 : 1) * (176 + r() * 4);
    }
    out.push({ id: i, lat: Math.min(90, lat), lon: Math.max(-180, Math.min(180, lon)) });
  }
  return out;
}

const RADII = [1, 25, 100, 250];

function planarNm(lat1: number, lon1: number, lat2: number, lon2: number): number {
  return Math.hypot((lat2 - lat1) * 60, (lon2 - lon1) * 60);
}

describe("snapshot holder geometry", () => {
  it("G1: the index answers exactly the brute-force great-circle set (poles, antimeridian, 250 NM)", () => {
    const items = population(20261208, 4000);
    const index = new PointIndex(items);
    const queries = population(812, 400);
    let compared = 0;
    let found = 0;
    let mismatched = 0;
    for (let q = 0; q < queries.length; q++) {
      const { lat, lon } = queries[q];
      const d = RADII[q % RADII.length];
      const got = new Set(index.within(lat, lon, d).map((h) => h.item.id));
      const want = new Set(items.filter((it) => greatCircleNm(lat, lon, it.lat, it.lon) <= d).map((it) => it.id));
      compared++;
      found += want.size;
      if (got.size !== want.size || [...want].some((id) => !got.has(id))) mismatched++;
    }
    console.log(`G1 compared ${compared} queries, found ${found} positions, mismatched ${mismatched}`);
    expect(mismatched).toBe(0);
    // A comparison over empty sets proves nothing: the population must actually be found.
    expect(found).toBeGreaterThan(1000);
  });

  it("G1c CONTROL: planar membership disagrees with great-circle on the same population", () => {
    const items = population(20261208, 4000);
    const queries = population(812, 400);
    let disagree = 0;
    for (let q = 0; q < queries.length; q++) {
      const { lat, lon } = queries[q];
      const d = RADII[q % RADII.length];
      for (const it of items) {
        const gc = greatCircleNm(lat, lon, it.lat, it.lon) <= d;
        const pl = planarNm(lat, lon, it.lat, it.lon) <= d;
        if (gc !== pl) disagree++;
      }
    }
    console.log(`G1c planar vs great-circle disagreements: ${disagree}`);
    expect(disagree).toBeGreaterThan(0);
  });

  it("G2: one degree of longitude on the equator is 60.04 NM", () => {
    const d = greatCircleNm(0, 10, 0, 11);
    expect(Math.abs(d - (2 * Math.PI * EARTH_RADIUS_NM) / 360)).toBeLessThan(1e-9);
    expect(Math.abs(d - 60.04)).toBeLessThan(0.01);
  });

  it("E1: every-location counts on a 5-degree world grid sum to the positions count", () => {
    const items: P[] = [
      ...population(5, 3000),
      { id: -1, lat: 90, lon: 0 },
      { id: -2, lat: -90, lon: 0 },
      { id: -3, lat: 0, lon: 180 },
      { id: -4, lat: 0, lon: -180 },
      { id: -5, lat: 45, lon: 45 },
      { id: -6, lat: -5, lon: -175 },
    ];
    const c = worldCellCounts(items, 5);
    console.log(`E1 positions ${c.positions}, sum ${c.sum}, cells with aircraft ${c.cellsWithAircraft} of ${36 * 72}`);
    expect(c.sum).toBe(c.positions);
    expect(c.cellsWithAircraft).toBeGreaterThan(0);
    for (const k of c.cells.keys()) expect(k >= 0 && k < 36 * 72).toBe(true);
  });

  it("E1c CONTROL: a cell function that double-counts edge positions makes the sum exceed the count", () => {
    const items: P[] = [{ id: 1, lat: 45, lon: 45 }, { id: 2, lat: 10, lon: 12 }];
    const overlapping = (lat: number, lon: number, step: number): number[] => {
      const one = worldCell(lat, lon, step);
      return (lon / step) % 1 === 0 ? [one, worldCell(lat, lon - step / 2, step)] : [one];
    };
    const c = worldCellCounts(items, 5, overlapping);
    expect(c.sum).toBeGreaterThan(c.positions);
  });
});

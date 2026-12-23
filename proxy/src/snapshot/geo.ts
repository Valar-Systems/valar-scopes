// The snapshot holder's geometry (docs: _handoffs snapshot build plan, B0). Two jobs, both checked against brute force
// in test/snapshot-geo.test.ts:
//
//   1. A point query that answers EXACTLY what a great-circle radius query answers. FEED-SOURCING.md's first rule for
//      a snapshot origin: `dist` must be great-circle, not planar, or the picture differs from adsb.fi's at the edges
//      and nobody notices until someone compares. The grid only narrows the candidates; membership is decided by
//      greatCircleNm alone, so the grid can be wrong only by MISSING a candidate, and the brute-force test is built to
//      catch exactly that (poles, the antimeridian, the largest radius).
//   2. The every-location proof (plan Amendment 1): one snapshot split into every cell of a world grid, each position
//      in exactly one cell, so the per-cell counts sum to the positions count. Cells are named by index, never by a
//      coordinate.

/** Mean Earth radius in nautical miles (6,371 km / 1.852). The B4 equivalence soak compares edge cases with adsb.fi. */
export const EARTH_RADIUS_NM = 6371 / 1.852;

const RAD = Math.PI / 180;

/** Great-circle distance (haversine) between two positions, in nautical miles. */
export function greatCircleNm(lat1: number, lon1: number, lat2: number, lon2: number): number {
  const dLat = (lat2 - lat1) * RAD;
  const dLon = (lon2 - lon1) * RAD;
  const a = Math.sin(dLat / 2) ** 2 + Math.cos(lat1 * RAD) * Math.cos(lat2 * RAD) * Math.sin(dLon / 2) ** 2;
  return 2 * EARTH_RADIUS_NM * Math.asin(Math.min(1, Math.sqrt(a)));
}

/** Anything the index can hold: a position, and whatever else rides along untouched. */
export interface Positioned {
  lat: number;
  lon: number;
}

/** The index cell size, in degrees. 1 degree keeps a 250 NM query to a few dozen cells away from the poles. */
export const INDEX_CELL_DEG = 1;

const LAT_ROWS = 180 / INDEX_CELL_DEG;
const LON_COLS = 360 / INDEX_CELL_DEG;

function latRow(lat: number): number {
  return Math.min(LAT_ROWS - 1, Math.max(0, Math.floor((lat + 90) / INDEX_CELL_DEG)));
}

function lonCol(lon: number): number {
  const c = Math.floor((lon + 180) / INDEX_CELL_DEG);
  return ((c % LON_COLS) + LON_COLS) % LON_COLS;
}

/** A position's grid of 1-degree buckets; built once per snapshot, read by every point query until the next one. */
export class PointIndex<T extends Positioned> {
  private readonly cells = new Map<number, T[]>();
  readonly size: number;

  constructor(items: readonly T[]) {
    for (const it of items) {
      const key = latRow(it.lat) * LON_COLS + lonCol(it.lon);
      const bucket = this.cells.get(key);
      if (bucket) bucket.push(it);
      else this.cells.set(key, [it]);
    }
    this.size = items.length;
  }

  /**
   * Every item within `distNm` (great-circle) of the point, each paired with its distance. The candidate cells are a
   * superset: the latitude band is widened by distNm/60 degrees, and the longitude span by the same distance over the
   * cosine of the band's most polar latitude. A band that reaches a pole, or a span of 180 degrees or more, takes every
   * longitude column.
   */
  within(lat: number, lon: number, distNm: number): { item: T; distNm: number }[] {
    const dLat = distNm / 60 + INDEX_CELL_DEG;
    const lo = lat - dLat;
    const hi = lat + dLat;
    const rowLo = latRow(lo);
    const rowHi = latRow(hi);
    const polar = Math.max(Math.abs(lo), Math.abs(hi));
    let cols: number[];
    if (polar >= 89) {
      cols = allCols();
    } else {
      const dLon = distNm / (60 * Math.cos(polar * RAD)) + INDEX_CELL_DEG;
      if (dLon >= 180) {
        cols = allCols();
      } else {
        const c0 = Math.floor((lon - dLon + 180) / INDEX_CELL_DEG);
        const c1 = Math.floor((lon + dLon + 180) / INDEX_CELL_DEG);
        const seen = new Set<number>();
        for (let c = c0; c <= c1; c++) seen.add(((c % LON_COLS) + LON_COLS) % LON_COLS);
        cols = [...seen];
      }
    }
    const out: { item: T; distNm: number }[] = [];
    for (let r = rowLo; r <= rowHi; r++) {
      for (const c of cols) {
        const bucket = this.cells.get(r * LON_COLS + c);
        if (!bucket) continue;
        for (const it of bucket) {
          const d = greatCircleNm(lat, lon, it.lat, it.lon);
          if (d <= distNm) out.push({ item: it, distNm: d });
        }
      }
    }
    return out;
  }
}

let ALL_COLS: number[] | null = null;
function allCols(): number[] {
  if (!ALL_COLS) ALL_COLS = Array.from({ length: LON_COLS }, (_, i) => i);
  return ALL_COLS;
}

/**
 * The every-location proof's cell for a position, on a world grid of `stepDeg` degrees: one index per cell, row-major
 * from the south-west corner. Latitude 90 falls in the top row; longitude 180 wraps to column 0. Exactly one cell per
 * position, which is what makes the sum check below mean something.
 */
export function worldCell(lat: number, lon: number, stepDeg: number): number {
  const rows = Math.round(180 / stepDeg);
  const cols = Math.round(360 / stepDeg);
  const r = Math.min(rows - 1, Math.max(0, Math.floor((lat + 90) / stepDeg)));
  const c = (((Math.floor((lon + 180) / stepDeg)) % cols) + cols) % cols;
  return r * cols + c;
}

/** Per-cell counts over a world grid, with the sum beside the positions count so a reader sees whether they agree. */
export function worldCellCounts(
  items: readonly Positioned[],
  stepDeg: number,
  cellOf: (lat: number, lon: number, stepDeg: number) => number | number[] = worldCell,
): { cells: Map<number, number>; sum: number; positions: number; cellsWithAircraft: number } {
  const cells = new Map<number, number>();
  let sum = 0;
  for (const it of items) {
    const got = cellOf(it.lat, it.lon, stepDeg);
    for (const k of Array.isArray(got) ? got : [got]) {
      cells.set(k, (cells.get(k) ?? 0) + 1);
      sum++;
    }
  }
  return { cells, sum, positions: items.length, cellsWithAircraft: cells.size };
}

/** What checkEveryPlace found. Counts only: no field is, or can be turned into, a position. */
export interface EveryPlace {
  /** Places asked: one per cell of the world grid. */
  places: number;
  /** Cells holding at least one aircraft, and the per-cell counts' sum, which must equal `positions`. */
  occupied: number;
  positions: number;
  sum: number;
  /** CONTROL: the same sum with a cell rule that counts some positions twice. It must exceed `positions`. */
  overlapSum: number;
  /** Aircraft returned over all places, and places where the index and brute force returned different aircraft. */
  hits: number;
  mismatched: number;
  /** CONTROL: places that differ when the index is asked 1 NM short. 0 would mean the comparison cannot see a miss. */
  shortMismatched: number;
}

/**
 * The every-place check on one real picture (build plan, B3): ask every cell of a world grid for the aircraft around
 * one place in it, and compare the index's answer with brute force over every position. An occupied cell is asked at
 * its first aircraft's place, rounded to 2 decimals as a visitor's place is; an empty one at its centre. The places
 * are used here and never returned.
 */
export function checkEveryPlace<T extends Positioned>(
  items: readonly T[],
  within: (lat: number, lon: number, distNm: number) => { item: T }[],
  stepDeg: number,
  distNm: number,
): EveryPlace {
  const rows = Math.round(180 / stepDeg);
  const cols = Math.round(360 / stepDeg);
  const first = new Map<number, T>();
  for (const it of items) {
    const k = worldCell(it.lat, it.lon, stepDeg);
    if (!first.has(k)) first.set(k, it);
  }
  const round2 = (v: number) => Math.round(v * 100) / 100;
  const differs = (got: { item: T }[], want: ReadonlySet<T>) => got.length !== want.size || got.some((h) => !want.has(h.item));
  let hits = 0;
  let mismatched = 0;
  let shortMismatched = 0;
  for (let k = 0; k < rows * cols; k++) {
    const it = first.get(k);
    const lat = it ? round2(it.lat) : -90 + (Math.floor(k / cols) + 0.5) * stepDeg;
    const lon = it ? round2(it.lon) : -180 + ((k % cols) + 0.5) * stepDeg;
    const want = new Set(items.filter((p) => greatCircleNm(lat, lon, p.lat, p.lon) <= distNm));
    hits += want.size;
    if (differs(within(lat, lon, distNm), want)) mismatched++;
    if (differs(within(lat, lon, distNm - 1), want)) shortMismatched++;
  }
  const c = worldCellCounts(items, stepDeg);
  const overlap = worldCellCounts(items, stepDeg, (lat, lon, step) => {
    const one = worldCell(lat, lon, step);
    const inCell = (lon + 180) / step;
    return inCell - Math.floor(inCell) < 0.1 ? [one, (one + 1) % (rows * cols)] : [one];
  });
  return { places: rows * cols, occupied: c.cellsWithAircraft, positions: c.positions, sum: c.sum, overlapSum: overlap.sum, hits, mismatched, shortMismatched };
}

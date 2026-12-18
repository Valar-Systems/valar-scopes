// R2 of the UK data plan (docs/wx-opuk.md): K1-K10 (with K1b, K2' and K4' as ruled), K14 and K15, and LAEA against pyproj. Every check is a function of
// the thing it checks, and its sabotage hands the same function a broken variant -- so a sabotage that does not turn
// its row red shows up as a passing check, never as silence. K11 (CPU and memory) is scripts/wx-opuk-measure.ts; K12
// is scripts/wx-fixtures.ts's opuk crops; K13 the host render.
//
// Centres are public airports, named by code (test/fixtures/wx-airports-uk.txt); no coordinate is printed.
import { env } from "cloudflare:test";
import { describe, expect, it } from "vitest";
import { VIEW, cropCellBox, quantise, viewDegrees } from "../src/wx/crop";
import { FrameBuilder, type FrameMeta, type GridGeom, frameMeta, objectBytes, readHeader, tileBytes, tileOffset, tiledCellAt } from "../src/wx/grid";
import { type LatestRecord, handleWx, readLatest } from "../src/wx/handler";
import { type Fetch, type IngestX, OPERA_BUCKET, OPERA_UA, PRUNE_BACK_S, RETAIN_S, ingestOnce, pruneByKey, pruneOld } from "../src/wx/ingest";
import { WGS84, laea } from "../src/wx/laea";
import { HEAD_BYTES, NODATA, type OperaGeo, OperaRefused, type RangeFetch, parseHead, readWindow, windowFor } from "../src/wx/opera";
import { OPUK_FIXTURE_GRID, OPUK_GRID, OPUK_LAND, OPUK_MARGIN, PRODUCTS, type Product, cropEtag, frameKey, framesPrefix, latestKey } from "../src/wx/products";
import { servedProduct } from "../src/wx/region";
import { type MaskOpts, OPUK_QI_MASK, buildMap, cachedMap, clearMapCache, encodeMap, mapFor, mapKey, operaCode, prepareCentreOnly,
         resample } from "../src/wx/resample";
import dryBin from "./fixtures/wx/opera/20261029T0130.ranges.bin";
import dryExp from "./fixtures/wx/opera/20261029T0130.expected.json";
import dryRanges from "./fixtures/wx/opera/20261029T0130.ranges.json";
import wetBin from "./fixtures/wx/opera/20261028T0255.ranges.bin";
import wetExp from "./fixtures/wx/opera/20261028T0255.expected.json";
import wetRanges from "./fixtures/wx/opera/20261028T0255.ranges.json";
import pairs from "./fixtures/wx/opera/laea-pairs.json";
import airportsUk from "./fixtures/wx-airports-uk.txt";
import { apiRequest, call } from "./helpers";
import { CONUS } from "./wx-synth";

const cref = PRODUCTS.find((p) => p.id === "cref")!;
const opuk = PRODUCTS.find((p) => p.id === "opuk")!;
/** opuk on the grid the stored fixtures hold (docs/wx-opera-code-stage.md §2): its id and keys, the fixtures' window. */
const opukFx: Product = { ...opuk, grid: OPUK_FIXTURE_GRID };
const SLOW = 180_000;

const AP = new Map(airportsUk.split(/\r?\n/).filter((l) => l.trim() && !l.startsWith("#")).map((l) => {
  const [id, lat, lon] = l.trim().split(/\s+/);
  return [id!, { lat: Number(lat), lon: Number(lon) }] as const;
}));
AP.set("KMCI", { lat: 39.30, lon: -94.71 });       // as in test/wx-endpoint.test.ts
const at = (id: string) => { const a = AP.get(id); if (!a) throw new Error(`no airport ${id}`); return a; };

// ---- the fixtures: exactly the byte ranges the reader requests (tools/wx/opera_fixture.py) -------------------------

interface Fx { name: string; ranges: { url: string; size: number; ranges: number[][] }; bin: ArrayBuffer;
               exp: { window: number[]; sha256_value_band: string; counts: Record<string, number>;
                      projection: { lat_0: number; lon_0: number; x_0: number; y_0: number } } }
const WET: Fx = { name: "wet 20261028T0255", ranges: wetRanges, bin: wetBin, exp: wetExp };
const DRY: Fx = { name: "dry 20261029T0130", ranges: dryRanges, bin: dryBin, exp: dryExp };

/** A RangeFetch over a fixture. Any range the fixture does not hold is an error: the reader asks for exactly these. */
function fixtureRanges(fx: Fx, asked?: string[]): RangeFetch {
  const all = new Uint8Array(fx.bin);
  const offs = new Map<string, number>();
  let o = 0;
  for (const [a, z] of fx.ranges.ranges) { offs.set(`${a}-${z}`, o); o += z! - a! + 1; }
  if (o !== all.length) throw new Error(`${fx.name}: ranges add up to ${o} B, the fixture holds ${all.length}`);
  return async (a, z) => {
    asked?.push(`${a}-${z}`);
    const s = offs.get(`${a}-${z}`);
    if (s === undefined) throw new Error(`${fx.name}: range ${a}-${z} is not in the fixture`);
    return all.slice(s, s + z - a + 1);
  };
}
const keyOf = (fx: Fx) => fx.ranges.url.slice(OPERA_BUCKET.length + 1);
const epochOf = (fx: Fx) => { const m = /@(\d{8})T(\d{4})@/.exec(fx.ranges.url)!;
  return Date.parse(`${m[1]!.slice(0, 4)}-${m[1]!.slice(4, 6)}-${m[1]!.slice(6, 8)}T${m[2]!.slice(0, 2)}:${m[2]!.slice(2, 4)}:00Z`) / 1000; };

interface Seen { url: string; headers: Record<string, string> }
/** OPERA's cache as the ingest sees it: a listing holding the fixture's key, and its byte ranges. */
function operaFetch(fx: Fx, seen?: Seen[]): Fetch {
  const rf = fixtureRanges(fx);
  return async (u, init) => {
    const headers = { ...(init?.headers ?? {}) };
    seen?.push({ url: u, headers });
    if (!u.startsWith(OPERA_BUCKET)) return new Response("", { status: 404 });     // cref's NOAA: not this test's
    if (u.includes("list-type=2")) {
      return new Response(`<ListBucketResult><Contents><Key>${keyOf(fx)}</Key></Contents></ListBucketResult>`);
    }
    const m = /^bytes=(\d+)-(\d+)$/.exec(headers.Range ?? "");
    if (!m || u !== fx.ranges.url) return new Response("", { status: 400 });
    return new Response(await rf(Number(m[1]), Number(m[2])), { status: 206 });
  };
}

async function hex(buf: ArrayBuffer | Uint8Array | Uint32Array) {
  const d = await crypto.subtle.digest("SHA-256", buf);
  return [...new Uint8Array(d)].map((b) => b.toString(16).padStart(2, "0")).join("");
}
/** The value band as the fixture tool hashes it: float32 LE, every NaN written as 0x7FC00000. */
async function bandSha(v: Float32Array) {
  const raw = new Uint32Array(v.buffer, v.byteOffset, v.length);
  const u = new Uint32Array(v.length);
  for (let i = 0; i < v.length; i++) u[i] = Number.isNaN(v[i]!) ? 0x7fc00000 : raw[i]!;
  return hex(u);
}

/** env.WX with every list() counted (K10). */
function countingOps() {
  let lists = 0, deletes = 0;
  const WX = new Proxy(env.WX!, {
    get(t, prop) {
      const v = Reflect.get(t, prop);
      if (prop === "list") return (...a: unknown[]) => { lists++; return (v as (...x: unknown[]) => unknown).apply(t, a); };
      if (prop === "delete") return (...a: unknown[]) => { deletes++; return (v as (...x: unknown[]) => unknown).apply(t, a); };
      return typeof v === "function" ? v.bind(t) : v;
    },
  }) as R2Bucket;
  return { WX, lists: () => lists, deletes: () => deletes };
}

// ---- LAEA against pyproj -------------------------------------------------------------------------------------------
// Tolerances stated before the first run: forward within 1 mm, inverse within 1e-7 deg (about 1 cm). The pixels are
// 1 km; either bound is three orders of magnitude inside what the resampling can see.

function laeaErrors(invF: number) {
  const P = laea({ lat0: 55, lon0: 10, x0: 1950000, y0: -2100000, a: WGS84.a, invF });
  let fwd = 0, inv = 0;
  for (const [lon, lat, x, y] of pairs.forward as number[][]) {
    const [px, py] = P.forward(lon!, lat!);
    fwd = Math.max(fwd, Math.abs(px - x!), Math.abs(py - y!));
  }
  for (const [x, y, lon, lat] of pairs.inverse as number[][]) {
    const [plon, plat] = P.inverse(x!, y!);
    inv = Math.max(inv, Math.abs(plon - lon!), Math.abs(plat - lat!));
  }
  return { fwd, inv };
}

describe("LAEA: laea.ts against pyproj's PROJ", () => {
  it("CONTROL: the pairs are OPERA's projection, as the frames' own GeoKeys give it", () => {
    for (const fx of [WET, DRY]) {
      const p = fx.exp.projection;
      const got = Object.fromEntries([...pairs.proj.matchAll(/\+(lat_0|lon_0|x_0|y_0)=([-\d.]+)/g)].map((m) => [m[1], Number(m[2])]));
      expect(got).toEqual({ lat_0: p.lat_0, lon_0: p.lon_0, x_0: p.x_0, y_0: p.y_0 });
      expect(pairs.proj).toContain("+proj=laea");
      expect(pairs.proj).toContain("+ellps=WGS84");
    }
    expect(pairs.forward.length).toBeGreaterThan(500);
    expect(pairs.inverse.length).toBeGreaterThan(1000);
  });
  it("forward within 1 mm, inverse within 1e-7 deg", () => {
    const e = laeaErrors(WGS84.invF);
    console.log(`LAEA vs pyproj ${pairs.pyproj}: forward max ${e.fwd.toExponential(2)} m over ${pairs.forward.length}, ` +
                `inverse max ${e.inv.toExponential(2)} deg over ${pairs.inverse.length}`);
    expect(e.fwd).toBeLessThanOrEqual(1e-3);
    expect(e.inv).toBeLessThanOrEqual(1e-7);
  });
  it("SABOTAGE: a near-sphere (1/f = 1e9) misses by more than 1 m", () => {
    const e = laeaErrors(1e9);
    console.log(`LAEA sabotage (near-sphere): forward max ${e.fwd.toFixed(0)} m`);
    expect(e.fwd).toBeGreaterThan(1);
  });
});

// ---- K1: the COG reader on the wettest and driest frames ------------------------------------------------------------

async function k1(fx: Fx, band = 0) {
  const asked: string[] = [];
  const w = await readWindow(fixtureRanges(fx, asked), OPUK_FIXTURE_GRID, band);
  const sha = await bandSha(w.value);
  const p = w.geo.proj, e = fx.exp.projection;
  const projOk = [[p.lat0, e.lat_0], [p.lon0, e.lon_0], [p.x0, e.x_0], [p.y0, e.y_0]].every(([a, b]) => Math.abs(a! - b!) <= 1e-9);
  return { sha, shaOk: sha === fx.exp.sha256_value_band, projOk, window: w.window, asked };
}

describe("K1: the COG reader equals each frame's own HDF5", () => {
  for (const fx of [WET, DRY]) {
    it(`${fx.name}: the window, its value band's sha and the projection numbers`, async () => {
      const r = await k1(fx);
      console.log(`K1 ${fx.name}: sha ${r.shaOk ? "equal" : "DIFFERENT"}, projection ${r.projOk ? "equal" : "DIFFERENT"}, ` +
                  `${r.asked.length} ranges asked, echo cells ${fx.exp.counts.echo_ge_15}`);
      expect(r.window).toEqual(fx.exp.window);
      expect(r.asked).toEqual(fx.ranges.ranges.map(([a, z]) => `${a}-${z}`));   // exactly the fixture's ranges
      expect(r.shaOk).toBe(true);
      expect(r.projOk).toBe(true);
    }, SLOW);
  }
  it("SABOTAGE: band 1 read for band 0 -- the shas differ", async () => {
    for (const fx of [WET, DRY]) expect((await k1(fx, 1)).shaOk, fx.name).toBe(false);
  }, SLOW);
  it("refuses a layout it does not know (a predictor set)", async () => {
    const head = new Uint8Array(DRY.bin.slice(0, HEAD_BYTES));
    expect(() => parseHead(head)).not.toThrow();
    // OPERA's IFD 0 carries Predictor (317) = 1 explicitly: plant 2 over it
    const bad = head.slice();
    const ifd = bad[4]! | (bad[5]! << 8) | (bad[6]! << 16) | (bad[7]! << 24);
    const n = bad[ifd]! | (bad[ifd + 1]! << 8);
    let hit = false;
    for (let i = 0; i < n; i++) {
      const e = ifd + 2 + 12 * i;
      if ((bad[e]! | (bad[e + 1]! << 8)) === 317) { expect(bad[e + 8], "CONTROL: Predictor is 1 before the plant").toBe(1); bad[e + 8] = 2; hit = true; }
    }
    expect(hit, "CONTROL: the Predictor tag was found to plant over").toBe(true);
    expect(() => parseHead(bad)).toThrow(/predictor/);
  });
});

// ---- K1b: the reader's corner rule (ruled 2026-10-29) -------------------------------------------------------------

/** Where a tag's values live in a head (classic TIFF; value inline when it fits in 4 bytes). */
function tagAt(h: Uint8Array, tag: number): number {
  const dv = new DataView(h.buffer, h.byteOffset, h.length);
  const ifd = dv.getUint32(4, true), n = dv.getUint16(ifd, true);
  for (let i = 0; i < n; i++) {
    const e = ifd + 2 + 12 * i;
    if (dv.getUint16(e, true) !== tag) continue;
    const type = dv.getUint16(e + 2, true), count = dv.getUint32(e + 4, true);
    const bytes = ({ 3: 2, 4: 4, 12: 8 } as Record<number, number>)[type]! * count;
    return bytes <= 4 ? e + 8 : dv.getUint32(e + 8, true);
  }
  throw new Error(`tag ${tag} not in the head`);
}
/** A copy of `head` with the tiepoint's model (X, Y) planted; the plant is read back before it is returned. */
function plantTiepoint(head: Uint8Array, x: number, y: number): Uint8Array {
  const h = head.slice();
  const dv = new DataView(h.buffer, h.byteOffset, h.length);
  const at = tagAt(h, 33922);
  dv.setFloat64(at + 24, x, true);
  dv.setFloat64(at + 32, y, true);
  if (dv.getFloat64(at + 24, true) !== x || dv.getFloat64(at + 32, true) !== y) throw new Error("the tiepoint plant did not apply");
  return h;
}
/** A copy of `head` with GeoKey 1025 (GTRasterTypeGeoKey) planted; read back before it is returned. */
function plantRasterType(head: Uint8Array, v: number): Uint8Array {
  const h = head.slice();
  const dv = new DataView(h.buffer, h.byteOffset, h.length);
  const at = tagAt(h, 34735);
  const n = dv.getUint16(at + 6, true);
  for (let k = 0; k < n; k++) {
    const base = at + 8 + 8 * k;
    if (dv.getUint16(base, true) !== 1025) continue;
    if (dv.getUint16(base + 2, true) !== 0) throw new Error("GeoKey 1025 is not stored inline");
    dv.setUint16(base + 6, v, true);
    if (dv.getUint16(base + 6, true) !== v) throw new Error("the raster-type plant did not apply");
    return h;
  }
  throw new Error("GeoKey 1025 not in the head");
}

function k1b(parse: (h: Uint8Array) => OperaGeo) {
  const head = new Uint8Array(DRY.bin.slice(0, HEAD_BYTES));
  const refused = (h: Uint8Array) => {
    try { parse(h); return false; } catch (e) { if (e instanceof OperaRefused) return true; throw e; }
  };
  return {
    originWindow: windowFor(parse(plantTiepoint(head, 0, 0)), OPUK_FIXTURE_GRID),
    originCorner: parse(plantTiepoint(head, 0, 0)).corner,
    refusedOffSlip: refused(plantTiepoint(head, -501, 500)),
    refusedOffOrigin: refused(plantTiepoint(head, 1, 0)),
    refusedPixelIsPoint: refused(plantRasterType(head, 2)),
  };
}

describe("K1b: the reader's corner rule", () => {
  it("the real heads are the CIRRUS slip, and give the HDF5's window on both frames", () => {
    for (const fx of [WET, DRY]) {
      const geo = parseHead(new Uint8Array(fx.bin.slice(0, HEAD_BYTES)));
      expect([geo.corner, geo.ulx, geo.uly], fx.name).toEqual(["cirrus-slip", 0, 0]);
      expect(windowFor(geo, OPUK_FIXTURE_GRID), fx.name).toEqual(fx.exp.window);
    }
  });
  it("on the origin: used as is; 1 m off the slip or the origin: refused; PixelIsPoint: refused", () => {
    const r = k1b((h) => parseHead(h));
    console.log(`K1b ${JSON.stringify(r)}`);
    expect(r).toEqual({ originWindow: DRY.exp.window, originCorner: "origin",
                        refusedOffSlip: true, refusedOffOrigin: true, refusedPixelIsPoint: true });
  });
  it("SABOTAGE: with the acceptance check removed, the 1 m case is no longer refused", () => {
    expect(k1b((h) => parseHead(h, true)).refusedOffSlip).toBe(false);
  });
});

// ---- K2: resampling keeps a one-pixel line unbroken -----------------------------------------------------------------

async function realGeo(): Promise<OperaGeo> { return parseHead(new Uint8Array(DRY.bin.slice(0, HEAD_BYTES))); }

/** K2's line: undetect everywhere, one 40 dBZ pixel per window row from the north-west corner to the south-east. */
function k2(geo: OperaGeo, centreOnly: boolean) {
  const g = OPUK_FIXTURE_GRID;
  const win = windowFor(geo, g);
  const rows = win[1] - win[0] + 1, cols = win[3] - win[2] + 1;
  const value = new Float32Array(rows * cols).fill(NaN), quality = new Float32Array(rows * cols).fill(0.9);
  for (let r = 0; r < rows; r++) value[r * cols + Math.round((r * (cols - 1)) / (rows - 1))] = 40;
  const m = mapFor(geo, win, g);
  if (centreOnly) prepareCentreOnly(geo, win, g, m);
  const { codes } = resample(value, quality, m, g, { centreOnly });
  const has: boolean[] = [];
  for (let tr = 0; tr < g.nj; tr++) {
    let e = false;
    for (let tc = 0; tc < g.ni && !e; tc++) { const c = codes[tr * g.ni + tc]!; if (c >= 1 && c <= 13) e = true; }
    has.push(e);
  }
  const first = has.indexOf(true), last = has.lastIndexOf(true);
  let gaps = 0;
  for (let tr = first + 1; tr < last; tr++) if (!has[tr]) gaps++;
  return { first, last, gaps, rows, cols };
}

// K2 as frozen stays as the record (ruled 2026-10-29): the diagonal's 0 gap rows, and its sabotage pinned as BLIND --
// a diagonal cannot separate the two rules. The unfrozen "> 1000" row-span control is dropped (the line crosses 865).
describe("K2 as frozen: a one-pixel diagonal line (the record; K2 reads FAIL, its sabotage BLIND)", () => {
  it("0 rows between the line's first and last without an echo cell", async () => {
    const r = k2(await realGeo(), false);
    console.log(`K2 line over ${r.rows} x ${r.cols} source px: grid rows ${r.first}-${r.last}, gaps ${r.gaps}`);
    expect(r.first).toBeGreaterThanOrEqual(0);        // the line reaches the grid at all
    expect(r.gaps).toBe(0);
  }, SLOW);
  it("SABOTAGE AS FROZEN (the centre rule alone) is BLIND on a diagonal: 0 gaps too (pinned)", async () => {
    const r = k2(await realGeo(), true);
    console.log(`K2 sabotage as frozen (centre rule alone): gaps ${r.gaps} -- BLIND`);
    // Pinned: if this ever reads > 0, the record in docs/wx-opuk.md is stale.
    expect(r.gaps).toBe(0);
  }, SLOW);
});

/** K2' (ruled 2026-10-29): one 40 dBZ pixel at the centre of every 7 x 7 block of the window, undetect elsewhere.
 *  An echo pixel is KEPT when some echo cell lies within +-2 grid rows and +-3 grid columns of the cell holding its
 *  centre (about 2.2 x 1.9 km; the next echo is about 7 km away). Counted over pixels whose centre lies in the grid. */
function k2prime(geo: OperaGeo, centreOnly: boolean) {
  const g = OPUK_FIXTURE_GRID;
  const win = windowFor(geo, g);
  const rows = win[1] - win[0] + 1, cols = win[3] - win[2] + 1;
  const value = new Float32Array(rows * cols).fill(NaN), quality = new Float32Array(rows * cols).fill(0.9);
  const echoes: number[] = [];
  for (let r = 3; r < rows; r += 7) for (let c = 3; c < cols; c += 7) { value[r * cols + c] = 40; echoes.push(r * cols + c); }
  const m = mapFor(geo, win, g);
  if (centreOnly) prepareCentreOnly(geo, win, g, m);
  const { codes } = resample(value, quality, m, g, { centreOnly });
  let inGrid = 0, lost = 0;
  for (const p of echoes) {
    const cell = m.cellOf[p]!;
    if (cell < 0) continue;
    inGrid++;
    const tr = Math.floor(cell / g.ni), tc = cell % g.ni;
    let kept = false;
    for (let r = Math.max(0, tr - 2); r <= Math.min(g.nj - 1, tr + 2) && !kept; r++)
      for (let c = Math.max(0, tc - 3); c <= Math.min(g.ni - 1, tc + 3) && !kept; c++) {
        const k = codes[r * g.ni + c]!;
        if (k >= 1 && k <= 13) kept = true;
      }
    if (!kept) lost++;
  }
  return { echoes: echoes.length, inGrid, lost };
}

describe("K2': isolated single-pixel echoes survive the resampling", () => {
  it("the block rule loses 0 echo pixels whose centre lies in the grid", async () => {
    const r = k2prime(await realGeo(), false);
    console.log(`K2' echoes ${r.echoes}, centre in the grid ${r.inGrid}, lost ${r.lost}`);
    expect(r.inGrid).toBeGreaterThan(0);              // CONTROL: the plant reached the grid (the count is printed)
    expect(r.lost).toBe(0);
  }, SLOW);
  it("SABOTAGE: the centre rule alone loses some", async () => {
    const r = k2prime(await realGeo(), true);
    console.log(`K2' sabotage (centre rule alone): lost ${r.lost} of ${r.inGrid}`);
    expect(r.lost).toBeGreaterThan(0);
  }, SLOW);
});

// ---- K3: the codes --------------------------------------------------------------------------------------------------

function k3(code: (v: number) => number): string[] {
  const bad: string[] = [];
  const want: Array<[number, number]> = [[NaN, 0], [NODATA, 14], [14.99, 0], [15.0, 1], [75.0, 13], [78.5, 13]];
  for (const [v, c] of want) if (code(v) !== c) bad.push(`${v} -> ${code(v)}, not ${c}`);
  for (let v = -40; v <= 120; v += 0.01) if (code(v) === 15) { bad.push(`${v.toFixed(2)} -> 15`); break; }
  return bad;
}
const unmasked = (v: number) => operaCode(v, 1);

describe("K3: OPERA values to WXC1 codes", () => {
  it("NaN 0, nodata 14, 14.99 0, 15 1, 75 13, 78.5 13, never 15", () => { expect(k3(unmasked)).toEqual([]); });
  it("SABOTAGE: 15 dBZ mapped to 0", () => {
    const r = k3((v) => (v <= 15 && !Number.isNaN(v) && v !== NODATA ? 0 : unmasked(v)));
    expect(r).toEqual(["15 -> 0, not 1"]);
  });
});

// ---- K4: WXG1 -------------------------------------------------------------------------------------------------------

const pattern = (r: number, c: number) => (r * 7 + c * 13) % 15;   // 0-14, every code

function buildPattern(g: GridGeom) {
  const m = frameMeta("opuk", 1, g);
  const fb = new FrameBuilder(m);
  const row = new Uint8Array(g.ni);
  for (let r = 0; r < g.nj; r++) { for (let c = 0; c < g.ni; c++) row[c] = pattern(r, c); fb.setRow(r, row); }
  return { m, bytes: fb.bytes };
}
/** Cells that differ after a round trip, reading the tiles with `meta` (the sabotage hands a swapped one). A cell the
 *  layout cannot read -- its tile was never produced, so tiledCellAt throws -- counts as differing (K4', pinned).
 *  The walk is tile by tile, with one probe per tile through the same reader: tiledCellAt decides "not fetched" from
 *  the tile (ty, tx) alone, so a tile whose probe throws would throw on every one of its cells, and all of them are
 *  counted without being read. The count is the per-cell walk's exactly (1,001,498 on K4' either way, read
 *  2026-12-17), without its ~491,000 caught throws, which made K4' a 3-6 s test; CI's pool drop ("Network connection
 *  lost") hits whatever test is running, and the long ones most (docs/wx-test-timeouts.md). */
function roundTripDiffs(g: GridGeom, bytes: Uint8Array, meta: FrameMeta) {
  const tiles = new Map<string, Uint8Array>();
  for (let ty = 0; ty < meta.tilesY; ty++) for (let tx = 0; tx < meta.tilesX; tx++) {
    const o = tileOffset(meta, ty, tx);
    tiles.set(`${ty}-${tx}`, bytes.subarray(o, o + tileBytes(meta.tile)));
  }
  const cellAt = tiledCellAt(meta, tiles);
  const t = meta.tile;
  let diffs = 0;
  for (let r0 = 0; r0 < g.nj; r0 += t) for (let c0 = 0; c0 < g.ni; c0 += t) {
    const r1 = Math.min(r0 + t, g.nj), c1 = Math.min(c0 + t, g.ni);
    try { cellAt(r0, c0); } catch { diffs += (r1 - r0) * (c1 - c0); continue; }
    for (let r = r0; r < r1; r++) {
      for (let c = c0; c < c1; c++) {
        let v: number;
        try { v = cellAt(r, c); } catch { diffs++; continue; }
        if (v !== pattern(r, c)) diffs++;
      }
    }
  }
  return diffs;
}

describe("K4: opuk as WXG1", () => {
  it("1,515 x 1,455 cells, 9 tiles, 1,179,712 B; a round trip identical cell for cell", () => {
    const { m, bytes } = buildPattern(OPUK_FIXTURE_GRID);
    const h = readHeader(bytes);
    expect([h.nj, h.ni, h.tilesX * h.tilesY]).toEqual([1515, 1455, 9]);
    expect([bytes.length, objectBytes(m)]).toEqual([1179712, 1179712]);
    expect(roundTripDiffs(OPUK_FIXTURE_GRID, bytes, h)).toBe(0);
  });
  it("SABOTAGE AS FROZEN (tilesY for tilesX) is BLIND on this grid: 3 = 3 (the record, docs/wx-opuk.md; K4' below)", () => {
    const { m, bytes } = buildPattern(OPUK_FIXTURE_GRID);
    const swapped: FrameMeta = { ...m, tilesX: m.tilesY, tilesY: m.tilesX };
    const d = roundTripDiffs(OPUK_FIXTURE_GRID, bytes, swapped);
    console.log(`K4 sabotage as frozen: tilesX ${m.tilesX}, tilesY ${m.tilesY}, cells differing ${d} -- BLIND`);
    // Pinned: if this ever differs, the grid changed and the record in docs/wx-opuk.md is stale.
    expect(d).toBe(0);
  });
});

// K4' (ruled 2026-10-29): the same sabotage on a grid whose tile counts differ, 1,515 x 1,000 (3 x 2 tiles).
describe("K4': the tile-count swap on 3 x 2 tiles", () => {
  const G: GridGeom = { ...OPUK_FIXTURE_GRID, ni: 1000 };
  it("CONTROL: without the swap the round trip is identical", () => {
    const { m, bytes } = buildPattern(G);
    expect([m.tilesX, m.tilesY]).toEqual([2, 3]);
    expect(roundTripDiffs(G, bytes, m)).toBe(0);
  });
  it("SABOTAGE: tilesY for tilesX fails cell for cell", () => {
    const { m, bytes } = buildPattern(G);
    const d = roundTripDiffs(G, bytes, { ...m, tilesX: m.tilesY, tilesY: m.tilesX });
    console.log(`K4' sabotage (tilesY for tilesX on 3 x 2): cells differing ${d} of ${G.ni * G.nj}`);
    expect(d).toBeGreaterThan(0);
    // The file's SLOW, as its other heavy tests (docs/wx-test-timeouts.md): CI read it at 3.1-4.0 s, and 5.4 s on a
    // slow runner, past vitest's 5 s default. The check is unchanged.
  }, SLOW);
});

// ---- K5, K7, K8: the dispatch, the ETag, the age limit, through the endpoint ------------------------------------------

const SMALL = { ni: 600, nj: 400, la1: 40.0, lo1: -100.0, di: 0.01, dj: 0.01 };   // cref's test grid: KMCI inside

async function storeFrame(p: Product, g: GridGeom, epoch: number, coveredShare?: number) {
  const m = frameMeta(p.id, epoch, g);
  const fb = new FrameBuilder(m);
  const row = new Uint8Array(g.ni);
  for (let r = 0; r < g.nj; r++) { for (let c = 0; c < g.ni; c++) row[c] = (r * 7 + c * 3) % 14; fb.setRow(r, row); }
  await env.WX!.put(frameKey(p, epoch), fb.bytes);
  const rec: LatestRecord = { product: p.id, epoch, key: frameKey(p, epoch), ingestedAt: Date.now(), ...g, tile: m.tile,
                              ...(coveredShare === undefined ? {} : { coveredShare }) };
  await env.WX!.put(latestKey(p), JSON.stringify(rec));
}
const q = (id: string, r = 161) => { const a = at(id); return `lat=${a.lat.toFixed(2)}&lon=${a.lon.toFixed(2)}&r=${r}`; };
const wxAt = (product: string, id: string, h: Record<string, string> = {}) =>
  call(apiRequest(`/api/v1/blipscope/wx/${product}?${q(id)}`, h));
const now = () => Math.floor(Date.now() / 1000);
/** One long run of code 14 covering every cell: 0xE0 then the LEB128 length (as test/wx-endpoint.test.ts). */
const allNoCoverage = (b: Uint8Array) => b[32] === 0xe0;

describe("K5: /wx/cref is served from opuk inside the UK land box, and only there", () => {
  const served = (id: string, byWindow = false) => { const a = at(id); const qq = quantise(a.lat, a.lon, 161); return servedProduct(cref, qq.lat, qq.lon, { byWindow }).id; };

  it("LHR opuk; CDG, KMCI, PHNL cref; the land box and CONUS do not overlap", () => {
    expect([served("LHR"), served("CDG"), served("KMCI"), served("PHNL")]).toEqual(["opuk", "cref", "cref", "cref"]);
    for (const id of ["MAN", "EDI", "GLA", "BFS", "ABZ", "CWL", "NQY"]) expect(served(id), id).toBe("opuk");
    const conusE = CONUS.lo1 + (CONUS.ni - 1) * CONUS.di, conusS = CONUS.la1 - (CONUS.nj - 1) * CONUS.dj;
    const overlap = !(OPUK_LAND.lonW > conusE || OPUK_LAND.lonE < CONUS.lo1 || OPUK_LAND.latS > CONUS.la1 || OPUK_LAND.latN < conusS);
    expect(overlap).toBe(false);
    // CONTROL: CDG is inside opuk's grid window -- the case the land box exists for
    const a = at("CDG"), g = OPUK_FIXTURE_GRID;
    expect(a.lat <= g.la1 && a.lat >= g.la1 - (g.nj - 1) * g.dj && a.lon >= g.lo1 && a.lon <= g.lo1 + (g.ni - 1) * g.di).toBe(true);
  });

  it("through the endpoint: LHR's crop names opuk; CDG's is cref's all-14 crop; PHNL's too", async () => {
    const e = now() - 120;
    await storeFrame(cref, SMALL, e);
    await storeFrame(opuk, OPUK_FIXTURE_GRID, e, 0.5);
    const lhr = await wxAt("cref", "LHR");
    expect(lhr.status).toBe(200);
    expect(lhr.headers.get("ETag")).toContain("-opuk-");
    for (const id of ["CDG", "PHNL"]) {
      const res = await wxAt("cref", id);
      const body = new Uint8Array(await res.arrayBuffer());
      expect(res.status, id).toBe(200);
      expect(res.headers.get("ETag"), id).toContain("-cref-");
      expect(allNoCoverage(body), id).toBe(true);
    }
    const kmci = await wxAt("cref", "KMCI");
    expect([kmci.status, kmci.headers.get("ETag")?.includes("-cref-")]).toEqual([200, true]);
  }, SLOW);

  it("SABOTAGE: dispatch by the grid's window -- CDG is served opuk", async () => {
    expect(served("CDG", true)).toBe("opuk");
    const e = now() - 120;
    await storeFrame(cref, SMALL, e);
    await storeFrame(opuk, OPUK_FIXTURE_GRID, e, 0.5);
    const res = await handleWx(new Request(`https://proxy.test/api/v1/blipscope/wx/cref?${q("CDG")}`), env, "cref", { byWindow: true });
    expect(res.headers.get("ETag")).toContain("-opuk-");
  }, SLOW);
});

function k7(etag: (p: Product, e: number, la: string, lo: string, r: number) => string) {
  const a = quantise(at("LHR").lat, at("LHR").lon, 161);
  return etag(cref, 1, a.lat2, a.lon2, a.rKm) !== etag(opuk, 1, a.lat2, a.lon2, a.rKm);
}

describe("K7: the ETag names the served product", () => {
  it("the same query and epoch give different ETags for cref and opuk", () => { expect(k7(cropEtag)).toBe(true); });
  it("a device moved from LHR to KMCI never gets a 304", async () => {
    const e = now() - 120;
    await storeFrame(cref, SMALL, e);
    await storeFrame(opuk, OPUK_FIXTURE_GRID, e, 0.5);
    const first = await wxAt("cref", "LHR");
    const tag = first.headers.get("ETag")!;
    const moved = await wxAt("cref", "KMCI", { "If-None-Match": tag });
    expect([first.status, moved.status]).toEqual([200, 200]);
    const again = await wxAt("cref", "LHR", { "If-None-Match": tag });
    expect(again.status, "CONTROL: the same query does get its 304").toBe(304);
  }, SLOW);
  it("SABOTAGE: an ETag without the product collides", () => {
    expect(k7((_p, e, la, lo, r) => `"wx1-${e}-${la}_${lo}_${r}"`)).toBe(false);
  });
});

/** Which ages a product's limit lets through (K8), with the limit taken from `limitOf`. */
function k8(limitOf: (p: Product) => number) {
  const ok = (p: Product, age: number) => age <= limitOf(p);
  return { opuk900: ok(opuk, 900), cref900: ok(cref, 900), opuk1801: ok(opuk, 1801) };
}

describe("K8: opuk's 1,800 s limit", () => {
  it("opuk at 900 s 200; cref at 900 s 503; opuk at 1,801 s 503 wx_stale", async () => {
    expect(k8((p) => p.maxAgeS)).toEqual({ opuk900: true, cref900: false, opuk1801: false });
    await storeFrame(opuk, OPUK_FIXTURE_GRID, now() - 900, 0.5);
    await storeFrame(cref, SMALL, now() - 900);
    expect((await wxAt("cref", "LHR")).status).toBe(200);
    const c = await wxAt("cref", "KMCI");
    expect(c.status).toBe(503);
    expect(await c.json()).toMatchObject({ error: "wx_stale" });
    await storeFrame(opuk, OPUK_FIXTURE_GRID, now() - 1801, 0.5);
    const o = await wxAt("cref", "LHR");
    expect(o.status).toBe(503);
    expect(await o.json()).toMatchObject({ error: "wx_stale" });
  }, SLOW);
  it("SABOTAGE: the limit read from cref -- opuk at 900 s is refused", () => {
    expect(k8(() => cref.maxAgeS).opuk900).toBe(false);
  });
});

// ---- K6: every view served from opuk lies inside its grid -----------------------------------------------------------

function gridFor(margin: number): GridGeom {
  const la1 = OPUK_LAND.latN + margin, lo1 = OPUK_LAND.lonW - margin;
  return { la1, lo1, di: 0.01, dj: 0.01,
           nj: Math.round((la1 - (OPUK_LAND.latS - margin)) / 0.01) + 1, ni: Math.round((OPUK_LAND.lonE + margin - lo1) / 0.01) + 1 };
}

function k6(g: GridGeom) {
  const north = g.la1 + g.dj / 2, south = g.la1 - (g.nj - 1) * g.dj - g.dj / 2;
  const west = g.lo1 - g.di / 2, east = g.lo1 + (g.ni - 1) * g.di + g.di / 2;
  const E = 1e-9;
  let cases = 0, views = 0, outside = 0, padOut = 0, notOpuk = 0;
  for (let i = 0; ; i++) {
    const lat = OPUK_LAND.latS + i * 0.05;
    if (lat > OPUK_LAND.latN + 1e-9) break;
    for (let j = 0; ; j++) {
      const lon = OPUK_LAND.lonW + j * 0.05;
      if (lon > OPUK_LAND.lonE + 1e-9) break;
      for (const r of [1, 25, 80, 160, 222, 300, 500]) {
        const qq = quantise(lat, lon, r);
        cases++;
        if (servedProduct(cref, qq.lat, qq.lon).id !== "opuk") { notOpuk++; continue; }
        const b = cropCellBox(g, qq);
        if (b.r0 < 0 || b.c0 < 0 || b.r0 + b.rows > g.nj || b.c0 + b.cols > g.ni) padOut++;
        for (const dLat of [-0.005, 0.005]) for (const dLon of [-0.005, 0.005]) for (const dR of [-0.5, 0.5]) {
          const pl = qq.lat + dLat, pn = qq.lon + dLon;
          const { radLat, radLon } = viewDegrees(pl, Math.max(0.5, qq.rKm + dR), VIEW);
          views++;
          if (pl + radLat > north + E || pl - radLat < south - E || pn - radLon < west - E || pn + radLon > east + E) outside++;
        }
      }
    }
  }
  return { cases, views, outside, padOut, notOpuk };
}

describe("K6: every view served from opuk lies inside its grid", () => {
  it("CONTROL: the fixture grid (opuk's until the code stage) is the land box plus 2.02 deg at 0.01 deg", () => {
    const g = gridFor(OPUK_MARGIN);
    expect([g.ni, g.nj]).toEqual([OPUK_FIXTURE_GRID.ni, OPUK_FIXTURE_GRID.nj]);
    expect(Math.abs(g.la1 - OPUK_FIXTURE_GRID.la1) < 1e-9 && Math.abs(g.lo1 - OPUK_FIXTURE_GRID.lo1) < 1e-9).toBe(true);
  });
  it("0 views outside the grid; crops whose padding reaches outside printed", () => {
    const r = k6(OPUK_GRID);
    console.log(`K6 cases ${r.cases}, views ${r.views}, outside ${r.outside}, crops padded past the grid ${r.padOut}, ` +
                `not served opuk ${r.notOpuk}`);
    expect(r.notOpuk).toBe(0);
    expect(r.views).toBe(r.cases * 8);
    expect(r.outside).toBe(0);
  });
  it("SABOTAGE: a margin of 1.0 deg leaves views outside", () => {
    const r = k6(gridFor(1.0));
    console.log(`K6 sabotage (margin 1.0): outside ${r.outside} of ${r.views}`);
    expect(r.outside).toBeGreaterThan(0);
  });
});

// ---- K9, K10, K14: the ingest on a real frame ------------------------------------------------------------------------

describe("K9: the covered share", () => {
  it("the stored frame's record carries the window's share; /healthz prints it", async () => {
    const t = (epochOf(DRY) + 300) * 1000;
    const r = await ingestOnce(env.WX!, opukFx, t, operaFetch(DRY));
    expect(r.status).toBe("stored");
    const rec = await readLatest(env.WX!, opuk);
    console.log(`K9 ${DRY.name}: covered share ${r.coveredShare?.toFixed(4)}, record ${rec?.coveredShare?.toFixed(4)}`);
    expect(r.coveredShare).toBeGreaterThan(0);
    expect(r.coveredShare).toBeLessThanOrEqual(1);
    expect(rec?.coveredShare).toBe(r.coveredShare);
    const h = await call(new Request("https://proxy.test/healthz"));
    const wx = ((await h.json()) as { wx: Record<string, { coveredShare?: number | null }> }).wx;
    expect(wx.opuk!.coveredShare).toBe(r.coveredShare);
    expect("coveredShare" in wx.cref!).toBe(false);     // cref's entry is unchanged
  }, SLOW);

  const allNodata = async (o: { coveredFixed?: number } = {}) => {
    const geo = await realGeo();
    const win = windowFor(geo, OPUK_FIXTURE_GRID);
    const n = (win[1] - win[0] + 1) * (win[3] - win[2] + 1);
    return resample(new Float32Array(n).fill(NODATA), new Float32Array(n), mapFor(geo, win, OPUK_FIXTURE_GRID), OPUK_FIXTURE_GRID, o).covered;
  };
  it("an all-nodata frame reads 0", async () => { expect(await allNodata()).toBe(0); }, SLOW);
  it("SABOTAGE: the share fixed at 1 -- the all-nodata frame reads 1", async () => {
    expect(await allNodata({ coveredFixed: 1 })).toBe(1);
  }, SLOW);
});

// K10 as re-registered by stage 1a (docs/wx-opera-europe.md section 11, PK1): opuk still prunes only on the check that
// stores a frame, and that prune is now BY KEY -- one delete, no list.
describe("K10 re-registered (PK1): opuk prunes only on a storing check, by key", () => {
  const run = async (x: IngestX) => {
    const t = (epochOf(DRY) + 300) * 1000;
    const a = countingOps();
    const stored = await ingestOnce(a.WX, opukFx, t, operaFetch(DRY), undefined, x);
    const b = countingOps();
    const again = await ingestOnce(b.WX, opukFx, t + 30_000, operaFetch(DRY), undefined, x);
    return { stored: stored.status, storeLists: a.lists(), storeDeletes: a.deletes(), pruneKeys: stored.pruneKeys,
             pruned: stored.pruned, again: again.status, againLists: b.lists(), againDeletes: b.deletes() };
  };
  it("storing: 0 lists, 1 delete; storing nothing: 0 lists, 0 deletes", async () => {
    const r = await run({});
    console.log(`PK1: ${r.stored} with ${r.storeLists} list(s), ${r.storeDeletes} delete(s), pruneKeys ${r.pruneKeys}; ` +
                `then ${r.again} with ${r.againLists} list(s), ${r.againDeletes} delete(s)`);
    expect([r.stored, r.again]).toEqual(["stored", "already-stored"]);
    expect([r.storeLists, r.storeDeletes, r.againLists, r.againDeletes]).toEqual([0, 1, 0, 0]);
    expect(r.pruneKeys).toBe(900);
    expect(r.pruned).toBeUndefined();
  }, SLOW);
  it("SABOTAGE PK1s-a: prune by listing -- the storing check lists", async () => {
    expect((await run({ pruneBy: "list" })).storeLists).toBeGreaterThan(0);
  }, SLOW);
  it("SABOTAGE PK1s-b: prune on every check (K10's own) -- the second check deletes", async () => {
    expect((await run({ pruneAlways: true })).againDeletes).toBe(1);
  }, SLOW);
});

// PK2, PK3, PK5: what a prune by key leaves, against a seeded bucket. T0 is the cut, a whole 5-minute mark; frames sit
// every 300 s from 18 h before `now` to `now`, plus one at a whole minute OFF the 5-minute grid inside the window, and
// `latest` names a frame inside the window (it never does in production, where a storing check moves it first).
describe("PK2, PK3, PK5: a prune by key, on a seeded bucket", () => {
  const T0 = 1_793_970_000;                                  // the cut: 300 * 5,979,900
  const NOW = (T0 + RETAIN_S) * 1000;
  const OFF_GRID = T0 - 420, LATEST = T0 - 1200;
  const seeded = [...Array.from({ length: 217 }, (_, k) => T0 - 61_200 + 300 * k), OFF_GRID].sort((a, b) => a - b);
  const keys = (es: number[]) => es.map((e) => frameKey(opuk, e)).sort();
  const seed = async (latestAt: number) => {
    const have = await env.WX!.list({ prefix: framesPrefix(opuk) });
    if (have.objects.length) await env.WX!.delete(have.objects.map((o) => o.key));
    for (const e of seeded) await env.WX!.put(frameKey(opuk, e), "x");
    await env.WX!.put(latestKey(opuk), JSON.stringify({ product: opuk.id, epoch: latestAt, key: frameKey(opuk, latestAt) }));
  };
  const left = async () => (await env.WX!.list({ prefix: framesPrefix(opuk) })).objects.map((o) => o.key).sort();
  // the rule, written out: at or after the cut; latest's; older than the window (left to expire-1d)
  const expected = keys(seeded.filter((e) => e >= T0 || e === LATEST || e < T0 - PRUNE_BACK_S));

  it("PK2: left = at/after the cut + latest's + older than the window, as whole lists; PK5: 899 sent", async () => {
    await seed(LATEST);
    const sent = await pruneByKey(env.WX!, opuk, NOW);
    const got = await left();
    console.log(`PK2: seeded ${seeded.length}, left ${got.length} (expected ${expected.length}); PK5: sent ${sent}`);
    expect(got).toEqual(expected);
    expect(got.length).toBe(38);                             // 13 at/after the cut + latest's + 24 strays
    expect(sent).toBe(899);
  });
  it("PK5: with latest outside the window, 900 keys are sent", async () => {
    await seed(T0 + RETAIN_S);
    expect(await pruneByKey(env.WX!, opuk, NOW)).toBe(900);
  });
  it("SABOTAGE PK2s-a: the bound inclusive at the cut -- the frame AT the cut goes", async () => {
    await seed(LATEST);
    await pruneByKey(env.WX!, opuk, NOW, { inclusiveCut: true });
    const got = await left();
    expect(got).not.toEqual(expected);
    expect(got).not.toContain(frameKey(opuk, T0));
  });
  it("SABOTAGE PK2s-b: latest's key not excluded -- latest's frame goes", async () => {
    await seed(LATEST);
    await pruneByKey(env.WX!, opuk, NOW, { ignoreLatest: true });
    const got = await left();
    expect(got).not.toEqual(expected);
    expect(got).not.toContain(frameKey(opuk, LATEST));
  });
  it("SABOTAGE PK2s-c: a 300 s step -- the off-grid frame stays", async () => {
    await seed(LATEST);
    await pruneByKey(env.WX!, opuk, NOW, { stepS: 300 });
    const got = await left();
    expect(got).not.toEqual(expected);
    expect(got).toContain(frameKey(opuk, OFF_GRID));
  });
  it("PK3: against today's prune (pruneOld) -- the same, except the strays only pruneOld reaches", async () => {
    await seed(LATEST);
    await pruneOld(env.WX!, opuk, NOW);
    const byList = await left();
    await seed(LATEST);
    await pruneByKey(env.WX!, opuk, NOW);
    const byKey = await left();
    const strays = keys(seeded.filter((e) => e < T0 - PRUNE_BACK_S));
    console.log(`PK3: by list ${byList.length}, by key ${byKey.length}, strays ${strays.length}`);
    expect(byKey.filter((k) => !strays.includes(k))).toEqual(byList);
    expect(byKey.filter((k) => strays.includes(k))).toEqual(strays);
  });
});

// ---- Stage 1c (docs/wx-opera-map-r2.md): the resample map from R2, MP1-MP4 ------------------------------------------

describe("Stage 1c: the resample map from R2", () => {
  const T = (epochOf(DRY) + 300) * 1000;
  const mapsPrefix = `wx/${opuk.id}/map/`;
  const wipe = async (prefix: string) => {
    const l = await env.WX!.list({ prefix });
    if (l.objects.length) await env.WX!.delete(l.objects.map((o) => o.key));
  };
  // one storing check of the DRY frame, from no frames and no latest, so every call builds
  const store = async (x: IngestX = {}) => {
    await wipe(framesPrefix(opuk));
    await env.WX!.delete(latestKey(opuk));
    const r = await ingestOnce(env.WX!, opukFx, T, operaFetch(DRY), undefined, x);
    const o = await env.WX!.get(frameKey(opuk, r.epoch!));
    return { r, bytes: new Uint8Array(await o!.arrayBuffer()) };
  };
  const maps = async () => (await env.WX!.list({ prefix: mapsPrefix })).objects;
  const same = (a: Uint8Array, b: Uint8Array) => a.length === b.length && a.every((v, i) => v === b[i]);
  // replace the one stored map's bytes, keeping its metadata (the key), so only what the bytes say can refuse it
  const restore = async (bytes: Uint8Array) => {
    const [obj] = await maps();
    const cur = await env.WX!.get(obj!.key);
    await env.WX!.put(obj!.key, bytes, { customMetadata: cur!.customMetadata });
  };

  it("MP1: built, then r2, then cache; MP2: the three frames identical; MP4: the object's size", async () => {
    clearMapCache(); await wipe(mapsPrefix);
    const a = await store();
    const objs = await maps();
    clearMapCache();
    const b = await store();
    const c = await store();
    const w = await readWindow(fixtureRanges(DRY), OPUK_FIXTURE_GRID);
    const px = (w.window[1] - w.window[0] + 1) * (w.window[3] - w.window[2] + 1), cells = OPUK_FIXTURE_GRID.ni * OPUK_FIXTURE_GRID.nj;
    console.log(`MP1: ${a.r.map}, ${b.r.map}, ${c.r.map}; MP4: ${objs.length} object(s), ${objs[0]?.size} B = ` +
                `16 + 4 x (${px} window px + ${cells} cells) = ${16 + 4 * (px + cells)}; ` +
                `MP2: identical ${same(a.bytes, b.bytes) && same(b.bytes, c.bytes)}`);
    expect([a.r.status, a.r.map, b.r.map, c.r.map]).toEqual(["stored", "built", "r2", "cache"]);
    expect(objs.length).toBe(1);
    expect(objs[0]!.size).toBe(16 + 4 * (px + cells));
    expect(same(a.bytes, b.bytes) && same(b.bytes, c.bytes)).toBe(true);
    expect(a.r.mapRefused).toBeUndefined();
  }, SLOW);

  it("SABOTAGE MP1s: the R2 level off -- the second cold build reads built, and nothing is stored", async () => {
    clearMapCache(); await wipe(mapsPrefix);
    await store({ mapR2: "off" });
    clearMapCache();
    const b = await store({ mapR2: "off" });
    expect(b.r.map).toBe("built");
    expect((await maps()).length).toBe(0);
  }, SLOW);

  it("SABOTAGE MP2s: one Int32 of the stored cellOf altered -- the frame through r2 differs", async () => {
    clearMapCache(); await wipe(mapsPrefix);
    const a = await store();
    const w = await readWindow(fixtureRanges(DRY), OPUK_FIXTURE_GRID);
    const m = cachedMap(mapKey(w.geo, w.window, OPUK_FIXTURE_GRID))!;
    const codes = resample(w.value, w.quality, m, OPUK_FIXTURE_GRID).codes;
    // a no-coverage pixel moved into a covered, echo-free cell that has pixel centres: that cell must turn 14
    const i = m.cellOf.findIndex((cell, k) => cell >= 0 && w.value[k] === NODATA);
    const cB = codes.findIndex((code, k) => code === 0 && m.fill[k] === -2);
    const bytes = encodeMap(m);
    new DataView(bytes.buffer).setInt32(16 + 4 * i, cB, true);
    await restore(bytes);
    clearMapCache();
    const b = await store();
    console.log(`MP2s: pixel ${i} -> cell ${cB}; through ${b.r.map}, identical ${same(a.bytes, b.bytes)}`);
    expect(i).toBeGreaterThanOrEqual(0);
    expect(cB).toBeGreaterThanOrEqual(0);
    expect(b.r.map).toBe("r2");
    expect(same(a.bytes, b.bytes)).toBe(false);
  }, SLOW);

  // a map built for a window one column narrower: right key and metadata, wrong counts and length
  const narrower = async () => {
    const w = await readWindow(fixtureRanges(DRY), OPUK_FIXTURE_GRID);
    const [r0, r1, c0, c1] = w.window;
    return encodeMap(buildMap(w.geo, [r0, r1, c0, c1 - 1], OPUK_FIXTURE_GRID));
  };
  it("MP3: an object written for another window is refused and rebuilt; the frame is the right one", async () => {
    clearMapCache(); await wipe(mapsPrefix);
    const a = await store();
    await restore(await narrower());
    clearMapCache();
    const b = await store();
    clearMapCache();
    const c = await store();
    console.log(`MP3: ${b.r.map} (refused ${b.r.mapRefused}), identical ${same(a.bytes, b.bytes)}; then ${c.r.map}`);
    expect([b.r.map, b.r.mapRefused]).toEqual(["built", true]);
    expect(same(a.bytes, b.bytes)).toBe(true);
    expect(c.r.map).toBe("r2");                              // the refused object was replaced
  }, SLOW);

  it("SABOTAGE MP3s: validation skipped -- the wrong map is used, and the frame differs or the build throws", async () => {
    clearMapCache(); await wipe(mapsPrefix);
    const a = await store();
    await restore(await narrower());
    clearMapCache();
    let red: string;
    try {
      const b = await store({ mapNoCheck: true });
      red = same(a.bytes, b.bytes) ? "" : `frame differs (through ${b.r.map})`;
    } catch (err) {
      red = `threw: ${String(err).slice(0, 80)}`;
    }
    console.log(`MP3s: ${red || "NOT RED"}`);
    expect(red).not.toBe("");
  }, SLOW);
});

// ---- docs/wx-opera-map-put.md: a failed map put keeps the frame, MF1-MF3 --------------------------------------------

describe("A failed map put keeps the frame", () => {
  const T = (epochOf(DRY) + 300) * 1000;
  const mapsPrefix = `wx/${opuk.id}/map/`;
  const wipe = async (prefix: string) => {
    const l = await env.WX!.list({ prefix });
    if (l.objects.length) await env.WX!.delete(l.objects.map((o) => o.key));
  };
  // a bucket that differs from env.WX only for the map keys
  const bent = (op: "put" | "get", f: () => Promise<unknown>) => new Proxy(env.WX!, {
    get(t, prop) {
      const v = Reflect.get(t, prop);
      if (prop === op) {
        return (k: string, ...a: unknown[]) => k.startsWith(mapsPrefix) ? f() : (v as (...x: unknown[]) => unknown).apply(t, [k, ...a]);
      }
      return typeof v === "function" ? v.bind(t) : v;
    },
  }) as R2Bucket;
  const throwingPut = () => bent("put", () => Promise.reject(new Error("R2 put refused (MF1's plant)")));
  const missingGet = () => bent("get", () => Promise.resolve(null));
  const store = async (bucket: R2Bucket, x: IngestX = {}) => {
    await wipe(framesPrefix(opuk));
    await env.WX!.delete(latestKey(opuk));
    const r = await ingestOnce(bucket, opukFx, T, operaFetch(DRY), undefined, x);
    const o = r.epoch === undefined ? null : await env.WX!.get(frameKey(opuk, r.epoch));
    return { r, bytes: o ? new Uint8Array(await o.arrayBuffer()) : null };
  };
  const maps = async () => (await env.WX!.list({ prefix: mapsPrefix })).objects;
  const same = (a: Uint8Array | null, b: Uint8Array | null) => !!a && !!b && a.length === b.length && a.every((v, i) => v === b[i]);

  it("MF1: the map put throws -- stored, the same frame, mapPutErrors 1, no map object; MF2: the control", async () => {
    clearMapCache(); await wipe(mapsPrefix);
    const ok = await store(env.WX!);                         // MF2: the put works
    const okMaps = (await maps()).length;
    clearMapCache(); await wipe(mapsPrefix);
    const bad = await store(throwingPut());
    console.log(`MF2: ${ok.r.status} ${ok.r.map}, mapPutErrors ${ok.r.mapPutErrors}, maps ${okMaps}; ` +
                `MF1: ${bad.r.status} ${bad.r.map}, mapPutErrors ${bad.r.mapPutErrors}, err "${bad.r.mapPutErr}", ` +
                `same frame ${same(ok.bytes, bad.bytes)}, maps ${(await maps()).length}`);
    expect([ok.r.status, ok.r.map, ok.r.mapPutErrors, okMaps]).toEqual(["stored", "built", undefined, 1]);
    expect([bad.r.status, bad.r.map, bad.r.mapPutErrors]).toEqual(["stored", "built", 1]);
    expect((bad.r.mapPutErr ?? "").length).toBeGreaterThan(0);
    expect((bad.r.mapPutErr ?? "").length).toBeLessThanOrEqual(80);
    expect(same(ok.bytes, bad.bytes)).toBe(true);
    expect((await maps()).length).toBe(0);
  }, SLOW);

  it("SABOTAGE MF1s: the catch removed -- the check throws, and no frame is stored", async () => {
    clearMapCache(); await wipe(mapsPrefix);
    let threw = "";
    try { await store(throwingPut(), { mapPutNoCatch: true }); } catch (err) { threw = String(err).slice(0, 60); }
    const frames = (await env.WX!.list({ prefix: framesPrefix(opuk) })).objects.length;
    console.log(`MF1s: threw "${threw}", frames ${frames}`);
    expect(threw).not.toBe("");
    expect(frames).toBe(0);
  }, SLOW);

  it("MF3: a lost create-only race -- the put returns null, built, no mapPutErrors, the object left as it was", async () => {
    clearMapCache(); await wipe(mapsPrefix);
    await store(env.WX!);                                     // an object now sits under the key
    const [before] = await maps();
    clearMapCache();
    const r = await store(missingGet());                     // the GET misses, the put finds the object
    const [after] = await maps();
    console.log(`MF3: ${r.r.status} ${r.r.map}, mapPutErrors ${r.r.mapPutErrors}; object etag kept ${before?.etag === after?.etag}`);
    expect([r.r.status, r.r.map, r.r.mapPutErrors]).toEqual(["stored", "built", undefined]);
    expect(after?.etag).toBe(before?.etag);
  }, SLOW);
});

/** The request kinds that went out without K14's User-Agent. */
function k14(seen: Seen[]) {
  const kinds = new Map<string, number>();
  const missing = new Set<string>();
  for (const s of seen) {
    if (!s.url.startsWith(OPERA_BUCKET)) continue;
    const kind = s.url.includes("list-type=2") ? "list" : s.headers.Range === `bytes=0-${HEAD_BYTES - 1}` ? "head" : "tiles";
    kinds.set(kind, (kinds.get(kind) ?? 0) + 1);
    if (s.headers["User-Agent"] !== OPERA_UA) missing.add(kind);
  }
  return { kinds: Object.fromEntries(kinds), missing: [...missing].sort() };
}

describe("K14: every CloudFerro request names us", () => {
  const run = async (x: IngestX) => {
    const seen: Seen[] = [];
    const r = await ingestOnce(env.WX!, opukFx, (epochOf(DRY) + 300) * 1000, operaFetch(DRY, seen), undefined, x);
    expect(r.status).toBe("stored");
    return k14(seen);
  };
  it("the listing, the header and every tile range carry the User-Agent", async () => {
    const r = await run({});
    console.log(`K14 requests ${JSON.stringify(r.kinds)}, missing the UA: ${JSON.stringify(r.missing)}`);
    expect(r.kinds).toEqual({ list: 1, head: 1, tiles: DRY.ranges.ranges.length - 1 });
    expect(r.missing).toEqual([]);
  }, SLOW);
  for (const kind of ["list", "head", "tiles"] as const) {
    it(`SABOTAGE: the header dropped from the ${kind} request`, async () => {
      expect((await run({ uaOff: kind })).missing).toEqual([kind]);
    }, SLOW);
  }
});

// ---- K15: the clutter mask, one switch ------------------------------------------------------------------------------

function k15(mask: MaskOpts) {
  const off: MaskOpts = { ...mask, on: false };
  return [operaCode(40, 0.4, mask), operaCode(40, 0.5, mask), operaCode(40, 0.9, mask), operaCode(40, 0.4, off)];
}

// M1 (docs/wx-opuk.md, the mask off): K15 restated for a default of off. The switch's own behaviour, switched on, is
// K15's frozen rows, unchanged.
const MASK_ON: MaskOpts = { on: true, threshold: 0.5 };

describe("K15 / M1: the mask switch, default off", () => {
  it("the default is off at 0.5: (40, 0.4) 6, (40, 0.5) 6, (40, 0.9) 6", () => {
    expect(OPUK_QI_MASK).toEqual({ on: false, threshold: 0.5 });
    expect([operaCode(40, 0.4), operaCode(40, 0.5), operaCode(40, 0.9)]).toEqual([6, 6, 6]);
  });
  it("switched on: (40, 0.4) 0, (40, 0.5) 6, (40, 0.9) 6; off: (40, 0.4) 6 -- K15's frozen rows", () => {
    expect(k15(MASK_ON)).toEqual([0, 6, 6, 6]);
  });
  it("SABOTAGE: <= for < -- (40, 0.5) masks", () => {
    expect(k15({ ...MASK_ON, cmp: "le" })).toEqual([0, 0, 6, 6]);
  });
});

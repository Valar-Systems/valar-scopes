// S01-S18 of the Santa registration (_handoffs/map-server/santa/santa-registration-20261207.md, 3760f9c914ae,
// section 7): the pure function. Each test is named by its id. Expected values are computed HERE from the
// registration's section 2, never read back from the module, and the identity tests read the other side's source
// (virtual:santa-sources) rather than a restated copy.
import { describe, expect, it } from "vitest";
import src from "virtual:santa-sources";
import { isNonIcaoAddress } from "../src/icaoalloc";
import { militaryOperator } from "../src/military";
import {
  SANTA,
  STOPS,
  chooseStop,
  hexFor,
  inSantaBlock,
  parseSantaHex,
  passCentre,
  passPlan,
  sleigh,
  type Plan,
  type SleighRow,
} from "../src/santa/santa";

// ---- the registration's numbers, typed from its sections 1-2 (not from the module) ----------------------------------
const BLOCK_LO = 0xb12000;
const BLOCK_HI = 0xb123ff;
const ENV_LO = 1798027200; // 2026-12-23T12:00Z
const ENV_HI = 1798286400; // 2026-12-26T12:00Z
const WIN_LO = 1798070400; // 2026-12-24T00:00 local mean time
const WIN_HI = 1798243200; // 2026-12-26T00:00 local mean time
const Y2027 = 1829606400; // 2027-12-24T00:00Z
const KT = 1.852 / 3600; // km/s per knot
const R_EARTH = 6371.0088;
const KM_PER_DEG = 111.195; // the server's flat projection
const DEV_KM_PER_DEG = 111.0; // the device's IsOverhead (checked against its source in S13)

// ---- the other side's tables ------------------------------------------------------------------------------------------
function arrayBody(text: string, opener: string): string {
  const at = text.indexOf(opener);
  if (at < 0) throw new Error(`no ${opener}`);
  const rest = text.slice(at);
  const end = rest.indexOf("};");
  if (end < 0) throw new Error(`no end of ${opener}`); // never slice(0, -1): that is most of the file, not the table
  return rest.slice(0, end);
}
function stripComments(t: string): string {
  return t.replace(/\/\/[^\n]*/g, "").replace(/\/\*[\s\S]*?\*\//g, "");
}
const HEADER_STOPS = [...stripComments(arrayBody(src.airportsH, "AIRPORTS[] = {")).matchAll(
  /\{\s*(-?\d+(?:\.\d+)?)f,\s*(-?\d+(?:\.\d+)?)f,\s*"([A-Z0-9]{3})"\s*\}/g,
)].map((m) => ({ code: m[3] as string, lat: Number(m[1]), lon: Number(m[2]) }));
function ranges(body: string): Array<[number, number]> {
  return [...stripComments(body).matchAll(/\{\s*0x([0-9A-Fa-f]{6}),\s*0x([0-9A-Fa-f]{6})/g)].map((m) => [
    parseInt(m[1] as string, 16),
    parseInt(m[2] as string, 16),
  ]);
}
const FW_MIL = ranges(arrayBody(src.specialCpp, "MIL_RANGES[] = {"));
const FW_NON_ICAO = ranges(arrayBody(src.specialCpp, "NON_ICAO_RANGES[] = {"));
const FW_COUNTRY = ranges(arrayBody(src.countryCpp, "BLOCKS[] = {"));
const overlaps = (lo: number, hi: number, rs: Array<[number, number]>) => rs.some(([a, b]) => a <= hi && b >= lo);

// ---- the registration's section 2, by hand -----------------------------------------------------------------------------
const clamp = (x: number, a: number, b: number) => Math.min(Math.max(x, a), b);
function handPlan(rReq: number): { rKm: number; v: number; T: number; P: number } {
  const rKm = clamp(rReq, 10, 160);
  const v = clamp((2 * rKm) / 300, 120 * KT, 450 * KT);
  const T = (2 * rKm) / v;
  return { rKm, v, T, P: T <= 900 ? 1200 : 1800 };
}
function gc(aLat: number, aLon: number, bLat: number, bLon: number): number {
  const r = Math.PI / 180;
  const dp = (bLat - aLat) * r;
  const dl = (bLon - aLon) * r;
  const h = Math.sin(dp / 2) ** 2 + Math.cos(aLat * r) * Math.cos(bLat * r) * Math.sin(dl / 2) ** 2;
  return 2 * R_EARTH * Math.asin(Math.sqrt(Math.min(1, h)));
}
function handStop(lat: number, lon: number): number {
  let best = -1;
  let bestD = Infinity;
  for (const pass of [true, false]) {
    HEADER_STOPS.forEach((s, i) => {
      if (pass && !(s.lat < lat)) return;
      const d = gc(lat, lon, s.lat, s.lon);
      if (d < bestD) {
        bestD = d;
        best = i;
      }
    });
    if (best >= 0) return best;
  }
  return best;
}
const wrap = (dl: number) => ((((dl + 180) % 360) + 360) % 360) - 180;
function flatKm(row: { lat: number; lon: number }, lat: number, lon: number, kmPerDeg: number): number {
  const dy = (row.lat - lat) * kmPerDeg;
  const dx = wrap(row.lon - lon) * kmPerDeg * Math.cos((lat * Math.PI) / 180);
  return Math.hypot(dx, dy);
}
const localOpen = (tEff: number, lon: number) => {
  const tl = tEff + Math.round(lon * 240);
  return tl >= WIN_LO && tl < WIN_HI && tEff >= ENV_LO && tEff < ENV_HI;
};

// ---- quiet nights, typed from correction 17 (not from the module) --------------------------------------------------------
const QLO = 75600; // 21:00 by the sun at the board's longitude
const QHI = 28800; // 08:00
const NIGHT_X = 0.9; // a quiet pass passes 0.9 r to the side
const NIGHT_DEV = 0.8984; // 0.9 x 111.0 / 111.195, rounded down: the same distance on the device's formula
function handQuietAt(t: number, lon: number): boolean {
  const s = (((t + Math.round(lon * 240)) % 86400) + 86400) % 86400; // WIN_LO is a whole day, so this is the time of day
  return s >= QLO || s < QHI;
}
/** A pass is quiet as a whole when either end of its time on the radar (centre +- T/2, T by hand) is in the quiet hours. */
function handQuiet(plan: Plan, k: number, r: number, lon: number): boolean {
  const c = passCentre(plan, k);
  const T = handPlan(r).T;
  return handQuietAt(c - T / 2, lon) || handQuietAt(c + T / 2, lon);
}

// ---- the grid (section 7) --------------------------------------------------------------------------------------------
const LATS = [...Array.from({ length: 15 }, (_, i) => -60 + 10 * i), -46.4, 89.4];
const LONS = [...Array.from({ length: 12 }, (_, i) => -180 + 30 * i), 179.99, -179.99];
const RS = [5, 10, 25, 40, 80, 104, 105, 160, 250];
interface Combo {
  lat: number;
  lon: number;
  r: number;
}
const COMBOS: Combo[] = LATS.flatMap((lat) => LONS.flatMap((lon) => RS.map((r) => ({ lat, lon, r }))));
// Every pass index whose centre lies in the board's window (section 2.3: c_k = WIN_LO + phase + k * P).
function centresInWindow(plan: Plan, lon: number): number[] {
  const ks: number[] = [];
  const kLo = Math.floor((ENV_LO - WIN_LO - plan.phaseS) / plan.periodS) - 1;
  const kHi = Math.ceil((ENV_HI - WIN_LO - plan.phaseS) / plan.periodS) + 1;
  for (let k = kLo; k <= kHi; k++) if (localOpen(passCentre(plan, k), lon)) ks.push(k);
  return ks;
}
// The window's first 8 passes are all at night (00:00-02:40 by the sun), so the sampled tests take the first 8 DAY
// passes too (correction 17): both placements are sampled, and the day keeps the coverage it had before.
function firstPasses(plan: Plan, lon: number, r: number): number[] {
  const ks = centresInWindow(plan, lon);
  return [...ks.slice(0, 8), ...ks.filter((k) => !handQuiet(plan, k, r, lon)).slice(0, 8)];
}
const SLOW = 180_000;
// The sweeps run for seconds inside workerd. A long synchronous stretch starves its event loop, and the runner's own
// storage call after the test then dies with "Network connection lost" (build run 1: S11-S13 at 8.8-15.2 s, the
// assertions never reached; registration correction 4). Every grid loop awaits breathe(): a macrotask every 25
// boards. The cases checked are unchanged.
let breaths = 0;
async function breathe(): Promise<void> {
  if (++breaths % 25 !== 0) return;
  await new Promise((r) => setTimeout(r, 0));
}

// ---- S13's reader: the device's distance formula, wherever AircraftManager.cpp keeps it ----------------------------------
// It is in IsOverhead today. #427 moves it, unchanged, into CentreDistanceKm, which IsOverhead then calls. So: when
// IsOverhead CALLS that function, read it there; otherwise read IsOverhead. Comments are stripped first, because #884's
// IsOverhead names CentreDistanceKm in a comment while the formula is still in place.
const MOVED = "CentreDistanceKm(tracked)";
function fnBody(cpp: string, signature: string): string {
  const at = cpp.indexOf(signature);
  if (at < 0) throw new Error(`no ${signature}`);
  const rest = cpp.slice(at);
  const end = rest.indexOf("\n}\n");
  if (end < 0) throw new Error(`no end of ${signature}`); // a -1 here once read as most of the file (7 factors, not 2)
  return stripComments(rest.slice(0, end));
}
function overheadFormula(cpp: string): { factors: number; cosOfLat: boolean } {
  const own = fnBody(cpp, "bool AircraftManager::IsOverhead(");
  const body = own.includes(MOVED) ? fnBody(cpp, "float AircraftManager::CentreDistanceKm(") : own;
  return { factors: body.match(/\* 111\.0f/g)?.length ?? 0, cosOfLat: body.includes("cosf(radians((float)lat))") };
}
const SAME_FORMULA = { factors: 2, cosOfLat: true };
/** #884 at a67a43beee51, verbatim. */
const FORM_884 = `bool AircraftManager::IsOverhead(const TrackedAircraft& tracked) const
{
    if (tracked.state.onGround)
        return false;
    // The ghosts rule: no overhead claim from a picture too old to be true. Every claim -- the LOOK UP ring, the tone,
    // ntfy, MQTT's flag and its event -- comes through here, so the rule lives here once. (The auto card picks its own
    // way, CentreDistanceKm + autocard::Pick, so it carries the same check itself.)
    if (!PictureFreshForAlert(tracked))
        return false;
    auto [aLat, aLon] = tracked.GetDisplayPosition();
    const float dLatKm = (aLat - (float)lat) * 111.0f;
    const float dLonKm = (aLon - (float)lon) * 111.0f * cosf(radians((float)lat));
    return sqrtf(dLatKm * dLatKm + dLonKm * dLonKm) <= (float)overheadKm;
}
`;
/** #427 at 6fe91feb0bb0, verbatim. */
const FORM_427 = `float AircraftManager::CentreDistanceKm(const TrackedAircraft& tracked) const
{
    auto [aLat, aLon] = tracked.GetDisplayPosition();
    const float dLatKm = (aLat - (float)lat) * 111.0f;
    const float dLonKm = (aLon - (float)lon) * 111.0f * cosf(radians((float)lat));
    return sqrtf(dLatKm * dLatKm + dLonKm * dLonKm);
}
bool AircraftManager::IsOverhead(const TrackedAircraft& tracked) const
{
    if (tracked.state.onGround)
        return false;
    // The ghosts rule: no overhead claim from a picture too old to be true. Every claim -- the LOOK UP ring, the tone,
    // ntfy, MQTT's flag and its event -- comes through here, so the rule lives here once. (The auto card picks its own
    // way, CentreDistanceKm + autocard::Pick, so it carries the same check itself.)
    if (!PictureFreshForAlert(tracked))
        return false;
    return CentreDistanceKm(tracked) <= (float)overheadKm;
}
`;

describe("Santa: the pure function (registration section 7)", () => {
  it("S01 the stop table equals include/Airports.h AIRPORTS[], in order", () => {
    expect(HEADER_STOPS.length).toBeGreaterThan(200); // the parse itself found the table
    expect(STOPS.map((s) => ({ code: s.code, lat: s.lat, lon: s.lon }))).toEqual(HEADER_STOPS);
  });

  // S02-S05 and S12 read the MODULE's block, so each tests a property of whatever block ships. The registered value
  // (0xB12000-0xB123FF) is pinned in one place only: W02's hand-computed hex.
  it("S02 the block is outside every non-ICAO range, on both sides", () => {
    expect(Number.isInteger(SANTA.BLOCK_LO) && SANTA.BLOCK_HI - SANTA.BLOCK_LO + 1 === BLOCK_HI - BLOCK_LO + 1).toBe(true);
    expect(FW_NON_ICAO.length).toBeGreaterThan(0);
    expect(overlaps(SANTA.BLOCK_LO, SANTA.BLOCK_HI, FW_NON_ICAO)).toBe(false);
    for (let n = SANTA.BLOCK_LO; n <= SANTA.BLOCK_HI; n++) expect(isNonIcaoAddress(n.toString(16))).toBe(false);
  });

  it("S03 the block is outside every military range, on both sides", () => {
    expect(Number.isInteger(SANTA.BLOCK_LO) && SANTA.BLOCK_HI - SANTA.BLOCK_LO + 1 === BLOCK_HI - BLOCK_LO + 1).toBe(true);
    expect(FW_MIL.length).toBeGreaterThan(10);
    expect(overlaps(SANTA.BLOCK_LO, SANTA.BLOCK_HI, FW_MIL)).toBe(false);
    for (let n = SANTA.BLOCK_LO; n <= SANTA.BLOCK_HI; n++) expect(militaryOperator(n.toString(16))).toBe("");
  });

  it("S04 the block is in a gap of IcaoCountry.cpp", () => {
    expect(Number.isInteger(SANTA.BLOCK_LO) && Number.isInteger(SANTA.BLOCK_HI)).toBe(true);
    expect(FW_COUNTRY.length).toBeGreaterThan(100);
    expect(overlaps(SANTA.BLOCK_LO, SANTA.BLOCK_HI, FW_COUNTRY)).toBe(false);
  });

  it("S05 two hexes per stop fit the block and parse back", () => {
    expect(STOPS.length).toBe(HEADER_STOPS.length);
    expect(2 * STOPS.length).toBeLessThanOrEqual(SANTA.BLOCK_HI - SANTA.BLOCK_LO + 1);
    for (let i = 0; i < STOPS.length; i++) {
      for (const d of [0, 1] as const) {
        const hex = hexFor(i, d);
        expect(hex).toBe((SANTA.BLOCK_LO + 2 * i + d).toString(16).padStart(6, "0"));
        expect(parseSantaHex(hex)).toEqual({ stop: i, d });
        expect(inSantaBlock(hex)).toBe(true);
      }
    }
    const unassigned = (SANTA.BLOCK_LO + 2 * STOPS.length).toString(16);
    expect(inSantaBlock(unassigned)).toBe(true);
    expect(parseSantaHex(unassigned)).toBeNull();
    for (const outside of [SANTA.BLOCK_LO - 1, SANTA.BLOCK_HI + 1]) {
      expect(inSantaBlock(outside.toString(16))).toBe(false);
      expect(parseSantaHex(outside.toString(16))).toBeNull();
    }
  });

  it("S06 NPOL is not a baked code and matches /airport's CODE_RE", () => {
    expect(SANTA.NPOL).toBe("NPOL");
    expect(HEADER_STOPS.some((s) => s.code === SANTA.NPOL)).toBe(false);
    expect(/^[A-Z0-9]{3,4}$/.test(SANTA.NPOL)).toBe(true);
  });

  it("S07 consecutive pass centres are exactly P apart", async () => {
    let pairs = 0;
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      const h = handPlan(c.r);
      expect(plan.periodS).toBe(h.P);
      expect(plan.phaseS).toBe((plan.stop * 420) % h.P);
      const ks = centresInWindow(plan, c.lon);
      expect(ks.length).toBeGreaterThan(0);
      for (let j = 1; j < ks.length; j++) {
        expect(passCentre(plan, ks[j] as number) - passCentre(plan, ks[j - 1] as number)).toBe(h.P);
        pairs++;
      }
    }
    expect(pairs).toBeGreaterThan(COMBOS.length * 90);
  }, SLOW);

  it("S08 alert-pass time on screen is 2r/v, inside [300, 1383] s", async () => {
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      const h = handPlan(c.r);
      expect(plan.rKm).toBe(h.rKm);
      expect(plan.vKmps).toBeCloseTo(h.v, 12);
      expect(plan.tPassS).toBeCloseTo(h.T, 9);
      expect(plan.tPassS).toBeGreaterThanOrEqual(300 - 1e-9);
      expect(plan.tPassS).toBeLessThanOrEqual(1383);
    }
  });

  it("S09 never two sleighs: every pass is shorter than P, and none between passes", async () => {
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      expect(plan.tPassS).toBeLessThan(plan.periodS);
      for (const k of firstPasses(plan, c.lon, c.r)) {
        expect(sleigh(c.lat, c.lon, c.r, passCentre(plan, k) + plan.periodS / 2)).toBeNull();
      }
    }
  }, SLOW);

  // Rows sampled at 9 times across each of the first 8 passes and the first 8 day passes, plus their +-1 s neighbours
  // for the derivative.
  function samples(c: Combo, plan: Plan): Array<{ t: number; k: number; row: SleighRow | null }> {
    const out: Array<{ t: number; k: number; row: SleighRow | null }> = [];
    for (const k of firstPasses(plan, c.lon, c.r)) {
      const ck = passCentre(plan, k);
      for (let f = -1; f <= 1.0001; f += 0.25) {
        const t = Math.round(ck + (f * plan.tPassS) / 2);
        out.push({ t, k, row: sleigh(c.lat, c.lon, c.r, t) });
      }
    }
    return out;
  }

  it("S10 every row is within r (+1 m) of the board", async () => {
    let rows = 0;
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      for (const s of samples(c, plan)) {
        if (!s.row) continue;
        rows++;
        expect(flatKm(s.row, c.lat, c.lon, KM_PER_DEG)).toBeLessThanOrEqual(plan.rKm + 0.001);
      }
    }
    expect(rows).toBeGreaterThan(COMBOS.length * 8 * 5);
  }, SLOW);

  it("S11 gs and track equal the central-difference derivative over +-1 s", async () => {
    let checked = 0;
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      for (const s of samples(c, plan)) {
        if (!s.row) continue;
        const a = sleigh(c.lat, c.lon, c.r, s.t - 1);
        const b = sleigh(c.lat, c.lon, c.r, s.t + 1);
        if (!a || !b) continue;
        const cos = Math.cos((c.lat * Math.PI) / 180);
        const dy = (b.lat - a.lat) * KM_PER_DEG;
        const dx = wrap(b.lon - a.lon) * KM_PER_DEG * cos;
        const kt = Math.hypot(dx, dy) / 2 / KT;
        const trk = ((Math.atan2(dx, dy) * 180) / Math.PI + 360) % 360;
        expect(Math.abs(kt - s.row.gsKt)).toBeLessThanOrEqual(1);
        const dTrk = Math.abs(((trk - s.row.trackDeg + 540) % 360) - 180);
        expect(dTrk).toBeLessThanOrEqual(1);
        checked++;
      }
    }
    expect(checked).toBeGreaterThan(COMBOS.length * 8 * 3);
  }, SLOW);

  it("S12 k even flies to the stop (track 180, d 0); k odd to the Pole (track 0, d 1)", async () => {
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      for (const k of centresInWindow(plan, c.lon)) {
        const row = sleigh(c.lat, c.lon, c.r, passCentre(plan, k)) as SleighRow;
        expect(row.k).toBe(k);
        const even = ((k % 2) + 2) % 2 === 0;
        expect([row.trackDeg, row.d]).toEqual(even ? [180, 0] : [0, 1]);
        expect(row.hex).toBe((SANTA.BLOCK_LO + 2 * handStop(c.lat, c.lon) + row.d).toString(16).padStart(6, "0"));
      }
    }
  }, SLOW);

  it("S13 alert passes cross the request position; the rest pass >= 6.48 km off (the device's own formula)", async () => {
    // The device's own formula, read from its source: two 111.0f factors and a cosf of the board's latitude.
    expect(overheadFormula(src.aircraftManagerCpp)).toEqual(SAME_FORMULA);
    // The reader itself, on the two forms that are on their way (both verbatim), and on two it must not accept.
    expect(overheadFormula(FORM_884)).toEqual(SAME_FORMULA); // in IsOverhead, under a comment that names the other function
    expect(overheadFormula(FORM_427)).toEqual(SAME_FORMULA); // moved into CentreDistanceKm, which IsOverhead calls
    expect(() => overheadFormula(FORM_427.replace("float AircraftManager::CentreDistanceKm(", "float AircraftManager::Gone("))).toThrow("no float AircraftManager::CentreDistanceKm(");
    const changed = FORM_427.replace("* 111.0f *", "* 110.0f *");
    expect(changed).not.toBe(FORM_427);
    expect(overheadFormula(changed)).not.toEqual(SAME_FORMULA);
    let alerts = 0;
    let others = 0;
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      for (const k of centresInWindow(plan, c.lon)) {
        const row = sleigh(c.lat, c.lon, c.r, passCentre(plan, k)) as SleighRow;
        const dist = flatKm(row, c.lat, c.lon, DEV_KM_PER_DEG);
        const quiet = handQuiet(plan, k, c.r, c.lon);
        const alert = !quiet && ((k % 4) + 4) % 4 === 0; // correction 17: never an alert pass in the quiet hours
        expect(row.alert).toBe(alert);
        if (alert) {
          expect(dist).toBeLessThan(0.01);
          alerts++;
        } else if (quiet) {
          expect(dist).toBeGreaterThanOrEqual(NIGHT_DEV * handPlan(c.r).rKm - 0.001);
          others++;
        } else {
          expect(dist).toBeGreaterThanOrEqual(6.48);
          others++;
        }
      }
    }
    expect(others).toBeGreaterThan(2.5 * alerts); // three offset passes for each alert pass, and every quiet pass
  }, SLOW);

  it("S14 no row outside the board's 24-25 Dec, outside the envelope, or in 2027", async () => {
    let probed = 0;
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      const ks = centresInWindow(plan, c.lon);
      const kFirst = ks[0] as number;
      const kLast = ks[ks.length - 1] as number;
      const shift = Math.round(c.lon * 240);
      const probes = [
        passCentre(plan, kFirst - 1),
        passCentre(plan, kFirst - 2),
        passCentre(plan, kLast + 1),
        passCentre(plan, kLast + 2),
        WIN_LO - shift - 1,
        WIN_HI - shift,
        ENV_LO - 1,
        ENV_HI,
      ];
      for (const t of probes) {
        if (localOpen(t, c.lon)) continue;
        expect(sleigh(c.lat, c.lon, c.r, t)).toBeNull();
        probed++;
      }
    }
    // A coarse sweep on a subset of boards, 2 h either side of the envelope, and the same days in 2027.
    for (const lat of [-46.4, 0, 47.4, 70]) {
      for (const lon of LONS) {
        for (const r of [10, 160]) {
          for (let t = ENV_LO - 7200; t < ENV_HI + 7200; t += 600) {
            if (localOpen(t, lon)) continue;
            expect(sleigh(lat, lon, r, t)).toBeNull();
            probed++;
          }
          for (let t = Y2027 - 43200; t < Y2027 + 3 * 86400; t += 600) {
            expect(sleigh(lat, lon, r, t)).toBeNull();
            probed++;
          }
        }
      }
    }
    expect(probed).toBeGreaterThan(50000);
  }, SLOW);

  it("S15 CONTROL: every grid board has a row at its first DAY alert pass's centre", async () => {
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      const k = centresInWindow(plan, c.lon).find((x) => ((x % 4) + 4) % 4 === 0 && !handQuiet(plan, x, c.r, c.lon)) as number;
      const row = sleigh(c.lat, c.lon, c.r, passCentre(plan, k));
      expect(row).not.toBeNull();
      expect(row?.alert).toBe(true);
    }
  });

  it("S16 the chosen stop is the nearest with a lower latitude, else the nearest overall", () => {
    let fallbacks = 0;
    for (const lat of LATS) {
      for (const lon of LONS) {
        const want = handStop(lat, lon);
        expect(chooseStop(lat, lon)).toBe(want);
        if (!((HEADER_STOPS[want] as { lat: number }).lat < lat)) fallbacks++;
      }
    }
    expect(fallbacks).toBeGreaterThan(0); // the -60 row has no stop south of it: the fallback was exercised
    expect(passPlan(89.5, 0, 40)).toBeNull();
    expect(sleigh(89.5, 0, 40, WIN_LO + 86400)).toBeNull();
  });

  it("S17 across the antimeridian: lon stays in [-180, 180) and S10/S11 hold at +-179.99", async () => {
    let wrapped = 0;
    for (const lon of [179.99, -179.99]) {
      for (const lat of LATS) {
        for (const r of RS) {
          await breathe();
          const plan = passPlan(lat, lon, r) as Plan;
          for (const k of firstPasses(plan, lon, r)) {
            const ck = passCentre(plan, k);
            for (let f = -1; f <= 1.0001; f += 0.25) {
              const t = Math.round(ck + (f * plan.tPassS) / 2);
              const row = sleigh(lat, lon, r, t);
              if (!row) continue;
              expect(row.lon).toBeGreaterThanOrEqual(-180);
              expect(row.lon).toBeLessThan(180);
              if (Math.sign(row.lon) !== Math.sign(lon)) wrapped++;
              expect(flatKm(row, lat, lon, KM_PER_DEG)).toBeLessThanOrEqual(plan.rKm + 0.001);
            }
          }
        }
      }
    }
    expect(wrapped).toBeGreaterThan(0); // some offset passes crossed the antimeridian, so the wrap was exercised
  }, SLOW);

  it("S18 an offset moves the schedule exactly", async () => {
    for (const c of COMBOS.filter((_, i) => i % 7 === 0)) {
      await breathe();
      for (const offset of [-86400, -3600, 0, 977, 3 * 86400]) {
        for (let t = ENV_LO - offset; t < ENV_HI - offset; t += 3600 + 17) {
          expect(sleigh(c.lat, c.lon, c.r, t, offset)).toEqual(sleigh(c.lat, c.lon, c.r, t + offset, 0));
        }
      }
    }
  }, SLOW);

  // ---- quiet nights (registration correction 17) -----------------------------------------------------------------------
  it("N01 a pass is quiet exactly when it touches 21:00-08:00 by the sun at the board's longitude", async () => {
    let dayCentred = 0;
    let quietCentred = 0;
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      const T = handPlan(c.r).T;
      let q = 0;
      let d = 0;
      for (const k of centresInWindow(plan, c.lon)) {
        const ck = passCentre(plan, k);
        const want = handQuiet(plan, k, c.r, c.lon);
        expect((sleigh(c.lat, c.lon, c.r, ck) as SleighRow).quiet).toBe(want);
        if (want) q++;
        else d++;
        if (handQuietAt(ck - T / 2, c.lon) !== handQuietAt(ck + T / 2, c.lon)) {
          if (handQuietAt(ck, c.lon)) quietCentred++;
          else dayCentred++;
        }
      }
      expect([q > 0, d > 0]).toEqual([true, true]); // CONTROL: every board has both
    }
    // CONTROL: passes that cross 21:00 or 08:00 exist with the centre on either side, so the whole-pass rule is exercised.
    expect([dayCentred > 0, quietCentred > 0]).toEqual([true, true]);
  }, SLOW);

  it("N02 the planted night hour: at 00:00-06:00 by the sun no pass alerts, and none comes nearer than 0.9 r", async () => {
    let night = 0;
    let nightAlerts = 0;
    for (const c of COMBOS) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      const dayAlerts = [0, 0];
      for (const k of centresInWindow(plan, c.lon)) {
        const ck = passCentre(plan, k);
        const local = ck + Math.round(c.lon * 240) - WIN_LO; // seconds since 24 Dec 00:00 by the sun
        const day = Math.floor(local / 86400);
        const sod = local - day * 86400;
        const row = sleigh(c.lat, c.lon, c.r, ck);
        if (sod < 6 * 3600) {
          night++;
          expect(row).not.toBeNull();
          if ((row as SleighRow).alert) nightAlerts++;
          expect(flatKm(row as SleighRow, c.lat, c.lon, DEV_KM_PER_DEG)).toBeGreaterThanOrEqual(NIGHT_DEV * handPlan(c.r).rKm - 0.001);
        } else if (sod >= 10 * 3600 && sod < 16 * 3600 && row?.alert) dayAlerts[day] = (dayAlerts[day] as number) + 1;
      }
      expect(dayAlerts.map((n) => n >= 1)).toEqual([true, true]); // CONTROL: the same board alerts by day, both days
    }
    expect(nightAlerts).toBe(0);
    expect(night).toBeGreaterThan(COMBOS.length * 24);
  }, SLOW);

  // H's sleigh() (6f24a1b3), copied here on the module's own plan, centre and hex, with the module's own arithmetic.
  const RAD = Math.PI / 180;
  function hSleigh(lat: number, lon: number, rReq: number, tEff: number): Omit<SleighRow, "quiet"> | null {
    if (!(tEff >= SANTA.ENV_LO && tEff < SANTA.ENV_HI)) return null;
    const local = tEff + Math.round(lon * 240);
    if (!(local >= SANTA.WIN_LO && local < SANTA.WIN_HI)) return null;
    const plan = passPlan(lat, lon, rReq);
    if (!plan) return null;
    const k = Math.round((tEff - SANTA.WIN_LO - plan.phaseS) / plan.periodS) + 0;
    const d: 0 | 1 = ((k % 2) + 2) % 2 === 0 ? 0 : 1;
    const alert = ((k % 4) + 4) % 4 === 0;
    const offKm = clamp(plan.rKm / 2, 6.5, 20);
    const x = alert ? 0 : d === 0 ? offKm : -offKm;
    const s = (tEff - passCentre(plan, k)) * plan.vKmps;
    const y = d === 0 ? -s : s;
    if (x * x + y * y > plan.rKm * plan.rKm) return null;
    return {
      hex: hexFor(plan.stop, d),
      lat: lat + y / KM_PER_DEG,
      lon: wrap(lon + x / (KM_PER_DEG * Math.cos(lat * RAD))),
      gsKt: Math.round(plan.vKmps / KT),
      trackDeg: d === 0 ? 180 : 0,
      k,
      d,
      alert,
    };
  }

  it("N03 the day is H's, byte for byte: every day pass, 5 samples, on every 7th grid board", async () => {
    let compared = 0;
    let boards = 0;
    for (const c of COMBOS.filter((_, i) => i % 7 === 0)) {
      await breathe();
      boards++;
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      const T = handPlan(c.r).T;
      for (const k of centresInWindow(plan, c.lon)) {
        if (handQuiet(plan, k, c.r, c.lon)) continue;
        const ck = passCentre(plan, k);
        for (const f of [-1, -0.5, 0, 0.5, 1]) {
          const t = Math.round(ck + (f * T) / 2);
          const h = hSleigh(c.lat, c.lon, c.r, t);
          expect(sleigh(c.lat, c.lon, c.r, t)).toEqual(h === null ? null : { ...h, quiet: false });
          compared++;
        }
      }
    }
    expect(compared).toBeGreaterThan(boards * 200);
  }, SLOW);

  it("N04 the hour is the board's own: one instant is night at LA and day in Paris, and later the other way round", () => {
    const quietNear = (lat: number, lon: number, tUtc: number) => {
      const plan = passPlan(lat, lon, 40) as Plan;
      const k = Math.round((tUtc - WIN_LO - plan.phaseS) / plan.periodS);
      return (sleigh(lat, lon, 40, passCentre(plan, k)) as SleighRow).quiet;
    };
    const t1 = Date.UTC(2026, 11, 24, 13, 0, 0) / 1000; // LA 05:07 by the sun, Paris 13:09
    const t2 = Date.UTC(2026, 11, 25, 1, 0, 0) / 1000; // LA 17:07, Paris 01:09
    expect([quietNear(34.05, -118.24, t1), quietNear(48.86, 2.35, t1)]).toEqual([true, false]);
    expect([quietNear(34.05, -118.24, t2), quietNear(48.86, 2.35, t2)]).toEqual([false, true]);
  });

  it("N05 Tuesday's staging board, read here first: two quiet passes at 72 km, then the run-through and his sitting as built", () => {
    const OFF = 777600; // staging's offset (correction 13)
    const [lat, lon, r] = [33.94, -118.4, 80]; // the board's question: the airport it is set to, 2 decimals
    const z = (h: number, m: number) => Date.UTC(2026, 11, 15, h, m, 0) / 1000;
    const dev = (row: SleighRow) => flatKm(row, lat, lon, DEV_KM_PER_DEG);
    for (const c of [z(13, 6), z(13, 26)]) {
      const row = sleigh(lat, lon, r, c, OFF) as SleighRow;
      expect([row.quiet, row.alert]).toEqual([true, false]);
      expect(Math.abs(dev(row) - 71.8737)).toBeLessThanOrEqual(0.001);
      for (const s of [-150, 150]) expect(sleigh(lat, lon, r, c + s, OFF)).not.toBeNull();
      for (const s of [-151, 151]) expect(sleigh(lat, lon, r, c + s, OFF)).toBeNull();
    }
    const run = sleigh(lat, lon, r, z(16, 46), OFF) as SleighRow;
    expect([run.quiet, run.alert]).toEqual([false, false]);
    expect(Math.abs(dev(run) - 19.965)).toBeLessThanOrEqual(0.001);
    const sitting = sleigh(lat, lon, r, z(18, 46), OFF) as SleighRow;
    expect([sitting.quiet, sitting.alert]).toEqual([false, true]);
    expect(dev(sitting)).toBeLessThan(0.01);
  });

  it("N06 a pass that touches the quiet hours is quiet for its whole length: one route, no alert", async () => {
    let straddlers = 0;
    let dayCentred = 0;
    let rows = 0;
    for (const c of COMBOS.filter((_, i) => i % 7 === 0)) {
      await breathe();
      const plan = passPlan(c.lat, c.lon, c.r) as Plan;
      const h = handPlan(c.r);
      for (const k of centresInWindow(plan, c.lon)) {
        const ck = passCentre(plan, k);
        if (handQuietAt(ck - h.T / 2, c.lon) === handQuietAt(ck + h.T / 2, c.lon)) continue;
        straddlers++;
        if (!handQuietAt(ck, c.lon)) dayCentred++;
        for (let f = -1; f <= 1.0001; f += 0.25) {
          const row = sleigh(c.lat, c.lon, c.r, Math.round(ck + (f * h.T) / 2));
          if (!row) continue;
          rows++;
          expect([row.quiet, row.alert]).toEqual([true, false]);
          const dx = wrap(row.lon - c.lon) * KM_PER_DEG * Math.cos((c.lat * Math.PI) / 180);
          expect(Math.abs(Math.abs(dx) - NIGHT_X * h.rKm)).toBeLessThanOrEqual(0.001);
        }
      }
    }
    expect([straddlers > 100, dayCentred > 0, rows > straddlers]).toEqual([true, true, true]); // CONTROLS
  }, SLOW);
});

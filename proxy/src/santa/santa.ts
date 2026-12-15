// Santa, 24-25 Dec 2026 -- the server half. The registration: _handoffs/map-server/santa/santa-registration-20261207.md
// (3760f9c914ae, with corrections 1-2), accepted by the reviewer. The owner's decisions: D1 shuttle, D2 one pass in
// four alerts, D3 no type code, D4 a kill setting only he flips, D5 overhead on the alert passes and offset on the
// rest, D6 boards only, D7 his picture, D8 the public baked list and NPOL, D9 sent only while in range.
// QUIET NIGHTS (the owner, 14 Dec; registration correction 17): a pass that touches 21:00-08:00 by the sun at the
// board's longitude is never an alert pass, and passes 0.9 r to the side.
//
// ONE PURE FUNCTION, sleigh(), decides where he is. /blips evaluates it at its own body's `t`; /enrich never needs a
// position, because the hex carries the stop and the direction. Nothing stores or invents a position, so the radar
// and the card cannot disagree.
//
// DORMANT ALL YEAR. Outside the envelope (2026-12-23T12:00Z to 2026-12-26T12:00Z) a /blips body leaves byte-identical
// after one integer compare, nothing reads KV, and nothing is logged. Year-pinned: nothing happens in 2027.
import type { Env } from "../types";
import type { RequestMetric } from "../metrics";
import { SCHEMA_V } from "../schema";
import { squareSizeFor } from "../photos";
import { jsonResponse } from "../util";
import { SANTA_PICTURE_KEYS } from "./picture-keys.generated";
import { STOP_ROWS } from "./stops.generated";

export const SANTA = {
  CS: "SANTA",
  NPOL: "NPOL", // 4 characters: no board's 3-letter baked table resolves it, so the card shows it as text
  TN: "Reindeer sleigh",
  ALT_FT: 2500, // low: never a board's "highest contact"
  // No country in the firmware's table (US ends 0xAFFFFF, Canada starts 0xC00000), outside every military and
  // non-ICAO range on both sides; S02-S04 read those tables from source.
  BLOCK_LO: 0xb12000,
  BLOCK_HI: 0xb123ff,
  ENV_LO: 1798027200, // 2026-12-23T12:00Z
  ENV_HI: 1798286400, // 2026-12-26T12:00Z
  WIN_LO: 1798070400, // 2026-12-24T00:00, in each board's mean solar time
  WIN_HI: 1798243200, // 2026-12-26T00:00, likewise
  // Correction 17: the owner's 22:00-07:00, an hour's margin each side, in the same mean solar time as the window.
  // The sun is not the clock: Kashgar's clock runs 2 h 56 ahead of it, Madrid's 1 h 15 (the table is in correction 17.2).
  QLO: 75600, // 21:00
  QHI: 28800, // 08:00
  NIGHT_X: 0.9, // a quiet pass passes this fraction of r to the side: never overhead, never an alert
} as const;

export interface Stop {
  code: string;
  lat: number;
  lon: number;
}
export const STOPS: readonly Stop[] = STOP_ROWS.map(([code, lat, lon]) => ({ code, lat, lon }));

export interface Plan {
  stop: number;
  rKm: number;
  vKmps: number;
  periodS: number;
  phaseS: number;
  tPassS: number;
}

export interface SleighRow {
  hex: string;
  lat: number;
  lon: number;
  gsKt: number;
  trackDeg: number;
  k: number;
  d: 0 | 1;
  alert: boolean;
  quiet: boolean;
}

export type KillState = "run" | "killed" | "error";

export interface SantaHealth {
  state: "before" | "open" | "after";
  kill: "unread" | KillState;
  offsetS: number;
}

const KT = 1.852 / 3600; // km/s per knot
const KM_PER_DEG = 111.195;
const R_EARTH = 6371.0088;
const RAD = Math.PI / 180;
const clamp = (x: number, a: number, b: number) => Math.min(Math.max(x, a), b);
const wrapLon = (l: number) => ((((l + 180) % 360) + 360) % 360) - 180;

export function inEnvelope(tEff: number): boolean {
  return tEff >= SANTA.ENV_LO && tEff < SANTA.ENV_HI;
}
function inLocalWindow(tEff: number, lon: number): boolean {
  const local = tEff + Math.round(lon * 240); // mean solar time: 240 s per degree of longitude
  return local >= SANTA.WIN_LO && local < SANTA.WIN_HI;
}

function gcKm(aLat: number, aLon: number, bLat: number, bLon: number): number {
  const dp = (bLat - aLat) * RAD;
  const dl = (bLon - aLon) * RAD;
  const h = Math.sin(dp / 2) ** 2 + Math.cos(aLat * RAD) * Math.cos(bLat * RAD) * Math.sin(dl / 2) ** 2;
  return 2 * R_EARTH * Math.asin(Math.sqrt(Math.min(1, h)));
}

/** The board's stop: the nearest with a lower latitude (farther from the Pole), else the nearest overall. */
export function chooseStop(lat: number, lon: number): number {
  let lower = -1;
  let lowerD = Infinity;
  let any = -1;
  let anyD = Infinity;
  for (let i = 0; i < STOPS.length; i++) {
    const s = STOPS[i] as Stop;
    const d = gcKm(lat, lon, s.lat, s.lon);
    if (s.lat < lat && d < lowerD) {
      lowerD = d;
      lower = i;
    }
    if (d < anyD) {
      anyD = d;
      any = i;
    }
  }
  return lower >= 0 ? lower : any;
}

/** Everything about a board's passes that does not depend on `t`. Null where he never flies (near a pole). */
export function passPlan(lat: number, lon: number, rReq: number): Plan | null {
  if (!Number.isFinite(lat) || !Number.isFinite(lon) || !Number.isFinite(rReq)) return null;
  if (Math.abs(lat) >= 89.5) return null;
  const rKm = clamp(rReq, 10, 160);
  const vKmps = clamp((2 * rKm) / 300, 120 * KT, 450 * KT);
  const tPassS = (2 * rKm) / vKmps;
  const periodS = tPassS <= 900 ? 1200 : 1800;
  const stop = chooseStop(lat, lon);
  return { stop, rKm, vKmps, periodS, phaseS: (stop * 420) % periodS, tPassS };
}

export function passCentre(plan: Plan, k: number): number {
  return SANTA.WIN_LO + plan.phaseS + k * plan.periodS;
}

/** True when tEff is 21:00-08:00 by the sun at this longitude (the window's own mean solar time). */
function quietAt(tEff: number, lon: number): boolean {
  const s = (((tEff + Math.round(lon * 240)) % 86400) + 86400) % 86400;
  return s >= SANTA.QLO || s < SANTA.QHI;
}
/**
 * A pass is quiet AS A WHOLE when any part of its time on the radar (centre +- tPass/2) touches the quiet hours, so no
 * pass changes its route halfway. The span is under 13 h, shorter than the day, so its two ends decide it exactly.
 */
export function quietPass(plan: Plan, k: number, lon: number): boolean {
  const c = passCentre(plan, k);
  return quietAt(c - plan.tPassS / 2, lon) || quietAt(c + plan.tPassS / 2, lon);
}

/** Where this board's sleigh is at tSec (+ the staging offset), or null when he is not on its radar. */
export function sleigh(lat: number, lon: number, rReq: number, tSec: number, offsetS = 0): SleighRow | null {
  const tEff = tSec + offsetS;
  if (!inEnvelope(tEff) || !inLocalWindow(tEff, lon)) return null;
  const plan = passPlan(lat, lon, rReq);
  if (!plan) return null;
  const k = Math.round((tEff - SANTA.WIN_LO - plan.phaseS) / plan.periodS) + 0; // + 0: never -0
  const d: 0 | 1 = ((k % 2) + 2) % 2 === 0 ? 0 : 1;
  const quiet = quietPass(plan, k, lon);
  const alert = !quiet && ((k % 4) + 4) % 4 === 0; // D2: one pass in four, never in the quiet hours
  // D5: the alert pass crosses the request position; the rest pass east (to the stop) or west (to the Pole) of it.
  const offKm = quiet ? SANTA.NIGHT_X * plan.rKm : clamp(plan.rKm / 2, 6.5, 20);
  const x = alert ? 0 : d === 0 ? offKm : -offKm;
  const s = (tEff - passCentre(plan, k)) * plan.vKmps;
  const y = d === 0 ? -s : s; // to the stop: north to south along the board's meridian
  if (x * x + y * y > plan.rKm * plan.rKm) return null; // D9: only while in range
  return {
    hex: hexFor(plan.stop, d),
    lat: lat + y / KM_PER_DEG,
    lon: wrapLon(lon + x / (KM_PER_DEG * Math.cos(lat * RAD))),
    gsKt: Math.round(plan.vKmps / KT),
    trackDeg: d === 0 ? 180 : 0,
    k,
    d,
    alert,
    quiet,
  };
}

export function hexFor(stop: number, d: 0 | 1): string {
  return (SANTA.BLOCK_LO + 2 * stop + d).toString(16).padStart(6, "0");
}
function hexNum(hex: string): number | null {
  return /^[0-9a-f]{6}$/i.test(hex) ? parseInt(hex, 16) : null;
}
export function inSantaBlock(hex: string): boolean {
  const n = hexNum(hex);
  return n !== null && n >= SANTA.BLOCK_LO && n <= SANTA.BLOCK_HI;
}
/** The stop and direction an ASSIGNED hex names; null for anything else, including the block's unassigned tail. */
export function parseSantaHex(hex: string): { stop: number; d: 0 | 1 } | null {
  const n = hexNum(hex);
  if (n === null || n < SANTA.BLOCK_LO || n >= SANTA.BLOCK_LO + 2 * STOPS.length) return null;
  const off = n - SANTA.BLOCK_LO;
  return { stop: off >> 1, d: (off & 1) as 0 | 1 };
}

/** The staging rehearsal's clock offset, in whole seconds. Production never sets it (W12; /healthz reports it). */
export function clockOffsetS(env: Env): number {
  const raw = env.SANTA_CLOCK_OFFSET_S;
  if (raw === undefined || raw === "") return 0;
  const n = Number(raw);
  return Number.isInteger(n) ? n : 0;
}

// ---- the kill switch (D4) and the transition log ----------------------------------------------------------------------
// `cfg:santa`: absent or exactly "on" runs; anything else kills; a read error kills (fail-closed: a missing Santa
// harms nothing). Only the owner writes it. Read only inside the envelope, memoised 60 s per isolate.
const KILL_KEY = "cfg:santa";
const MEMO_MS = 60_000;
let memo: { state: KillState; at: number } | null = null;
let lastEnvelope = false; // closed is the resting state: an isolate starting outside the envelope logs nothing
let lastKill: KillState | null = null;

function log(what: string): void {
  console.log(JSON.stringify({ evt: "santa", what }));
}
function noteEnvelope(open: boolean): void {
  if (open === lastEnvelope) return;
  lastEnvelope = open;
  log(open ? "envelope_open" : "envelope_closed");
}

export async function killState(env: Env, nowMs: number): Promise<KillState> {
  if (memo && nowMs - memo.at < MEMO_MS) return memo.state;
  let state: KillState;
  try {
    const v = await env.ENRICH_KV.get(KILL_KEY);
    state = v === null || v === "on" ? "run" : "killed";
  } catch {
    state = "error";
  }
  memo = { state, at: nowMs };
  if (state !== lastKill) {
    lastKill = state;
    log(`kill_${state}`);
  }
  return state;
}

// ---- /blips -------------------------------------------------------------------------------------------------------------
const BODY_T = /^\{"v":\d+,"t":(-?\d+),/; // blipsBody's own key order (schema.ts)

/**
 * The served body, with his row when this board should see him at the body's own `t`. Called at the one place every
 * 200 body leaves (blips.ts), never where a tile is built, so no cached tile, site-feed handoff or other reuse of a
 * stored body can contain him. Any body it does not change goes out as the same string, unparsed.
 *
 * ORDER IS PART OF THE DESIGN (registration section 7, X3/X4): the envelope, then the kill read, then sleigh().
 *
 * HE IS ALWAYS ONE ROW MORE, also when the list is already as long as the board asked for (correction 13.4, option c):
 * no aircraft loses its row to him. v20 takes it: its parser has no row bound and its only cut is MAX_AIRCRAFT, 60,
 * against the 40 it asks for. `t` is never touched, so his row says nothing about the picture's age.
 */
export async function addSanta(body: string, env: Env, lat: number, lon: number, rReq: number): Promise<string> {
  try {
    const m = BODY_T.exec(body);
    if (!m) return body;
    const t = Number(m[1]);
    const offsetS = clockOffsetS(env);
    const open = inEnvelope(t + offsetS);
    noteEnvelope(open);
    if (!open) return body;
    if ((await killState(env, Date.now())) !== "run") return body;
    const row = sleigh(lat, lon, rReq, t, offsetS);
    if (!row) return body;
    const parsed = JSON.parse(body) as { v: number; t: number; n: number; a: unknown[][] };
    if (parsed.a.some((r) => r[0] === row.hex)) return body; // a row already carries his hex: leave it alone
    const santaRow = [row.hex, SANTA.CS, Math.round(row.lat * 1e4), Math.round(row.lon * 1e4), SANTA.ALT_FT, row.gsKt, row.trackDeg, 0, 10, 0];
    parsed.a = [...parsed.a, santaRow];
    parsed.n = parsed.a.length;
    return JSON.stringify(parsed);
  } catch {
    log("inject_error"); // never a broken radar: the body goes out as it came
    return body;
  }
}

// ---- /enrich ------------------------------------------------------------------------------------------------------------
/**
 * His card, or the empty body, for a SANTA request on a hex in his block; null for anything else, which then takes
 * the normal path unchanged (a real aircraft that ever holds one of these addresses keeps its card: a wrong exclusion
 * blanks something real, a normal lookup costs one request). Reads no KV key but cfg:santa and calls no upstream.
 *
 * WHEN HE IS NOT FLYING -- outside the envelope, or switched off -- callsign SANTA on a hex in the block gets the EMPTY
 * card, not a lookup. That is safe because the block is nobody's: S02-S04 read the firmware's and the Worker's own
 * tables and find it outside every non-ICAO and military range and inside a gap of the country table, so there is no
 * aircraft to blank. Both must hold, the block AND the callsign, and no other callsign on those hexes is touched.
 *
 * PASSED IN BY index.ts as handleEnrich's `answerFirst`, and named nowhere else (W13): the screen service calls
 * handleEnrich without it.
 */
export async function santaEnrich(env: Env, hex: string, cs: string, meta: RequestMetric, request: Request): Promise<Response | null> {
  if (!inSantaBlock(hex)) return null;
  if (cs !== SANTA.CS) return null;
  meta.cache = "SANTA";
  const which = parseSantaHex(hex);
  const tEff = Math.floor(Date.now() / 1000) + clockOffsetS(env);
  const card = which !== null && inEnvelope(tEff) && (await killState(env, Date.now())) === "run";
  if (!card) return jsonResponse({ v: SCHEMA_V, r: "", t: "", tn: "", op: "", o: "", d: "" });
  const stop = (STOPS[which.stop] as Stop).code;
  const [o, d] = which.d === 0 ? [SANTA.NPOL, stop] : [stop, SANTA.NPOL];
  // His picture (section 5; correction 8): the file for this board's size, chosen by squareSizeFor() exactly as for any
  // library photo, so a full-bleed board gets its square or nothing, never the rectangle. pk "hex": it IS him, shown
  // uncaptioned. The key comes from the bundle, never KV. No key (before the picture is embedded): no `p`, the card
  // the addendum described.
  const square = squareSizeFor(request.headers.get("X-Blip-FW"), request.headers.get("X-Blip-Model"));
  const key = SANTA_PICTURE_KEYS[square === null ? "legacy" : String(square)];
  if (!key) return jsonResponse({ v: SCHEMA_V, r: "", t: "", tn: SANTA.TN, op: "", o, d });
  return jsonResponse({ v: SCHEMA_V, r: "", t: "", tn: SANTA.TN, op: "", o, d, p: `/api/v1/blipscope/photo/${key}`, pk: "hex" });
}

// ---- /healthz -----------------------------------------------------------------------------------------------------------
export async function santaHealth(env: Env): Promise<SantaHealth> {
  const offsetS = clockOffsetS(env);
  const tEff = Math.floor(Date.now() / 1000) + offsetS;
  const state = tEff < SANTA.ENV_LO ? "before" : tEff >= SANTA.ENV_HI ? "after" : "open";
  const kill = state === "open" ? await killState(env, Date.now()) : "unread";
  return { state, kill, offsetS };
}

// ---- test seams ---------------------------------------------------------------------------------------------------------
export function __resetSantaForTests(): void {
  memo = null;
  lastEnvelope = false;
  lastKill = null;
}
export function __expireSantaMemoForTests(): void {
  memo = null;
}

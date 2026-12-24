// The worldwide snapshot, as the holder keeps it (snapshot build plan, B0).
//
// WHAT IS KEPT, AND WHY IT IS NOT A GUESS. The holder answers point queries that the proxy's chain feeds straight into
// normalizeReadsbAc (schema.ts). Each held aircraft keeps only the fields that function reads, so a 7.2 MB picture
// does not sit in a 128 MB isolate twice over. KEEP_FIELDS is checked from the OTHER side of that contract:
// test/snapshot-parse.test.ts runs normalizeReadsbAc on full aircraft and on their slimmed copies and requires the same
// output, and a control drops one kept field and requires a difference. If schema.ts starts reading a new field, that
// test fails here, not on a device.
//
// `now` PASSES THROUGH UNCHANGED (FEED-SOURCING.md rule 2): the chain's freshness failover reads the feed's own stamp,
// so the holder never restamps it. `nowMs` exists only for the holder's own age arithmetic and log lines.

/** The readsb fields normalizeReadsbAc reads. A test derives the check from schema.ts's behaviour, not from this list. */
export const KEEP_FIELDS = [
  "hex",
  "flight",
  "lat",
  "lon",
  "alt_baro",
  "alt_geom",
  "gs",
  "track",
  "baro_rate",
  "geom_rate",
  "category",
  "seen_pos",
  "squawk",
] as const;

/**
 * Kept for the website, which shows what each aircraft is: its type code (`t`) and its type name (`desc`). Friday's first real picture carried it on
 * at least half of its positions, the rule set before that picture was taken. normalizeReadsbAc does not read it, so a
 * device's answer is the same with or without it (P5).
 */
export const SITE_FIELDS = ["t", "desc"] as const;

export type HeldAircraft = Record<string, unknown> & { lat: number; lon: number };

export interface ParsedSnapshot {
  /** The snapshot's own `now`, exactly as sent (number), passed through to every answer. */
  nowRaw: number;
  /** The same instant in epoch ms, for the holder's arithmetic only. */
  nowMs: number;
  /** Aircraft entries in the snapshot, with or without a position. */
  aircraftTotal: number;
  /** The entries with a numeric lat/lon, slimmed to KEEP_FIELDS and SITE_FIELDS. Only these can answer a point query. */
  positions: HeldAircraft[];
  /** How many of those entries carried a type code (`t`) and a type name (`desc`). Counted (B3). */
  withType: number;
  withTypeName: number;
}

export type ParseRefusal = { refused: "not_object" | "no_now" | "no_aircraft_array" };

/** Epoch ms from a readsb-family `now` (ms or seconds), the same rule as the chain's upstreamNowMs; null if unusable. */
export function nowToMs(now: unknown): number | null {
  if (typeof now !== "number" || !Number.isFinite(now)) return null;
  if (now > 1e12) return Math.round(now);
  if (now > 1e9) return Math.round(now * 1000);
  return null;
}

function finite(v: unknown): v is number {
  return typeof v === "number" && Number.isFinite(v);
}

function named(v: unknown): boolean {
  return typeof v === "string" && v.trim() !== "";
}

/**
 * A parsed JSON body to a held snapshot. Refuses (never coerces) a body without a usable `now` or an aircraft array:
 * the holder then keeps serving its last good picture with that picture's honest `now`, and the chain's degraded
 * threshold decides when it is too old.
 */
export function parseSnapshot(json: unknown): ParsedSnapshot | ParseRefusal {
  if (json === null || typeof json !== "object" || Array.isArray(json)) return { refused: "not_object" };
  const body = json as Record<string, unknown>;
  const nowMs = nowToMs(body.now);
  if (nowMs === null) return { refused: "no_now" };
  const list = Array.isArray(body.aircraft) ? body.aircraft : Array.isArray(body.ac) ? body.ac : null;
  if (list === null) return { refused: "no_aircraft_array" };
  const positions: HeldAircraft[] = [];
  let withType = 0;
  let withTypeName = 0;
  for (const raw of list) {
    if (raw === null || typeof raw !== "object") continue;
    const r = raw as Record<string, unknown>;
    if (!finite(r.lat) || !finite(r.lon)) continue;
    positions.push(slim(r));
    if (named(r.t)) withType++;
    if (named(r.desc)) withTypeName++;
  }
  return { nowRaw: body.now as number, nowMs, aircraftTotal: list.length, positions, withType, withTypeName };
}

const HELD_FIELDS: readonly string[] = [...KEEP_FIELDS, ...SITE_FIELDS];

/** One aircraft reduced to the held fields (a field absent from the source stays absent; nothing is invented). */
export function slim(r: Record<string, unknown>, fields: readonly string[] = HELD_FIELDS): HeldAircraft {
  const out: Record<string, unknown> = {};
  for (const f of fields) if (f in r) out[f] = r[f];
  return out as HeldAircraft;
}

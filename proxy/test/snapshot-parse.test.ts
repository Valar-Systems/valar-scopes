// The held snapshot's shape (snapshot build plan, B0). Synthetic aircraft only.
//
// P1  THE OTHER SIDE OF THE CONTRACT: the chain feeds the holder's answers to normalizeReadsbAc (schema.ts). Over a
//     varied population carrying every common readsb field, normalizing a slimmed aircraft gives exactly what
//     normalizing the full one gives. If schema.ts starts reading a field that KEEP_FIELDS drops, this fails here.
// P1c CONTROL: drop any ONE kept field and at least one aircraft normalizes differently. So every kept field is load
//     bearing, and P1 is sensitive to a missing field rather than passing on a population that never exercises it.
// P2  `now` passes through exactly as sent, in ms and in seconds; nowMs is the ms instant.
// P3  a body without a usable `now`, or without an aircraft array, is REFUSED (never coerced): the holder then keeps
//     its last good picture.
// P5  the website's fields ride along on every held aircraft that has them, and a device's answer does not change by it.
// P4  positions are the entries with a numeric lat/lon; aircraftTotal counts every entry; `ac` is accepted as well.

import { describe, expect, it } from "vitest";
import { normalizeReadsbAc } from "../src/schema";
import { KEEP_FIELDS, SITE_FIELDS, parseSnapshot, slim } from "../src/snapshot/parse";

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

/** A synthetic readsb aircraft with the common fields, varied so every field the normalizer reads matters somewhere. */
function aircraft(i: number, r: () => number): Record<string, unknown> {
  const a: Record<string, unknown> = {
    hex: (0xa00000 + i).toString(16).toUpperCase(),
    type: "adsb_icao",
    flight: `TST${100 + (i % 900)}  `,
    r: `N${i}TS`,
    t: "B738",
    desc: "SYNTHETIC",
    dbFlags: i % 16,
    lat: r() * 170 - 85,
    lon: r() * 360 - 180,
    alt_baro: Math.round(r() * 40000),
    alt_geom: Math.round(r() * 40000) + 1,
    gs: r() * 500,
    ias: Math.round(r() * 300),
    tas: Math.round(r() * 450),
    mach: r(),
    track: r() * 360,
    track_rate: r() - 0.5,
    roll: r() * 10,
    mag_heading: r() * 360,
    true_heading: r() * 360,
    baro_rate: Math.round(r() * 4000 - 2000),
    geom_rate: Math.round(r() * 4000 - 2000) + 1,
    squawk: "1200",
    emergency: "none",
    category: ["A1", "A3", "A5", "B6", "C1"][i % 5],
    nav_qnh: 1013.2,
    nav_altitude_mcp: 30000,
    nav_heading: 90,
    nic: 8,
    rc: 186,
    seen_pos: r() * 20,
    version: 2,
    nic_baro: 1,
    nac_p: 9,
    nac_v: 1,
    sil: 3,
    sil_type: "perhour",
    gva: 2,
    sda: 2,
    alert: 0,
    spi: 0,
    mlat: [],
    tisb: [],
    messages: 1000 + i,
    seen: r() * 5,
    rssi: -20 - r() * 10,
  };
  // Vary presence so each fallback and filter in the normalizer is exercised.
  if (i % 7 === 0) delete a.alt_baro; // alt_geom becomes the altitude
  if (i % 11 === 0) a.alt_baro = "ground"; // filtered out
  if (i % 5 === 1) delete a.baro_rate; // geom_rate becomes the vertical rate
  if (i % 13 === 0) a.seen_pos = 600 + r() * 600; // too old: filtered out
  if (i % 17 === 0) delete a.flight;
  return a;
}

const POP = (() => {
  const r = rng(1208);
  return Array.from({ length: 600 }, (_, i) => aircraft(i, r));
})();

describe("the held snapshot's shape", () => {
  it("P1: normalizing a slimmed aircraft gives exactly what normalizing the full one gives", () => {
    let differ = 0;
    let normalized = 0;
    for (const a of POP) {
      const full = normalizeReadsbAc(a);
      const held = normalizeReadsbAc(slim(a));
      if (full !== null) normalized++;
      if (JSON.stringify(full) !== JSON.stringify(held)) differ++;
    }
    console.log(`P1 aircraft ${POP.length}, normalized ${normalized}, differing ${differ}`);
    expect(differ).toBe(0);
    expect(normalized).toBeGreaterThan(400);
  });

  it("P1c CONTROL: dropping any one kept field changes at least one aircraft's normalization", () => {
    const blind: string[] = [];
    for (const f of KEEP_FIELDS) {
      const fields = KEEP_FIELDS.filter((k) => k !== f);
      const changed = POP.some((a) => JSON.stringify(normalizeReadsbAc(a)) !== JSON.stringify(normalizeReadsbAc(slim(a, fields))));
      if (!changed) blind.push(f);
    }
    console.log(`P1c fields ${KEEP_FIELDS.length}, not load-bearing: ${blind.length ? blind.join(",") : "none"}`);
    expect(blind).toEqual([]);
  });

  it("P5: the website's fields are kept, and normalizing ignores them", () => {
    expect([...SITE_FIELDS]).toEqual(["t", "desc"]);
    for (const a of POP) {
      for (const f of SITE_FIELDS) expect(slim(a)[f]).toBe(a[f]);
      expect(normalizeReadsbAc(slim(a))).toEqual(normalizeReadsbAc(slim(a, KEEP_FIELDS)));
    }
    for (const f of SITE_FIELDS) expect(f in slim({ hex: "a1", lat: 1, lon: 2 })).toBe(false); // absent stays absent
  });

  it("P2: `now` passes through exactly as sent; nowMs is the ms instant", () => {
    const ms = parseSnapshot({ now: 1765000000123, aircraft: [] });
    expect("refused" in ms).toBe(false);
    if (!("refused" in ms)) {
      expect(ms.nowRaw).toBe(1765000000123);
      expect(ms.nowMs).toBe(1765000000123);
    }
    const s = parseSnapshot({ now: 1765000000.5, aircraft: [] });
    expect("refused" in s).toBe(false);
    if (!("refused" in s)) {
      expect(s.nowRaw).toBe(1765000000.5);
      expect(s.nowMs).toBe(1765000000500);
    }
  });

  it("P3: a body without a usable `now` or an aircraft array is refused, never coerced", () => {
    expect(parseSnapshot(null)).toEqual({ refused: "not_object" });
    expect(parseSnapshot([])).toEqual({ refused: "not_object" });
    expect(parseSnapshot({ aircraft: [] })).toEqual({ refused: "no_now" });
    expect(parseSnapshot({ now: "1765000000123", aircraft: [] })).toEqual({ refused: "no_now" });
    expect(parseSnapshot({ now: 12345, aircraft: [] })).toEqual({ refused: "no_now" });
    expect(parseSnapshot({ now: 1765000000123 })).toEqual({ refused: "no_aircraft_array" });
    expect(parseSnapshot({ now: 1765000000123, aircraft: {} })).toEqual({ refused: "no_aircraft_array" });
  });

  it("P4: positions are the entries with a numeric lat/lon; aircraftTotal counts all; `ac` is accepted", () => {
    const body = {
      now: 1765000000123,
      aircraft: [
        { hex: "a1", lat: 1, lon: 2 },
        { hex: "a2", lat: "1", lon: 2 },
        { hex: "a3" },
        null,
        { hex: "a4", lat: 3, lon: 4, extra: "dropped" },
      ],
    };
    const p = parseSnapshot(body);
    expect("refused" in p).toBe(false);
    if (!("refused" in p)) {
      expect(p.aircraftTotal).toBe(5);
      expect(p.positions.map((a) => a.hex)).toEqual(["a1", "a4"]);
      expect("extra" in p.positions[1]).toBe(false);
    }
    const ac = parseSnapshot({ now: 1765000000123, ac: [{ hex: "b1", lat: 0, lon: 0 }] });
    expect("refused" in ac ? -1 : ac.positions.length).toBe(1);
  });
});

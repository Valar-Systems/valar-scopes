// The Bend site feed (docs/bend-site-feed.md): live aircraft over Bend, Oregon, for valarscopes.com.
//
// SELF-CONTAINED AND REMOVABLE. Everything lives in this file, behind one switch (SITE_FEED_BEND = "on").
// Removing it is one small PR; the steps are in proxy/README.md, "Bend site feed".
//
// WHERE ITS DATA COMES FROM. Two writers, and the newest picture wins:
//   1. the device path: fetches the devices already made, when a device's area happens to cover downtown Bend;
//   2. OUR OWN ASK (the owner, 2026-12-24), behind a second switch (SITE_FEED_BEND_ASK = "on"): when somebody reads
//      the feed, the one global instance asks adsb.fi's paid Data API for this circle, at most once per 10 s for all
//      readers together, a failed try included. NOBODY READING = NO REQUEST. Only that API, with the key this Worker
//      already holds for the devices; without the key or the data mode it asks nobody, and no other source steps in.
//      With the switch off, or missing, this file asks nobody at all.
// It shares no state with the device path: it neither sets nor reads the feeds' breakers and holds (upstreams/types.ts),
// so a refusal here can't take a device's feed away. /healthz reads the feed too and must NEVER ask (sitefeedHealth).
//
// WHAT IT NEVER CARRIES. The device's tile, radius bucket and limit, and anything that would let a reader
// infer them. The snapshot is cut from the FULL upstream list (the device's `limit` cut is a disc around
// its own tile, whose edge would give the tile away) to a fixed circle around downtown, and it is written
// only when that whole circle lies inside the fetched area -- so it is complete, and it says nothing about
// where the fetch was centred.
//
//   writer (device path)    -> per-isolate 10 s guard -> waitUntil(DO PUT)   [never awaited by the device]
//   BendSnapshotDO          -> refuses a write within 10 s of the STORED row's own time (global by construction),
//                              then one whose data is OLDER than the stored row's (keep the newest)
//   ... on the way out      -> a LADD or PIA mark is kept until 60 min after its aircraft was last seen (MarkStore)
//   BendFeed.snapshot()     -> colo cache (10 s; 2 s with the ask on) -> DO GET -> no planes past 120 s
//   ... with the ask on     -> DO GET ?ask=1 -> BendAsker -> adsb.fi; the reader waits 1.5 s at most, then gets what is stored
import { DurableObject, WorkerEntrypoint } from "cloudflare:workers";
import type { NormalizedAircraft } from "../schema";
import { normalizeReadsbAc, upstreamDistNm } from "../schema";
import type { Env } from "../types";
import { adsbFi, adsbFiDataMode } from "../upstreams/adsb_fi";

/** Downtown Bend, Oregon (Daniel, 2026-10-21). The snapshot's centre, always -- never a device's tile. */
export const BEND = { lat: 44.06, lon: -121.31 } as const;
/** 30 mi (Daniel, 2026-10-21): the circle the snapshot keeps. */
export const RADIUS_KM = 48.28;
/** At most one stored write per 10 s, enforced on the STORED row's own time. 30 s until 2026-11-04 (Daniel): the
 *  site measured a median age of 21 s and a max of 42 s with it (docs/bend-site-feed.md, "The 10 s writer throttle").
 *  It gates only how often a DEVICE's snapshot is saved; our own ask has its own limit, ASK_MIN_INTERVAL_MS. */
export const WRITE_MIN_INTERVAL_MS = 10_000;
/** Past this, the reader serves no planes (the site shows the age and an empty sky). */
export const MAX_SHOW_AGE_S = 120;
/** Reads are cached this long in the visitor's colo, so a spike can't flood the one instance. */
export const COLO_CACHE_MS = 10_000;

/** Our own ask: at most one request per 10 s, for all readers and colos together (the owner, 2026-12-24). The time of
 *  the last TRY is stored before the request goes out, so a failure and a restart count as well. */
export const ASK_MIN_INTERVAL_MS = 10_000;
/** After any 4xx, no ask for a minute: the devices' rule for adsb.fi (ADSBFI_HOLD_MS), kept here separately because
 *  theirs lives in each isolate's memory: sharing it would hold in some isolates only, and pause the devices for us. */
export const ASK_PAUSE_4XX_MS = 60_000;
/** A reader who comes this little too early waits for the ask. The consumers read every 10 s themselves: without this,
 *  the two rhythms would miss each other by milliseconds and every second picture would be 20 s old. */
export const ASK_EARLY_MS = 1_000;
/** The longest a reader waits, the early second included; then the stored picture, with its age. The website gives a
 *  plane card 3 s in all, and the screen service reads this feed first (screen/details.ts): a longer wait would cost
 *  that card its registration, operator and route. */
export const READER_WAIT_MS = 1_500;
/** The request itself may run on this long, for the next reader. */
export const ASK_TIMEOUT_MS = 8_000;
/** The colo cache while the ask is on: only against a spike. At 10 s it would stand in front of the ask, and a reader
 *  would get the old picture just when a new one is due. */
export const ASK_COLO_CACHE_MS = 2_000;
/** A clock may be this far ahead of ours. Further = a failure: such a picture would read "0 s old" and, being "the
 *  newest", would keep every later one out. */
export const CLOCK_AHEAD_MS = 60_000;

/** A LADD or PIA mark is kept this long after its aircraft was last seen, whichever source sent the picture. */
export const MARK_HOLD_MS = 60 * 60_000;
/** At most this many addresses. An hour over Bend has far fewer aircraft, so reaching it means a broken source. */
export const MARKS_MAX = 10_000;
/** The two bits that hide an aircraft's details: PIA (4) and LADD (8). */
const HIDING_BITS = 4 | 8;

const CACHE_KEY = "https://sitefeed.internal/bend/v1";
const DO_BASE = "https://bend-snapshot.internal";
const DO_NAME = "bend";
const R_EARTH_KM = 6371.0088;

export const ATTRIBUTION: Record<string, string> = {
  "adsb.fi": "aircraft data: adsb.fi",
  "adsb.lol": "aircraft data © adsb.lol contributors, ODbL 1.0",
};

/** The link every page showing the data must carry (Daniel, 2026-10-21: credit adsb.fi with a link to adsb.fi). */
export const ATTRIBUTION_URL: Record<string, string> = {
  "adsb.fi": "https://adsb.fi",
  "adsb.lol": "https://adsb.lol",
};

export function enabled(env: Env): boolean {
  return env.SITE_FEED_BEND === "on" && env.BEND_SNAPSHOT !== undefined;
}

/** Our own ask: its own switch, and everything the devices' data mode needs. Any part missing = nobody is asked. */
export function askEnabled(env: Env): boolean {
  return enabled(env) && env.SITE_FEED_BEND_ASK === "on" && adsbFi.enabled(env) && adsbFiDataMode(env);
}

function rad(d: number): number {
  return (d * Math.PI) / 180;
}

export function haversineKm(lat1: number, lon1: number, lat2: number, lon2: number): number {
  const dLat = rad(lat2 - lat1);
  const dLon = rad(lon2 - lon1);
  const h = Math.sin(dLat / 2) ** 2 + Math.cos(rad(lat1)) * Math.cos(rad(lat2)) * Math.sin(dLon / 2) ** 2;
  return 2 * R_EARTH_KM * Math.asin(Math.min(1, Math.sqrt(h)));
}

/** The radius the upstream was asked for, around the tile centre (blips.ts asks in whole NM). */
export function fetchedKm(bucketKm: number): number {
  return upstreamDistNm(bucketKm) * 1.852;
}

/** Does the whole downtown circle lie inside the area this fetch covered? */
export function covers(tileLat: number, tileLon: number, bucketKm: number): boolean {
  return haversineKm(tileLat, tileLon, BEND.lat, BEND.lon) + RADIUS_KM <= fetchedKm(bucketKm);
}

/** Does this fetch touch the downtown circle at all? (Only those count a "skipped_not_covered".) */
function touches(tileLat: number, tileLon: number, bucketKm: number): boolean {
  return haversineKm(tileLat, tileLon, BEND.lat, BEND.lon) < RADIUS_KM + fetchedKm(bucketKm);
}

export interface SiteAircraft {
  hex: string;
  cs: string;
  lat: number;
  lon: number;
  alt_ft: number | null;
  gs_kt: number | null;
  track_deg: number | null;
  vrate_fpm: number | null;
  category: number;
  seen_s: number | null;
  // v2 (Daniel, 2026-10-21): passed through from the upstream AS RECEIVED, under the upstream's own names.
  // A value of the wrong type is refused (null), never coerced. Registration and operator are NOT passed.
  t: string | null;       // readsb type code, e.g. "B738"
  desc: string | null;    // readsb type name, e.g. "BOEING 737-800"
  dbFlags: number | null; // readsb bitfield: military 1, interesting 2, PIA 4, LADD 8 -- unchanged; 0..15 only
  // v2, additive (the owner, 2026-11-25: "malformed flags: hide"). PRESENT, and only ever `true`, when the upstream
  // record HAD a dbFlags key whose value is not an integer in 0..15. Its dbFlags is then null, as before, so a reader
  // that ignores this field sees what it always saw. It exists because null alone cannot be read: readsb leaves
  // dbFlags OUT when it is 0, and that also arrives as null. This is the last stage that can tell the two apart, so
  // every consumer (the site, the screen) hides on this field, never on null.
  dbFlagsBad?: true;
}

/** A stored aircraft. The v2 pass-through fields are OPTIONAL here because rows written by v1 code lack them;
 *  the reader serves them as null ("not received"). Served aircraft (SiteAircraft) always carry all three. */
export type StoredAircraft = Omit<SiteAircraft, "t" | "desc" | "dbFlags"> & Partial<Pick<SiteAircraft, "t" | "desc" | "dbFlags">>;

/** What is stored: the upstream's time, its operator, the planes. Nothing from the request. */
export interface Snapshot {
  t: number;
  source: string;
  aircraft: StoredAircraft[];
}

interface Stored extends Snapshot {
  writtenAt: number;
}

/** adsb_fi / adsb_fi_b -> "adsb.fi", adsb_lol / adsb_lol_b -> "adsb.lol"; anything else is not served. */
export function sourceName(upstreamId: string): string | null {
  if (upstreamId === "adsb_fi" || upstreamId === "adsb_fi_b") return "adsb.fi";
  if (upstreamId === "adsb_lol" || upstreamId === "adsb_lol_b") return "adsb.lol";
  return null;
}

/** THE circle test -- the only one. Both extract() and extractRaw() go through it, so they cannot disagree
 *  about membership (addendum 4: two copies of one rule once let an aircraft out with no hex or position). */
export function inCircle(a: NormalizedAircraft): boolean {
  return haversineKm(a.lat, a.lon, BEND.lat, BEND.lon) <= RADIUS_KM;
}

/** THE conversion -- the only one. Pass-through fields start null; extractRaw fills them from the raw record. */
function toSite(a: NormalizedAircraft): SiteAircraft {
  return {
    hex: a.hex,
    cs: a.cs,
    lat: a.lat,
    lon: a.lon,
    alt_ft: a.altFt,
    gs_kt: a.gsKt,
    track_deg: a.trackDeg,
    vrate_fpm: a.vrateFpm,
    category: a.category,
    seen_s: a.ageS,
    t: null,
    desc: null,
    dbFlags: null,
  };
}

/** The planes inside the downtown circle, from the FULL normalised list. */
export function extract(all: NormalizedAircraft[]): SiteAircraft[] {
  return all.filter(inCircle).map(toSite);
}

/** readsb's dbFlags carries four bits (military 1, interesting 2, PIA 4, LADD 8). A value above 15 is not one we
 *  know (fe's ruling, 2026-11-25, on the owner's aim): it is marked, so a new bit in the feed shows as a jump in the
 *  count and errs toward hidden, rather than passing silently. */
export const DBFLAGS_MAX = 15;

/** The pass-through fields of one raw upstream record: right type or null, and the malformed-flags marker. */
function passThrough(raw: unknown): Pick<SiteAircraft, "t" | "desc" | "dbFlags" | "dbFlagsBad"> {
  const r = (raw ?? {}) as Record<string, unknown>;
  const str = (v: unknown) => (typeof v === "string" ? v : null);
  const v = r.dbFlags;
  const known = typeof v === "number" && Number.isInteger(v) && v >= 0 && v <= DBFLAGS_MAX;
  const out: Pick<SiteAircraft, "t" | "desc" | "dbFlags" | "dbFlagsBad"> = { t: str(r.t), desc: str(r.desc), dbFlags: known ? v : null };
  /*P-MF1*/
  if (Object.hasOwn(r, "dbFlags") && !known) out.dbFlagsBad = true; // a key with a value we do not know; absent is 0
  return out;
}

/** How many of a snapshot's aircraft carry the malformed-flags marker. */
export function countDbFlagsBad(aircraft: ReadonlyArray<{ dbFlagsBad?: unknown }>): number {
  return aircraft.filter((a) => a.dbFlagsBad === true).length;
}

/** The planes inside the downtown circle, from the upstream's RAW records: normalised for position exactly as
 *  blips.ts does, plus the three pass-through fields (which normalisation drops). */
export function extractRaw(raw: unknown[]): SiteAircraft[] {
  const out: SiteAircraft[] = [];
  for (const r of raw) {
    const a = normalizeReadsbAc(r);
    if (!a || !inCircle(a)) continue;
    out.push({ ...toSite(a), ...passThrough(r) });
  }
  return out;
}

function count(env: Env, event: string, numbers: number[] = []): void {
  try {
    // Counts only: no tile, no device, no location.
    env.METRICS?.writeDataPoint({ blobs: ["sitefeed", event], doubles: [1, ...numbers], indexes: ["sitefeed"] });
  } catch {
    /* a metrics failure must not reach the device path either */
  }
}

/** One point per STORED write (the DO's 204: the snapshot that is served), including bad = 0, so a missing point
 *  means "no write" and never "nothing malformed": [bad, n]. Integers only -- no hex, no position, no tile. */
function countFlags(env: Env, aircraft: ReadonlyArray<{ dbFlagsBad?: unknown }>): void {
  try {
    /*P-MF2*/
    env.METRICS?.writeDataPoint({ blobs: ["sitefeed", "dbflags_bad"], doubles: [countDbFlagsBad(aircraft), aircraft.length], indexes: ["sitefeed"] });
  } catch {
    /* as count(): never reaches the device path */
  }
}

// One send per isolate per 10 s. Only keeps Durable Object traffic small; the 10 s RULE is the DO's.
let lastSendMs = 0;
let lastSkipCountMs = 0;

/** Test seam: reset the per-isolate guards. */
export function __resetSiteFeedForTests(): void {
  lastSendMs = 0;
  lastSkipCountMs = 0;
}

export type OnFetched = (raw: unknown[], upstreamId: string, upstreamNowMs: number) => void;

/**
 * The device-path hook, or undefined when the feed is off (then the device path does nothing at all).
 * The returned function never throws and never makes the caller wait: the write is handed to waitUntil.
 */
export function bendWriter(env: Env, ctx: ExecutionContext, latQ: string, lonQ: string, bucketKm: number): OnFetched | undefined {
  if (!enabled(env)) return undefined;
  return (raw, upstreamId, upstreamNowMs) => {
    try {
      const tileLat = parseFloat(latQ);
      const tileLon = parseFloat(lonQ);
      const now = Date.now();
      if (!covers(tileLat, tileLon, bucketKm)) {
        if (touches(tileLat, tileLon, bucketKm) && now - lastSkipCountMs >= WRITE_MIN_INTERVAL_MS) {
          lastSkipCountMs = now;
          count(env, "skipped_not_covered");
        }
        return;
      }
      const source = sourceName(upstreamId);
      if (!source) return;
      if (now - lastSendMs < WRITE_MIN_INTERVAL_MS) return;
      lastSendMs = now;
      const snap: Snapshot = { t: Math.floor(upstreamNowMs / 1000), source, aircraft: extractRaw(raw) };
      const stub = env.BEND_SNAPSHOT!.get(env.BEND_SNAPSHOT!.idFromName(DO_NAME));
      ctx.waitUntil(
        Promise.resolve()
          .then(() => stub.fetch(`${DO_BASE}/put`, { method: "PUT", body: JSON.stringify(snap) }))
          .then((r) => {
            count(env, r.status === 204 ? "written" : r.status === 409 ? "refused_30s"
              : r.status === 412 ? "refused_older" : "write_error");
            if (r.status === 204) countFlags(env, snap.aircraft); // only a stored snapshot is ever served
          })
          .catch(() => count(env, "write_error")),
      );
    } catch {
      count(env, "write_error");
    }
  };
}

/** The storage the 10 s rule reads. A Durable Object's storage, or a test's shared Map. */
export interface SnapStorage {
  get<T>(key: string): Promise<T | undefined>;
  put<T>(key: string, value: T): Promise<void>;
}

/**
 * The Durable Object's logic. The 10 s rule reads the STORED row's own `writtenAt` on every write, never
 * an instance field -- so it holds across isolates, colos, and a restart of the object itself.
 */
export class BendStore {
  constructor(
    private readonly storage: SnapStorage,
    private readonly now: () => number = Date.now,
  ) {}

  async write(snap: Snapshot): Promise<"written" | "refused_30s" | "refused_older"> {
    const prev = await this.storage.get<Stored>("snap");
    const now = this.now();
    // "refused_30s" keeps its name (the 30 s rule's) so the event's readers and series continue; it counts refusals
    // by WRITE_MIN_INTERVAL_MS, whatever its value (docs/bend-site-feed.md, "The 10 s writer throttle").
    if (prev && now - prev.writtenAt < WRITE_MIN_INTERVAL_MS) return "refused_30s";
    // Keep the newest (Daniel, 2026-11-05): a fetch whose upstream data is OLDER than the stored row's (a relay's cache,
    // a slow request, any writer) never replaces it. Strictly older: an equal `t` is accepted. Checked after the
    // interval, so a write that is both too soon and older counts as refused_30s, as it always has.
    if (prev && snap.t < prev.t) return "refused_older";
    await this.storage.put<Stored>("snap", { ...snap, writtenAt: now });
    return "written";
  }

  /** Our own ask's answer. No 10 s rule here: the ask has its own, on the time of the try. Newest wins, as in write(). */
  async writeOwn(snap: Snapshot): Promise<"written" | "refused_older"> {
    const prev = await this.storage.get<Stored>("snap");
    if (prev && snap.t < prev.t) return "refused_older";
    await this.storage.put<Stored>("snap", { ...snap, writtenAt: this.now() });
    return "written";
  }

  async read(): Promise<Snapshot | undefined> {
    const s = await this.storage.get<Stored>("snap");
    return s ? { t: s.t, source: s.source, aircraft: s.aircraft } : undefined;
  }
}

/** What MarkStore needs beyond SnapStorage. */
export interface MarkStorage extends SnapStorage {
  delete(key: string): Promise<boolean>;
  getAlarm(): Promise<number | null>;
  setAlarm(at: number): Promise<void>;
}
type Marks = Map<string, { bits: number; seen: number }>;

/**
 * Which aircraft a picture showed as LADD or PIA, kept beside the last picture and applied to every picture handed out.
 *   - PER AIRCRAFT: its address, which mark, when last seen. Nothing else, and it is in no log and no answer.
 *   - NO LONGER USED holdMs after the aircraft was last seen in ANY picture; the object's own alarm takes it off the list,
 *     nobody has to be looking.
 *   - IT ONLY HIDES: it adds the two bits to an aircraft that IS in the picture, and takes nothing away.
 *   - ONLY A READABLE MARK is remembered. A damaged one (dbFlagsBad) hides its own picture's row, as before, and no more.
 *     Nothing else about an aircraft is ever a reason.
 */
export class MarkStore {
  constructor(
    private readonly storage: MarkStorage,
    private readonly holdMs: number = MARK_HOLD_MS,
    private readonly now: () => number = Date.now,
  ) {}

  /** Every picture that arrives, a refused one too, BEFORE it is stored. Returns how many had to go: the list was full.
   *  Between load and save only storage calls: a fetch or a timer there would let a second writer in between. */
  async note(snap: Snapshot): Promise<number> {
    const seen = Math.min(snap.t * 1000, this.now());
    if (this.now() - seen >= this.holdMs) return 0;
    const marks = await this.load();
    let touched = false;
    for (const a of snap.aircraft) {
      if (typeof a?.hex !== "string" || a.hex === "") continue;
      const bits = typeof a.dbFlags === "number" ? a.dbFlags & HIDING_BITS : 0;
      const old = marks.get(a.hex);
      if (bits === 0 && !old) continue;
      marks.set(a.hex, { bits: bits | (old?.bits ?? 0), seen: Math.max(seen, old?.seen ?? 0) });
      touched = true;
    }
    if (!touched) return 0;
    const over = [...marks].sort((x, y) => x[1].seen - y[1].seen).slice(0, Math.max(0, marks.size - MARKS_MAX));
    for (const [hex] of over) marks.delete(hex);
    await this.save(marks);
    return over.length;
  }

  /** The picture with the marks applied. None to apply = the same object. */
  async apply(snap: Snapshot): Promise<Snapshot> {
    const marks = await this.load();
    if (!snap.aircraft.some((a) => marks.has(a.hex))) return snap;
    return {
      ...snap,
      aircraft: snap.aircraft.map((a) => {
        const m = marks.get(a.hex);
        return m ? { ...a, dbFlags: (a.dbFlags ?? 0) | m.bits } : a;
      }),
    };
  }

  /** The object's alarm: what is due comes off the list, and the alarm is set for the next. */
  async expire(): Promise<void> {
    await this.save(await this.load());
  }

  private async load(): Promise<Marks> {
    const all = (await this.storage.get<Marks>("marks")) ?? [];
    return new Map([...all].filter(([, m]) => this.now() - m.seen < this.holdMs));
  }

  private async save(marks: Marks): Promise<void> {
    if (marks.size === 0) {
      await this.storage.delete("marks");
      return;
    }
    await this.storage.put<Marks>("marks", marks);
    const due = Math.min(...[...marks.values()].map((m) => m.seen)) + this.holdMs;
    const alarm = await this.storage.getAlarm();
    if (alarm === null || alarm > due) await this.storage.setAlarm(due);
  }
}

/** The last try of our own ask, as stored. `outcome` is a short word, never an address, a header or an error text. */
export interface AskRow {
  at: number;
  pausedUntil: number;
  outcome: string;
}

/** One request to adsb.fi's Data API for the circle: the devices' own URL and headers, no retry. */
async function askOnce(env: Env, now: () => number): Promise<{ outcome: string; snap?: Snapshot }> {
  const ctl = new AbortController();
  const timer = setTimeout(() => ctl.abort(), ASK_TIMEOUT_MS);
  try {
    const res = await fetch(adsbFi.pointUrl(env, String(BEND.lat), String(BEND.lon), upstreamDistNm(RADIUS_KM)), {
      headers: adsbFi.headers(env),
      signal: ctl.signal,
      redirect: "manual", // the key goes to the configured address and nowhere else
    });
    if (res.status !== 200) {
      res.body?.cancel().catch(() => {}); // its text is not wanted
      return { outcome: `http_${res.status}` };
    }
    const j = (await res.json()) as { ac?: unknown; now?: unknown } | null;
    // An answer without its list or its clock (epoch ms) is a failure, never an empty sky.
    if (!Array.isArray(j?.ac) || typeof j.now !== "number" || !(j.now > 1e12) || j.now > now() + CLOCK_AHEAD_MS) return { outcome: "shape" };
    return { outcome: "ok", snap: { t: Math.floor(j.now / 1000), source: "adsb.fi", aircraft: extractRaw(j.ac) } };
  } catch {
    return { outcome: ctl.signal.aborted ? "timeout" : "error" };
  } finally {
    clearTimeout(timer);
  }
}

/** Counts only, in rows and a log line of their own: "upstream" stays the devices' path alone. The row's numbers are
 *  [1, ms, age_s, n, mil, pia, ladd, bad], and [1, ms] for a failed try. Readers go by position: append, never reorder. */
function recordAsk(env: Env, outcome: string, ms: number, snap: Snapshot | undefined, now: number): void {
  const flag = (bit: number) => snap?.aircraft.filter((a) => ((a.dbFlags ?? 0) & bit) !== 0).length ?? 0;
  const c = snap && { age_s: Math.floor(now / 1000) - snap.t, n: snap.aircraft.length, marked: snap.aircraft.filter((a) => a.dbFlags !== null).length, mil: flag(1), pia: flag(4), ladd: flag(8), bad: countDbFlagsBad(snap.aircraft) };
  count(env, `ask_${outcome}`, c ? [ms, c.age_s, c.n, c.mil, c.pia, c.ladd, c.bad] : [ms]);
  console.log(JSON.stringify({ evt: "sitefeed_ask", outcome, ms, ...c }));
}

/**
 * Our own ask, run inside the one global instance. All readers share the request under way, and the 10 s rule reads the
 * STORED time of the last try, so it holds across restarts too.
 */
export class BendAsker {
  private inflight: Promise<void> | null = null;

  constructor(
    private readonly env: Env,
    private readonly storage: SnapStorage,
    private readonly now: () => number = Date.now,
    private readonly sleep: (ms: number) => Promise<void> = (ms) => new Promise((r) => setTimeout(r, ms)),
    /** Every picture we got, before it is stored or refused. */
    private readonly onPicture: (snap: Snapshot) => Promise<void> = async () => {},
  ) {}

  /** Ends when the picture is as fresh as the rule allows. It never throws. */
  ask(): Promise<void> {
    this.inflight ??= this.run()
      .catch(() => count(this.env, "ask_error"))
      .finally(() => {
        this.inflight = null;
      });
    return this.inflight;
  }

  private async run(): Promise<void> {
    if (!askEnabled(this.env)) return;
    // Read again after every wait: what was true before it need not be true after it.
    for (;;) {
      const last = await this.storage.get<AskRow>("ask");
      const now = this.now();
      // A try stored as later than now (a clock that was set back) says nothing about when to ask next.
      const due = last && last.at - now <= ASK_EARLY_MS ? Math.max(last.at + ASK_MIN_INTERVAL_MS, last.pausedUntil) : 0;
      if (due - now > ASK_EARLY_MS) return;
      if (due <= now) break;
      await this.sleep(due - now);
    }
    const at = this.now();
    await this.storage.put<AskRow>("ask", { at, pausedUntil: 0, outcome: "started" }); // before the request, never after
    const { outcome, snap } = await askOnce(this.env, this.now);
    const refused = /^http_4/.test(outcome);
    await this.storage.put<AskRow>("ask", { at, pausedUntil: refused ? this.now() + ASK_PAUSE_4XX_MS : 0, outcome });
    if (snap) await this.onPicture(snap);
    if (snap && (await new BendStore(this.storage, this.now).writeOwn(snap)) === "written") countFlags(this.env, snap.aircraft);
    recordAsk(this.env, outcome, this.now() - at, snap, this.now());
  }

  /** For /healthz: how the last try ended, and when. */
  last(): Promise<AskRow | undefined> {
    return this.storage.get<AskRow>("ask");
  }
}

function validSnapshot(x: unknown): x is Snapshot {
  const s = x as Snapshot;
  return !!s && Number.isFinite(s.t) && typeof s.source === "string" && s.source in ATTRIBUTION && Array.isArray(s.aircraft);
}

/** One global instance (idFromName "bend"). PUT /put stores (204) or refuses (409 too soon, 412 older); GET /get reads;
 *  GET /get?ask=1 (a reader, never /healthz) asks adsb.fi first if it is due, and waits READER_WAIT_MS at most. */
export class BendSnapshotDO extends DurableObject<Env> {
  private asker?: BendAsker;
  /** A field, so that a test program can shorten it. */
  protected readonly markHoldMs: number = MARK_HOLD_MS;

  private marks(): MarkStore {
    return new MarkStore(this.ctx.storage, this.markHoldMs);
  }

  private async noteMarks(snap: Snapshot): Promise<void> {
    if ((await this.marks().note(snap)) > 0) count(this.env, "marks_full");
  }

  async alarm(): Promise<void> {
    await this.marks().expire();
  }

  async fetch(request: Request): Promise<Response> {
    const store = new BendStore(this.ctx.storage);
    const { pathname: path, searchParams } = new URL(request.url);
    if (request.method === "PUT" && path === "/put") {
      let body: unknown;
      try {
        body = await request.json();
      } catch {
        return new Response(null, { status: 400 });
      }
      if (!validSnapshot(body)) return new Response(null, { status: 400 });
      await this.noteMarks(body); // first: if this fails, the picture is not stored either, and the old one stays
      const r = await store.write({ t: body.t, source: body.source, aircraft: body.aircraft });
      return new Response(null, { status: r === "written" ? 204 : r === "refused_30s" ? 409 : 412 });
    }
    if (request.method === "GET" && path === "/get") {
      const headers: Record<string, string> = {};
      if (askEnabled(this.env)) {
        this.asker ??= new BendAsker(this.env, this.ctx.storage, undefined, undefined, (snap) => this.noteMarks(snap));
        if (searchParams.has("ask")) {
          const asked = this.asker.ask().then(() => true);
          this.ctx.waitUntil(asked); // it runs on for the next reader
          const done = await Promise.race([asked, new Promise<false>((r) => setTimeout(r, READER_WAIT_MS, false))]);
          if (!done) headers["X-Ask-Running"] = "1"; // the picture below is the old one: load() must not keep it
        }
        const last = await this.asker.last();
        if (last) headers["X-Ask"] = `${last.outcome} ${last.at}`;
      }
      const s = await store.read();
      return s ? Response.json(await this.marks().apply(s), { headers }) : new Response(null, { status: 404, headers });
    }
    return new Response(null, { status: 405 });
  }
}

export type SiteFeedResponse =
  | { available: false; reason: "disabled" | "empty" }
  | {
      available: true;
      v: 2;
      centre: { lat: number; lon: number };
      radius_km: number;
      t: number;
      age_s: number;
      stale: boolean;
      source: string;
      attribution: string;
      attribution_url: string;
      aircraft: SiteAircraft[];
    };

interface Cached {
  cachedAt: number;
  snap: Snapshot | null;
  /** The last try of our own ask, "<outcome> <epoch ms>"; only with the ask on. */
  ask?: string;
}

/** Colo cache first (its expiry checked on cachedAt, not left to the cache), then the DO. `looking` = a person's read,
 *  the only kind that may ask adsb.fi. /healthz's reads keep a cache entry of their own while the ask is on: a health
 *  check would otherwise hand the next visitor an old picture that nobody asked for. */
async function load(env: Env, nowMs: number, cache: Cache, looking: boolean): Promise<Cached> {
  const asks = askEnabled(env);
  const key = new Request(asks && !looking ? `${CACHE_KEY}/health` : CACHE_KEY);
  const ttlMs = asks && looking ? ASK_COLO_CACHE_MS : COLO_CACHE_MS;
  const hit = await cache.match(key);
  if (hit) {
    const c = (await hit.json()) as Cached;
    if (nowMs - c.cachedAt < ttlMs) return c;
  }
  const stub = env.BEND_SNAPSHOT!.get(env.BEND_SNAPSHOT!.idFromName(DO_NAME));
  const r = await stub.fetch(`${DO_BASE}/get${asks && looking ? "?ask=1" : ""}`);
  const ask = asks ? r.headers.get("X-Ask") : null;
  const c: Cached = { cachedAt: nowMs, snap: r.status === 200 ? ((await r.json()) as Snapshot) : null, ...(ask ? { ask } : {}) };
  if (!r.headers.has("X-Ask-Running")) {
    await cache.put(
      key,
      new Response(JSON.stringify(c), {
        headers: { "Content-Type": "application/json", "Cache-Control": `max-age=${Math.ceil(ttlMs / 1000)}` },
      }),
    );
  }
  return c;
}

/** The reader: somebody is looking. A wait inside the load makes age_s at most READER_WAIT_MS too
 *  small, never negative; the consumers work out the age from `t` themselves. */
export async function readSnapshot(env: Env, nowMs: number = Date.now(), cache: Cache = caches.default): Promise<SiteFeedResponse> {
  if (!enabled(env)) return { available: false, reason: "disabled" };
  return respond((await load(env, nowMs, cache, true)).snap, nowMs);
}

function respond(snap: Snapshot | null, nowMs: number): SiteFeedResponse {
  if (!snap) return { available: false, reason: "empty" };
  const age_s = Math.max(0, Math.floor(nowMs / 1000) - snap.t);
  const stale = age_s > MAX_SHOW_AGE_S;
  return {
    available: true,
    v: 2,
    centre: { lat: BEND.lat, lon: BEND.lon },
    radius_km: RADIUS_KM,
    t: snap.t,
    age_s,
    stale,
    source: snap.source,
    attribution: ATTRIBUTION[snap.source] ?? "",
    attribution_url: ATTRIBUTION_URL[snap.source] ?? "",
    // A row stored by v1 code has no pass-through fields: they read null ("not received"), never invented.
    aircraft: stale ? [] : snap.aircraft.map((a) => ({ ...a, t: a.t ?? null, desc: a.desc ?? null, dbFlags: a.dbFlags ?? null })),
  };
}

/** `/healthz`'s `sitefeed` block (the malformed-flags reader). FLAT -- no array, no "commit" key -- for the two readers
 *  index.ts names. Counts and an age only: no centre, no hex. A stale snapshot serves no planes, so its n and its
 *  count are 0, beside stale: true. It never throws: a read that fails is `read_error`, and /healthz still answers.
 *  IT NEVER ASKS adsb.fi: anybody can call /healthz. So with the ask on, an old picture here is normal (nobody is
 *  looking), and `ask` / `ask_s` say how our last try ended and how long ago it was. */
export type SiteFeedHealth =
  | ({ available: false; reason: "disabled" | "empty" | "read_error" } & AskHealth)
  | ({ available: true; stale: boolean; age_s: number; n: number; dbFlagsBad: number } & AskHealth);

/** Present only with the ask on, and once it has tried. */
interface AskHealth {
  ask?: string;
  ask_s?: number;
}

export async function sitefeedHealth(env: Env, nowMs: number = Date.now(), cache: Cache = caches.default): Promise<SiteFeedHealth> {
  try {
    if (!enabled(env)) return { available: false, reason: "disabled" };
    const c = await load(env, nowMs, cache, false);
    const [outcome, at] = c.ask?.split(" ") ?? [];
    const ask: AskHealth = outcome ? { ask: outcome, ask_s: Math.max(0, Math.floor((nowMs - Number(at)) / 1000)) } : {};
    const r = respond(c.snap, nowMs);
    if (!r.available) return { available: false, reason: r.reason, ...ask };
    /*P-MF5*/
    return { available: true, stale: r.stale, age_s: r.age_s, n: r.aircraft.length, dbFlagsBad: countDbFlagsBad(r.aircraft), ...ask };
  } catch {
    return { available: false, reason: "read_error" };
  }
}

/**
 * The service-binding entrypoint: `[[services]] service = "blipscope-proxy", entrypoint = "BendFeed"`.
 * BEND ONLY, BY CONSTRUCTION: adsb.fi's OK (Daniel, 2026-10-21) covers Bend and nothing else, so `snapshot()` takes
 * no place. Adding one is a licensing change, not a feature -- it needs adsb.fi's OK first (test B12 refuses it).
 */
export class BendFeed extends WorkerEntrypoint<Env> {
  async snapshot(): Promise<SiteFeedResponse> {
    return readSnapshot(this.env);
  }
}

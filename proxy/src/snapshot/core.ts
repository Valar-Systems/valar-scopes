// The snapshot holder's logic, kept free of the Durable Object so it can be tested with a fake clock and a fake fetch
// (test/snapshot-core.test.ts). holder.ts is the thin Durable Object shell around it. Snapshot build plan, B0.
//
// THE RATE IS AN AGREEMENT, NOT A TUNING KNOB. One fetch per 5 s is what adsb.fi agreed to. So:
//   - starts are at least MIN_INTERVAL_MS apart, whatever SNAP_INTERVAL_MS says (a smaller value is raised, never obeyed);
//   - never two fetches in flight: a tick that finds one running does nothing;
//   - a 4xx (which adsb.fi counts against us) holds the next fetch for HOLD_4XX_MS, the same hold the chain uses, and
//     longer each time it is refused again (HOLDS_MS): running day and night with nobody watching, a key that has
//     stopped working must not be tried every minute for a week.
//
// NO FETCH IS WAITED FOR WITHOUT END (FETCH_TIMEOUT_MS). "Never two in flight" means a fetch that never answered would
// keep every later one from starting, and the holder would go on serving an older and older picture.
//
// THE KEY. It goes into one header, built here, `Authorization: Key <key>` (the owner's fact 2 of 12-07). It is
// never logged, never in an error, never in a response header: every log line passes through redact() before it
// leaves, so even an error message that quotes the request cannot carry it out. The trace request never carries it.
//
// THE PROOF OF PLACEMENT travels on every answer (plan section 2): x-snap-colo (read from /cdn-cgi/trace by this same
// isolate, at the first fetch and every TRACE_EVERY-th), x-snap-fb-ms (the held snapshot's first-byte time) and
// x-snap-now (the snapshot's own `now`, never restamped).

import { PointIndex, checkEveryPlace, worldCellCounts } from "./geo";
import { type HeldAircraft, type ParsedSnapshot, parseSnapshot } from "./parse";
import { SITE_DIST_NM, type SiteAnswer, isPlace } from "./site";

export const MIN_INTERVAL_MS = 5000;
export const HOLD_4XX_MS = 60_000;
/** The hold after the 1st, 2nd, 3rd and every later 4xx in a row. A good fetch starts it again from the first. */
export const HOLDS_MS = [HOLD_4XX_MS, 5 * 60_000, 15 * 60_000, 60 * 60_000] as const;
/** How long to wait for a fetch's headers, and then again for its body. The probe's slowest whole fetch took 195 ms. */
export const FETCH_TIMEOUT_MS = 20_000;
export const TRACE_EVERY = 60;
export const TRACE_URL = "https://www.cloudflare.com/cdn-cgi/trace";
/** adsb.fi's own radius cap for a point query. */
export const MAX_DIST_NM = 250;

/** How the snapshot request asks for compression (plan section 3). "none" sets no Accept-Encoding header at all. */
export type EncodingVariant = "gzip" | "br, gzip" | "none";

export interface CoreDeps {
  fetch: (url: string, init: RequestInit) => Promise<Response>;
  now: () => number;
  log: (line: Record<string, unknown>) => void;
  userAgent: string;
  /** Tests only: the limit, shortened. */
  fetchTimeoutMs?: number;
}

export interface CoreConfig {
  /** The snapshot endpoint. Never logged. */
  url: string | undefined;
  key: string | undefined;
  intervalMs: number;
}

export type TickOutcome =
  | "inert_no_key"
  | "inert_no_url"
  | "skip_in_flight"
  | "too_soon"
  | "fetched"
  | "http_error"
  | "refused"
  | "network_error";

export interface TickResult {
  outcome: TickOutcome;
  /** When the next tick should run (epoch ms), or null for "do not re-arm". */
  next: number | null;
}

/** The effective interval: SNAP_INTERVAL_MS if it is a number of at least MIN_INTERVAL_MS, else MIN_INTERVAL_MS. */
export function effectiveIntervalMs(raw: string | undefined): number {
  const n = raw === undefined ? NaN : Number(raw);
  return Number.isFinite(n) && n >= MIN_INTERVAL_MS ? Math.round(n) : MIN_INTERVAL_MS;
}

/** Replace every occurrence of the key in a string. An empty or absent key redacts nothing. */
export function redact(s: string, key: string | undefined): string {
  return key ? s.split(key).join("[key]") : s;
}

interface Held {
  snap: ParsedSnapshot;
  index: PointIndex<HeldAircraft>;
  fbMs: number;
}

export class SnapshotCore {
  private held: Held | null = null;
  private inFlight = false;
  private lastStart = -Infinity;
  private fetches = 0;
  private refusals = 0;
  private colo: string | null = null;

  constructor(private readonly deps: CoreDeps) {}

  get isInFlight(): boolean {
    return this.inFlight;
  }

  private secrets: (string | undefined)[] = [];

  private emit(line: Record<string, unknown>): void {
    // One JSON round trip so redaction covers every nested string, then the parsed copy goes out. Each secret is
    // redacted both as itself and as JSON would escape it, so a quote or backslash in a key cannot slip past.
    let text = JSON.stringify(line);
    for (const s of this.secrets) {
      if (!s) continue;
      text = redact(redact(text, s), JSON.stringify(s).slice(1, -1));
    }
    this.deps.log(JSON.parse(text) as Record<string, unknown>);
  }

  /** `work`, or a rejection once the limit has passed. The request is aborted too, but the limit does not rely on it. */
  private async bounded<T>(work: (signal: AbortSignal) => Promise<T>): Promise<T> {
    const limit = this.deps.fetchTimeoutMs ?? FETCH_TIMEOUT_MS;
    const ctl = new AbortController();
    let timer: ReturnType<typeof setTimeout> | undefined;
    const late = new Promise<never>((_, reject) => {
      timer = setTimeout(() => {
        ctl.abort();
        reject(new Error(`no answer in ${limit} ms`));
      }, limit);
    });
    try {
      return await Promise.race([work(ctl.signal), late]);
    } finally {
      clearTimeout(timer);
    }
  }

  private async readColo(): Promise<void> {
    try {
      const res = await this.bounded((signal) => this.deps.fetch(TRACE_URL, { headers: { "User-Agent": this.deps.userAgent }, signal }));
      const text = await this.bounded(() => res.text());
      const m = /^colo=([A-Z]{3})$/m.exec(text);
      this.colo = m ? m[1] : null;
      this.emit({ evt: "snap_trace", ok: m !== null, colo: this.colo });
    } catch (err) {
      this.colo = null;
      this.emit({ evt: "snap_trace", ok: false, err: err instanceof Error ? err.name : "unknown" });
    }
  }

  /**
   * One scheduled step: maybe fetch, and say when the next step should run. Never throws. `tags` ride on this step's
   * log lines (B2's role and step number); they never change what is fetched.
   */
  async tick(cfg: CoreConfig, encoding: EncodingVariant = "gzip", tags: Record<string, unknown> = {}): Promise<TickResult> {
    const interval = Math.max(MIN_INTERVAL_MS, cfg.intervalMs);
    this.secrets = [cfg.key, cfg.url];
    if (!cfg.key) return { outcome: "inert_no_key", next: null };
    if (!cfg.url) return { outcome: "inert_no_url", next: null };
    if (this.inFlight) return { outcome: "skip_in_flight", next: null };
    const start = this.deps.now();
    if (start - this.lastStart < MIN_INTERVAL_MS) return { outcome: "too_soon", next: this.lastStart + MIN_INTERVAL_MS };

    this.inFlight = true;
    this.lastStart = start;
    this.fetches++;
    const n = this.fetches;
    try {
      if (n === 1 || n % TRACE_EVERY === 0) await this.readColo();
      const headers: Record<string, string> = { Authorization: `Key ${cfg.key}`, "User-Agent": this.deps.userAgent };
      if (encoding !== "none") headers["Accept-Encoding"] = encoding;
      const fetchStart = this.deps.now();
      const url = cfg.url;
      const res = await this.bounded((signal) => this.deps.fetch(url, { headers, signal }));
      const fbMs = this.deps.now() - fetchStart;
      // Read BEFORE the body is touched: what came over the wire, not what the runtime decoded (plan section 3).
      const enc = res.headers.get("content-encoding") ?? "none";
      const clen = res.headers.get("content-length");
      const base = { evt: "snap_fetch", ...tags, n, enc_asked: encoding, status: res.status, colo: this.colo, fb_ms: fbMs, enc, clen };
      if (!res.ok) {
        await res.body?.cancel();
        const refused = res.status >= 400 && res.status < 500;
        const holdMs = refused ? HOLDS_MS[Math.min(this.refusals++, HOLDS_MS.length - 1)] : 0;
        this.emit({ ...base, ok: false, outcome: "http_error", held_ms: holdMs });
        const end = this.deps.now();
        return { outcome: "http_error", next: refused ? end + holdMs : Math.max(start + interval, end) };
      }
      const buf = await this.bounded(() => res.arrayBuffer());
      const lastByte = this.deps.now();
      let json: unknown;
      try {
        json = JSON.parse(new TextDecoder().decode(buf));
      } catch {
        json = undefined;
      }
      const parsed = json === undefined ? { refused: "bad_json" as const } : parseSnapshot(json);
      if ("refused" in parsed) {
        this.emit({ ...base, ok: false, outcome: "refused", reason: parsed.refused, total_ms: lastByte - fetchStart, bytes: buf.byteLength });
        return { outcome: "refused", next: Math.max(start + interval, this.deps.now()) };
      }
      this.held = { snap: parsed, index: new PointIndex(parsed.positions), fbMs };
      this.refusals = 0;
      this.emit({
        ...base,
        ok: true,
        outcome: "fetched",
        total_ms: lastByte - fetchStart,
        bytes: buf.byteLength,
        age_at_end_ms: lastByte - parsed.nowMs,
        aircraft: parsed.aircraftTotal,
        positions: parsed.positions.length,
      });
      return { outcome: "fetched", next: Math.max(start + interval, this.deps.now()) };
    } catch (err) {
      const msg = err instanceof Error ? `${err.name}: ${err.message}` : "unknown";
      this.emit({ evt: "snap_fetch", ...tags, n, ok: false, outcome: "network_error", err: msg });
      return { outcome: "network_error", next: Math.max(start + interval, this.deps.now()) };
    } finally {
      this.inFlight = false;
    }
  }

  /**
   * B2's anchor: the same header reading as a snapshot fetch (encoding and length BEFORE the body, then the decoded
   * size), against a URL that is not adsb.fi, with NO key. It proves the instrument can see a compressed response at
   * all; if it cannot, the size-on-the-wire reading is void (plan section 3).
   */
  async anchor(url: string, tags: Record<string, unknown> = {}): Promise<void> {
    const start = this.deps.now();
    try {
      const res = await this.deps.fetch(url, { headers: { "Accept-Encoding": "gzip", "User-Agent": this.deps.userAgent } });
      const fbMs = this.deps.now() - start;
      const enc = res.headers.get("content-encoding") ?? "none";
      const clen = res.headers.get("content-length");
      const bytes = (await res.arrayBuffer()).byteLength;
      this.emit({ evt: "snap_anchor", ...tags, status: res.status, fb_ms: fbMs, total_ms: this.deps.now() - start, enc, clen, bytes });
    } catch (err) {
      this.emit({ evt: "snap_anchor", ...tags, ok: false, err: err instanceof Error ? err.name : "unknown" });
    }
  }

  /**
   * B3: the every-place check (geo.ts) on the picture this holder already holds, as ONE log line of counts. It fetches
   * nothing, and no place it asks about is in the line. How long it took is not reported: a Worker's clock does not
   * run while it computes, so a time measured in here would be wrong. The load test times queries from outside.
   */
  proof(stepDeg: number, distNm: number, tags: Record<string, unknown> = {}): void {
    if (!this.held) {
      this.emit({ evt: "snap_proof", ...tags, ok: false, reason: "no_snapshot" });
      return;
    }
    const { snap, index } = this.held;
    const p = checkEveryPlace(snap.positions, (lat, lon, d) => index.within(lat, lon, d), stepDeg, distNm);
    this.emit({
      evt: "snap_proof",
      ...tags,
      ok: p.sum === p.positions && p.mismatched === 0,
      step_deg: stepDeg,
      dist_nm: distNm,
      age_ms: this.deps.now() - snap.nowMs,
      places: p.places,
      occupied: p.occupied,
      positions: p.positions,
      sum: p.sum,
      ctl_overlap_sum: p.overlapSum,
      hits: p.hits,
      mismatched: p.mismatched,
      ctl_short_mismatched: p.shortMismatched,
      with_type: snap.withType,
      with_type_name: snap.withTypeName,
    });
  }

  private proofHeaders(): Record<string, string> {
    const h: Record<string, string> = { "Content-Type": "application/json", "Cache-Control": "no-store" };
    h["x-snap-colo"] = this.colo ?? "unknown";
    if (this.held) {
      h["x-snap-fb-ms"] = String(this.held.fbMs);
      h["x-snap-now"] = String(this.held.snap.nowRaw);
    }
    return h;
  }

  /** A point query in adsb.fi's own shape: `{ac, now, total}`, each aircraft with its great-circle `dst` in NM. */
  answerPoint(lat: number, lon: number, distNm: number): Response {
    if (!(lat >= -90 && lat <= 90 && lon >= -180 && lon <= 180 && distNm > 0 && distNm <= MAX_DIST_NM)) {
      return new Response(JSON.stringify({ error: "bad_query" }), { status: 400, headers: this.proofHeaders() });
    }
    if (!this.held) return new Response(JSON.stringify({ error: "no_snapshot" }), { status: 503, headers: this.proofHeaders() });
    const ac = this.near(this.held, lat, lon, distNm);
    return new Response(JSON.stringify({ ac, now: this.held.snap.nowRaw, total: ac.length }), { headers: this.proofHeaders() });
  }

  /** The website's answer (site.ts): the same aircraft a point query gives, at the page's one fixed radius. */
  answerSite(lat: number, lon: number): SiteAnswer {
    if (!isPlace(lat, lon)) return { ok: false, error: "bad_place" };
    if (!this.held) return { ok: false, error: "no_snapshot" };
    const { snap } = this.held;
    const ac = this.near(this.held, lat, lon, SITE_DIST_NM);
    return { ok: true, ac, now: snap.nowRaw, nowMs: snap.nowMs, ageMs: this.deps.now() - snap.nowMs, total: ac.length };
  }

  private near(held: Held, lat: number, lon: number, distNm: number): (HeldAircraft & { dst: number })[] {
    const hits = held.index.within(lat, lon, distNm);
    hits.sort((a, b) => a.distNm - b.distNm);
    return hits.map(({ item, distNm: d }) => ({ ...item, dst: Math.round(d * 1000) / 1000 }));
  }

  /** The every-location proof (plan Amendment 1), counts only: no coordinate leaves, cells are indices. */
  answerCells(stepDeg: number): Response {
    if (!(stepDeg >= 1 && stepDeg <= 90 && Number.isInteger(180 / stepDeg) && Number.isInteger(360 / stepDeg))) {
      return new Response(JSON.stringify({ error: "bad_step" }), { status: 400, headers: this.proofHeaders() });
    }
    if (!this.held) return new Response(JSON.stringify({ error: "no_snapshot" }), { status: 503, headers: this.proofHeaders() });
    const c = worldCellCounts(this.held.snap.positions, stepDeg);
    const body = {
      step: stepDeg,
      now: this.held.snap.nowRaw,
      positions: c.positions,
      sum: c.sum,
      agree: c.sum === c.positions,
      cells_with_aircraft: c.cellsWithAircraft,
      counts: Object.fromEntries([...c.cells.entries()].sort((a, b) => a[0] - b[0])),
    };
    return new Response(JSON.stringify(body), { headers: this.proofHeaders() });
  }
}

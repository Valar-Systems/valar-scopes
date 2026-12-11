/**
 * routes-poll.ts -- the read-after-write rule's one home (the owner, 2026-12-08: "the check should wait for exactly that
 * value, up to a fixed time limit ... a slow answer is a wait and not a stop"). Registration:
 * _handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md, POLL1-POLL4.
 *
 * KV is eventually consistent, and a key read shortly before its write can answer the OLD value (or a cached
 * not-found) for 60 s or more. So no single read after a write is evidence: every read-after-write site in the route
 * tools waits, through pollUntil, for the exact value it wrote, at most POLL.reads reads POLL.intervalMs apart, and
 * prints one `poll:` line either way (pollLine), so a slow store is a number in the log, never a hang and never silent.
 */
import { sleepSync } from "./exec-retry";

/** POLL1: reads at t = 0, 15, ..., 300 s -- a 300 s limit, about 5x the 62 s this repo measured on 2026-08-25. */
export const POLL = { intervalMs: 15_000, reads: 21 } as const;
/** The limit in whole seconds, as the refusals state it: the production limit, whatever the test seam does. */
export const POLL_LIMIT_S = ((POLL.reads - 1) * POLL.intervalMs) / 1000;

/**
 * POLL3, the test seam: ROUTES_POLL_INTERVAL_MS shortens the interval, and is read ONLY when ROUTES_KV_CLI (the fake KV)
 * is set, so FK1's refusal of the fake wherever a real credential is in reach covers it. It never changes POLL.reads,
 * so every attempt count a test predicts is the production count. A malformed value is refused, never coerced.
 */
export function pollIntervalMs(env: Record<string, string | undefined> = process.env): number {
  const seam = env.ROUTES_POLL_INTERVAL_MS;
  if (!env.ROUTES_KV_CLI || seam === undefined) return POLL.intervalMs;
  if (!/^\d{1,6}$/.test(seam)) throw new Error(`ROUTES_POLL_INTERVAL_MS must be a whole number of ms (got ${seam.length} characters)`);
  return Number(seam);
}

/** What the reads that did NOT satisfy a poll returned, by class. Over several keys these are key-reads, summed. */
export type ReadCounts = { older: number; absent: number; error: number };

export type Polled<T> =
  | { ok: true; value: T; attempt: number; seconds: number; seen: ReadCounts }
  | { ok: false; last: T | undefined; error: unknown; attempt: number; seconds: number; seen: ReadCounts };

/**
 * POLL1/POLL4: read until isExact(answer), at most POLL.reads times, sleeping the interval between reads. An answer
 * that is not exact (not-found, an older value) is a wait. A read that THROWS is not an answer: it is retried inside
 * the same reads, and if the LAST read threw, the timeout carries that error (the caller decides what it means).
 * A refusal that no copy written by this run could produce belongs inside `read`, which exits at once, as today.
 *
 * `classify` says what an answer that did not satisfy the poll was: an older value, a not-found or a read error. A read
 * that throws is counted as a read error here, so a classifier never sees it. The counts change nothing the poll does.
 */
export function pollUntil<T>(read: (attempt: number) => T, isExact: (answer: T) => boolean,
  opts: { intervalMs?: number; sleep?: (ms: number) => void; now?: () => number; classify?: (answer: T) => Partial<ReadCounts> } = {}): Polled<T> {
  const interval = opts.intervalMs ?? pollIntervalMs();
  const sleep = opts.sleep ?? sleepSync, now = opts.now ?? Date.now;
  const t0 = now();
  let last: T | undefined, error: unknown;
  const seen: ReadCounts = { older: 0, absent: 0, error: 0 };
  const tally = (c: Partial<ReadCounts>) => { seen.older += c.older ?? 0; seen.absent += c.absent ?? 0; seen.error += c.error ?? 0; };
  for (let attempt = 1; attempt <= POLL.reads; attempt++) {
    try {
      last = read(attempt); error = undefined;
      if (isExact(last)) return { ok: true, value: last, attempt, seconds: Math.round((now() - t0) / 1000), seen };
      if (opts.classify) tally(opts.classify(last));
    } catch (e) { error = e; tally({ error: 1 }); }
    if (attempt < POLL.reads) sleep(interval);
  }
  return { ok: false, last, error, attempt: POLL.reads, seconds: Math.round((now() - t0) / 1000), seen };
}

/** POLL2: the one line every poll prints, on success and on timeout. A separate line, so every older line keeps its bytes. */
export const pollLine = (site: string, outcome: string, p: { attempt: number; seconds: number }) =>
  `poll: ${site} ${outcome} on attempt ${p.attempt} after ${p.seconds}s`;

/**
 * A3 (2026-12-09): what the reads before that returned, as a line of its own, or null when the first read satisfied the
 * poll. Two refreshes each took five reads of a journal, and "on attempt 5" could not say whether the four before it
 * met an older copy, a cached not-found or an error. "reads" for one key; "rounds" where a round re-reads several.
 */
export function pollReads(site: string, unit: "reads" | "rounds", p: { ok: boolean; attempt: number; seen: ReadCounts }): string | null {
  const n = p.ok ? p.attempt - 1 : p.attempt;
  if (n === 0) return null;
  return `poll reads: ${site}: ${n} ${p.ok ? "earlier " : ""}${unit} (older value ${p.seen.older}, not found ${p.seen.absent}, read error ${p.seen.error})`;
}

/** pollReads, printed when there is something to say. Every poll site calls it right after its pollLine. */
export function logPollReads(site: string, unit: "reads" | "rounds", p: { ok: boolean; attempt: number; seen: ReadCounts }): void {
  const line = pollReads(site, unit, p);
  if (line !== null) console.log(line);
}

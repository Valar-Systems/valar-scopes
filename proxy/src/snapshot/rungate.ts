// The run gate: which run the snapshot holder obeys, and how a close reaches a holder that is already running.
//
// WHY IT EXISTS (Monday 14 December 2026). A close was a deploy whose config says SNAP_RUN "0". The new version's cron
// ran within a minute, but the holder instance already running kept the OLD environment, SNAP_RUN "1", in memory, and
// went on fetching every 5 s for 3 min 45 s until Cloudflare replaced it. A switch-off that waits on the platform's
// timing is not a switch-off.
//
// THE FIX. The cron is the part that always runs the newest version. On every tick it passes ITS run into the holder
// (acceptRun), the holder stores it, and every alarm reads the stored word before it fetches (gate). The holder fetches
// only when its own environment AND the stored word name the same open run. So a close reaches whichever instance is
// live at the next cron (at most a minute) plus one alarm (5 s), and a new instance started with SNAP_RUN "0" is closed
// whatever the store says. Nothing stored means closed: the safe direction.
//
// This file holds no Worker types, so its tests run anywhere (test/snapshot-rungate.test.ts).

export type Run = "1" | "b2" | "closed";

/** The storage key of the cron's word. */
export const RUN_KEY = "run";

/** Any value that is not exactly "1" or "b2" is a closed run. Never coerced into an open one. */
export function runOf(v: unknown): Run {
  return v === "1" || v === "b2" ? v : "closed";
}

/** The run the holder obeys: open only when its own environment AND the stored word name the SAME open run. */
export function effectiveRun(envRun: unknown, stored: unknown): Run {
  const e = runOf(envRun);
  return e !== "closed" && e === runOf(stored) ? e : "closed";
}

/** The slice of Durable Object storage the gate uses. */
export interface GateStorage {
  get<T>(key: string): Promise<T | undefined>;
  put<T>(key: string, value: T): Promise<void>;
  deleteAlarm(): Promise<void>;
}

/**
 * The cron's word, from the newest deployed version: store it. A closed word also deletes any pending alarm, so the loop
 * stops at once instead of at its next alarm. Returns the run that was stored.
 */
export async function acceptRun(storage: GateStorage, callerRun: unknown): Promise<Run> {
  const r = runOf(callerRun);
  await storage.put(RUN_KEY, r);
  if (r === "closed") await storage.deleteAlarm();
  return r;
}

/** What an alarm obeys, read fresh from storage every time. */
export async function gate(storage: GateStorage, envRun: unknown): Promise<Run> {
  return effectiveRun(envRun, await storage.get<string>(RUN_KEY));
}

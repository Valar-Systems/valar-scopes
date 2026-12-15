// The run gate (src/snapshot/rungate.ts): how a close reaches a snapshot holder that is already running.
//
// The case it exists for, Monday 14 December 2026: a close deploy (SNAP_RUN "0") at 10:16:14Z; the running instance kept
// SNAP_RUN "1" in memory and fetched every 5 s until ~10:20Z. Cloudflare's own record: 12 alarms a minute on the old
// version through 10:19, then one inert alarm on the new one. These tests pin the fix: the cron's word, stored, read on
// every alarm. G3c is the CONTROL: the check the gate replaces cannot see the close at all.
import { describe, expect, it } from "vitest";
import { type GateStorage, RUN_KEY, acceptRun, effectiveRun, gate, runOf } from "../src/snapshot/rungate";

/** One Durable Object's storage, shared by whichever instance is live, as Cloudflare's is. */
class MemStorage implements GateStorage {
  data = new Map<string, unknown>();
  alarm: number | null = null;
  deletes = 0;
  async get<T>(key: string): Promise<T | undefined> {
    return this.data.get(key) as T | undefined;
  }
  async put<T>(key: string, value: T): Promise<void> {
    this.data.set(key, value);
  }
  async deleteAlarm(): Promise<void> {
    this.alarm = null;
    this.deletes++;
  }
}

describe("snapshot run gate", () => {
  it("G1: only exactly \"1\" or \"b2\" is an open run; everything else is closed, never coerced open", () => {
    expect(runOf("1")).toBe("1");
    expect(runOf("b2")).toBe("b2");
    for (const v of ["0", "", " 1", "1 ", "B2", "true", "open", 1, true, null, undefined, {}]) expect(runOf(v)).toBe("closed");
  });

  it("G2: open only when the instance's environment AND the stored word name the SAME open run", () => {
    expect(effectiveRun("1", "1")).toBe("1");
    expect(effectiveRun("b2", "b2")).toBe("b2");
    expect(effectiveRun("1", "closed")).toBe("closed"); // the close reaching an old instance
    expect(effectiveRun("0", "1")).toBe("closed"); // a new instance started closed
    expect(effectiveRun("1", undefined)).toBe("closed"); // nothing stored: the safe direction
    expect(effectiveRun("1", "b2")).toBe("closed");
    expect(effectiveRun("b2", "1")).toBe("closed");
  });

  it("G3: Monday's case -- the close version's cron word stops an instance still holding SNAP_RUN \"1\"", async () => {
    const s = new MemStorage();
    const oldEnv = "1"; // the instance opened at 10:05Z keeps this in memory
    s.alarm = 1;
    expect(await acceptRun(s, "1")).toBe("1"); // the opening version's cron
    expect(await gate(s, oldEnv)).toBe("1"); // it fetches
    expect(s.alarm).toBe(1);
    expect(await acceptRun(s, runOf("0"))).toBe("closed"); // the CLOSE version's cron, a minute after the deploy
    expect(await gate(s, oldEnv)).toBe("closed"); // the old instance's next alarm fetches nothing
    expect(s.alarm).toBe(null); // and the pending alarm is gone at once
    expect(s.deletes).toBe(1);
    expect(s.data.get(RUN_KEY)).toBe("closed");
  });

  it("G3c CONTROL: the check the gate replaces (the instance's own environment alone) cannot see the close", async () => {
    const s = new MemStorage();
    await acceptRun(s, "1");
    await acceptRun(s, "closed");
    const envAlone = (env: string) => runOf(env) !== "closed"; // holder.ts before 14 Dec
    expect(envAlone("1")).toBe(true); // the old instance would go on fetching
    expect(await gate(s, "1")).toBe("closed"); // the gate does not
  });

  it("G4: a new instance started with SNAP_RUN \"0\" is closed even before the cron's word arrives", async () => {
    const s = new MemStorage();
    await acceptRun(s, "1"); // a stale open word from the last run
    expect(await gate(s, "0")).toBe("closed");
  });

  it("G5: garbage from a caller is stored as closed and deletes the alarm; it never opens a run", async () => {
    const s = new MemStorage();
    s.alarm = 7;
    for (const v of [undefined, "", "yes", 1, null]) {
      expect(await acceptRun(s, v)).toBe("closed");
      expect(await gate(s, "1")).toBe("closed");
    }
    expect(s.alarm).toBe(null);
  });

  it("G6: a close is not permanent: the next opening version's word opens it again", async () => {
    const s = new MemStorage();
    await acceptRun(s, "closed");
    expect(await gate(s, "1")).toBe("closed");
    await acceptRun(s, "1");
    expect(await gate(s, "1")).toBe("1");
  });

  it("G7: the bound -- after a close deploy, at most one cron (60 s) plus one alarm of fetches; the old way, until the platform replaces the instance", async () => {
    // Timeline in ms. Alarms every 5,000 from t=0; crons every 60,000 at an offset (Monday's ran at :53).
    // The close is deployed at CLOSE; from then on every cron carries "closed". The old instance (env "1") lives on
    // until REPLACED (Monday: ~225 s after the deploy).
    const run = async (useGate: boolean, CLOSE: number, CRON_OFFSET: number, REPLACED: number) => {
      const s = new MemStorage();
      await acceptRun(s, "1");
      let after = 0;
      const events: Array<[number, "cron" | "alarm"]> = [];
      for (let t = 0; t < CLOSE + 600_000; t += 5_000) events.push([t, "alarm"]);
      for (let t = CRON_OFFSET; t < CLOSE + 600_000; t += 60_000) events.push([t, "cron"]);
      events.sort((a, b) => a[0] - b[0] || (a[1] === "cron" ? -1 : 1));
      for (const [t, kind] of events) {
        const env = t < CLOSE + REPLACED ? "1" : "0"; // the live instance's own environment
        if (kind === "cron") await acceptRun(s, t >= CLOSE ? "closed" : "1");
        else {
          const open = useGate ? (await gate(s, env)) !== "closed" : runOf(env) !== "closed";
          if (open && t >= CLOSE) after++;
        }
      }
      return after;
    };
    let worst = 0;
    for (const off of [0, 7_000, 53_000]) for (const close of [0, 1_000, 30_000, 59_999]) {
      worst = Math.max(worst, await run(true, 300_000 + close, off, 225_000));
    }
    expect(worst).toBeLessThanOrEqual(13); // 60 s / 5 s + the alarm in flight
    // CONTROL: the env-only check fetches until the instance is replaced -- Monday's 3 min 45 s is ~45 fetches.
    expect(await run(false, 300_000, 53_000, 225_000)).toBeGreaterThanOrEqual(44);
  });
});

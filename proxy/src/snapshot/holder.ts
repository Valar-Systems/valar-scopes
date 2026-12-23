// The snapshot holder: the ONE Durable Object that fetches adsb.fi's worldwide snapshot, holds it, and answers point
// queries for the staging and production proxies (snapshot build plan, sections 1-2). The logic is SnapshotCore
// (core.ts); this file only wires it to the Durable Object's alarm and fetch.
//
// THE LOOP, and why it cannot double the agreed rate:
//   - alarm() arms a SAFETY alarm at start + interval BEFORE it fetches, so a holder that dies mid-fetch still cannot
//     be woken sooner than the agreed interval after its last start;
//   - an alarm that fires while a fetch is still running returns at once (SnapshotCore.isInFlight): the running tick
//     re-arms when it finishes, at max(start + interval, end);
//   - alarm() never throws, so Cloudflare's retry of a failed alarm handler can never add a fetch;
//   - it fetches only while a run is open (SNAP_RUN "1" steady, or "b2" the scripted first staging fetch) and the key
//     and the URL are present. Otherwise the alarm is not re-armed and nothing is fetched (plan section 1).
//   - "open" is decided by the RUN GATE (rungate.ts), read from storage on every alarm: the cron passes the newest
//     version's run in on every tick, so a close reaches an instance still running the old environment within a
//     minute. Before 14 Dec it read this.env alone, and a close took 3 min 45 s to bite.
//
// B2 (b2plan.ts) is walked by THIS holder, one step per alarm, B2_SPACING_MS apart. A control step is fetched by the
// control holder (a second instance of this class, created outside Europe) through probeOnce(), so the request leaves
// from the control's location; it is never given an alarm, so it never fetches on its own.

import { DurableObject } from "cloudflare:workers";
import { USER_AGENT } from "../upstreams/types";
import { B2_PLAN, B2_SPACING_MS, PROOF_AFTER_STEP, PROOF_DIST_NM, PROOF_STEP_DEG } from "./b2plan";
import { type EncodingVariant, SnapshotCore, effectiveIntervalMs } from "./core";
import { type Run, acceptRun, gate, runOf } from "./rungate";
import type { SiteAnswer } from "./site";

export interface SnapshotEnv {
  HOLDER: DurableObjectNamespace<SnapshotHolderDO>;
  /** The owner enters it in the dashboard (plan section 4). Never in a file, never logged. */
  ADSBFI_SNAPSHOT_KEY?: string;
  /** The snapshot endpoint: set at the B1 deploy, never written in the repo (it comes from the owner's format doc). */
  SNAP_URL?: string;
  /** "1" steady loop; "b2" the scripted first staging fetch; anything else keeps the holder from fetching. */
  SNAP_RUN?: string;
  SNAP_INTERVAL_MS?: string;
}

export type HolderState =
  | "armed"
  | "running"
  | "b2_armed"
  | "b2_done"
  | "inert_run_closed"
  | "inert_no_key"
  | "inert_no_url";

/** The control holder for B2 only: outside Europe on purpose (plan section 2). */
export const CONTROL_NAME = "world-na-ctl";
export const CONTROL_HINT: DurableObjectLocationHint = "enam";

const POINT_PATH = /^\/v3\/lat\/(-?\d+(?:\.\d+)?)\/lon\/(-?\d+(?:\.\d+)?)\/dist\/(\d+(?:\.\d+)?)$/;
const CELLS_PATH = /^\/cells\/(\d+)$/;
const B2_KEY = "b2k";

export class SnapshotHolderDO extends DurableObject<SnapshotEnv> {
  private readonly core = new SnapshotCore({
    fetch: (url, init) => fetch(url, init),
    now: () => Date.now(),
    log: (line) => console.log(JSON.stringify(line)),
    userAgent: USER_AGENT,
  });

  /** The key and the URL: presence only. */
  private missing(): "inert_no_key" | "inert_no_url" | null {
    if (!this.env.ADSBFI_SNAPSHOT_KEY) return "inert_no_key";
    if (!this.env.SNAP_URL) return "inert_no_url";
    return null;
  }

  /** The main holder's check: the run gate (stored word AND own environment), then the key and the URL. */
  private async inert(): Promise<{ run: Run; why: "inert_run_closed" | "inert_no_key" | "inert_no_url" | null }> {
    const run = await gate(this.ctx.storage, this.env.SNAP_RUN);
    return { run, why: run === "closed" ? "inert_run_closed" : this.missing() };
  }

  private cfg(intervalMs: number) {
    return { url: this.env.SNAP_URL, key: this.env.ADSBFI_SNAPSHOT_KEY, intervalMs };
  }

  /**
   * Called by the Worker's cron on the main holder, with the cron's own run (the newest version's). Stores that word
   * (a closed word also deletes the pending alarm), then arms the loop if the gate says open and nothing is armed.
   * Called with no run (the proxies' /ensure path), it changes nothing stored and only reports.
   */
  async ensure(callerRun?: string): Promise<HolderState> {
    if (callerRun !== undefined) await acceptRun(this.ctx.storage, callerRun);
    const { run, why } = await this.inert();
    if (why) return why;
    if (this.core.isInFlight) return "running";
    if (run === "b2") {
      const k = (await this.ctx.storage.get<number>(B2_KEY)) ?? 0;
      if (k >= B2_PLAN.length) return "b2_done";
      if ((await this.ctx.storage.getAlarm()) === null) await this.ctx.storage.setAlarm(Date.now());
      return "b2_armed";
    }
    if ((await this.ctx.storage.getAlarm()) === null) await this.ctx.storage.setAlarm(Date.now());
    return "armed";
  }

  async alarm(): Promise<void> {
    try {
      // The gate is read from storage on EVERY alarm: this is where a close reaches an instance that still holds the
      // old environment. Closed or missing a key/URL: delete any pending alarm and stop; nothing is fetched.
      const { run, why } = await this.inert();
      if (why) {
        await this.ctx.storage.deleteAlarm();
        return;
      }
      if (this.core.isInFlight) return;
      if (run === "b2") return await this.b2Step();
      const interval = effectiveIntervalMs(this.env.SNAP_INTERVAL_MS);
      await this.ctx.storage.setAlarm(Date.now() + interval);
      const r = await this.core.tick(this.cfg(interval));
      if (r.next !== null) await this.ctx.storage.setAlarm(r.next);
    } catch (err) {
      console.log(JSON.stringify({ evt: "snap_alarm", ok: false, err: err instanceof Error ? err.name : "unknown" }));
    }
  }

  private async b2Step(): Promise<void> {
    const k = (await this.ctx.storage.get<number>(B2_KEY)) ?? 0;
    if (k >= B2_PLAN.length) return;
    await this.ctx.storage.put(B2_KEY, k + 1); // advance first: a step is never repeated
    const start = Date.now();
    await this.ctx.storage.setAlarm(start + B2_SPACING_MS); // safety: never sooner than the spacing
    const step = B2_PLAN[k];
    const tags = { run: "b2", step: k, role: step.role };
    // "anchor" first: it is the only member TS can narrow by one comparison ("eu" | "ctl" share a member).
    if (step.role === "anchor") {
      await this.core.anchor(step.url, tags);
    } else if (step.role === "eu") {
      await this.core.tick(this.cfg(effectiveIntervalMs(this.env.SNAP_INTERVAL_MS)), step.encoding, tags);
      if (k === PROOF_AFTER_STEP) this.core.proof(PROOF_STEP_DEG, PROOF_DIST_NM, { run: "b2" });
    } else {
      const ctl = this.env.HOLDER.get(this.env.HOLDER.idFromName(CONTROL_NAME), { locationHint: CONTROL_HINT });
      await ctl.probeOnce(step.encoding, k);
    }
    if (k + 1 >= B2_PLAN.length) {
      await this.ctx.storage.deleteAlarm();
      console.log(JSON.stringify({ evt: "snap_b2_done", steps: B2_PLAN.length }));
    } else {
      await this.ctx.storage.setAlarm(Math.max(start + B2_SPACING_MS, Date.now()));
    }
  }

  /**
   * B2's control step, on the control holder: one fetch from here, never an alarm, nothing kept in storage. The control
   * holder never receives the cron's word (only the main holder does), so it checks its own environment alone; it is
   * only ever called by the main holder's b2Step, which has passed the gate first.
   */
  async probeOnce(encoding: EncodingVariant, step: number): Promise<void> {
    if (runOf(this.env.SNAP_RUN) === "closed" || this.missing()) return;
    await this.core.tick(this.cfg(effectiveIntervalMs(this.env.SNAP_INTERVAL_MS)), encoding, { run: "b2", step, role: "ctl" });
  }

  /** The website's question, asked through SiteReader (worker.ts). Reads the held picture; never fetches. */
  async nearby(lat: number, lon: number): Promise<SiteAnswer> {
    return this.core.answerSite(lat, lon);
  }

  async fetch(request: Request): Promise<Response> {
    const url = new URL(request.url);
    if (request.method !== "GET") return new Response("method not allowed", { status: 405 });
    if (url.pathname === "/ensure") return new Response(await this.ensure());
    const p = POINT_PATH.exec(url.pathname);
    if (p) return this.core.answerPoint(Number(p[1]), Number(p[2]), Number(p[3]));
    const c = CELLS_PATH.exec(url.pathname);
    if (c) return this.core.answerCells(Number(c[1]));
    return new Response("not found", { status: 404 });
  }
}

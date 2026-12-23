// blipscope-snapshot: the Worker around the one snapshot holder (snapshot build plan; config snapshot.wrangler.toml).
//
// It has no route and no workers.dev URL. The only ways in are a service binding from our own proxies (fetch), one from
// our own website (SiteReader, which can ask one question and nothing else) and its own cron (scheduled), which keeps the holder's loop armed while a run is open and logs one line saying which state
// it found, so "not fetching" always says why (closed run, no key, no URL) instead of being silence.
//
// The worker's fetch reaches only the MAIN holder. The B2 control holder (holder.ts, CONTROL_NAME) is addressed by
// the main holder alone, during B2, so no caller can ever query or wake it.
//
// PLACEMENT (plan section 2): the holder is created with a locationHint on its first get(). A Durable Object never
// moves, so a hint that lands in the wrong place is answered by a NEW name (world-eu-2, "weur"), never a retry.

import { WorkerEntrypoint } from "cloudflare:workers";
import { type HolderState, type SnapshotEnv, SnapshotHolderDO } from "./holder";
import { runOf } from "./rungate";
import { type SiteAnswer, askHolder } from "./site";

export { SnapshotHolderDO };

export const HOLDER_NAME = "world-eu-1";
export const HOLDER_HINT: DurableObjectLocationHint = "eeur";

function holder(env: SnapshotEnv) {
  return env.HOLDER.get(env.HOLDER.idFromName(HOLDER_NAME), { locationHint: HOLDER_HINT });
}

/** What the website's Worker binds to. It reaches `nearby` alone: not fetch, not the cells, not the control holder. */
export class SiteReader extends WorkerEntrypoint<SnapshotEnv> {
  async nearby(lat: unknown, lon: unknown): Promise<SiteAnswer> {
    return askHolder(holder(this.env), lat, lon);
  }
}

export default {
  async fetch(request: Request, env: SnapshotEnv): Promise<Response> {
    return holder(env).fetch(request);
  },

  async scheduled(_controller: ScheduledController, env: SnapshotEnv): Promise<void> {
    // The cron always runs the NEWEST deployed version, so it carries the run word into the holder on every tick
    // (rungate.ts). That is how a close reaches an instance still running an older environment, within a minute.
    const run = runOf(env.SNAP_RUN);
    let state: HolderState | "error";
    try {
      state = await holder(env).ensure(run);
    } catch {
      state = "error";
    }
    // Presence as booleans only, never a value or a length: B1 reads key_present to confirm the owner's entry landed
    // while the run is still closed (the state alone would say inert_run_closed either way).
    console.log(
      JSON.stringify({
        evt: "snap_tick",
        state,
        run,
        key_present: Boolean(env.ADSBFI_SNAPSHOT_KEY),
        url_present: Boolean(env.SNAP_URL),
      }),
    );
  },
} satisfies ExportedHandler<SnapshotEnv>;

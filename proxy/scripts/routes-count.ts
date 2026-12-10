/**
 * routes-count.ts -- CNT3 of the read-after-write fix (_handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md,
 * section 4; the owner, 2026-12-08: "The report prints counts read back after the writes, never the planned ones").
 *
 *   npx tsx scripts/routes-count.ts --env <staging|production> --plan <the writer's --out-plan file>
 *
 * Reads the planned keys back through the verify's own reader and counts two things only: `held`, the planned writes
 * that read their new value, and `gone`, the planned deletes that read the answer's own not-found (a key the answer does
 * not mention is not counted as gone: a short answer is not "not found"). A stale copy can only UNDER-count (it is
 * older), so the count is read in rounds until two rounds in a row agree, up to the poll limit. Counts only, never a key.
 * Exit 0 with a `read-back count: held N, gone M ...` line; exit 1 with `read-back count: FAILED (...)` and no counts.
 */
import { existsSync, readFileSync } from "node:fs";
import { fk1Refusal } from "./routes-fk1";
import { bulkGet } from "./routes-kvread";
import { POLL, POLL_LIMIT_S, pollIntervalMs } from "./routes-poll";
import { tmpDir } from "./routes-tmp";
import { sleepSync } from "./exec-retry";

const KV_CLI = process.env.ROUTES_KV_CLI ?? "scripts/wrangler-run.mjs";
const argv = process.argv.slice(2);
const val = (f: string) => { const i = argv.indexOf(f); return i >= 0 ? argv[i + 1] : undefined; };
const env = val("--env"), planPath = val("--plan");
// A function DECLARATION, not a const arrow: TypeScript's control-flow analysis ends a path at a `never` call only when
// the callee is explicitly typed, so `catch { fail(...) }` must end here for `plan` below to read as assigned (TS2454).
function fail(why: string): never { console.log(`read-back count: FAILED (${why})`); process.exit(1); }
if ((env !== "staging" && env !== "production") || !planPath || argv.length !== 4) fail("usage: --env <staging|production> --plan <file>");
const fk1 = process.env.ROUTES_KV_CLI ? fk1Refusal(process.env, env as string, existsSync) : null;
if (fk1) fail("FK1: the fake KV is refused where a real credential is in reach");

let plan: { v?: number; env?: string; writes?: Record<string, string>; deletes?: string[] };
try { plan = JSON.parse(readFileSync(planPath as string, "utf8")) as typeof plan; } catch { fail("the plan does not parse"); }
if (plan.v !== 1 || plan.env !== env || typeof plan.writes !== "object" || plan.writes === null || !Array.isArray(plan.deletes)) {
  fail("the plan is not a v1 plan for this environment");
}
const writes = plan.writes as Record<string, string>, deletes = plan.deletes as string[];
const keys = [...Object.keys(writes), ...deletes];
const tmp = tmpDir("routes-count-");

const round = (): { held: number; gone: number } => {
  let got: Map<string, string | null>;
  try { got = bulkGet(keys, env as string, tmp, KV_CLI); }
  catch (e) { const s = (e as { status?: number }).status; return fail(`the read failed${s === undefined ? "" : `, exit ${s}`}`); }
  return {
    held: Object.entries(writes).filter(([k, v]) => got.get(k) === v).length,
    gone: deletes.filter((k) => got.get(k) === null).length,
  };
};

const interval = pollIntervalMs(), t0 = Date.now();
let last = round(), rounds = 1, settled = false;
while (rounds < POLL.reads && Date.now() - t0 < POLL_LIMIT_S * 1000) {
  sleepSync(interval);
  const next = round(); rounds++;
  if (next.held === last.held && next.gone === last.gone) { settled = true; last = next; break; }
  last = next;
}
if (!settled) console.log(`read-back count: not settled at ${POLL_LIMIT_S} s`);
console.log(`read-back count: held ${last.held}, gone ${last.gone} (${settled ? `two reads agree, round ${rounds}` : `the last of ${rounds} rounds`})`);

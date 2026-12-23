/**
 * verify-routes.ts -- prove every route key the mirror claims to have written is
 * actually in KV, and report it PER SHARD.
 *
 *   npm run verify:routes -- --env staging --file sd.tar.gz
 *
 * ============================================================================
 * WHY A SEPARATE TOOL, WHEN THE INGEST ALREADY CHECKS ITSELF
 *
 * The ingest's checks are real but small, and their weakness is specific:
 *
 *   written=619103   is the tally of chunks the CLI ACCEPTED, not keys that
 *                    exist. A silently dropped 10,000-key chunk still
 *                    increments it, because the increment happens on a
 *                    zero exit status.
 *   sample 12/12     is 0.002% of the set, on a fixed stride. Any given
 *                    dropped chunk has roughly a 1-in-60 chance of holding a
 *                    sampled key.
 *
 * Both pass against a load missing an entire chunk. So this enumerates the
 * WHOLE `rt:` namespace from the API and diffs it against the keys the corpus
 * says should exist -- authoritative on both sides, no sampling anywhere.
 *
 * PER SHARD, BECAUSE THAT IS WHERE A GAP WILL LIVE. A dropped chunk is 10,000
 * CONSECUTIVE keys, and pairs are built shard by shard in sorted order, so a
 * gap lands inside a handful of adjacent airlines. Reported globally that is
 * "98.4% present" -- a number comfortable enough to wave through. Reported per
 * shard it is a few airlines at 0% and everything else at 100%, which cannot be
 * waved through. Same asymmetry this project keeps meeting: a global percentage
 * buries a concentrated failure, and concentrated is how real failures arrive.
 */
import { execSync } from "node:child_process";
import { createHash } from "node:crypto";
import { existsSync, mkdtempSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { isGenuineSelfLoop, routeEndpoints } from "./routerule";
import { fk1Refusal } from "./routes-fk1";
import { MIRROR_KEY } from "./routes-guards";
import { bulkGet as readBulk } from "./routes-kvread";
import { logPollReads, pollLine, pollUntil } from "./routes-poll";
import { sweepAtStart, tmpDir } from "./routes-tmp";
import { q, sh } from "./shquote";

const TARBALL = "https://codeload.github.com/vradarserver/standing-data/tar.gz/refs/heads/main";
/** Every KV call goes through the helper. ROUTES_KV_CLI is for TESTS ONLY (the writer's same hook; FK1 below). */
const KV_CLI = process.env.ROUTES_KV_CLI ?? "scripts/wrangler-run.mjs";
const MADE_UP = "rt:ZZQQQQQX"; // GR10a: a key nobody writes, which must read null

// Temp dirs: tmpDir() removes them on every exit, and sweepAtStart() clears a killed run's (routes-tmp.ts, shared).
/** THE value comparison, byte for byte. The GR10m control calls it too, so the control and the check share one path. */
const same = (expected: string, got: string | null | undefined) => got === expected;

interface Args {
  env?: string;
  file?: string;
  checkValues?: string;
  expectAbsent?: string;
  receipt?: string;
  outMissing?: string;
}

function parseArgs(argv: string[]): Args {
  const a: Args = {};
  for (let i = 0; i < argv.length; i++) {
    if (argv[i] === "--env") a.env = argv[++i];
    else if (argv[i] === "--file") a.file = argv[++i];
    else if (argv[i] === "--check-values") a.checkValues = argv[++i];
    else if (argv[i] === "--expect-absent") a.expectAbsent = argv[++i];
    else if (argv[i] === "--receipt") a.receipt = argv[++i];
    else if (argv[i] === "--out-missing") a.outMissing = argv[++i];
  }
  return a;
}

/** `kv bulk get` through the helper: the ONE reader the route tools share (routes-kvread.ts, docs/route-weekly-code.md
 *  2q), so the writer's backup and this verify can never read a value two ways. */
const bulkGet = (keys: string[], env: string, tmp: string) => readBulk(keys, env, tmp, KV_CLI);

/**
 * Quote-aware CSV split -- the same one ingest-routes.ts uses, and it must stay
 * the same one. If this file parsed the corpus differently from the writer, the
 * diff would report failures that are really disagreements between two parsers,
 * which is worse than no check at all.
 */
function splitCsvLine(line: string): string[] {
  const out: string[] = [];
  let cur = "";
  let inQuotes = false;
  for (let i = 0; i < line.length; i++) {
    const c = line[i] as string;
    if (inQuotes) {
      if (c === '"') {
        if (line[i + 1] === '"') { cur += '"'; i++; }
        else inQuotes = false;
      } else cur += c;
    } else if (c === '"') inQuotes = true;
    else if (c === ",") { out.push(cur); cur = ""; }
    else cur += c;
  }
  out.push(cur);
  return out;
}

function rows(text: string): Record<string, string>[] {
  const lines = text.replace(/^﻿/, "").split(/\r?\n/).filter((l) => l.trim().length > 0);
  if (lines.length < 2) return [];
  const head = splitCsvLine(lines[0] as string);
  const out: Record<string, string>[] = [];
  for (let i = 1; i < lines.length; i++) {
    const cells = splitCsvLine(lines[i] as string);
    const rec: Record<string, string> = {};
    head.forEach((h, j) => (rec[h.trim()] = (cells[j] ?? "").trim()));
    out.push(rec);
  }
  return out;
}

function csvFiles(dir: string, out: string[] = []): string[] {
  for (const name of readdirSync(dir)) {
    const p = join(dir, name);
    if (statSync(p).isDirectory()) csvFiles(p, out);
    else if (name.toLowerCase().endsWith(".csv")) out.push(p);
  }
  return out;
}

async function main() {
  const args = parseArgs(process.argv.slice(2));
  if (!args.env) {
    console.error("usage: --env <staging|production> [--file sd.tar.gz]");
    process.exit(2);
  }
  // FK1 (docs/route-weekly-code.md, section 2e): the fake KV never stands in for real KV where a real credential is in
  // reach. One rule, shared with the writer (routes-fk1.ts).
  sweepAtStart(["verify-"]); // a killed run's leftovers, older than 6 h and only ours (routes-tmp.ts)
  const fk1 = process.env.ROUTES_KV_CLI ? fk1Refusal(process.env, args.env, existsSync) : null;
  if (fk1) {
    console.error(`REFUSING (FK1): ROUTES_KV_CLI is a test-only stand-in for KV, and it is not allowed here: ${fk1}.`);
    process.exit(2);
  }
  // RCP1: a stale receipt never survives this run. It is written again only on a full PASS, at the very end.
  if (args.receipt && existsSync(args.receipt)) rmSync(args.receipt);

  const tmp = tmpDir("verify-");
  const tarPath = args.file ?? join(tmp, "sd.tar.gz");
  if (!args.file) {
    execSync(`curl -sL --max-time 300 ${q(TARBALL)} -o ${q(sh(tarPath))}`, { stdio: "inherit" });
  }
  execSync(`tar xzf ${q(sh(tarPath))} -C ${q(sh(tmp))} --force-local`, { stdio: "inherit" });
  const rootDirs = readdirSync(tmp).filter((d) => d.startsWith("standing-data-"));
  const root = join(tmp, rootDirs[0] as string);
  const sourceCommit = (rootDirs[0] as string).slice("standing-data-".length);

  // The writer's run files (W2): their facts must agree with each other, with --env, and with this source.
  type RunFile = Record<string, unknown> & { env?: string; sourceCommit?: string; prevMetaSha256?: string };
  const readRun = (p?: string): RunFile | null => (p ? JSON.parse(readFileSync(p, "utf8")) as RunFile : null);
  const wf = readRun(args.checkValues), df = readRun(args.expectAbsent);
  for (const [name, f] of [["--check-values", wf], ["--expect-absent", df]] as const) {
    if (!f) continue;
    if (f.env !== args.env || f.sourceCommit !== sourceCommit) {
      console.error(`REFUSING: the ${name} file is for another environment or source commit than this verify.`);
      process.exit(2);
    }
  }
  if (wf && df && (wf.prevMetaSha256 !== df.prevMetaSha256 || wf.sourceSha256 !== df.sourceSha256)) {
    console.error("REFUSING: the --check-values and --expect-absent files come from different runs.");
    process.exit(2);
  }

  // ---- what SHOULD be there, per shard ------------------------------------
  const expectedByShard = new Map<string, Set<string>>();
  const expectedAll = new Set<string>();
  // Values too, not just keys -- presence is not correctness.
  // `circular` records whether the SOURCE row was genuinely all-same, which is
  // what separates reality from a self-loop the rule manufactured.
  const expectedValues = new Map<string, { o: string; d: string; circular: boolean }>();
  for (const fp of csvFiles(join(root, "routes")).sort()) {
    const shard = sh(fp.slice(root.length + 1));
    const keys = new Set<string>();
    for (const r of rows(readFileSync(fp, "utf8"))) {
      const cs = (r["Callsign"] ?? "").toUpperCase();
      const codes = r["AirportCodes"] ?? "";
      if (!cs || !codes || codes.toLowerCase() === "unknown") continue;
      if (codes.split("-").filter((p) => p.length > 0).length < 2) continue;
      const legs = codes.split("-").filter((p) => p.length > 0);
      const [o, d] = routeEndpoints(legs);
      keys.add(`rt:${cs}`);
      expectedAll.add(`rt:${cs}`);
      expectedValues.set(`rt:${cs}`, { o, d, circular: isGenuineSelfLoop(legs) });
    }
    if (keys.size > 0) expectedByShard.set(shard, keys);
  }
  console.log(`expected: ${expectedByShard.size} shards, ${expectedAll.size} distinct keys`);

  // ---- what IS there: one authoritative enumeration ------------------------
  //
  // --prefix=rt: bounds this to route keys; the namespace also holds ac:, pa:,
  // tn:, mil:, ovr: and meta:. wrangler paginates internally, so this is one
  // command and several hundred API pages.
  console.log("enumerating the whole rt: namespace (several minutes) ...");
  const listed = execSync(
    ["node", KV_CLI, "kv", "key", "list", "--prefix=rt:", "--binding=ENRICH_KV",
      `--env=${args.env}`, "--remote"].join(" "),
    { encoding: "utf8", stdio: ["ignore", "pipe", "inherit"], maxBuffer: 512 * 1024 * 1024 },
  );
  // O3(a): each listed key carries `expiration` when it has a TTL (the real wrangler field, seen on 4.35.0's listings;
  // the fake KV reports it the same way). Read here from the listing this verify already makes: no extra KV call.
  type Listed = { name: string; expiration?: unknown };
  const listedKeys = JSON.parse(listed) as Listed[];
  const actual = new Set(listedKeys.map((k) => k.name));
  console.log(`actual:   ${actual.size} keys present under rt:`);

  // THE PROBE MUST PROVE IT CAN OBSERVE PRESENCE BEFORE ITS ABSENCES MEAN
  // ANYTHING. An empty or truncated listing is the single most likely shape of a
  // broken enumeration -- wrong directory, expired token, wrong binding -- and it
  // reports as "everything is missing", which reads as a catastrophe rather than
  // as a broken tool. Refuse to draw conclusions from a listing that returned
  // implausibly little.
  if (actual.size < expectedAll.size / 2) {
    console.error("");
    console.error(`REFUSING TO JUDGE: the listing returned ${actual.size} keys against`);
    console.error(`${expectedAll.size} expected. That is far more likely to be a broken`);
    console.error("enumeration than a half-empty namespace. Check the binding, the env and");
    console.error("the token before believing any coverage number from this run.");
    process.exit(2);
  }

  // ---- the diff, per shard -------------------------------------------------
  let missingTotal = 0;
  const allMissing: string[] = []; // F1: every missing key, for --out-missing (a local file, never printed)
  const badShards: { shard: string; have: number; want: number; sample: string[] }[] = [];
  for (const [shard, want] of expectedByShard) {
    const missing: string[] = [];
    for (const k of want) if (!actual.has(k)) missing.push(k);
    if (missing.length > 0) {
      missingTotal += missing.length;
      allMissing.push(...missing);
      badShards.push({ shard, have: want.size - missing.length, want: want.size, sample: missing.slice(0, 3) });
    }
  }

  console.log("");
  console.log("================ COVERAGE ================");
  console.log(`shards complete: ${expectedByShard.size - badShards.length}/${expectedByShard.size}`);
  console.log(`keys present:    ${expectedAll.size - missingTotal}/${expectedAll.size}`);
  if (missingTotal === 0) {
    console.log("RESULT: PASS -- every expected key present, in every shard");
  } else {
    console.log(`RESULT: FAIL -- ${missingTotal} keys missing across ${badShards.length} shard(s)`);
    // Worst first: a dropped chunk shows up as adjacent shards near 0%.
    badShards.sort((a, b) => a.have / a.want - b.have / b.want);
    for (const b of badShards.slice(0, 25)) {
      console.log(`  ${b.shard}: ${b.have}/${b.want} (${Math.round((100 * b.have) / b.want)}%)  e.g. ${b.sample.join(", ")}`);
    }
    if (badShards.length > 25) console.log(`  ... and ${badShards.length - 25} more shard(s)`);
  }

  // ---- VALUE assertion: origin must not equal destination ------------------
  //
  // Presence is not correctness. A key can be present, byte-identical to what
  // the writer produced, and still say the aircraft flew from Dallas to Dallas.
  //
  // That is not hypothetical -- it shipped to staging. The inherited multi-leg
  // rule took the first and last leg of "KDFW-KBUR-KDFW" and rendered DFW-DFW,
  // on 9,249 routes. Every coverage check passed, because every one of them
  // asked "is the key there" and none asked "is the value meaningful". It was
  // caught by eyeballing three AAL flight numbers in a disagreement sample,
  // which is not a process.
  //
  // A self-loop is the one route value that is provably wrong without needing a
  // second source to compare against -- no scheduled service departs and arrives
  // at the same airport -- so it is exactly the kind of thing a verifier should
  // assert rather than a human should notice.
  // A self-loop that traces to an all-same SOURCE row is reality -- 38 of them
  // are training circuits, test and positioning flights (CWL91 at RAF Cranwell,
  // CLX789 at Schiphol). Those pass, and the card renders them as a local flight.
  //
  // A self-loop the RULE manufactured from a row containing DISTINCT airports is
  // a bug and stays a hard failure. That is the case that caught DLH8985
  // (EGTE-EGTE-EGTE under rev 2, where legs[1] was also EGTE), and narrowing the
  // assertion must not blunt it.
  console.log("checking values (a self-loop must trace to a circular source row) ...");
  const manufactured: string[] = [];
  let circular = 0;
  for (const [shard, want] of expectedByShard) {
    for (const k of want) {
      const v = expectedValues.get(k);
      if (!v || !v.o || v.o !== v.d) continue;
      if (v.circular) { circular++; continue; }
      manufactured.push(`${k} = ${v.o}-${v.d}  [${shard}]`);
    }
  }
  if (manufactured.length > 0) {
    console.log("");
    console.log(`RESULT: FAIL -- ${manufactured.length} self-loop(s) NOT present in the source`);
    manufactured.slice(0, 15).forEach((x) => console.log(`  ${x}`));
    if (manufactured.length > 15) console.log(`  ... and ${manufactured.length - 15} more`);
    console.log("These rows contain distinct airports, so the RULE produced the self-loop.");
    console.log("See routeEndpoints() in scripts/routerule.ts and bump RULE_REV when fixing.");
    process.exit(1);
  }
  console.log(`values: 0 manufactured self-loops (${circular} genuine circular routes, which are real)`);

  // Keys under rt: the corpus does not expect. NOT a failure: adsbdb-era entries
  // are still aging out on their 24 h TTL, and an anchor's negative entry lives
  // here too. Stated rather than silently ignored, because a large number here
  // would mean something else is writing routes.
  let extra = 0;
  for (const k of actual) if (!expectedAll.has(k)) extra++;
  console.log(`extra keys under rt: not in the corpus: ${extra} (adsbdb-era TTL entries, anchors)`);
  // D3's waiver condition (docs/route-weekly-code.md 2o): leftover sentinels are inert, but counted on every verify, so
  // an accumulation is a reading rather than a silence. A count only, never a key, and never a failure.
  let sentinels = 0;
  for (const k of actual) if (/^rt:ZZ[0-9A-F]{5}S$/.test(k)) sentinels++;
  console.log(`sentinels: ${sentinels} leftover rt:ZZ sentinel key(s)`);
  // O3(a) (_handoffs/uk-data/o3a-verify-ttl-registration-20261201.md; the TTL'd rt: puts decision, 2026-12-01): a
  // mirror-shaped key IN THE CORPUS that carries a TTL is a doomed row. The Worker's runtime route cache (enrich.ts,
  // resolveRoute) put it over the mirror inside KV's propagation window, and it expires 24 h later -- after which no
  // weekly run re-puts it, because an unchanged key is never in a run's diff. So it FAILS the verify, before any
  // receipt. Outside the corpus such a key expires by itself and is counted only. A count line; the keys join the local
  // bad-keys file below and are never printed.
  const hasTtl = (k: Listed) => typeof k.expiration === "number" && k.expiration > 0;
  let ttlIn = 0, ttlOut = 0;
  const ttlKeys: string[] = [];
  for (const k of listedKeys) {
    if (!hasTtl(k) || !MIRROR_KEY.test(k.name)) continue;
    if (expectedAll.has(k.name)) { ttlIn++; ttlKeys.push(k.name); } else ttlOut++;
  }
  console.log(`ttl: mirror-shaped rt: keys with a TTL: ${ttlIn + ttlOut} (in the corpus ${ttlIn}, outside it ${ttlOut})`);
  // F1 (_handoffs/uk-data/repair-missing-registration-20261201.md): --out-missing lists the keys an attended
  // --repair-missing may put back -- every missing corpus key, and every TTL'd one (Q1) -- in a local file, written
  // whether this verify passes or not, never printed. metaSha256 hashes meta:routes read EXACTLY as the writer's
  // readMeta reads it (the same `kv key get` through the same helper; N2: key get and bulk get can differ by a byte), so
  // the writer's RM1 compares like with like and refuses a list made against another meta.
  if (args.outMissing) {
    const metaRaw = execSync(["node", KV_CLI, "kv", "key", "get", q("meta:routes"), "--binding=ENRICH_KV", `--env=${args.env}`, "--remote"].join(" "),
      { encoding: "utf8", stdio: ["ignore", "pipe", "pipe"], maxBuffer: 64 * 1024 * 1024 });
    writeFileSync(args.outMissing, JSON.stringify({
      v: 1, env: args.env, sourceCommit, metaSha256: createHash("sha256").update(metaRaw).digest("hex"),
      checkedAt: new Date().toISOString(), missing: [...allMissing].sort(), ttl: [...ttlKeys].sort(),
    }));
    console.log(`missing: ${allMissing.length} key(s), ttl: ${ttlKeys.length} key(s), listed in ${args.outMissing} (not printed)`);
  }

  // ---- W3: the values the run wrote, and the absence of what it deleted ---------------------------------------
  let valuesBad = 0, presentBad = 0;
  const bad: string[] = [...ttlKeys];
  if (wf || df) {
    // The controls first. A check that cannot fail, or cannot see absence, is not believed (#700's D2).
    const written = (wf?.written ?? {}) as Record<string, string>;
    const wKeys = Object.keys(written);
    if (wKeys.length > 0) {
      const k0 = wKeys[0] as string;
      const got0 = bulkGet([k0], args.env, tmp).get(k0);
      // The control goes through the SAME comparison as every value below, so a broken comparison breaks the control.
      const controlMismatches = same(`${written[k0]}#deliberately-wrong`, got0) ? 0 : 1;
      console.log(`CONTROL (GR10m): a known-correct key against a deliberately wrong value: ${controlMismatches} mismatch (must be exactly 1)`);
      if (controlMismatches !== 1) { console.error("REFUSING TO JUDGE: the value comparison cannot detect a mismatch."); process.exit(2); }
    } else if (wf) {
      // N5 (docs/route-weekly-code.md 4b): an empty written set used to skip GR10m and every value check WITHOUT A WORD.
      // A genuinely empty change (an upstream commit that touched no route) stays legitimate; it is now said.
      console.log("CONTROL (GR10m): NOT RUN -- the change wrote no key, so there is nothing to compare");
    }
    const madeUp = bulkGet([MADE_UP], args.env, tmp).get(MADE_UP);
    console.log(`CONTROL (GR10a): the made-up key reads ${madeUp === null ? "null" : "NOT null"} (must be null)`);
    if (madeUp !== null) { console.error("REFUSING TO JUDGE: the read cannot see absence."); process.exit(2); }
  }
  const kvEnv = args.env as string;
  if (wf) {
    const written = (wf.written ?? {}) as Record<string, string>;
    // RAW3 (the read-after-write fix, 2026-12-08): in ROUNDS over the keys not yet equal to their value, up to the
    // limit, because one read can answer an older copy. The `values:` line counts each key's LAST read. A read that
    // throws is retried; if the last one threw, it is thrown, as before.
    const got = new Map<string, string | null | undefined>();
    let left = Object.keys(written);
    const vp = pollUntil(() => {
      const g = bulkGet(left, kvEnv, tmp);
      for (const k of left) got.set(k, g.get(k));
      left = left.filter((k) => !same(written[k] as string, got.get(k)));
      return left.length;
    }, (n) => n === 0, { classify: () => {
      const absent = left.filter((k) => typeof got.get(k) !== "string").length;
      return { absent, older: left.length - absent };
    } });
    console.log(pollLine("values", vp.ok ? "matched" : "timeout", vp));
    logPollReads("values", "rounds", vp);
    if (!vp.ok && vp.error !== undefined) throw vp.error;
    let match = 0, absent = 0, mismatch = 0;
    for (const [k, v] of Object.entries(written)) {
      const g = got.get(k);
      if (same(v, g)) match++;
      else if (g === null || g === undefined) { absent++; bad.push(k); }
      else { mismatch++; bad.push(k); }
    }
    valuesBad = absent + mismatch;
    console.log(`values: checked ${Object.keys(written).length}, match ${match}, MISMATCH ${mismatch}, ABSENT ${absent}`);
  }
  if (df) {
    const deleted = (df.deleted ?? []) as string[];
    // RAW4 (the read-after-write fix, 2026-12-08): in ROUNDS over the keys still PRESENT, up to the limit -- a stale copy
    // of a deleted key answers its old value. The `absence:` line counts each key's LAST read.
    const got = new Map<string, string | null | undefined>();
    let left = deleted;
    const ap = pollUntil(() => {
      const g = bulkGet(left, kvEnv, tmp);
      for (const k of left) got.set(k, g.get(k));
      left = left.filter((k) => { const v = got.get(k); return v !== null && v !== undefined; });
      return left.length;
    }, (n) => n === 0, { classify: () => ({ older: left.length }) });   // what is left still answers its old value
    console.log(pollLine("absence", ap.ok ? "matched" : "timeout", ap));
    logPollReads("absence", "rounds", ap);
    if (!ap.ok && ap.error !== undefined) throw ap.error;
    let absent = 0;
    for (const k of deleted) { const g = got.get(k); if (g === null || g === undefined) absent++; else { presentBad++; bad.push(k); } }
    console.log(`absence: checked ${deleted.length}, absent ${absent}, PRESENT ${presentBad}`);
  }
  if (bad.length > 0) {
    const p = join(tmp, "verify-bad-keys.json");
    writeFileSync(p, JSON.stringify(bad));
    console.log(`the ${bad.length} failing key(s) are in a local file, not printed: ${p}`);
  }

  const pass = missingTotal === 0 && valuesBad === 0 && presentBad === 0 && ttlIn === 0;
  if (args.receipt) {
    const why = !pass ? "the verify did not PASS"
      : !wf || !df ? "a receipt needs both --check-values and --expect-absent"
      : wf.deletesRefused !== false ? "the run's deletes were refused, so no receipt may follow"
      : "";
    if (why || !wf || !df) console.log(`receipt: NOT written (${why})`);
    else {
      writeFileSync(args.receipt, JSON.stringify({
        v: 1, result: "PASS", env: args.env, sourceCommit,
        sourceSha256: createHash("sha256").update(readFileSync(tarPath)).digest("hex"),
        prevSourceCommit: wf.prevSourceCommit, prevMetaSha256: wf.prevMetaSha256,
        written: Object.keys((wf.written ?? {}) as object).length, deleted: ((df.deleted ?? []) as string[]).length,
        deletesRefused: false, readback: wf.readback, ...(typeof wf.sentinel === "string" ? { sentinel: wf.sentinel } : {}),
        // J7 (docs/route-weekly-code.md 2n): the journal the verified run left; --seal-only refuses if it has changed
        journalSha256: typeof wf.journalSha256 === "string" ? wf.journalSha256 : null,
        checkedAt: new Date().toISOString(),
      }));
      console.log("receipt: written");
    }
  }
  process.exit(pass ? 0 : 1);
}

main().catch((e) => {
  console.error(e);
  process.exit(1);
});

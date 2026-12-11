#!/usr/bin/env node
// sabotage-routes-weekly.mjs -- W8 (docs/route-weekly-code.md, sections 2g and 7): every recorded sabotage, replayed.
//
// THE BASELINE FIRST (the reviewer's ruling, after this driver's instrument failure #1 on 2026-11-14): every grader runs
// on the CLEAN tree and must read its full count before any plant. A grader that reads no rows, or the wrong count, is
// BLIND and STOPS the driver (exit 2): a grader that cannot start must never read as "red []", which is exactly how six
// npx-graded plants passed for nothing in the first run (execFileSync("npx") is ENOENT on Windows without a shell).
// So the graders run as `node node_modules/<pkg>/<bin>`: no npx, no shell, the same on Windows and Linux.
//
// Then each plant asserts its anchor appears EXACTLY once and that the file changed, runs its grader, compares the red
// set with the registered one EXACTLY, and restores the file from a byte copy checked by sha256. A plant that does not
// apply stops the driver.
//
//   cd proxy && node scripts/sabotage-routes-weekly.mjs                   exit 0 every set as registered, 1 off, 2 BLIND
//   cd proxy && node scripts/sabotage-routes-weekly.mjs --sabotage-blind  the driver's own sabotage: one grader pointed
//                                                                         at a missing binary; it must STOP, exit 2
//   ... --only <plant> --show-fail <id,...>   F1 (docs/route-weekly-code.md 2p): also PRINT the named rows' whole
//                                             `FAIL <id>: ...` lines from the planted run. Print-only: no set, grade or
//                                             exit code changes
import { execFileSync } from "node:child_process";
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";

const BLIND_SAB = process.argv.includes("--sabotage-blind");
const sha = (b) => createHash("sha256").update(b).digest("hex");
const run = (cmd, args, cwd = ".") => {
  try { return execFileSync(cmd, args, { cwd, encoding: "utf8", stdio: ["ignore", "pipe", "pipe"], maxBuffer: 64 << 20 }); }
  catch (e) { return `${e.stdout ?? ""}\n${e.stderr ?? ""}`; }
};
const NODE = process.execPath;
const TSX = BLIND_SAB ? "node_modules/tsx/dist/no-such-binary.mjs" : "node_modules/tsx/dist/cli.mjs";
const VITEST = "node_modules/vitest/vitest.mjs";
// On Windows `python3` can be the Store's stub, which fails every call (deploy.sh's CL10 finding): use `python` there.
const PY = process.platform === "win32" ? "python" : "python3";

// Each grader returns { ids, fails }: the row ids it read, and which were red. passFail also keeps the text, which only
// --show-fail reads (2p).
const passFail = (out) => ({
  ids: new Set([...out.matchAll(/^(?:PASS|FAIL) ([A-Za-z0-9-]+)/gm)].map((m) => m[1])),
  fails: new Set([...out.matchAll(/^FAIL (\S+?):/gm)].map((m) => m[1])),
  out,
});
// Instrument failure #2 (2026-11-14): vitest prints "✓ <file> > <describe> > RH1: ...", and two rows read
// "RH8 (control):", so the id is taken after the LAST "> ", up to a word boundary.
const vitest = (out) => {
  const o = out.replace(/\x1b\[[0-9;]*m/g, "");
  return { ids: new Set([...o.matchAll(/^\s+(?:✓|×) .*?> (RH\w+)\b/gm)].map((m) => m[1])),
    fails: new Set([...o.matchAll(/^\s+× .*?> (RH\w+)\b/gm)].map((m) => m[1])) };
};
const reconcileParse = (out) => {
  const m = out.match(/RC5-RC6 \(the real source\): [^\n]*red (?:\[([^\]]*)\]|none)/);
  return { ids: new Set(m ? ["RC5-RC6"] : []), fails: new Set(m && m[1] ? m[1].split(",").map((s) => s.trim().replace(/'/g, "")).filter(Boolean) : []) };
};
// The ids each selftest DECLARES, read from its own source (the reviewer's addition): the baseline compares SETS, so a
// parser that reads the right number of the wrong rows stops too.
const src = (p) => readFileSync(p, "utf8");
const all = (re, s) => new Set([...s.matchAll(re)].map((m) => m[1]));
const union = (...ss) => new Set(ss.flatMap((s) => [...s]));
const GRADERS = {
  // literal row("ID", ...) calls, plus G6's loop, which names its rows in [["GR7a", "rt:..."], ...] tuples, and M3's
  // signal loop, which names them in [["SG1", "SIGINT", 130], ...] tuples
  guards: { declared: () => { const s = src("scripts/routes-guards.selftest.mts"); return union(all(/\brow\("([A-Za-z0-9-]+)"/g, s), all(/\["(GR7[a-z])", "rt:/g, s), all(/\["(SG\d)", "SIG/g, s)); },
    read: () => passFail(run(NODE, [TSX, "scripts/routes-guards.selftest.mts"])) },
  writer: { declared: () => { const s = src("scripts/routes-writer.selftest.sh"); return union(all(/\b(?:ok|bad) ([A-Z][A-Za-z0-9-]*)\b/g, s), all(/^gr9 (GR9[a-z])\b/gm, s), all(/^un (UN\d)\b/gm, s), all(/^n6 (N6[a-z])\b/gm, s)); },
    read: () => passFail(run("bash", ["scripts/routes-writer.selftest.sh"])) },
  freeze: { declared: () => all(/\b(?:ok|bad) (FZC\d)\b/g, src("scripts/routes-freeze.selftest.sh")),
    read: () => passFail(run("bash", ["scripts/routes-freeze.selftest.sh"])) },
  runs: { declared: () => all(/\b(?:ok|bad) ([A-Z][A-Za-z0-9-]*)\b/g, src("scripts/routes-run.selftest.sh")),
    read: () => passFail(run("bash", ["scripts/routes-run.selftest.sh"])) },
  // F1 (--repair-missing): the repair selftest's rows -- its ok/bad/refused calls, plus RM3's loop, which names its rows
  // in "RM3-<case>:<key>" strings
  repair: { declared: () => { const s = src("scripts/routes-repair.selftest.sh"); return union(all(/\b(?:ok|bad|refused) ((?:RM|VM|SAW)[A-Za-z0-9-]*)\b/g, s), all(/"(RM3-[a-z]+):/g, s)); },
    read: () => passFail(run("bash", ["scripts/routes-repair.selftest.sh"])) },
  health: { declared: () => all(/\bit\("(RH\w+)\b/g, src("test/routes-health.test.ts")),
    read: () => vitest(run(NODE, [VITEST, "run", "test/routes-health.test.ts", "--reporter=verbose"])) },
  reconcile: { declared: () => new Set(["RC5-RC6"]),
    read: () => reconcileParse(run(PY, ["scripts/reconcile-fleet.selftest.py"], "..")) },
};
const same = (a, b) => a.size === b.size && [...a].every((x) => b.has(x));

// ---- the baseline: every grader, on the clean tree, reads EXACTLY its declared ids with nothing red -------------------
for (const [name, g] of Object.entries(GRADERS)) {
  const want = g.declared(), r = g.read();
  g.want = want;
  if (want.size === 0 || !same(r.ids, want) || r.fails.size > 0) {
    const missing = [...want].filter((x) => !r.ids.has(x)).length, extra = [...r.ids].filter((x) => !want.has(x)).length;
    console.log(`BASELINE ${name}: BLIND -- read ${r.ids.size} of ${want.size} declared ids (${missing} missing, ${extra} not declared), ${r.fails.size} red. STOPPING: no plant was applied.`);
    process.exit(2);
  }
  console.log(`BASELINE ${name}: ${r.ids.size} of ${want.size} declared ids, 0 red`);
}
if (BLIND_SAB) { console.log("--sabotage-blind: the baseline did NOT stop on a missing binary -- the driver is broken"); process.exit(1); }

const PLANTS = [
  { id: "S-GR9", file: "scripts/ingest-routes.ts", a: "  if (why.length > 0) refuse(1, `REFUSING (GR9)", b: "  if (false && why.length > 0) refuse(1, `REFUSING (GR9)", grade: "writer", want: ["GR9b", "GR9c", "GR9e", "GR9f", "GR9g"] },
  { id: "S-GR8", file: "scripts/ingest-routes.ts", a: '  console.log(`wrote ${writes.length} route keys${live ? " (+1 sentinel)" : ""}; deleted ${dels.length} (accepted by KV, not read back)`);', b: '  kvChunks("put", [{ key: META_KEY, value: "planted" }], env, tmp);\n  console.log(`wrote ${writes.length} route keys${live ? " (+1 sentinel)" : ""}; deleted ${dels.length} (accepted by KV, not read back)`);', grade: "writer", want: ["GR8", "RCP2", "UN1", "UN2", "UN3", "J1", "J2", "J3", "J4", "J5", "J7", "JR1", "UNDO1", "UNDO2", "UNDO3", "RS2", "J7w", "J7w-ctl", "SAW6", "SAW6b", "PR3"] },   // 2r: DERIVED from the code, NOT RUN (W8 runs once); A3: PR3 DERIVED (its seal then meets the planted meta and refuses before its poll)
  { id: "S-FK1", file: "scripts/routes-fk1.ts", a: "  for (const v of CREDENTIAL_VARS) if (env[v]) return `a real credential variable is set (${v})`;\n  const tf = env.BLIPSCOPE_TOKEN_FILE;\n  if (tf && exists(tf)) return", b: "  const tf = env.BLIPSCOPE_TOKEN_FILE;\n  if (false && tf && exists(tf)) return", grade: "guards", want: ["FK1d", "FK1e", "FK1f", "FK1h", "BL1", "BL2"] },
  { id: "S-VAL", file: "scripts/verify-routes.ts", a: "const same = (expected: string, got: string | null | undefined) => got === expected;", b: "const same = (expected: string, got: string | null | undefined) => true || got === expected;", grade: "writer", want: ["GR10m", "GR10a", "RCP2", "GR10", "GR11", "UN1", "UN2", "UN3", "J3", "J7", "JR1", "SN1", "SN1-ctl", "UNDO1", "RS2", "J7w", "J7w-ctl", "TT1", "TT2-b", "TT3-b", "TTc-b", "SAW4", "SAW5", "SAW6", "SAW6b", "PR3", "PR5", "PR6", "PR7"] },   // A3: PR3, PR5, PR6, PR7 DERIVED (each needs a --check-values verify to judge); raw-fix: SAW4, SAW5, SAW6, SAW6b DERIVED; 2p: SN1 and SN1-ctl added (the 15:55Z MISS stays on the record); 2r: UNDO1, RS2, J7w, J7w-ctl DERIVED, NOT RUN; O3(a) Amendment 2: TT1, TT2-b, TT3-b, TTc-b DERIVED (each grades a --check-values verify's exit, which S-VAL makes 2)
  { id: "S-RH9s", file: "src/routeshealth.ts", a: 'typeof sc === "string" && SOURCE_DATE.test(sc) && Number.isFinite(Date.parse(sc))', b: 'typeof sc === "string"', grade: "health", want: ["RH9s"] },
  { id: "S-TK1", file: "scripts/routes-token-check.ts", a: "if (days <= WARN_DAYS) return", b: "if (days < 0) return", grade: "guards", want: ["TK1a"] },
  { id: "S-FZ", file: "scripts/routes-guards.ts", a: "  return Date.parse(nowIso) < Date.parse(freezeUntil)", b: "  return false && Date.parse(nowIso) < Date.parse(freezeUntil)", grade: "guards", want: ["FZ1"] },
  { id: "S-FZC", file: "scripts/routes-freeze.ts", a: 'process.exit(v.action === "run" ? 0 : v.action === "skip" ? 4 : 1);', b: 'process.exit(v.action === "run" ? 0 : v.action === "skip" ? 0 : 1);', grade: "freeze", want: ["FZC1"] },
  { id: "S-SC4", file: "scripts/routes-notify.ts", a: 'No receipt, so no seal.",', b: 'No receipt, so no seal. First failing key: rt:QX00001.",', grade: "guards", want: ["SC4"] },
  { id: "S-SC2", file: "scripts/routes-env-check.ts", a: "    mainOnly = !!p && p.protected_branches === false", b: "    mainOnly = !!p || p.protected_branches === false", grade: "guards", want: ["SC2b", "SC2c"] },
  { id: "S-RR3", file: "scripts/routes-refresh-run.sh", a: "  verify || finish verify-fail\n", b: "  verify || true\n", grade: "runs", want: ["RR3"] },
  { id: "S-TMP", file: "scripts/routes-tmp.ts", a: "  for (const d of made) { try { rmSync(", b: "  for (const d of [] as string[]) { try { rmSync(", grade: "writer", want: ["TMP1"] },
  // (c), section 2i: the same plant graded by the guards selftest, whose SG rows share the cleanup M3 added
  { id: "S-TMP-G", file: "scripts/routes-tmp.ts", a: "  for (const d of made) { try { rmSync(", b: "  for (const d of [] as string[]) { try { rmSync(", grade: "guards", want: ["SG1", "SG2"] },
  { id: "S-SW", file: "scripts/routes-tmp.ts", a: "    if (nowMs - st.mtimeMs < STALE_MS) { out.kept++; continue; }", b: "    if (false && nowMs - st.mtimeMs < STALE_MS) { out.kept++; continue; }", grade: "guards", want: ["SW2", "SW5"] },
  { id: "S-RC6", file: "../scripts/reconcile-fleet.py", a: 'key.strip() in ("test-device", "ci-test-device")', b: 'key.strip() in ("test-device",)', grade: "reconcile", want: ["RC6"] },
  // D1 and J7 (docs/route-weekly-code.md 2n, re-registered 09:09Z before any run): the diff ignores the journal, under
  // both graders; and the seal's journal comparison disabled
  { id: "S-JN-W", file: "scripts/ingest-routes.ts", a: '  const pendingKeys = new Set(pend.kind === "current" ? pend.keys : []);', b: "  const pendingKeys = new Set<string>();", grade: "writer", want: ["J1", "J2", "J3", "J7", "J7w-ctl", "UNDO2", "N1a", "N1-ctl", "N6-ctl"] },   // 2r: J7w-ctl, UNDO2 DERIVED, NOT RUN; N1 Amendment 1: N1a, N1-ctl DERIVED (the pending line prints pendingKeys.size); N6 Amendment 1: N6-ctl DERIVED (the pending line prints pendingKeys.size)
  { id: "S-JN-R", file: "scripts/ingest-routes.ts", a: '  const pendingKeys = new Set(pend.kind === "current" ? pend.keys : []);', b: "  const pendingKeys = new Set<string>();", grade: "runs", want: ["RR6"] },
  { id: "S-J7", file: "scripts/ingest-routes.ts", a: '  if (!j7.ok) refuse(1, "REFUSING (J7)', b: '  if (false && !j7.ok) refuse(1, "REFUSING (J7)', grade: "writer", want: ["J7", "J7w-ctl", "SAW6b"] },   // 2r: J7w-ctl DERIVED, NOT RUN; raw-fix: the anchor moved to the seal poll's verdict, SAW6b DERIVED
  // O3(a) (the TTL'd rt: puts decision, 2026-12-01; its registration with Amendment 1): the TTL parse drops `expiration`.
  // ONE registered red set, {TT1, TT2-l, TT-run}, read by the two graders its rows live in (as S-JN-W and S-JN-R).
  { id: "S-TT", file: "scripts/verify-routes.ts", a: '  const hasTtl = (k: Listed) => typeof k.expiration === "number" && k.expiration > 0;', b: '  const hasTtl = (k: Listed) => false && typeof k.expiration === "number" && k.expiration > 0;', grade: "writer", want: ["TT1", "TT2-l"] },
  { id: "S-TT-R", file: "scripts/verify-routes.ts", a: '  const hasTtl = (k: Listed) => typeof k.expiration === "number" && k.expiration > 0;', b: '  const hasTtl = (k: Listed) => false && typeof k.expiration === "number" && k.expiration > 0;', grade: "runs", want: ["TT-run"] },
  // F1 (the repair-missing registration, Amendment 3): S-RMp, the repair's puts skipped -- a two-line anchor, because the
  // put line alone also occurs in restoreMain; S-RMx, RM2's still-absent check skipped. (S-RM itself is a removed KEY in
  // a runtime fixture store, so it lives in RM9, with its removal proved applied first.)
  { id: "S-RMp", file: "scripts/ingest-routes.ts", a: '  const puts = keys.map((k) => ({ key: k, value: newVal.get(k) as string }));\n  kvChunks("put", puts, env, tmp);', b: '  const puts = keys.map((k) => ({ key: k, value: newVal.get(k) as string }));\n  void kvChunks;', grade: "repair", want: ["RM9", "RM10", "RM8-ctl", "RM1a-ctl", "SAW7"] },   // raw-fix: SAW7 DERIVED
  { id: "S-RMx", file: "scripts/ingest-routes.ts", a: "  if (present > 0 || gone > 0) {", b: "  if (false && (present > 0 || gone > 0)) {", grade: "repair", want: ["RM2"] },
  // Amendment 4 (BK2s pinned at two writeBackup( calls, each with 2 arguments): S-BK2s tests the argument half (the
  // repair's call gains a third argument); S-BK2n tests the count half (a third call with 2 arguments, never executed,
  // so only a source scan can see it).
  { id: "S-BK2s", file: "scripts/ingest-routes.ts", a: "  try { digest = writeBackup(args.backup as string, payload); }", b: "  try { digest = writeBackup(args.backup as string, payload, {}); }", grade: "guards", want: ["BK2s"] },
  { id: "S-BK2n", file: "scripts/ingest-routes.ts", a: '  console.log(`backup: ${keys.length} key(s) (${list.missing.length} missing, ${list.ttl.length} ttl), meta and journal saved, sha256 ${digest}`);', b: '  void (() => writeBackup(args.backup as string, payload));\n  console.log(`backup: ${keys.length} key(s) (${list.missing.length} missing, ${list.ttl.length} ttl), meta and journal saved, sha256 ${digest}`);', grade: "guards", want: ["BK2s"] },
  // N1 (its registration): the journal read's bound set back to Node's 1 MiB default
  { id: "S-N1", file: "scripts/ingest-routes.ts", a: 'raw: execSync(cmd, { encoding: "utf8", stdio: ["ignore", "pipe", "pipe"], maxBuffer: 512 * 1024 * 1024 }) };', b: 'raw: execSync(cmd, { encoding: "utf8", stdio: ["ignore", "pipe", "pipe"], maxBuffer: 1024 * 1024 }) };', grade: "writer", want: ["N1a"] },   // raw-fix: the anchor moved into getPendingRaw
  // N5 (its registration): the conversion's carry-forward reverted (prev == source sealed again), and the verify's
  // NOT RUN line removed (an empty change silent again)
  { id: "S-N5", file: "scripts/ingest-routes.ts", a: '  const chainPrev = pv.commit === nw.commit && typeof sealedPrev === "string" && /^[0-9a-f]{40}$/.test(sealedPrev) ? sealedPrev : pv.commit;', b: "  const chainPrev = pv.commit;", grade: "runs", want: ["N5a"] },
  { id: "S-N5v", file: "scripts/verify-routes.ts", a: '      console.log("CONTROL (GR10m): NOT RUN -- the change wrote no key, so there is nothing to compare");', b: "      void 0;", grade: "writer", want: ["N5b"] },
  // N6 (its registration, Amendment 1): the journal-read shape check removed; and planOutside admitting the meta keys
  { id: "S-N6", file: "scripts/ingest-routes.ts", a: "  if (outside > 0) refuse(1, `REFUSING (JN2): ${META_PENDING_KEY} names ${outside} key(s)", b: "  if (false && outside > 0) refuse(1, `REFUSING (JN2): ${META_PENDING_KEY} names ${outside} key(s)", grade: "writer", want: ["N6a", "N6b"] },
  { id: "S-N6p", file: "scripts/routes-guards.ts", a: "  return keys.filter((k) => !MIRROR_KEY.test(k)).length;", b: '  return keys.filter((k) => !MIRROR_KEY.test(k) && k !== "meta:routes" && k !== "meta:routes-pending").length;', grade: "guards", want: ["N6p"] },
  // A3 (the poll-reads registration): every read that did not satisfy a poll is called an older value
  { id: "S-PR", file: "scripts/routes-poll.ts", a: "  const tally = (c: Partial<ReadCounts>) => { seen.older += c.older ?? 0; seen.absent += c.absent ?? 0; seen.error += c.error ?? 0; };", b: "  const tally = (c: Partial<ReadCounts>) => { seen.older += (c.older ?? 0) + (c.absent ?? 0) + (c.error ?? 0); };", grade: "writer", want: ["PR2", "PR3"] },
];

// --only <id>: one plant, still after the full baseline (the reviewer's order: S-SW alone, then the whole driver).
const onlyAt = process.argv.indexOf("--only"), ONLY = onlyAt >= 0 ? process.argv[onlyAt + 1] : null;
const RUN = ONLY ? PLANTS.filter((p) => p.id === ONLY) : PLANTS;
if (ONLY && RUN.length !== 1) { console.log(`--only ${ONLY}: no such plant`); process.exit(2); }
// --show-fail <id,...> (2p): print-only. A value is required; an id the grader does not read prints as such.
const sfAt = process.argv.indexOf("--show-fail");
const SHOW = sfAt >= 0 ? (process.argv[sfAt + 1] ?? "").split(",").filter(Boolean) : [];
if (sfAt >= 0 && SHOW.length === 0) { console.log("--show-fail needs <id,...>"); process.exit(2); }
let off = 0;
for (const p of RUN) {
  const clean = readFileSync(p.file);
  const s = clean.toString("utf8");
  const n = s.split(p.a).length - 1;
  if (n !== 1) { console.log(`${p.id}: PLANT DID NOT APPLY (anchor found ${n} times) -- stopping`); process.exit(1); }
  writeFileSync(p.file, s.replace(p.a, p.b));
  if (sha(readFileSync(p.file)) === sha(clean)) { console.log(`${p.id}: PLANT DID NOT CHANGE THE FILE -- stopping`); process.exit(1); }
  let r;
  try { r = GRADERS[p.grade].read(); } finally { writeFileSync(p.file, clean); }
  if (sha(readFileSync(p.file)) !== sha(clean)) { console.log(`${p.id}: RESTORE FAILED -- stopping`); process.exit(1); }
  if (!same(r.ids, GRADERS[p.grade].want)) { console.log(`${p.id}: BLIND under the plant -- read ${r.ids.size} of ${GRADERS[p.grade].want.size} declared ids. STOPPING`); process.exit(2); }
  const got = [...r.fails].sort(), want = [...p.want].sort();
  const ok = JSON.stringify(got) === JSON.stringify(want);
  off += ok ? 0 : 1;
  console.log(`${p.id}: ${ok ? "as registered" : "OFF"} -- red ${JSON.stringify(got)} (want ${JSON.stringify(want)}); restored, sha equal`);
  if (SHOW.length > 0) {
    console.log(`${p.id} --show-fail ${SHOW.join(",")}:`);
    const lines = (r.out ?? "").split(/\r?\n/);
    for (const id of SHOW) {
      const hit = lines.filter((l) => l.startsWith(`FAIL ${id}:`));
      if (hit.length === 0) console.log(`(no FAIL line for ${id})`);
      for (const l of hit) console.log(l);
    }
  }
}
console.log(off ? `SABOTAGE: ${off} off` : `SABOTAGE PASSED (${RUN.length} plant(s), after a full baseline)`);
process.exit(off ? 1 : 0);

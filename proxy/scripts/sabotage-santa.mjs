#!/usr/bin/env node
// Santa's sabotage drivers X1-X11 (registration section 7: _handoffs/map-server/santa/santa-registration-20261207.md,
// 3760f9c914ae with corrections 1-2). Each plant must turn EXACTLY its frozen red set red, and nothing else.
//
//   node scripts/sabotage-santa.mjs --dry            every anchor matches exactly once; nothing is written
//   node scripts/sabotage-santa.mjs [--only X3,X7]   C0 control, the plants, C1 control
//
// Per plant: wait for the port gate (TIME_WAIT < 2000, no other vitest), copy the target's bytes + sha256, apply the
// plant (every anchor exactly once, on LF text, written back with the file's own line ending), ASSERT it applied
// (bytes changed, the planted text present), run the two Santa test files, RESTORE from the byte copy and check the
// sha, then grade. A restore that does not reproduce the sha aborts the whole run.
//
// Verdicts per plant: AS PREDICTED (red set equals the frozen one) | OUTSIDE (a different set: stop and report the
// driver; never adjust the prediction) | VOID (a case unread, a file not loaded, or the plant could not be applied).
// C0/C1: all 32 green, else the run is VOID. C1 also proves every touched file is back to its starting bytes.
//
// Results are written to <out>/results.jsonl as they arrive (first), then the summary; exit status via process.exitCode.
import { createHash } from "node:crypto";
import { spawnSync } from "node:child_process";
import { existsSync, mkdirSync, readFileSync, writeFileSync, appendFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const PROXY = join(dirname(fileURLToPath(import.meta.url)), "..");
const VITEST = join(PROXY, "node_modules", "vitest", "vitest.mjs");
const TESTS = ["test/santa-sleigh.test.ts", "test/santa-wire.test.ts"];
const ALL = [
  ...Array.from({ length: 18 }, (_, i) => `S${String(i + 1).padStart(2, "0")}`),
  ...Array.from({ length: 14 }, (_, i) => `W${String(i + 1).padStart(2, "0")}`),
];

/** Each plant: file, edits [from, to] (each `from` must occur exactly once), and the frozen red set. */
const PLANTS = {
  X1: { file: "src/blips.ts", red: ["W03"], why: "add him inside buildFresh as well as at serve time",
    edits: [["  const body = blipsBody(t, list);\n", "  const body = await addSanta(blipsBody(t, list), env, latC, lonC, bucketKm, limit);\n"]] },
  X2: { file: "src/santa/santa.ts", red: ["S14"], why: "drop the board's local-window check (envelope stays)",
    edits: [["if (!inEnvelope(tEff) || !inLocalWindow(tEff, lon)) return null;", "if (!inEnvelope(tEff)) return null;"]] },
  X3: { file: "src/santa/santa.ts", red: ["W14"], why: "drop the envelope check at the /blips gate only",
    edits: [["    noteEnvelope(open);\n    if (!open) return body;\n", "    noteEnvelope(open);\n"]] },
  X4: { file: "src/santa/santa.ts", red: ["W05"], why: "at the /blips gate, a kill read error runs",
    edits: [['if ((await killState(env, Date.now())) !== "run") return body;', 'if ((await killState(env, Date.now())) === "killed") return body;']] },
  X5: { file: "src/santa/santa.ts", red: ["W08"], why: "drop cs = SANTA from the enrich condition",
    edits: [["  if (cs !== SANTA.CS) return null;\n", ""]] },
  X6: { file: "src/santa/santa.ts", red: ["W04"], why: "append past the limit instead of replacing the last row",
    edits: [["parsed.a = parsed.a.length < limit ? [...parsed.a, santaRow] : [...parsed.a.slice(0, Math.max(0, limit - 1)), santaRow];",
      "parsed.a = [...parsed.a, santaRow];"]] },
  X7: { file: "src/santa/santa.ts", red: ["S03", "S04", "W02"], why: "move the block to 0xAE1000 (correction 2: W02 too)",
    edits: [["  BLOCK_LO: 0xb12000,", "  BLOCK_LO: 0xae1000,"], ["  BLOCK_HI: 0xb123ff,", "  BLOCK_HI: 0xae13ff,"]] },
  X8: { file: "wrangler.toml", red: ["W12"], why: "set SANTA_CLOCK_OFFSET_S in [env.production.vars]",
    edits: [["\n[env.production.vars]\n", '\n[env.production.vars]\nSANTA_CLOCK_OFFSET_S = "0"\n']] },
  X9: { file: "src/screen/answer.ts", red: ["W13"], why: "import src/santa/ from src/screen/answer.ts",
    edits: [['import type { Outcome } from "./metrics";\n', 'import type { Outcome } from "./metrics";\nimport "../santa/santa"; // X9 plant\n']] },
  X10: { file: "src/santa/santa.ts", red: ["S07", "W02"], why: "P = 1199 s instead of 1200",
    edits: [["const periodS = tPassS <= 900 ? 1200 : 1800;", "const periodS = tPassS <= 900 ? 1199 : 1800;"]] },
  // Correction 5: S17 too -- with no offset pass nothing crosses the antimeridian, so its exercise check cannot be met.
  X11: { file: "src/santa/santa.ts", red: ["S13", "S17"], why: "every pass is an alert pass",
    edits: [["const alert = ((k % 4) + 4) % 4 === 0;", "const alert = true;"]] },
};

const args = process.argv.slice(2);
const DRY = args.includes("--dry");
const onlyArg = args.find((a) => a.startsWith("--only="))?.slice(7) ?? (args.includes("--only") ? args[args.indexOf("--only") + 1] : "");
const ONLY = onlyArg ? onlyArg.split(",").map((s) => s.trim()).filter(Boolean) : Object.keys(PLANTS);
for (const id of ONLY) if (!PLANTS[id]) { console.error(`unknown plant ${id}`); process.exit(2); }
const stamp = () => new Date().toISOString().replace(/\.\d{3}Z$/, "Z");
const OUT = args.find((a) => a.startsWith("--out="))?.slice(6) ?? join(PROXY, "..", "..", `sabotage-santa-${stamp().replace(/[-:]/g, "")}`);
const sha = (b) => createHash("sha256").update(b).digest("hex");

function eolOf(b, file) {
  const s = b.toString("latin1");
  const crlf = (s.match(/\r\n/g) ?? []).length;
  const lf = (s.match(/\n/g) ?? []).length;
  if (lf > 0 && crlf === lf) return "\r\n";
  if (lf > 0 && crlf === 0) return "\n";
  throw new Error(`${file}: mixed line endings (crlf=${crlf}, lf=${lf})`);
}

/** Apply a plant's edits in memory: returns the new bytes, or throws naming the anchor that did not match once. */
function planted(id) {
  const p = PLANTS[id];
  const before = readFileSync(join(PROXY, p.file));
  const eol = eolOf(before, p.file);
  let text = before.toString("utf8").replace(/\r\n/g, "\n");
  for (const [from, to] of p.edits) {
    const n = text.split(from).length - 1;
    if (n !== 1) throw new Error(`${id}: anchor matched ${n} times in ${p.file}: ${JSON.stringify(from.slice(0, 70))}`);
    text = text.replace(from, () => to);
  }
  const after = Buffer.from(eol === "\r\n" ? text.replace(/\n/g, "\r\n") : text, "utf8");
  return { before, after, eol };
}

function timeWait() {
  const r = spawnSync("netstat", ["-an"], { encoding: "utf8", maxBuffer: 256 * 1024 * 1024 });
  if (r.error || r.status !== 0) throw new Error(`netstat failed: ${r.error ?? r.status}`);
  return r.stdout.split("\n").filter((l) => l.includes("TIME_WAIT")).length;
}
function otherVitest() {
  const ps = "@(Get-CimInstance Win32_Process -Filter \"Name='node.exe'\" | Where-Object { $_.CommandLine -match 'vitest' }).Count";
  const r = spawnSync("powershell", ["-NoProfile", "-Command", ps], { encoding: "utf8" });
  if (r.error || r.status !== 0) throw new Error(`process list failed: ${r.error ?? r.status}`);
  return Number(r.stdout.trim());
}
function gate(label) {
  const t0 = Date.now();
  for (;;) {
    const tw = timeWait();
    const vt = otherVitest();
    if (tw < 2000 && vt === 0) return { tw, vt };
    if (Date.now() - t0 > 10 * 60_000) throw new Error(`${label}: port gate timed out (TIME_WAIT ${tw}, vitest ${vt})`);
    spawnSync(process.execPath, ["-e", "setTimeout(()=>{},5000)"]); // a 5 s wait without a shell sleep
  }
}

/** Run the two Santa files; return {status: id -> passed|failed, void: [...]} read from the JSON reporter. */
function runTests(label) {
  const json = join(OUT, `${label}.json`);
  const r = spawnSync(process.execPath, [VITEST, "run", ...TESTS, "--reporter=json", `--outputFile=${json}`], {
    cwd: PROXY, encoding: "utf8", maxBuffer: 256 * 1024 * 1024,
  });
  writeFileSync(join(OUT, `${label}.stdout.txt`), r.stdout ?? "");
  writeFileSync(join(OUT, `${label}.stderr.txt`), r.stderr ?? "");
  const out = { exit: r.status, status: {}, void: [] };
  if (!existsSync(json)) { out.void.push("no JSON result"); return out; }
  let d;
  try { d = JSON.parse(readFileSync(json, "utf8")); } catch { out.void.push("unparseable JSON"); return out; }
  if ((d.testResults ?? []).length !== 2) out.void.push(`files=${(d.testResults ?? []).length}`);
  for (const f of d.testResults ?? []) {
    if ((f.assertionResults ?? []).length === 0) out.void.push(`${f.name.split(/[\\/]/).pop()}: 0 tests`);
    for (const a of f.assertionResults ?? []) {
      const id = a.title.split(" ")[0];
      if (!ALL.includes(id)) { out.void.push(`unknown test ${a.title.slice(0, 40)}`); continue; }
      if (out.status[id]) out.void.push(`${id} twice`);
      out.status[id] = a.status;
    }
  }
  for (const id of ALL) if (!out.status[id]) out.void.push(`${id} missing`);
  for (const [id, s] of Object.entries(out.status)) if (s !== "passed" && s !== "failed") out.void.push(`${id} ${s}`);
  return out;
}

const record = (o) => { appendFileSync(join(OUT, "results.jsonl"), JSON.stringify(o) + "\n"); console.log(JSON.stringify(o)); };

// ---- dry: anchors only ---------------------------------------------------------------------------------------------------
if (DRY) {
  let bad = 0;
  for (const id of ONLY) {
    try { const { before, after } = planted(id); console.log(`${id} anchors OK (${PLANTS[id].file}, ${before.length} -> ${after.length} bytes)`); }
    catch (e) { bad++; console.log(`${id} ANCHOR FAIL: ${e.message}`); }
  }
  console.log(bad ? `DRY: ${bad} plant(s) cannot apply` : `DRY: all ${ONLY.length} plants apply; nothing written`);
  process.exitCode = bad ? 2 : 0;
} else {
  mkdirSync(OUT, { recursive: true });
  const files = [...new Set(ONLY.map((id) => PLANTS[id].file))];
  const start = Object.fromEntries(files.map((f) => [f, sha(readFileSync(join(PROXY, f)))]));
  let current = null; // {file, before, beforeSha} while a plant is on disk
  const restore = () => {
    if (!current) return true;
    writeFileSync(join(PROXY, current.file), current.before);
    const ok = sha(readFileSync(join(PROXY, current.file))) === current.beforeSha;
    record({ evt: "restore", file: current.file, ok, at: stamp() });
    current = null;
    return ok;
  };
  for (const sig of ["SIGINT", "SIGTERM", "SIGHUP"]) process.on(sig, () => { restore(); process.exit(130); });

  let outside = 0, voids = 0;
  const control = (label) => {
    gate(label);
    const r = runTests(label);
    const red = ALL.filter((id) => r.status[id] === "failed");
    const ok = r.void.length === 0 && red.length === 0;
    record({ evt: "control", label, at: stamp(), exit: r.exit, red, void: r.void, verdict: ok ? "ALL GREEN" : "VOID" });
    if (!ok) voids++;
    return ok;
  };

  if (control("C0")) {
    for (const id of ONLY) {
      const p = PLANTS[id];
      let res;
      try {
        const g = gate(id);
        const { before, after } = planted(id);
        current = { file: p.file, before, beforeSha: sha(before) };
        writeFileSync(join(PROXY, p.file), after);
        const back = readFileSync(join(PROXY, p.file));
        const text = back.toString("utf8").replace(/\r\n/g, "\n");
        const applied = !back.equals(before) && p.edits.every(([, to]) => to === "" || text.includes(to));
        if (!applied) throw new Error(`${id}: plant did not apply`);
        const r = runTests(id);
        if (!restore()) { record({ evt: "ABORT", id, why: "restore sha mismatch" }); process.exitCode = 9; break; }
        const red = ALL.filter((t) => r.status[t] === "failed");
        const want = [...p.red].sort();
        let verdict = "AS PREDICTED";
        if (r.void.length) { verdict = "VOID"; voids++; }
        else if (red.join() !== want.join()) { verdict = "OUTSIDE"; outside++; }
        res = { evt: "plant", id, why: p.why, at: stamp(), tw: g.tw, exit: r.exit, predicted: want, red, void: r.void, verdict };
      } catch (e) {
        const okRestore = restore();
        voids++;
        res = { evt: "plant", id, at: stamp(), verdict: "VOID", error: e.message, restored: okRestore };
        if (!okRestore) { record(res); record({ evt: "ABORT", id, why: "restore sha mismatch" }); process.exitCode = 9; break; }
      }
      record(res);
    }
  }
  if (process.exitCode !== 9) {
    control("C1");
    const end = Object.fromEntries(files.map((f) => [f, sha(readFileSync(join(PROXY, f)))]));
    const same = files.every((f) => start[f] === end[f]);
    record({ evt: "bytes", same, files: files.length });
    if (!same) voids++;
    const verdict = voids ? "VOID" : outside ? "OUTSIDE" : "AS PREDICTED";
    record({ evt: "summary", at: stamp(), plants: ONLY.length, outside, voids, verdict, out: OUT });
    process.exitCode = voids ? 4 : outside ? 1 : 0;
  }
}

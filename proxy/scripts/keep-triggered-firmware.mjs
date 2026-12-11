// keep-triggered-firmware.mjs -- a server test can read only the firmware files that start the server tests.
//
//   node proxy/scripts/keep-triggered-firmware.mjs               # in GitHub Actions only: it DELETES files
//   node proxy/scripts/keep-triggered-firmware.mjs --root <dir>  # the same, on a throwaway checkout
//   node proxy/scripts/keep-triggered-firmware.mjs --selftest    # prove every refusal, on temp repos of its own
//
// THE GAP IT CLOSES. workers.yml starts only when a path in its `paths` lists changes. Some server tests also read the
// boards' source (src/, include/, platformio.ini), to hold the two sides to one contract. If such a file is not in the
// lists, a change to it starts no server test: it merges green, and the NEXT server pull request is red for something it
// did not do. That was about to happen on 2026-12-10: Santa's test S13 reads one function of src/AircraftManager.cpp, and
// an open radar branch had moved the code it looks for.
//
// HOW. Before any test runs, this removes every one of those files that the lists do not name. A test
// that needs an unlisted file then fails on the pull request that adds it, with the file's name, however the path is
// built and in whatever language. The fix is to add the file to BOTH lists in .github/workflows/workers.yml. The files are
// taken from the lists rather than from a search for "../src" in the tests, because a search sees only the spellings its
// author thought of.
//
// WHAT IT CANNOT SEE: a reader that tolerates a missing file stays green and simply reads less. There is one today:
// smoke-prod.sh prints SKIP when src/ConfigurationWebServer.cpp is not there. Do not write another; let the read fail.
import { execFileSync, spawnSync } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const WORKFLOW = ".github/workflows/workers.yml";
const HERE = fileURLToPath(import.meta.url);
const FIRMWARE = ["src", "include", "platformio.ini"];
const isFirmware = (p) => FIRMWARE.some((f) => p === f || p.startsWith(`${f}/`));

class Refused extends Error {}

/** The `paths` list of one trigger. One-line JSON arrays only: that is what the file has, and a shape this cannot read
 *  must stop the job rather than be read as "nothing listed". */
function listOf(yml, trigger) {
  const block = new RegExp(`^  ${trigger}:\\n((?:    .*\\n|\\s*\\n)+)`, "m").exec(yml)?.[1];
  const line = block && /^    paths: (\[.*\])\s*$/m.exec(block)?.[1];
  if (!line) throw new Refused(`no one-line \`paths: [...]\` under \`${trigger}:\` in ${WORKFLOW}`);
  let list;
  try { list = JSON.parse(line); } catch { throw new Refused(`the ${trigger} list is not a JSON array`); }
  if (!list.length || list.some((p) => typeof p !== "string")) throw new Refused(`the ${trigger} list is empty or not all strings`);
  return list;
}

/** A GitHub path pattern as a RegExp: `**` crosses folders, `*` does not. Any other special form is refused, not guessed. */
function matcher(pattern) {
  if (/[!?[\]+]/.test(pattern)) throw new Refused(`a pattern form this does not know: ${pattern}`);
  const re = pattern.split(/(\*\*|\*)/).map((s) => (s === "**" ? ".*" : s === "*" ? "[^/]*" : s.replace(/[.$^(){}|\\]/g, "\\$&")));
  return new RegExp(`^${re.join("")}$`);
}

/** Which tracked firmware files stay and which go. Throws Refused, and nothing is deleted, if the lists cannot be trusted. */
function plan(root) {
  const yml = readFileSync(join(root, WORKFLOW), "utf8").replace(/\r\n/g, "\n");
  const [push, pull] = [listOf(yml, "push"), listOf(yml, "pull_request")];
  const only = [...push.filter((p) => !pull.includes(p)), ...pull.filter((p) => !push.includes(p))];
  if (only.length) throw new Refused(`the push and pull_request lists differ: ${only.join(", ")}`);
  const patterns = push.map((p) => [p, matcher(p)]);
  const tracked = execFileSync("git", ["-C", root, "ls-files", "-z", "--", ...FIRMWARE], { encoding: "utf8" }).split("\0").filter(Boolean);
  if (!tracked.length) throw new Refused("no tracked firmware file: not a checkout of this repo");
  const listed = patterns.filter(([p]) => isFirmware(p));
  if (!listed.length) throw new Refused("the lists name no firmware file, and server tests do read some");
  for (const [p, re] of listed) if (!tracked.some((f) => re.test(f))) throw new Refused(`listed, but no such file (renamed or moved?): ${p}`);
  const keep = tracked.filter((f) => patterns.some(([, re]) => re.test(f)));
  return { keep, drop: tracked.filter((f) => !keep.includes(f)) };
}

function run(argv) {
  const at = argv.indexOf("--root");
  if (at < 0 && process.env.GITHUB_ACTIONS !== "true") {
    throw new Refused("this deletes source files. It runs in GitHub Actions; elsewhere, give it a throwaway checkout: --root <dir>");
  }
  if (at >= 0 && !argv[at + 1]) throw new Refused("--root needs a folder after it");
  const root = at < 0 ? resolve(dirname(HERE), "..", "..") : resolve(argv[at + 1]);
  const { keep, drop } = plan(root);
  for (const f of drop) rmSync(join(root, f), { force: true });
  console.log(`firmware files the server tests may read (${keep.length}), from the \`paths\` lists in ${WORKFLOW}:`);
  for (const f of keep) console.log(`  ${f}`);
  console.log(`the other ${drop.length} are removed from this job's checkout. If a test below cannot find one, add it to BOTH lists.`);
}

// ---- selftest: every case on a temp repo of its own ------------------------------------------------------------------------
function filesIn(dir, at = "") {
  return readdirSync(join(dir, at), { withFileTypes: true })
    .filter((e) => e.name !== ".git")
    .flatMap((e) => (e.isDirectory() ? filesIn(dir, `${at}${e.name}/`) : [`${at}${e.name}`]))
    .sort();
}

function selftest() {
  const BASE = ["proxy/**", "src/a.cpp", "include/h.h"];
  const TREE = ["include/g.h", "include/h.h", "platformio.ini", "proxy/src/x.ts", "proxy/test/reader.mjs", "src/a.cpp", "src/b.cpp", "src/sub/c.cpp", "src/sub/deep/d.cpp"];
  const READER = `import { readFileSync } from "node:fs";\nreadFileSync(new URL("../../src/a.cpp", import.meta.url));\n`;
  const ALL = [WORKFLOW, ...TREE].sort();
  const without = (...gone) => ALL.filter((f) => !gone.includes(f));
  const yml = (push, pull = push) => `on:\n  push:\n    branches: [main]\n    paths: ${push}\n  pull_request:\n    paths: ${pull}\n\njobs:\n`;
  const j = JSON.stringify;
  // name, the workflow, the exit code, the exact files left, a word the output must hold, and the reader's exit code (or null)
  const cases = [
    ["C0  control: only the listed firmware stays", yml(j(BASE)), 0, without("include/g.h", "platformio.ini", "src/b.cpp", "src/sub/c.cpp", "src/sub/deep/d.cpp"), "src/a.cpp", 0],
    ["P1  a file a test reads is not listed", yml(j(BASE.filter((p) => p !== "src/a.cpp"))), 0, without("include/g.h", "platformio.ini", "src/a.cpp", "src/b.cpp", "src/sub/c.cpp", "src/sub/deep/d.cpp"), "include/h.h", 1],
    ["P2  the two lists differ", yml(j(BASE), j(BASE.slice(0, 2))), 1, ALL, "differ: include/h.h", null],
    ["P3  a listed file does not exist", yml(j([...BASE, "src/gone.cpp"])), 1, ALL, "no such file", null],
    ["P4  no firmware file is listed", yml(j(["proxy/**"])), 1, ALL, "name no firmware file", null],
    ["P5  a list in a form it cannot read", yml('\n      - "proxy/**"\n      - "src/a.cpp"'), 1, ALL, "no one-line", null],
    ["P6  a folder pattern keeps that folder, and platformio.ini is listed by name", yml(j(["proxy/**", "src/sub/**", "platformio.ini"])), 0, without("include/g.h", "include/h.h", "src/a.cpp", "src/b.cpp"), "src/sub/deep/d.cpp", 1],
    ["P6b one star stays in its folder", yml(j(["proxy/**", "src/sub/*"])), 0, without("include/g.h", "include/h.h", "platformio.ini", "src/a.cpp", "src/b.cpp", "src/sub/deep/d.cpp"), "src/sub/c.cpp", 1],
    ["P7  a pattern form it does not know", yml(j([...BASE, "!src/b.cpp"])), 1, ALL, "does not know", null],
  ];
  let bad = 0;
  const report = (ok, name, why) => { console.log(`${ok ? "PASS" : "FAIL"}  ${name}${ok ? "" : `\n      ${why}`}`); if (!ok) bad++; };
  for (const [name, workflow, code, left, word, readerCode] of cases) {
    const dir = mkdtempSync(join(tmpdir(), "keep-firmware-"));
    try {
      for (const f of ALL) {
        mkdirSync(dirname(join(dir, f)), { recursive: true });
        writeFileSync(join(dir, f), f === WORKFLOW ? workflow : f.endsWith("reader.mjs") ? READER : `// ${f}\n`);
      }
      execFileSync("git", ["-C", dir, "init", "-q"]);
      execFileSync("git", ["-C", dir, "-c", "core.autocrlf=false", "add", "-A"]);
      const r = spawnSync(process.execPath, [HERE, "--root", dir], { encoding: "utf8" });
      const out = r.stdout + r.stderr, now = filesIn(dir);
      const why = [];
      if (r.status !== code) why.push(`exit ${r.status}, want ${code}`);
      if (now.join() !== left.join()) why.push(`files left: ${now.join(" ")}`);
      if (!out.includes(word)) why.push(`the output lacks "${word}": ${out.trim()}`);
      if (readerCode !== null) {
        const t = spawnSync(process.execPath, [join(dir, "proxy", "test", "reader.mjs")], { encoding: "utf8" });
        if (t.status !== readerCode) why.push(`the reader exited ${t.status}, want ${readerCode}`);
        if (readerCode && !/ENOENT[^\n]*a\.cpp/.test(t.stderr)) why.push("the reader's failure does not name the file");
      }
      report(!why.length, name, why.join("; "));
    } finally {
      rmSync(dir, { recursive: true, force: true });
    }
  }
  // P8 asks about THIS checkout, so it must be a refusal. The environment is set here, so the case is the same in CI.
  const env = { ...process.env };
  delete env.GITHUB_ACTIONS;
  const r = spawnSync(process.execPath, [HERE], { encoding: "utf8", env });
  const here = resolve(dirname(HERE), "..", "..", "src", "AircraftManager.cpp");
  report(r.status === 1 && /throwaway checkout/.test(r.stderr) && existsSync(here), "P8  outside GitHub Actions, with no --root", `exit ${r.status}: ${r.stderr.trim()}`);
  // P9 runs in an empty folder: before the refusal existed, a bare --root meant "the folder I am in".
  const empty = mkdtempSync(join(tmpdir(), "keep-firmware-"));
  const b = spawnSync(process.execPath, [HERE, "--root"], { encoding: "utf8", cwd: empty });
  rmSync(empty, { recursive: true, force: true });
  report(b.status === 1 && /needs a folder/.test(b.stderr), "P9  --root with no folder after it", `exit ${b.status}: ${b.stderr.trim()}`);
  console.log(bad ? `SELFTEST FAILED (${bad})` : `SELFTEST PASSED (${cases.length + 2} cases)`);
  return bad ? 1 : 0;
}

try {
  process.exitCode = process.argv.includes("--selftest") ? selftest() : (run(process.argv.slice(2)), 0);
} catch (e) {
  if (!(e instanceof Refused)) throw e;
  console.error(`REFUSED, and nothing removed: ${e.message}`);
  process.exitCode = 1;
}

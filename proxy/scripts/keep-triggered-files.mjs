// keep-triggered-files.mjs -- a server test can read only the files that start the server tests.
//
//   node proxy/scripts/keep-triggered-files.mjs               # in GitHub Actions only: it DELETES files
//   node proxy/scripts/keep-triggered-files.mjs --root <dir>  # the same, on a throwaway checkout
//   node proxy/scripts/keep-triggered-files.mjs --selftest    # prove every refusal, on temp repos of its own
//
// THE GAP IT CLOSES. workers.yml starts only when a path in its `paths` lists changes. Some server checks also read files
// elsewhere in the repo: the boards' source, to hold the two sides to one contract, and a few scripts, docs and fixtures. If
// such a file is not in the lists, a change to it starts no server test: it merges green, and the NEXT server pull request is
// red for something it did not do. That was about to happen on 2026-12-10: Santa's test S13 reads one function of
// src/AircraftManager.cpp, and an open radar branch had moved the code it looks for.
//
// HOW. Before any test runs, this removes every tracked file that the lists do not name. A check that needs an unlisted file
// then fails on the pull request that adds it, with the file's name, however the path is built and in whatever language. The
// fix is to add the file to BOTH lists in .github/workflows/workers.yml. The files are taken from the lists rather than from
// a search of the tests, because a search sees only the spellings its author thought of: the first one found five of the
// ten files outside the firmware that the checks read.
//
// WHAT IT CANNOT SEE: a read that does not fail when the file is gone, and a read through git (`git show HEAD:<path>`), which
// takes the file from the commit. The first kind exists today in smoke-prod.sh, which the test identity's selftest runs:
// src/ConfigurationWebServer.cpp, scripts/device-id-allowlist.txt and scripts/provision_one.py. They are in the lists because
// someone read the code. Do not write another; let the read fail.
import { execFileSync, spawnSync } from "node:child_process";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const WORKFLOW = ".github/workflows/workers.yml";
const HERE = fileURLToPath(import.meta.url);
const SELF = "proxy/scripts/keep-triggered-files.mjs";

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

/** Which tracked files stay and which go. Throws Refused, and nothing is deleted, if the lists cannot be trusted. */
function plan(root) {
  const yml = readFileSync(join(root, WORKFLOW), "utf8").replace(/\r\n/g, "\n");
  const [push, pull] = [listOf(yml, "push"), listOf(yml, "pull_request")];
  const only = [...push.filter((p) => !pull.includes(p)), ...pull.filter((p) => !push.includes(p))];
  if (only.length) throw new Refused(`the push and pull_request lists differ: ${only.join(", ")}`);
  const patterns = push.map((p) => [p, matcher(p)]);
  const tracked = execFileSync("git", ["-C", root, "ls-files", "-z"], { encoding: "utf8", maxBuffer: 1 << 26 }).split("\0").filter(Boolean);
  if (!tracked.includes(SELF)) throw new Refused("not a checkout of this repo: this script is not a tracked file in it");
  const named = patterns.map(([p, re]) => [p, tracked.filter((f) => re.test(f))]);
  for (const [p, files] of named) if (!files.length) throw new Refused(`listed, but no such file (renamed or moved?): ${p}`);
  const keep = new Set(named.flatMap(([, files]) => files));
  if (!keep.has(SELF)) throw new Refused(`the lists do not name ${SELF}: they would remove this script and its tests`);
  return { named, keep, drop: tracked.filter((f) => !keep.has(f)) };
}

function run(argv) {
  const at = argv.indexOf("--root");
  if (at < 0 && process.env.GITHUB_ACTIONS !== "true") {
    throw new Refused("this deletes tracked files. It runs in GitHub Actions; elsewhere, give it a throwaway checkout: --root <dir>");
  }
  if (at >= 0 && !argv[at + 1]) throw new Refused("--root needs a folder after it");
  const root = at < 0 ? resolve(dirname(HERE), "..", "..") : resolve(argv[at + 1]);
  const { named, keep, drop } = plan(root);
  for (const f of drop) rmSync(join(root, f), { force: true });
  console.log(`files the server tests may read (${keep.size}), from the \`paths\` lists in ${WORKFLOW}:`);
  for (const [p, files] of named) console.log(`  ${p}${files.length === 1 && files[0] === p ? "" : ` (${files.length})`}`);
  console.log(`the other ${drop.length} are removed from this job's checkout. If a check below cannot find one, add it to BOTH lists.`);
}

// ---- selftest: every case on a temp repo of its own ------------------------------------------------------------------------
function filesIn(dir, at = "") {
  return readdirSync(join(dir, at), { withFileTypes: true })
    .filter((e) => e.name !== ".git")
    .flatMap((e) => (e.isDirectory() ? filesIn(dir, `${at}${e.name}/`) : [`${at}${e.name}`]))
    .sort();
}

function selftest() {
  const BASE = ["proxy/**", "src/a.cpp", "include/h.h", "docs/told.md", "scripts/fleet*.py"];
  const TREE = [
    "README.md", "docs/told.md", "docs/untold.md", "include/g.h", "include/h.h", "platformio.ini", SELF, "proxy/src/x.ts", "proxy/test/reader.mjs",
    "scripts/fleet-a.py", "scripts/other.py", "src/a.cpp", "src/b.cpp", "src/sub/c.cpp", "src/sub/deep/d.cpp",
  ];
  const READER = `import { readFileSync } from "node:fs";\nfor (const f of ["src/a.cpp", "docs/told.md"]) readFileSync(new URL(\`../../${"${f}"}\`, import.meta.url));\n`;
  const ALL = [WORKFLOW, ...TREE].sort();
  const PROXY = [SELF, "proxy/src/x.ts", "proxy/test/reader.mjs"];
  const only = (...kept) => [...PROXY, ...kept].sort();
  const yml = (push, pull = push) => `on:\n  push:\n    branches: [main]\n    paths: ${push}\n  pull_request:\n    paths: ${pull}\n\njobs:\n`;
  const j = JSON.stringify;
  const less = (p) => BASE.filter((x) => x !== p);
  // name, the workflow, the exit code, the exact files left, a word the output must hold, and the file the reader must miss (null: it
  // must pass; undefined: not run)
  const cases = [
    ["C0  control: only the listed files stay, whatever they are", yml(j(BASE)), 0, only("docs/told.md", "include/h.h", "scripts/fleet-a.py", "src/a.cpp"), "scripts/fleet*.py (1)", null],
    ["P1  a firmware file a test reads is not listed", yml(j(less("src/a.cpp"))), 0, only("docs/told.md", "include/h.h", "scripts/fleet-a.py"), "include/h.h", "a.cpp"],
    ["P1b a file that isn't firmware, and isn't listed", yml(j(less("docs/told.md"))), 0, only("include/h.h", "scripts/fleet-a.py", "src/a.cpp"), "include/h.h", "told.md"],
    ["P2  the two lists differ", yml(j(BASE), j(less("include/h.h"))), 1, ALL, "differ: include/h.h", undefined],
    ["P3  a listed firmware file does not exist", yml(j([...BASE, "src/gone.cpp"])), 1, ALL, "no such file", undefined],
    ["P3b a listed pattern that isn't firmware matches nothing", yml(j([...BASE, "tools/gone/**"])), 1, ALL, "no such file (renamed or moved?): tools/gone/**", undefined],
    ["P4  the lists do not name this script", yml(j(BASE.slice(1))), 1, ALL, "do not name proxy/scripts/", undefined],
    ["P5  a list in a form it cannot read", yml('\n      - "proxy/**"\n      - "src/a.cpp"'), 1, ALL, "no one-line", undefined],
    ["P6  a folder pattern keeps that folder, and platformio.ini is listed by name", yml(j(["proxy/**", "src/sub/**", "platformio.ini"])), 0, only("platformio.ini", "src/sub/c.cpp", "src/sub/deep/d.cpp"), "src/sub/** (2)", "a.cpp"],
    ["P6b one star stays in its folder", yml(j(["proxy/**", "src/sub/*"])), 0, only("src/sub/c.cpp"), "src/sub/* (1)", "a.cpp"],
    ["P7  a pattern form it does not know", yml(j([...BASE, "!src/b.cpp"])), 1, ALL, "does not know", undefined],
  ];
  let bad = 0;
  const report = (ok, name, why) => { console.log(`${ok ? "PASS" : "FAIL"}  ${name}${ok ? "" : `\n      ${why}`}`); if (!ok) bad++; };
  for (const [name, workflow, code, left, word, missing] of cases) {
    const dir = mkdtempSync(join(tmpdir(), "keep-files-"));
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
      if (missing !== undefined) {
        const t = spawnSync(process.execPath, [join(dir, "proxy", "test", "reader.mjs")], { encoding: "utf8" });
        if (t.status !== (missing ? 1 : 0)) why.push(`the reader exited ${t.status}, want ${missing ? 1 : 0}`);
        if (missing && !new RegExp(`ENOENT[^\\n]*${missing.replace(".", "\\.")}`).test(t.stderr)) why.push(`the reader's failure does not name ${missing}`);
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
  const empty = mkdtempSync(join(tmpdir(), "keep-files-"));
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

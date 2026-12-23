// R8's sabotage (REG_HIGHLIGHT H6): MatchesHighlight made false must turn smoke's R8 red. A check that has never been
// seen failing is unproven; this makes it fail, and makes its absence fail.
//
//   node tools/web-renderer/sabotage_highlight_web.mjs <the real build's dist/s3-128>
//
// src/ and include/ are copied to a temporary SRC_ROOT, and in the copy's src/AircraftManager.h MatchesHighlight's
// first line, "return hlList != nullptr && hlList->list.n > 0 &&", becomes "return false &&". The anchor is asserted to
// occur once, and the copy asserted to differ. s3-128 is built from the copy (build.sh's SRC_ROOT, with OBJ and the
// dist in the temporary directory too), and smoke.mjs --r8-only is run on it: it must exit 1 with R8 its only red (no
// contact is colored, so the first R8 check fails; the second holds with nothing to see, and the control is clean).
// The control is the same run on the real build, which must exit 0. The real header's sha256 is compared before and
// after, and the temporary directory is removed.
// Exit 0 as predicted; 1 not; 2 the rig (a build or an instrument that could not run).
import { spawnSync } from "node:child_process";
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const ROOT = path.resolve(HERE, "..", "..");
const HEADER = path.join(ROOT, "src", "AircraftManager.h");
const ANCHOR = "return hlList != nullptr && hlList->list.n > 0 &&";
const PLANTED = "return false &&   /* SABOTAGE: MatchesHighlight never matches */";

// The plant, on the header's text: exactly one anchor, replaced; anything else is the rig's.
export function plant(text) {
  const n = text.split(ANCHOR).length - 1;
  if (n !== 1) throw new Error(`MatchesHighlight's anchor found ${n} times, need exactly 1`);
  const out = text.replace(ANCHOR, PLANTED);
  if (out === text) throw new Error("the copy is identical to the original: the plant did not apply");
  return out;
}

function sha(p) { return crypto.createHash("sha256").update(fs.readFileSync(p)).digest("hex"); }

function smokeR8(dist) {
  const r = spawnSync(process.execPath, [path.join(HERE, "smoke.mjs"), dist, "--r8-only"], { encoding: "utf8" });
  const out = (r.stdout || "") + (r.stderr || "");
  const red = [...out.matchAll(/^\s*FAIL\s+(\S+)/gm)].map((m) => m[1]);
  return { status: r.status, red, out };
}

function main(realDist) {
  const before = sha(HEADER);
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "highlight-web-sabotage-"));
  const src = path.join(tmp, "tree");
  const dist = path.join(tmp, "dist");
  let bad = 0;
  try {
    for (const d of ["src", "include"]) fs.cpSync(path.join(ROOT, d), path.join(src, d), { recursive: true });
    const header = path.join(src, "src", "AircraftManager.h");
    const text = fs.readFileSync(header, "utf8");
    fs.writeFileSync(header, plant(text));
    if (fs.readFileSync(header, "utf8") === text) { console.log("RIG: the planted copy reads back unchanged"); return 2; }
    console.log("plant: MatchesHighlight returns false, in the copy only");

    const b = spawnSync("bash", [path.join(HERE, "build.sh"), "s3-128", dist], { stdio: "inherit",
      env: { ...process.env, SRC_ROOT: src, OBJ: path.join(tmp, "obj") } });
    if (b.status !== 0) { console.log(`RIG: the planted copy did not build (exit ${b.status})`); return 2; }

    const cases = [["sabotaged: MatchesHighlight false", path.join(dist, "s3-128"), 1, ["R8"]],
                   ["control: the real build", realDist, 0, []]];
    for (const [label, d, wantStatus, wantRed] of cases) {
      const r = smokeR8(d);
      for (const l of r.out.trimEnd().split("\n")) console.log(`    | ${l}`);
      if (r.status === 2 || r.status === null) { console.log(`RIG: smoke --r8-only could not run on ${label} (exit ${r.status})`); return 2; }
      const ok = r.status === wantStatus && JSON.stringify(r.red) === JSON.stringify(wantRed);
      bad += ok ? 0 : 1;
      console.log(`  ${ok ? "ok  " : "FAIL"} ${label}: exit ${r.status}, red ${JSON.stringify(r.red)} ` +
                  `(want exit ${wantStatus}, red ${JSON.stringify(wantRed)})`);
    }
  } finally {
    fs.rmSync(tmp, { recursive: true, force: true });
  }
  const after = sha(HEADER);
  console.log(`the real header unchanged: ${before === after} (${after.slice(0, 12)})`);
  if (before !== after) return 2;
  console.log(bad ? `HIGHLIGHT WEB SABOTAGE: ${bad} NOT AS PREDICTED` : "HIGHLIGHT WEB SABOTAGE AS PREDICTED");
  return bad ? 1 : 0;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const realDist = process.argv[2];
  if (!realDist) { console.log("usage: node tools/web-renderer/sabotage_highlight_web.mjs <the real build's dist/s3-128>"); process.exit(2); }
  try {
    process.exit(main(path.resolve(realDist)));
  } catch (e) {
    console.log("RIG: " + (e && e.message || e));
    process.exit(2);
  }
}

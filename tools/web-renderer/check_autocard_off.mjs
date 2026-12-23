// Blipscope web renderer: the auto card (#427) is OFF in the web build, in writing. The owner, 2026-12-23: "web card:
// website only. It opens by itself there, the same way as on the board. Not on the screens yet." One web build serves
// the website and the screens (the kiosk), so the build says OFF and the website's page turns the card on for itself
// (web_config_set, before web_start); a screen that says nothing gets no card that opens by itself.
//
// This check used to hold the opposite (on, decided 2026-12-08) with one condition from the owner (2026-12-10): when
// photos come to the website or the kiosk, ask before the card starts opening there. Photos came with #799, the owner
// was asked, and the words above are the answer. So the photo rows are gone and the check is turned round.
//
//   node tools/web-renderer/check_autocard_off.mjs [<web-renderer dir>]   exit 0 off; 1 on; 2 cannot tell
//   node tools/web-renderer/check_autocard_off.mjs --selftest              its control and plants, each in a copy
//
// OFF is exactly ONE lookup-card entry in the web config's settings map, and it says "false". No entry is ON: the
// firmware reads an absent key as its own default, and include/AutoCard.h DEFAULT_ON is true. Two entries are refused
// whatever they say. Read as code: an entry inside a comment is no entry. A settings map that cannot be found is
// refused (exit 2). And the map's planes stay on the cloud (no data-source entry, or exactly {"data-source", "cloud"}):
// a card opens by itself only on the cloud feed (AutoCard.h, Gate::cloudSource), so any other source would silently
// take the website's card away.
//
// NOT covered here, and not mistaken for coverage: what a page passes at runtime. The website's page code, which turns
// the card on, lives in another repo.
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const KEY = "lookup-card";
const SOURCE = "data-source";
const CONFIG = path.join("web", "web_config.cpp");

// Code only: no comments ("https://" is not one).
const code = (s) => s.replace(/\/\*[\s\S]*?\*\//g, "").split(/\r?\n/).map((l) => l.replace(/(^|[^:])\/\/.*$/, "$1")).join("\n");

export function check(dir) {
  let config;
  try {
    config = code(fs.readFileSync(path.join(dir, CONFIG), "utf8"));
  } catch (e) {
    return { code: 2, why: `cannot read the web config: ${e.message}` };
  }
  const map = config.match(/static std::map<std::string, std::string> m = \{([\s\S]*?)\n\s*\};/);
  if (!map) return { code: 2, why: "the web config's settings map was not found: re-derive" };
  const entries = [...map[1].matchAll(/\{\s*"([^"]*)"\s*,\s*"([^"]*)"\s*\}/g)].map((e) => [e[1], e[2]]);
  const got = entries.filter(([k]) => k === KEY);
  const ruled = 'the owner, 2026-12-23: "Not on the screens yet"';
  if (got.length === 0)
    return { code: 1, why: `the web config has no ${KEY} entry, and the firmware reads an absent key as ON: a card would open by itself on the screens (${ruled})` };
  if (got.length > 1)
    return { code: 1, why: `the web config names ${KEY} ${got.length} times (${got.map(([, v]) => JSON.stringify(v)).join(", ")}): need exactly one, "false"` };
  if (got[0][1] !== "false")
    return { code: 1, why: `the web config's ${KEY} is ${JSON.stringify(got[0][1])}, not "false": a card would open by itself on the screens (${ruled})` };
  const elsewhere = entries.filter(([k, v]) => k === SOURCE && v !== "cloud");
  if (elsewhere.length)
    return { code: 1, why: `the web config's ${SOURCE} is ${elsewhere.map(([, v]) => JSON.stringify(v)).join(", ")}: no card opens by itself there, ` +
                           "so the website could not turn its own on (AutoCard.h, Gate::cloudSource)" };
  return { code: 0, why: `{"${KEY}", "false"}, once, in the web config's map (${entries.length} entries); its planes come from the cloud` };
}

function sha(p) { return crypto.createHash("sha256").update(fs.readFileSync(p)).digest("hex"); }

function selftest() {
  const real = path.join(HERE, CONFIG);
  const before = sha(real);
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "check-autocard-off-"));
  let bad = 0;
  try {
    const src = fs.readFileSync(real, "utf8");
    const ENTRY = `{"${KEY}", "false"},`, CLOUD = `{"${SOURCE}", "cloud"},`, MAP = "std::map<std::string, std::string> m = {";
    const planted = (name, anchor, repl) => {
      const d = path.join(tmp, name);
      fs.mkdirSync(path.join(d, "web"), { recursive: true });
      let s = src;
      if (anchor !== null) {
        const n = src.split(anchor).length - 1;
        if (n !== 1) throw new Error(`RIG: the anchor ${JSON.stringify(anchor)} occurs ${n} times, need 1`);
        s = src.replace(anchor, repl);
        if (s === src) throw new Error("RIG: the plant did not apply");
      }
      fs.writeFileSync(path.join(d, CONFIG), s);
      return d;
    };
    const cases = [
      ["control: an unplanted copy", planted("control", null), 0, "once"],
      ["plant: the entry removed (absent reads as ON)", planted("absent", ENTRY, "/* PLANT */"), 1, "has no lookup-card entry"],
      ['plant: the entry says "true"', planted("true", ENTRY, `{"${KEY}", "true"},`), 1, 'is "true"'],
      ['plant: the entry says ""', planted("empty", ENTRY, `{"${KEY}", ""},`), 1, 'is ""'],
      ['plant: entered twice, "false" and "true"', planted("twice", ENTRY, `${ENTRY} {"${KEY}", "true"},`), 1, "2 times"],
      ['plant: entered twice, both "false"', planted("twice-false", ENTRY, `${ENTRY} ${ENTRY}`), 1, "2 times"],
      ["plant: the entry only in a comment", planted("comment", ENTRY, `/* ${ENTRY} */`), 1, "has no lookup-card entry"],
      ["plant: the planes from OpenSky", planted("opensky", CLOUD, `{"${SOURCE}", "opensky"},`), 1, 'data-source is "opensky"'],
      ["plant: the settings map not found", planted("no-map", MAP, "std::map<std::string, std::string> settings_ = {"), 2, "not found"],
    ];
    for (const [label, dir, want, say] of cases) {
      const r = check(dir);
      const ok = r.code === want && r.why.includes(say);
      bad += ok ? 0 : 1;
      console.log(`  ${ok ? "ok  " : "FAIL"} ${label}: exit ${r.code} (want ${want}) -- ${r.why}`);
    }
  } catch (e) {
    console.log(String(e.message || e));
    return 2;
  } finally {
    fs.rmSync(tmp, { recursive: true, force: true });
  }
  const same = sha(real) === before;
  console.log(`  the real web config unchanged: ${same}`);
  if (!same) return 2;
  console.log(bad ? `CHECK AUTOCARD OFF SELFTEST: ${bad} NOT AS PREDICTED` : "CHECK AUTOCARD OFF SELFTEST AS PREDICTED");
  return bad ? 1 : 0;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const args = process.argv.slice(2);
  if (args[0] === "--selftest") process.exit(selftest());
  const r = check(path.resolve(args[0] || HERE));
  console.log(`check_autocard_off: ${r.code === 0 ? "OFF" : r.code === 1 ? "ON" : "CANNOT TELL"} -- ${r.why}`);
  process.exit(r.code);
}

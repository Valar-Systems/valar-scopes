// Blipscope web renderer: the auto card (#427) stays ON on the website and the kiosk (decided by the owner
// 2026-12-08: "auto card on the web and kiosk: on"; docs/autocard.md). The web build compiles the firmware's auto card
// unchanged and reads its switch through the same default, so "on" holds exactly while (a) the web config's settings
// map does not turn "lookup-card" off, (b) the firmware default include/AutoCard.h DEFAULT_ON is true, and (c) the web
// config's planes come from the cloud: since 2026-12-10 no card opens by itself on an own-receiver or OpenSky board
// (AutoCard.h, Gate::cloudSource). Any of the three changed would turn that decision off silently; this check refuses it.
//
//   node tools/web-renderer/check_autocard_on.mjs [<web-renderer dir>]   exit 0 on; 1 turned off; 2 cannot tell
//   node tools/web-renderer/check_autocard_on.mjs --selftest              its control and plants, each in a copy
//
// Read, not guessed: a web config whose settings map cannot be found, or an AutoCard.h without exactly one
// "constexpr bool DEFAULT_ON = true|false;" line, is refused (exit 2). "On" is NO lookup-card entry (the firmware
// default applies) or exactly {"lookup-card", "true"}; any other value is off. "The cloud" is no data-source entry (the
// firmware's default) or exactly {"data-source", "cloud"}.
//
// NOT covered here, and not mistaken for coverage: a page can pass "lookup-card" at runtime (web_config_set), and the
// website's page code lives in another repo.
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const KEY = "lookup-card";
const SOURCE = "data-source";
const DEFAULT_RE = /^constexpr bool DEFAULT_ON = (true|false);/;

export function check(dir, header) {
  let config, autocard;
  try {
    config = fs.readFileSync(path.join(dir, "web", "web_config.cpp"), "utf8");
    autocard = fs.readFileSync(header, "utf8");
  } catch (e) {
    return { code: 2, why: `cannot read the sources: ${e.message}` };
  }
  // Code only: a comment that names DEFAULT_ON is not its definition.
  const defs = autocard.split(/\r?\n/).map((l) => l.replace(/\/\/.*$/, "").trim()).filter((l) => /\bDEFAULT_ON\s*=/.test(l));
  const m = defs.length === 1 ? defs[0].match(DEFAULT_RE) : null;
  if (!m) return { code: 2, why: `AutoCard.h's DEFAULT_ON is not the one form this check reads (${JSON.stringify(defs)}): re-derive` };
  const map = config.match(/static std::map<std::string, std::string> m = \{([\s\S]*?)\n\s*\};/);
  if (!map) return { code: 2, why: "the web config's settings map was not found: re-derive" };
  const entries = [...map[1].matchAll(/\{\s*"([^"]*)"\s*,\s*"([^"]*)"\s*\}/g)].map((e) => [e[1], e[2]]);
  const got = entries.filter(([k]) => k === KEY);
  const off = got.filter(([, v]) => v !== "true");
  if (off.length)
    return { code: 1, why: `the web config turns ${KEY} off (${off.map(([, v]) => JSON.stringify(v)).join(", ")}): ` +
                           "the owner decided the auto card is on on the web and the kiosk (2026-12-08)" };
  if (got.length === 0 && m[1] !== "true")
    return { code: 1, why: `the web config leaves ${KEY} unset and AutoCard.h's DEFAULT_ON is ${m[1]}: ` +
                           "the auto card would be off on the web and the kiosk" };
  const elsewhere = entries.filter(([k, v]) => k === SOURCE && v !== "cloud");
  if (elsewhere.length)
    return { code: 1, why: `the web config's ${SOURCE} is ${elsewhere.map(([, v]) => JSON.stringify(v)).join(", ")}: ` +
                           "no card opens by itself there (AutoCard.h, Gate::cloudSource)" };
  return { code: 0, why: (got.length ? `{"${KEY}", "true"} in the web config's map (${entries.length} entries)`
                                     : `no ${KEY} entry in the web config's map (${entries.length} entries); DEFAULT_ON is true`) +
                         "; its planes come from the cloud" };
}

function sha(p) { return crypto.createHash("sha256").update(fs.readFileSync(p)).digest("hex"); }

function selftest() {
  const cfgReal = path.join(HERE, "web", "web_config.cpp");
  const hdrReal = path.join(HERE, "..", "..", "include", "AutoCard.h");
  const reals = [cfgReal, hdrReal];
  const before = reals.map(sha);
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "check-autocard-on-"));
  let bad = 0;
  try {
    const copy = (name) => {
      const d = path.join(tmp, name);
      fs.mkdirSync(path.join(d, "web"), { recursive: true });
      fs.copyFileSync(cfgReal, path.join(d, "web", "web_config.cpp"));
      fs.copyFileSync(hdrReal, path.join(d, "AutoCard.h"));
      return d;
    };
    const plant = (d, file, anchor, repl) => {
      const f = path.join(d, file);
      const s = fs.readFileSync(f, "utf8");
      if (s.split(anchor).length !== 2) throw new Error(`RIG: the anchor ${JSON.stringify(anchor)} occurs ${s.split(anchor).length - 1} times, need 1`);
      fs.writeFileSync(f, s.replace(anchor, repl));
      if (fs.readFileSync(f, "utf8") === s) throw new Error("RIG: the plant did not apply");
    };
    const MQTT = '{"mqtt", "false"},';
    const DEF = "constexpr bool DEFAULT_ON = true;";
    const cases = [];
    cases.push(["control: an unplanted copy", copy("control"), 0]);
    let d = copy("false");
    plant(d, path.join("web", "web_config.cpp"), MQTT, `${MQTT} {"${KEY}", "false"},   // PLANT`);
    cases.push([`plant: {"${KEY}", "false"} in a copy of the web config`, d, 1]);
    d = copy("true");
    plant(d, path.join("web", "web_config.cpp"), MQTT, `${MQTT} {"${KEY}", "true"},   // PLANT`);
    cases.push([`plant: {"${KEY}", "true"} in a copy of the web config (on in writing)`, d, 0]);
    d = copy("default-false");
    plant(d, "AutoCard.h", DEF, "constexpr bool DEFAULT_ON = false;");
    cases.push(["plant: DEFAULT_ON = false in a copy of AutoCard.h", d, 1]);
    d = copy("default-gone");
    plant(d, "AutoCard.h", DEF, "/* PLANT: the DEFAULT_ON line removed */");
    cases.push(["plant: the DEFAULT_ON line removed from a copy of AutoCard.h", d, 2]);
    for (const other of ["opensky", "local"]) {
      d = copy(`source-${other}`);
      plant(d, path.join("web", "web_config.cpp"), `{"${SOURCE}", "cloud"},`, `{"${SOURCE}", "${other}"},   // PLANT`);
      cases.push([`plant: {"${SOURCE}", "${other}"} in a copy of the web config`, d, 1]);
    }
    for (const [label, dir, want] of cases) {
      const r = check(dir, path.join(dir, "AutoCard.h"));
      const ok = r.code === want;
      bad += ok ? 0 : 1;
      console.log(`  ${ok ? "ok  " : "FAIL"} ${label}: exit ${r.code} (want ${want}) -- ${r.why}`);
    }
  } catch (e) {
    console.log(String(e.message || e));
    fs.rmSync(tmp, { recursive: true, force: true });
    return 2;
  } finally {
    fs.rmSync(tmp, { recursive: true, force: true });
  }
  const after = reals.map(sha);
  const same = before.every((s, i) => s === after[i]);
  console.log(`  the real files unchanged: ${same} (${after.map((s) => s.slice(0, 12)).join(", ")})`);
  if (!same) return 2;
  console.log(bad ? `CHECK AUTOCARD ON SELFTEST: ${bad} NOT AS PREDICTED` : "CHECK AUTOCARD ON SELFTEST AS PREDICTED");
  return bad ? 1 : 0;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const args = process.argv.slice(2);
  if (args[0] === "--selftest") process.exit(selftest());
  const dir = path.resolve(args[0] || HERE);
  const r = check(dir, path.join(dir, "..", "..", "include", "AutoCard.h"));
  console.log(`check_autocard_on: ${r.code === 0 ? "ON" : r.code === 1 ? "OFF" : "CANNOT TELL"} -- ${r.why}`);
  process.exit(r.code);
}

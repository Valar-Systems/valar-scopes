// Blipscope web renderer: the auto card (#427) stays ON on the website and the kiosk (decided by the owner
// 2026-12-08: "auto card on the web and kiosk: on"; docs/autocard.md). The web build compiles the firmware's auto card
// unchanged and reads its switch through the same default, so "on" holds exactly while (a) the web config's settings
// map does not turn "lookup-card" off, (b) the firmware default include/AutoCard.h DEFAULT_ON is true, and (c) the web
// config's planes come from the cloud: since 2026-12-10 no card opens by itself on an own-receiver or OpenSky board
// (AutoCard.h, Gate::cloudSource). Any of the three changed would turn that decision off silently; this check refuses it.
//
// AND PHOTOS DO NOT ARRIVE THERE UNASKED. Since 2026-12-10 a card opens by itself only with a photo, and the web build has none,
// so today no card opens by itself there although the switch is on. The owner, that day: "Website and kiosk: leave the switch
// on. One condition: when photos come to the website or the kiosk, ask me before the card starts opening there." So with the
// switch on, this check fails (exit 1, "ask the owner first") as soon as a photo can reach the web build: (d) web_http.cpp's
// Get(), the photo path, does anything but answer 404 itself; (e) web_route.h forwards a photo's address; (f) any code in
// web/, shim/ or site/ names a photo. When the owner has said yes, their words and the date go here, and (d) to (f) go.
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
// website's page code lives in another repo. A picture that page draws itself, beside the radar, is not the auto card.
import crypto from "node:crypto";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const KEY = "lookup-card";
const SOURCE = "data-source";
const DEFAULT_RE = /^constexpr bool DEFAULT_ON = (true|false);/;

const PHOTO_PATH = "/api/v1/blipscope/photo/";
const FORWARDS = 'if(StartsWith(path,kBlips)||StartsWith(path,kEnrich))returntrue;returnairportsRemote&&StartsWith(path,kAirports);';

// Code only: no comments ("https://" is not one).
const code = (s) => s.replace(/\/\*[\s\S]*?\*\//g, "").split(/\r?\n/).map((l) => l.replace(/(^|[^:])\/\/.*$/, "$1")).join("\n");

function files(dir) {
  return fs.readdirSync(dir, { withFileTypes: true }).flatMap((e) => {
    const f = path.join(dir, e.name);
    return e.isDirectory() ? files(f) : /\.(cpp|h|hpp|c|js|mjs)$/.test(e.name) ? [f] : [];
  });
}

// Can a photo reach the web build? { code: 0 no; 1 yes; 2 cannot tell }
function photos(dir) {
  let http, route, named;
  try {
    http = code(fs.readFileSync(path.join(dir, "web", "web_http.cpp"), "utf8"));
    route = code(fs.readFileSync(path.join(dir, "web", "web_route.h"), "utf8"));
    named = ["web", "shim", "site"].flatMap((d) => files(path.join(dir, d))).filter((f) => /photo/i.test(code(fs.readFileSync(f, "utf8"))));
  } catch (e) {
    return { code: 2, why: `cannot read the web build's sources: ${e.message}` };
  }
  const gets = [...http.matchAll(/HttpResult HttpRequestManager::Get\([^{]*\)\s*\{([\s\S]*?)\n\}/g)];
  if (gets.length !== 1) return { code: 2, why: `web_http.cpp holds ${gets.length} HttpRequestManager::Get(), need 1: re-derive` };
  if (gets[0][1].replace(/\s+/g, "") !== 'web::g_net.local404++;returnAnswer(404,"");')
    return { code: 1, why: "web_http.cpp's Get(), the photo path, no longer answers 404 itself" };
  const fwd = route.match(/inline bool Forwarded\([^)]*\)\s*\{([\s\S]*?)\n\}/);
  if (!fwd) return { code: 2, why: "web_route.h's Forwarded() was not found: re-derive" };
  const value = new Map([...route.matchAll(/constexpr const char\* (k\w+) = "([^"]*)";/g)].map((m) => [m[1], m[2]]));
  const asked = [...fwd[1].matchAll(/StartsWith\(path, (?:"([^"]*)"|(k\w+))\)/g)].map((m) => m[1] ?? value.get(m[2]));
  if (asked.length === 0 || asked.includes(undefined))
    return { code: 2, why: "web_route.h's forwarded addresses could not be read: re-derive" };
  const open = asked.filter((a) => PHOTO_PATH.startsWith(a) || a.startsWith(PHOTO_PATH.slice(0, -1)));
  if (open.length) return { code: 1, why: `web_route.h forwards ${open.map((a) => JSON.stringify(a)).join(", ")}, so a photo's address too` };
  if (named.length) return { code: 1, why: `the web build's code names a photo (${named.map((f) => path.relative(dir, f).replace(/\\/g, "/")).join(", ")})` };
  if (fwd[1].replace(/\s+/g, "") !== FORWARDS)
    return { code: 2, why: "web_route.h's Forwarded() is not the one form this check reads: re-derive" };
  return { code: 0, why: "no photo can reach the web build" };
}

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
  const photo = photos(dir);
  if (photo.code === 2) return photo;
  if (photo.code === 1)
    return { code: 1, why: `ASK THE OWNER FIRST: ${photo.why}, and the auto card's switch is on there, so cards would start opening by ` +
                           'themselves on the website and the kiosk. "When photos come to the website or the kiosk, ask me before the ' +
                           'card starts opening there" (the owner, 2026-12-10): ask the owner first' };
  return { code: 0, why: (got.length ? `{"${KEY}", "true"} in the web config's map (${entries.length} entries)`
                                     : `no ${KEY} entry in the web config's map (${entries.length} entries); DEFAULT_ON is true`) +
                         `; its planes come from the cloud; ${photo.why}` };
}

function sha(p) { return crypto.createHash("sha256").update(fs.readFileSync(p)).digest("hex"); }

function selftest() {
  const cfgReal = path.join(HERE, "web", "web_config.cpp");
  const hdrReal = path.join(HERE, "..", "..", "include", "AutoCard.h");
  const reals = [cfgReal, hdrReal, ...["web", "shim", "site"].flatMap((d) => files(path.join(HERE, d))).filter((f) => f !== cfgReal)];
  const before = reals.map(sha);
  const tmp = fs.mkdtempSync(path.join(os.tmpdir(), "check-autocard-on-"));
  let bad = 0;
  try {
    const copy = (name) => {
      const d = path.join(tmp, name);
      for (const sub of ["web", "shim", "site"]) fs.cpSync(path.join(HERE, sub), path.join(d, sub), { recursive: true });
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
    // The owner's condition, 2026-12-10: each way a photo could arrive, planted alone. Each must fail and say whom to ask.
    const ASK = "ask the owner first";
    const HTTP = path.join("web", "web_http.cpp"), ROUTE = path.join("web", "web_route.h"), MAIN = path.join("web", "web_main.cpp");
    const GET_BODY = '    web::g_net.local404++;\n    return Answer(404, "");\n}\n// GetBytes() is';
    d = copy("photo-get");
    plant(d, HTTP, GET_BODY, "    return FromThePage(url);   // PLANT\n}\n// GetBytes() is");
    cases.push(["plant: Get() passes the photo request on", d, 1, ASK]);
    d = copy("photo-route");
    plant(d, ROUTE, 'kEnrich = "/api/v1/blipscope/enrich/";', 'kEnrich = "/api/v1/blipscope/";   // PLANT');
    cases.push(["plant: web_route.h forwards every address, a photo's too", d, 1, ASK]);
    d = copy("photo-export");
    fs.appendFileSync(path.join(d, MAIN), '\nextern "C" void web_photo_set(const unsigned char*, int) {}   // PLANT\n');
    cases.push(["plant: the page can hand the web build a photo", d, 1, ASK]);
    d = copy("photo-get-off");
    plant(d, HTTP, GET_BODY, "    return FromThePage(url);   // PLANT\n}\n// GetBytes() is");
    plant(d, path.join("web", "web_config.cpp"), MQTT, `${MQTT} {"${KEY}", "false"},   // PLANT`);
    cases.push(["plant: photos, but the switch off: refused as off, not as photos", d, 1, "turns lookup-card off"]);
    d = copy("photo-get-gone");
    plant(d, HTTP, "HttpResult HttpRequestManager::Get(const String&,", "HttpResult HttpRequestManager::GetX(const String&,");
    cases.push(["plant: Get() cannot be found", d, 2]);
    d = copy("photo-route-form");
    plant(d, ROUTE, "    return airportsRemote && StartsWith(path, kAirports);", "    return airportsRemote;   // PLANT");
    cases.push(["plant: Forwarded() in a form this check does not read", d, 2]);
    for (const [label, dir, want, say] of cases) {
      const r = check(dir, path.join(dir, "AutoCard.h"));
      const ok = r.code === want && (!say || r.why.includes(say));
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
  console.log(`  the real files unchanged: ${same} (${after.length} files)`);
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

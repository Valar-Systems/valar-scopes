// Blipscope web renderer: the headless checks (docs/web-renderer.md, R3-R6), in Node, against a built model.
//
//   node tools/web-renderer/smoke.mjs [dist/s3-128] [--quick] [--r7-only] [--r8-only]
//
// The firmware runs at ~60 frames a second of wall time. globalThis.fetch is replaced by a recorder that answers
// from the synthetic scene (site/scene.js), so the renderer's OWN default fetch path is the one exercised --
// including what it sends: every call's init object is kept and checked for headers.
//   R3  the data path: /blips with the device's query, no header, ~12 a minute; labels default to the type only, so
//       contacts are drawn with a TYPE label, no aircraft with both its type and its callsign, and the callsign in
//       the type's place while the type is looked up; /config, /airports and posts never fetched; every request
//       under /api/v1/blipscope/. The scene offers a photo for EVERY hex, and with no card open none is fetched
//   R4  /enrich answered 404 (a scene with no type data, as on a board with no lookups): each hex asked at most 3
//       times; no type line drawn; under the default, callsigns drawn (never a bare dot while the callsign is known)
//   R5  /enrich answered: type lines drawn
//   R6  an off-base URL: answered locally (404), no request
//   R7  wx-layer on: the module stops at the shim's setBuffer, an abort with the shim's own line (docs/wx-device.md,
//       AB1). --r7-only runs it alone; its sabotage (sabotage_setbuffer.mjs) removes the abort and requires it red
//   R8  "Color these aircraft": mounted with hl-list "SKW" and hl-color UNSET, the SKW contacts' callsigns are drawn
//       in TABLE[0] (teal, the one color since the owner's word of 22 Dec) and no other text is; mounted without
//       either key, that color is never drawn. --r8-only runs it alone;
//       its sabotage (sabotage_highlight_web.mjs) makes MatchesHighlight false and requires it red
//   R9  a card opened on a contact fetches THAT contact's photo, exactly once, under /api/v1/blipscope/photo/
//       (_handoffs/p4/web-photos/REG-web-photos.txt, W5 as amended; R8 there)
// Exit 0 when every check holds, 1 when one does not, 2 when the instrument could not run, 3 (OUTSIDE) when a check the
// run must hold never ran: R8a, R8b and R8c in a full run and in --r8-only, and R9 in a full run.
import { createRequire } from "node:module";
import path from "node:path";
import fs from "node:fs";
import { fileURLToPath } from "node:url";
import { makeScene } from "./site/scene.js";

const HERE = path.dirname(fileURLToPath(import.meta.url));
const args = process.argv.slice(2);
const dir = path.resolve(args.find((a) => !a.startsWith("--")) || "tools/web-renderer/dist/s3-128");
const quick = args.includes("--quick");
const r7only = args.includes("--r7-only");
const r8only = args.includes("--r8-only");

// R7's expected line, read from the shim's setBuffer -- taken from the other side, never retyped here. null when it
// cannot be read, which is the instrument's failure, not the code's.
function setBufferMessage() {
  let shim;
  try { shim = fs.readFileSync(path.join(HERE, "shim", "LovyanGFX.hpp"), "utf8"); } catch { return null; }
  const body = shim.match(/void setBuffer\([^)]*\)\s*\{([\s\S]*?)std::abort\(\);/);
  const f = body && body[1].match(/std::fprintf\(stderr,([\s\S]*?)\);/);
  if (!f) return null;
  const s = [...f[1].matchAll(/"((?:[^"\\]|\\.)*)"/g)].map((x) => x[1]).join("").replace(/\\n$/, "");
  return s.length ? s : null;
}
if (args.includes("--print-setbuffer-message")) {   // a probe of the reading alone, with no build
  const m = setBufferMessage();
  console.log(m === null ? "INSTRUMENT: the shim's setBuffer message could not be read" : m);
  process.exit(m === null ? 2 : 0);
}
const require = createRequire(import.meta.url);
const loader = fs.readdirSync(dir).find((f) => /^blipscope-web-.*\.js$/.test(f));
if (!loader) { console.log(`INSTRUMENT: no blipscope-web-*.js in ${dir}`); process.exit(2); }
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
const CONFIG = { latitude: "44.06", longitude: "-121.32", radius: "40", "radius-unit": "km" };
const CALLSIGN = /^[A-Z]{2,3}\d|^N\d/;   // a drawn string shaped like a callsign (some type codes fit it too)
const results = [];
// Every check also records a key (its id unless given). A check that never ran is a result of its own: a verdict reading
// only the checks that DID run printed "AS PREDICTED" with R8 never called (REG_HIGHLIGHT H6 W2). The keys a run must
// hold are named at its verdict; one absent grades the whole run OUTSIDE, exit 3, whatever else passed.
const present = new Set();
const check = (id, ok, what, key = id) => {
  results.push(ok);
  present.add(key);
  console.log(`  ${ok ? "ok  " : "FAIL"} ${id}${key !== id ? " (" + key + ")" : ""} ${what}`);
};
const R8_KEYS = ["R8a", "R8b", "R8c"];

// W5: every hex offered a photo (the fixture's bytes; only the requests are counted), on the one photo prefix.
const PREFIX = "/api/v1/blipscope/photo/";
const FIXTURE = new Uint8Array(fs.readFileSync(path.join(HERE, "fixtures", "photo-240.jpg")));
const PHOTOS = Object.fromEntries(makeScene().planes.map((p) => [p[0], { path: `${PREFIX}smoke-${p[0]}`, bytes: FIXTURE }]));
const photoRequests = (scene) => scene.log.map((e) => new URL(e.url, "https://x.invalid/").pathname).filter((p) => p.startsWith(PREFIX));

async function run(label, { enrich, seconds, photos = null }) {
  const scene = makeScene({ enrich, photos });
  const inits = [];
  globalThis.fetch = (url, init) => { inits.push(init); return scene.fetch(String(url)).then((r) => ({
    status: r.status, arrayBuffer: async () => r.body.buffer.slice(r.body.byteOffset, r.body.byteOffset + r.body.byteLength) })); };
  delete require.cache[path.join(dir, loader)];
  const factory = require(path.join(dir, loader));
  const mod = await factory({ print: () => {}, printErr: () => {} });
  for (const [k, v] of Object.entries(CONFIG)) mod.ccall("web_config_set", null, ["string", "string"], [k, v]);
  mod.ccall("web_set_api_base", null, ["string"], [""]);
  mod._web_start();
  const t0 = Date.now();
  while (Date.now() - t0 < seconds * 1000) { mod._web_frame(); await sleep(16); }
  const ops = mod.HEAPF32.subarray(mod._web_list_ptr() >> 2, (mod._web_list_ptr() >> 2) + mod._web_list_len());
  const tb = mod._web_text_ptr(), text = [];
  for (let i = 0; i < ops.length; i += ops[i])
    if (ops[i + 1] === 11) text.push(Buffer.from(mod.HEAPU8.subarray(tb + ops[i + 8], tb + ops[i + 8] + ops[i + 9])).toString("latin1"));
  const net = mod.HEAPU32.subarray(mod._web_net_stats() >> 2, (mod._web_net_stats() >> 2) + 6);
  console.log(`${label}: ${path.basename(dir)}, ${seconds} s; requests ${scene.log.length}; ` +
              `net blips ${net[0]} enrich ${net[1]} answered-locally ${net[2]} posts ${net[3]} timeouts ${net[4]} from-loop ${net[5]}`);
  return { mod, scene, inits, text, net, seconds };
}

// R8's color: hlcolor::TABLE[index] read from include/HighlightColors.h -- the other side, never retyped here -- as the
// shim draws it on the radar's 16-bit backbuffer (shim/LovyanGFX.hpp q888 at depth 16: a 565 round trip). null when the
// table cannot be read, which is the instrument's failure, not the code's.
function highlightColor(index) {
  let h;
  try { h = fs.readFileSync(path.join(HERE, "..", "..", "include", "HighlightColors.h"), "utf8"); } catch { return null; }
  const table = h.match(/constexpr Rgb TABLE\[COUNT\] = \{([\s\S]*?)\};/);
  const rows = table ? [...table[1].matchAll(/\{\s*(\d+)\s*,\s*(\d+)\s*,\s*(\d+)\s*\}/g)] : [];
  if (index >= rows.length) return null;
  const [r, g, b] = rows[index].slice(1, 4).map(Number);
  const R = r >> 3, G = g >> 2, B = b >> 3;
  return ((((R << 3) | (R >> 2)) << 16) | (((G << 2) | (G >> 4)) << 8) | ((B << 3) | (B >> 2))) >>> 0;
}

// One R8 module: CONFIG plus `extra`, the scene with /enrich answered, `seconds` of frames, and EVERY frame's list read
// (run() keeps only the last frame's): how many ops of any kind are drawn in `color`, and the text of each TEXT op in it.
async function r8run(label, extra, color, seconds) {
  const scene = makeScene({ enrich: true });
  globalThis.fetch = (url) => scene.fetch(String(url)).then((r) => ({
    status: r.status, arrayBuffer: async () => r.body.buffer.slice(r.body.byteOffset, r.body.byteOffset + r.body.byteLength) }));
  delete require.cache[path.join(dir, loader)];
  const factory = require(path.join(dir, loader));
  const mod = await factory({ print: () => {}, printErr: () => {} });
  for (const [k, v] of Object.entries({ ...CONFIG, ...extra })) mod.ccall("web_config_set", null, ["string", "string"], [k, v]);
  mod.ccall("web_set_api_base", null, ["string"], [""]);
  mod._web_start();
  let inColor = 0, frames = 0;
  const texts = [];
  const t0 = Date.now();
  while (Date.now() - t0 < seconds * 1000) {
    mod._web_frame();
    frames++;
    const ops = mod.HEAPF32.subarray(mod._web_list_ptr() >> 2, (mod._web_list_ptr() >> 2) + mod._web_list_len());
    const tb = mod._web_text_ptr();
    for (let i = 0; i < ops.length; i += ops[i]) {
      if (ops[i + 2] !== color) continue;
      inColor++;
      if (ops[i + 1] === 11) texts.push(Buffer.from(mod.HEAPU8.subarray(tb + ops[i + 8], tb + ops[i + 8] + ops[i + 9])).toString("latin1"));
    }
    await sleep(16);
  }
  console.log(`${label}: ${path.basename(dir)}, ${seconds} s, ${frames} frames; requests ${scene.log.length}; ` +
              `ops in the color ${inColor}, of them text ${texts.length}`);
  return { inColor, texts };
}

// R8 (REG_HIGHLIGHT H6; teal only, 2026-12-22T20:20:05Z): "Color these aircraft" on the website. The page mounts hl-list
// (and hl-color, when a stored one exists) like any other key
// (render.js start() hands every config entry to web_config_set), and the firmware's own Initialise and DrawRadar do the
// rest. Two fresh modules over the same scene: one mounted with the keys, one without. The scene's SKW contacts are
// SKW5412 and SKW3307; a highlighted contact's always-on label is its callsign, drawn in the highlight color.
async function r8() {
  // hl-color is left UNSET: the owner's word of 22 Dec is that an unset value renders teal, TABLE[0].
  const color = highlightColor(0);
  if (color === null) { console.log("INSTRUMENT: hlcolor::TABLE[0] could not be read (include/HighlightColors.h)"); process.exit(2); }
  console.log(`R8: TABLE[0] as the shim draws it: 0x${color.toString(16).padStart(6, "0")}`);
  const on = await r8run("R8 keys", { "hl-list": "SKW" }, color, 12);
  const off = await r8run("R8 control", {}, color, 12);
  const skw = on.texts.filter((s) => s.startsWith("SKW"));
  const other = on.texts.filter((s) => !s.startsWith("SKW"));
  check("R8", skw.length >= 1,
        `hl-list "SKW", hl-color unset: SKW callsigns drawn in TABLE[0]: ${skw.length} (${[...new Set(skw)].join(" ") || "none"})`,
        "R8a");
  check("R8", other.length === 0,
        `no other text in TABLE[0]: ${other.length}${other.length ? " (" + [...new Set(other)].join(" ") + ")" : ""}`, "R8b");
  check("R8", off.inColor === 0, `the control, mounted without either key: TABLE[0] drawn ${off.inColor} times`, "R8c");
}

// R7 (docs/wx-device.md, AB1): wx-layer on must stop the module at the shim's setBuffer -- the per-pixel weather layer
// cannot run on a stand-in with no pixels. Initialise() reaches it inside _web_start(). Held only when something was
// thrown with "Aborted" in it AND printErr carried the shim's own line; with the abort removed, neither happens.
async function r7() {
  const msg = setBufferMessage();
  if (msg === null) { console.log("INSTRUMENT: the shim's setBuffer message could not be read (shim/LovyanGFX.hpp)"); process.exit(2); }
  const scene = makeScene({ enrich: false });
  globalThis.fetch = (url) => scene.fetch(String(url)).then((r) => ({
    status: r.status, arrayBuffer: async () => r.body.buffer.slice(r.body.byteOffset, r.body.byteOffset + r.body.byteLength) }));
  const errs = [];
  delete require.cache[path.join(dir, loader)];
  const factory = require(path.join(dir, loader));
  const mod = await factory({ print: () => {}, printErr: (s) => errs.push(String(s)) });
  for (const [k, v] of Object.entries({ ...CONFIG, "wx-layer": "true" })) mod.ccall("web_config_set", null, ["string", "string"], [k, v]);
  mod.ccall("web_set_api_base", null, ["string"], [""]);
  let thrown = null;
  try {
    await mod._web_start();
    for (let i = 0; i < 30; i++) { await mod._web_frame(); await sleep(16); }
  } catch (e) {
    thrown = e;
  }
  const what = thrown === null ? "" : String((thrown && thrown.message) || thrown);
  const said = errs.some((l) => l.includes(msg));
  console.log(`R7: ${path.basename(dir)}; thrown ${thrown === null ? "nothing" : JSON.stringify(what.slice(0, 60))}; ` +
              `the message ${said ? "printed" : "absent"}`);
  check("R7", /Aborted/.test(what) && said, "wx-layer on stops at the shim's setBuffer: an abort, with its message");
}

// R9 (_handoffs/p4/web-photos/REG-web-photos.txt, W5, where it is called R8): the scene offers a photo for every hex; a
// tap on the first callsign label drawn opens a card, and that card's own contact -- read from its title, drawn at text
// size 2 -- must be the one whose photo is fetched, exactly once, under the prefix. Nothing before the tap.
async function r9() {
  const scene = makeScene({ enrich: true, photos: PHOTOS });
  globalThis.fetch = (url) => scene.fetch(String(url)).then((r) => ({
    status: r.status, arrayBuffer: async () => r.body.buffer.slice(r.body.byteOffset, r.body.byteOffset + r.body.byteLength) }));
  delete require.cache[path.join(dir, loader)];
  const mod = await require(path.join(dir, loader))({ print: () => {}, printErr: () => {} });
  for (const [k, v] of Object.entries(CONFIG)) mod.ccall("web_config_set", null, ["string", "string"], [k, v]);
  mod.ccall("web_set_api_base", null, ["string"], [""]);
  mod._web_start();
  const planes = makeScene().planes, callsigns = new Set(planes.map((p) => p[1]));
  const drawn = () => {
    const ops = mod.HEAPF32.subarray(mod._web_list_ptr() >> 2, (mod._web_list_ptr() >> 2) + mod._web_list_len());
    const tb = mod._web_text_ptr(), out = [];
    for (let i = 0; i < ops.length; i += ops[i])
      if (ops[i + 1] === 11) out.push({ s: Buffer.from(mod.HEAPU8.subarray(tb + ops[i + 8], tb + ops[i + 8] + ops[i + 9])).toString("latin1"),
                                        x: ops[i + 4], y: ops[i + 5], sx: ops[i + 6] });
    return out;
  };
  let label = null;
  for (let k = 0; k < 900 && !label; k++) { mod._web_frame(); await sleep(16); label = drawn().find((t) => t.sx === 1 && callsigns.has(t.s)); }
  if (!label) { console.log("INSTRUMENT: R9: no callsign label was drawn in 900 frames"); process.exit(2); }
  const before = photoRequests(scene).length;
  mod._web_touch(1, label.x, label.y);
  for (let i = 0; i < 3; i++) { mod._web_frame(); await sleep(16); }
  mod._web_touch(0, label.x, label.y);
  for (let i = 0; i < 240; i++) { mod._web_frame(); await sleep(16); }
  const title = drawn().find((t) => t.sx === 2 && callsigns.has(t.s));
  if (!title) { console.log(`INSTRUMENT: R9: tapping ${label.s}'s label opened no card`); process.exit(2); }
  const want = PHOTOS[planes.find((p) => p[1] === title.s)[0]].path, got = photoRequests(scene);
  console.log(`R9: ${path.basename(dir)}; tapped ${label.s}'s label, the card for ${title.s} opened; photo requests ${before} before, ${got.length} after`);
  check("R9", before === 0 && got.length === 1 && got[0] === want,
        `the card fetches its own photo once, under the prefix: ${got.join(", ") || "none"} (want ${want})`);
}

function verdict(required) {
  const missing = required.filter((k) => !present.has(k));
  if (missing.length) {
    console.log(`WEB RENDERER SMOKE: OUTSIDE -- required checks never ran: ${missing.join(" ")}`);
    process.exit(3);
  }
  const ok = results.every(Boolean);
  console.log(ok ? "WEB RENDERER SMOKE AS PREDICTED" : `WEB RENDERER SMOKE: ${results.filter((x) => !x).length} NOT AS PREDICTED`);
  process.exit(ok ? 0 : 1);
}

if (r7only) {
  try {
    await r7();
  } catch (e) {
    console.log("INSTRUMENT: " + (e && e.stack || e));
    process.exit(2);
  }
  verdict([]);
}

if (r8only) {
  try {
    await r8();
  } catch (e) {
    console.log("INSTRUMENT: " + (e && e.stack || e));
    process.exit(2);
  }
  verdict(R8_KEYS);
}

const planes = makeScene().planes;
const types = new Set(planes.map((p) => p[2]));
try {
  // R3 + R5 (enrich answered), then R6 on the same module
  const a = await run("R3/R5", { enrich: true, seconds: quick ? 25 : 70, photos: PHOTOS });
  const blips = a.scene.log.filter((r) => r.url.startsWith("/api/v1/blipscope/blips?"));
  const q = blips.length ? new URL(blips[0].url, "https://x.invalid/").searchParams : new URLSearchParams();
  check("R3", a.scene.log.every((r) => r.url.startsWith("/api/v1/blipscope/blips?") || r.url.startsWith("/api/v1/blipscope/enrich/")),
        "every request is under /api/v1/blipscope/ (blips or enrich)");
  check("R3", q.get("lat") === "44.06" && q.get("lon") === "-121.32" && q.get("r") === "40" && q.get("limit") === "40",
        `the device's query: ${blips[0] ? blips[0].url : "(none)"}`);
  check("R3", a.inits.length > 0 && a.inits.every((i) => i && i.headers === undefined && i.credentials === "omit"),
        `no request carries a header (${a.inits.length} inits read)`);
  const perMin = (blips.length / a.seconds) * 60;
  check("R3", quick ? blips.length >= 4 : perMin >= 10 && perMin <= 14, `/blips ${blips.length} in ${a.seconds} s (${perMin.toFixed(1)} a minute)`);
  // Labels default to the type only (the owner's ruling, 2026-11-25), on the website as on the device, so a contact's
  // label is its type once /enrich answers. The firmware asks one lookup every 5 s (docs/web-renderer.md R4): a 70 s
  // run answers 13 of the scene's 21 typed planes, 13 type lines in all 38 model-runs read before this changed. The
  // floor keeps the old callsign check's own slack (15 of 24): 8 of 13. --quick (25 s, about 4 lookups): 2.
  const typeLines = a.text.filter((s) => types.has(s)).length;
  check("R3", typeLines >= (quick ? 2 : 8), `contacts drawn with a type label: ${typeLines}`);
  // NEVER BOTH: once its type is known, an aircraft draws its type alone. Read over the planes whose type is unique in
  // the scene (19 of 21; the two Dash 8s share DH8D), so a drawn type names exactly one plane.
  const typeCount = {};
  for (const p of planes) typeCount[p[2]] = (typeCount[p[2]] || 0) + 1;
  const both = planes.filter((p) => typeCount[p[2]] === 1 && a.text.includes(p[2]) && a.text.includes(p[1])).length;
  check("R3", both === 0, `no aircraft drawn with both its type and its callsign: ${both}`);
  // THE FALLBACK on the cloud feed: an aircraft whose lookup has not landed yet draws its callsign in the type's place
  // (never a bare dot while the callsign is known). A 70 s run leaves about 7 of the 20 present not yet looked up.
  const lookedUp = a.text.filter((s) => CALLSIGN.test(s) && !types.has(s)).length;
  check("R3", lookedUp >= 1, `callsigns drawn while their type is looked up: ${lookedUp}`);
  check("R3", a.net[2] >= 2 && a.net[5] === 0, `config and airports answered locally (${a.net[2]}), none from the loop`);
  check("R3", photoRequests(a.scene).length === 0,
        `no photo fetched with no card open, though every hex offers one: ${photoRequests(a.scene).length} photo request(s)`);
  check("R5", a.text.some((s) => types.has(s)), `type lines drawn: ${a.text.filter((s) => types.has(s)).join(" ") || "(none)"}`);
  const before = a.scene.log.length, local0 = a.mod.HEAPU32[(a.mod._web_net_stats() >> 2) + 2];
  const st = a.mod.ccall("web_http_probe", "number", ["string"], ["https://elsewhere.invalid/api/v1/blipscope/blips"]);
  const st2 = a.mod.ccall("web_http_probe", "number", ["string"], ["https://web.invalid/api/v1/blipscope/config"]);
  const local1 = a.mod.HEAPU32[(a.mod._web_net_stats() >> 2) + 2];
  check("R6", st === 404 && st2 === 404 && a.scene.log.length === before && local1 === local0 + 2,
        `off-base and not-allowed URLs answered locally (${st}, ${st2}), requests ${a.scene.log.length - before}`);

  // R4: /enrich answered 404
  if (!quick) {
    // The owner's own-receiver check: /enrich off is a scene with no type data, as on a board that makes no lookups.
    // Under the default every contact still draws its callsign; with no type line drawn, every CALLSIGN match is one.
    const b = await run("R4", { enrich: false, seconds: 130 });
    const per = {};
    for (const r of b.scene.log) { const m = r.url.match(/\/enrich\/([0-9a-f]+)/); if (m) per[m[1]] = (per[m[1]] || 0) + 1; }
    const worst = Math.max(0, ...Object.values(per));
    check("R4", Object.keys(per).length > 0 && worst <= 3, `each hex asked at most 3 times (${Object.keys(per).length} hexes, most ${worst})`);
    check("R4", !b.text.some((s) => types.has(s)), "no type line drawn");
    const shown = b.text.filter((s) => CALLSIGN.test(s)).length;
    check("R4", shown >= 15, `no type data, the default: callsigns drawn: ${shown}`);
  }

  // R8, on two fresh modules of its own
  await r8();

  // R9, on a fresh module: open whichever contact's card a tap on its label opens, and read the photo requests
  await r9();

  // R7, on a fresh module: last, because an abort leaves its module dead
  await r7();
} catch (e) {
  console.log("INSTRUMENT: " + (e && e.stack || e));
  process.exit(2);
}
verdict([...R8_KEYS, "R9"]);

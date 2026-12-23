#!/usr/bin/env node
// Save must point at the box that stops it, on whichever tab or in whichever fold it is (docs/save-other-tab.md, rows P1-P5).
//
// THE PAGE IS THE ONE THAT SHIPS: the lines of src/ConfigurationWebServer.cpp from CONFIG_SHELL_CSS to the end of the radar's
// CONFIG_HTML, compiled with FEATURE_CLOUD_FEED by the C++ compiler, printed, and its placeholders filled with good values.
// It runs in a real headless browser, because the fault is the browser's own refusal to point at a box it cannot show.
//
// Not in run.sh: it needs Chrome or Edge. T3 of check_follow_line_and_tab.py is what CI holds.
//
// RUN:  node test/host/save_other_tab.mjs <repo root> <c++ compiler> [--sabotage]
// EXIT: 0 every row True (with --sabotage: every plant as predicted)   1 a row is off   2 blind (page, browser or probe)

import { execFileSync } from "node:child_process";
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { pathToFileURL } from "node:url";

const [ROOT, CXX, MODE] = process.argv.slice(2);
const BROWSERS = [
  "C:/Program Files/Google/Chrome/Application/chrome.exe",
  "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe",
  "/usr/bin/google-chrome",
  "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
];
const GOOD = {
  RADIUS: "50", BRIGHTNESS: "128", TZ_OFFSET: "", RADAR_UP: "0", LOOKUP_DIST: "10", MQTT_PORT: "1883",
  LATITUDE: "10.00", LONGITUDE: "20.00", DATASRC_CLOUD: "selected", LD_UNSET: "selected", START_SECTION: "location",
};

class Blind extends Error {}
const blind = (why) => { throw new Blind(why); };

function pageOf(source, dir) {
  const from = source.indexOf("#define CONFIG_SHELL_CSS");
  const page = source.indexOf("static const char CONFIG_HTML[] PROGMEM", from);
  const end = source.indexOf('\n)";', page);
  if (from < 0 || page < 0 || end < 0) blind("the page's lines were not found");
  // The two macros, then the page. What lies between them (the diag page, helpers) is not needed.
  const js = source.indexOf("#define CONFIG_SHELL_JS", from);
  const stop = source.indexOf("\n#if", js);   // the first line after the macros; a macro's comments may span lines without a backslash
  if (js < 0 || stop < 0 || stop > page) blind("the end of CONFIG_SHELL_JS was not found");
  const cpp = join(dir, "page.cpp"), exe = join(dir, "page.exe");
  writeFileSync(cpp, "#include <cstdio>\n#define PROGMEM\n#define FEATURE_CLOUD_FEED\n#include \"HighlightAirlines.h\"\n" + source.slice(from, stop) + "\n" +
    source.slice(page, end + 4) + "\nint main() { std::fwrite(CONFIG_HTML, 1, sizeof(CONFIG_HTML) - 1, stdout); }\n");
  execFileSync(CXX, ["-std=c++17", "-static-libgcc", "-static-libstdc++", "-I" + join(ROOT, "include"), cpp, "-o", exe], { stdio: ["ignore", "ignore", "pipe"] });
  const html = execFileSync(exe, { maxBuffer: 1 << 26 }).toString("utf8").replace(/\r\n/g, "\n");
  return html.replace(/%([A-Z0-9_]+)%/g, (_, k) => GOOD[k] ?? "");
}

// Runs in the page, before its own script. Everything the owner does is a click.
function before() {
  window.__sent = 0;
  window.__errors = [];
  window.fetch = (url, o) => {
    if (o && o.method === "POST") window.__sent++;
    return Promise.resolve({ ok: true, status: 200, text: () => Promise.resolve("saved"), json: () => Promise.resolve({}) });
  };
  window.addEventListener("error", (e) => window.__errors.push(String(e.message)));
}

// Runs after the page's script.
async function probe() {
  const out = { rows: {}, notes: [] };
  const settle = () => new Promise((r) => setTimeout(r, 30));
  const form = document.getElementById("cfg");
  const tab = (name) => document.querySelector('.navb[data-go="' + name + '"]').click();
  const open = () => document.querySelector(".navb.on").dataset.go;
  const save = async () => { window.__sent = 0; form.querySelector("input[type=submit]").click(); await settle(); return window.__sent; };
  const home = (el) => el.closest(".sec").dataset.sec.split(" ")[0];
  const reset = () => {
    form.reset();
    document.getElementById("data-source").dispatchEvent(new Event("change"));
    for (const d of form.querySelectorAll("details")) d.open = false;
    if (document.activeElement) document.activeElement.blur();
  };
  const pointedAt = (el) => el.checkVisibility() && el.getClientRects().length > 0 && document.activeElement === el;
  // validity.valid, never checkValidity(): that call sends the same event a refused Save does, so the page would act on it.
  const spoil = (el) => {
    if (el.required) el.value = "";
    else el.value = el.max !== "" ? String(Number(el.max) + 1) : String(Number(el.min) - 1);
    if (el.validity.valid) out.notes.push("could not spoil " + el.name);
  };
  const boxes = [...form.querySelectorAll("input[min],input[max],input[required]")].filter((i) => i.type !== "range");
  const saveTabs = [...document.querySelectorAll(".navb")].map((b) => b.dataset.go).filter((n) => n !== "about");
  out.boxes = boxes.map((b) => b.name + " (" + home(b) + (b.closest("details") ? ", in a fold" : "") + ")");
  out.tabs = saveTabs;

  let ok = true;
  for (const el of boxes) {
    reset(); spoil(el);
    tab(home(el) === "labels" ? "follow" : "labels");
    const sent = await save();
    const good = sent === 0 && pointedAt(el);
    if (!good) out.notes.push("P1 " + el.name + ": sent " + sent + ", tab " + open() + ", cursor in " +
                              (document.activeElement && document.activeElement.name || "nothing"));
    ok = ok && good;
  }
  out.rows.P1 = ok;

  reset();
  const source = document.getElementById("data-source"), details = document.getElementById("local-details");
  source.value = "local"; source.dispatchEvent(new Event("change"));
  if (details.validity.valid) out.notes.push("P2 the question is not required");
  tab("labels");
  out.rows.P2 = (await save()) === 0 && pointedAt(details);

  ok = true;
  for (const name of saveTabs) {
    reset(); tab(name);
    const sent = await save();
    if (sent !== 1 || open() !== name) { ok = false; out.notes.push("P3 " + name + ": sent " + sent + ", tab " + open()); }
  }
  out.rows.P3 = ok;

  const flat = boxes.filter((b) => !b.closest("details"));
  reset(); spoil(flat[0]); tab(home(flat[0]));
  out.rows.P4 = (await save()) === 0 && pointedAt(flat[0]) && open() === home(flat[0]);

  const first = flat[0], second = flat.find((b) => home(b) !== home(first));
  reset(); spoil(first); spoil(second);
  tab(["labels", "follow", "collection"].find((n) => n !== home(first) && n !== home(second)));
  out.rows.P5 = (await save()) === 0 && pointedAt(first) && open() === home(first);

  out.errors = window.__errors;
  const pre = document.createElement("pre");
  pre.id = "probe-report";
  pre.textContent = "PROBE" + btoa(unescape(encodeURIComponent(JSON.stringify(out)))) + "END";
  document.body.appendChild(pre);
}

function run(source, browser) {
  const dir = mkdtempSync(join(tmpdir(), "savetab-"));
  try {
    let html = pageOf(source, dir);
    if (!html.includes("<head>") || !html.includes("</body>")) blind("the compiled page has no head or body");
    html = html.replace("<head>", () => "<head><script>(" + before + ")();</script>")
               .replace(/<\/body>(?![\s\S]*<\/body>)/, () => "<script>(" + probe + ")();</script></body>");
    const file = join(dir, "page.html");
    writeFileSync(file, html);
    const dom = execFileSync(browser, ["--headless", "--disable-gpu", "--no-sandbox", "--no-first-run", "--window-size=1200,900",
      "--virtual-time-budget=20000", "--user-data-dir=" + join(dir, "profile"), "--dump-dom", pathToFileURL(file).href],
      { maxBuffer: 1 << 26, stdio: ["ignore", "pipe", "ignore"], timeout: 90000 }).toString("utf8");
    const m = dom.match(/PROBE([A-Za-z0-9+/=]+)END/);
    if (!m) blind("the probe left no report");
    const rep = JSON.parse(Buffer.from(m[1], "base64").toString("utf8"));
    if (rep.errors.length) blind("the page's script failed: " + rep.errors.join("; "));
    if (rep.boxes.length < 5) blind("only " + rep.boxes.length + " boxes with a limit were found");
    if (rep.tabs.length !== 7) blind(rep.tabs.length + " tabs with a Save, not 7");
    if (rep.notes.some((n) => /could not spoil|not required/.test(n))) blind(rep.notes.join("; "));
    return rep;
  } finally {
    try { rmSync(dir, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 }); } catch { /* the browser still holds its profile */ }
  }
}

// The same breaks as S5-S9 of sabotage_follow_line_and_tab.py: [label, old, new, rows that must go red].
const PLANTS = [
  ["S5 not in the capture phase", "}, true);   // capture: this event does not bubble", "}, false);", ["P1", "P2", "P5"]],
  ["S6 the folds stay closed", "d.open = true;", ";", ["P1"]],
  ["S7 the tab is not opened", "showSection(sec.dataset.sec.split(' ')[0]);", ";", ["P1", "P2", "P5"]],
  ["S8 the browser's message is cancelled", "if (refused) return;", "e.preventDefault(); if (refused) return;", ["P1", "P2", "P4", "P5"]],
  ["S9 every refused box is acted on", "if (refused) return;", "", ["P5"]],
];

try {
  if (!ROOT || !CXX) blind("usage: node save_other_tab.mjs <repo root> <c++ compiler> [--sabotage]");
  const browser = BROWSERS.find((b) => existsSync(b)) ?? blind("no Chrome or Edge found");
  const source = readFileSync(join(ROOT, "src", "ConfigurationWebServer.cpp"), "utf8");
  const rep = run(source, browser);
  console.log("browser: " + browser + "\nboxes with a limit: " + rep.boxes.join(", "));
  for (const n of rep.notes) console.log("  " + n);
  for (const [k, v] of Object.entries(rep.rows)) console.log(k + ": " + (v ? "True" : "False"));
  let bad = Object.values(rep.rows).some((v) => !v);
  if (MODE === "--sabotage") {
    if (bad) blind("the unplanted page is not all True, so no plant can be read");
    for (const [label, old, now, want] of PLANTS) {
      if (source.split(old).length !== 2) blind(label + ": the anchor occurs " + (source.split(old).length - 1) + " times");
      const rows = run(source.replace(old, () => now), browser).rows;
      const red = Object.keys(rows).filter((k) => !rows[k]);
      const ok = red.join() === want.join();
      console.log("  " + (ok ? "ok  " : "FAIL") + " " + label + ": red [" + red + "] (want [" + want + "])");
      bad ||= !ok;
    }
    console.log(bad ? "SAVE OTHER TAB SABOTAGES: NOT AS PREDICTED" : "SAVE OTHER TAB SABOTAGES AS PREDICTED");
  }
  process.exitCode = bad ? 1 : 0;
} catch (e) {
  console.error("BLIND: " + (e instanceof Blind ? e.message : e.stack));
  process.exitCode = 2;
}

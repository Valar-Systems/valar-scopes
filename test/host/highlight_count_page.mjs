#!/usr/bin/env node
// The live count under the "Also color" box, run the way the page runs it (the owner's word of 17 Dec: "live count: yes,
// with the long-entry note"). This half GRADES NOTHING: it lifts the page's own script out of
// src/ConfigurationWebServer.cpp, runs it on each case of the corpus below, and writes what the page would show.
// test/host/test_highlight_count.cpp grades that against the save, computed through include/PrefixMatch.h.
//
// THE LIFT: the source's C++ raw strings R"(...)" joined in order (as scripts/check-setup-banner.mjs does), then the
// <script> that comes right after <span class="hint" id="hl-n"></span>, with nothing but white space between. The script
// runs under a small fake DOM, three ways per case, so that a script which counts once and never again is caught:
//   load    the box and the ticks already set, then the script runs;
//   input   the script runs on an empty form, then the box and the ticks are set and every 'input' listener is called;
//   change  the same, with the 'change' listeners.
//
// WHAT THE SAVE RECEIVES: the custom text as a browser posts it, every line break as CR LF (the page keeps LF in the
// box's value; the form's POST turns each into CR LF), and the ticked codes in the order the page lists them. Not
// covered, on purpose: a lone UTF-16 surrogate (a browser posts U+FFFD for it, so two different ones post the same
// bytes) and a NUL (the save reads the value as a C string).
//
// RUN:  node highlight_count_page.mjs <src/ConfigurationWebServer.cpp> <out file>
// OUT:  one line per case: <id> <custom as posted> <ticked, comma-separated> <load text> <input text> <change text>,
//       each field hex of its UTF-8 bytes, "-" for an empty one.
// EXIT: 0 written; 2 blind (the span or the script was not found, the script threw, or it set no text on load).

import { readFileSync, writeFileSync } from "node:fs";

const A = (from, to) => Array.from({ length: to - from + 1 }, (_, i) => "A" + (from + i));

// [id, the custom box's value, the ticked codes]. Each id's count and note are pinned by hand in the grader.
export const CASES = [
  ["empty", "", []],
  ["one", "SKW", []],
  ["box_only", "", ["SKW", "ASA"]],
  ["box_typed_same", "SKW", ["SKW"]],
  ["box_typed_case", "skw", ["SKW"]],
  ["typed_case", "N123AB, n123ab", []],
  ["typed_dup", "N123AB, N123AB ,N123AB", []],
  ["semis", "SKW;;ASA;", []],
  ["trailing_comma", "SKW, ASA,", []],
  ["crlf", "SKW\r\nASA\r\n", []],
  ["vtab", "\vSKW\v", ["SKW"]],
  ["tab_ff", "\tASA\f, \fASA\t", []],
  ["nbsp_dup", " SKW", ["SKW"]],
  ["nbsp_long", " ABCDEFGHIJKLMN", []],
  ["len15", "ABCDEFGHIJKLMNO", []],
  ["len16", "ABCDEFGHIJKLMNOP", []],
  ["two_byte_16", "Å".repeat(8), []],
  ["two_byte_14", "Å".repeat(7), []],
  ["four_byte_16", "ABCDEFGHIJKL\u{1F6E9}", []],
  ["n16", A(1, 16).join(","), []],
  ["n17", A(1, 17).join(","), []],
  ["n16_boxdup", [...A(1, 15), "SKW"].join(","), ["SKW"]],
  ["n17_box", A(1, 16).join(","), ["SKW"]],
  ["many_then_long", [...A(1, 17), "ABCDEFGHIJKLMNOP"].join(", "), []],
  ["long_then_many", ["ABCDEFGHIJKLMNOP", ...A(1, 17)].join(", "), []],
  ["two_long", "ABCDEFGHIJKLMNOP, QRSTUVWXYZABCDEFG", []],
  ["blank", " , ;\t\r\n\f", []],
  ["inner_space", "N 123, N  123", []],
];

class Blind extends Error {}

export function pageScript(cpp) {
  return [...cpp.matchAll(/R"\(([\s\S]*?)\)"/g)].map((m) => m[1]).join("");
}

export function lift(cpp) {
  const html = pageScript(cpp);
  const span = '<span class="hint" id="hl-n"></span>';
  const at = html.indexOf(span);
  if (at < 0) throw new Blind("the hl-n span");
  if (html.indexOf(span, at + 1) >= 0) throw new Blind("the hl-n span appears twice");
  const s0 = html.indexOf("<script>", at);
  const s1 = s0 < 0 ? -1 : html.indexOf("</script>", s0);
  if (s0 < 0 || s1 < 0) throw new Blind("the script after the hl-n span");
  if (html.slice(at + span.length, s0).trim() !== "") throw new Blind("something between the span and its script");
  return html.slice(s0 + "<script>".length, s1);
}

function page(custom, ticked) {
  const listeners = {};
  const state = { custom, ticked: ticked.slice() };
  const box = { get value() { return state.custom; } };
  const out = { textContent: undefined };
  const form = {
    elements: { "hl-custom": box },
    querySelectorAll(sel) {
      if (sel !== "[name=hl-a]:checked") throw new Error("an unexpected selector: " + sel);
      return state.ticked.map((v) => ({ value: v }));
    },
    addEventListener(type, fn) { (listeners[type] ||= []).push(fn); },
  };
  const document = {
    getElementById(id) {
      if (id === "cfg") return form;
      if (id === "hl-n") return out;
      throw new Error("an unexpected id: " + id);
    },
  };
  return { document, out, listeners, state };
}

function runScript(script, p) {
  new Function("document", "TextEncoder", script)(p.document, TextEncoder);
}

function threeWays(script, custom, ticked) {
  const load = page(custom, ticked);
  runScript(script, load);
  if (typeof load.out.textContent !== "string") throw new Blind("no text on load");
  const texts = [load.out.textContent];
  for (const type of ["input", "change"]) {
    const p = page("", []);
    runScript(script, p);
    p.state.custom = custom;
    p.state.ticked = ticked.slice();
    for (const fn of p.listeners[type] || []) fn({ type });
    texts.push(String(p.out.textContent));
  }
  return texts;
}

const hex = (s) => (s === "" ? "-" : Buffer.from(s, "utf8").toString("hex"));
const posted = (s) => s.replace(/\r\n|\r|\n/g, "\r\n");

function main() {
  const [src, outPath] = process.argv.slice(2);
  if (!src || !outPath) {
    console.log("usage: node highlight_count_page.mjs <src/ConfigurationWebServer.cpp> <out file>");
    return 2;
  }
  try {
    const script = lift(readFileSync(src, "utf8"));
    const lines = CASES.map(([id, custom, ticked]) => {
      const t = threeWays(script, custom, ticked);
      return [id, hex(posted(custom)), ticked.length ? ticked.map(hex).join(",") : "-", ...t.map(hex)].join(" ");
    });
    writeFileSync(outPath, lines.join("\n") + "\n");
    console.log(`highlight count page: ${CASES.length} cases written, the script lifted (${script.length} characters)`);
    return 0;
  } catch (e) {
    console.log(`highlight count page: BLIND -- ${e instanceof Blind ? "not found: " : ""}${e.message}`);
    return 2;
  }
}

process.exit(main());

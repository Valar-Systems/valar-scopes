#!/usr/bin/env node
/**
 * embed-santa-stops.mjs -- Santa's stop table from the firmware's baked airports (the Santa registration, D8: "public
 * list"). Reads include/Airports.h AIRPORTS[] and writes src/santa/stops.generated.ts, in file order: a stop's index
 * is its hex (0xB12000 + 2 * index + direction), so the order IS the contract with every board's cached card.
 *
 * Never fitted to where boards are: the list is the firmware's own, already public.
 *
 *   node scripts/embed-santa-stops.mjs           regenerate
 *   node scripts/embed-santa-stops.mjs --check   fail if stale
 *
 * test/santa-sleigh.test.ts S01 re-reads the header independently, so a stale file fails the suite as well.
 */
import { readFileSync, writeFileSync } from "node:fs";
import { join, dirname } from "node:path";
import { fileURLToPath } from "node:url";

const HERE = dirname(fileURLToPath(import.meta.url));
const HEADER = join(HERE, "..", "..", "include", "Airports.h");
const OUT = join(HERE, "..", "src", "santa", "stops.generated.ts");

const text = readFileSync(HEADER, "utf8");
const at = text.indexOf("AIRPORTS[] = {");
if (at < 0) {
  console.error(`no AIRPORTS[] in ${HEADER}`);
  process.exit(2);
}
const end = text.indexOf("};", at);
if (end < 0) {
  console.error(`no end of AIRPORTS[] in ${HEADER}`); // never slice by -1: that is the rest of the file, not the table
  process.exit(2);
}
const table = text.slice(at, end).replace(/\/\/[^\n]*/g, "").replace(/\/\*[\s\S]*?\*\//g, "");
const stops = [...table.matchAll(/\{\s*(-?\d+(?:\.\d+)?)f,\s*(-?\d+(?:\.\d+)?)f,\s*"([A-Z0-9]{3})"\s*\}/g)].map((m) => [
  m[3],
  Number(m[1]),
  Number(m[2]),
]);
if (stops.length < 200) {
  console.error(`only ${stops.length} stops parsed from ${HEADER}: refusing to write a short table`);
  process.exit(2);
}
if (new Set(stops.map((s) => s[0])).size !== stops.length) {
  console.error("duplicate airport code in the header: a stop's code must name one place");
  process.exit(2);
}

let body =
  "// GENERATED FILE -- DO NOT EDIT. Source: include/Airports.h AIRPORTS[], by `node scripts/embed-santa-stops.mjs`.\n" +
  "// The index is the contract: Santa's hex is 0xB12000 + 2 * index + direction (src/santa/santa.ts).\n" +
  "export const STOP_ROWS: ReadonlyArray<readonly [string, number, number]> = [\n";
for (const [code, lat, lon] of stops) body += `  [${JSON.stringify(code)}, ${lat}, ${lon}],\n`;
body += "];\n";

if (process.argv.includes("--check")) {
  let current = "";
  try {
    current = readFileSync(OUT, "utf8");
  } catch {
    /* absent counts as stale */
  }
  if (current.replace(/\r\n/g, "\n") !== body) { // a CRLF checkout of the same table is current, not stale
    console.error(`${OUT} is stale: run node scripts/embed-santa-stops.mjs`);
    process.exit(1);
  }
  console.log(`stops.generated.ts is current (${stops.length} stops)`);
} else {
  writeFileSync(OUT, body);
  console.log(`wrote ${OUT} (${stops.length} stops)`);
}

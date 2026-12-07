/**
 * embed-santa-picture.ts -- Santa's picture into the Worker (the Santa registration, section 5 and correction 8; D7:
 * the owner supplies it). Reads proxy/santa-picture/{legacy,240,412,480}.jpg -- made from his picture by
 * render-santa-picture.ts with the photo library's own renders -- and writes two modules:
 *
 *   src/santa/picture-keys.generated.ts    size label -> content-addressed key (his card's `p`; tiny)
 *   src/santa/picture-bytes.generated.ts   key -> bytes (served by the device Worker's photo route only)
 *
 * Two modules, not one, so the bytes stay out of the screen service's bundle: santa.ts is on the screen's path through
 * enrich.ts and needs only the keys (D6: boards only).
 *
 * ALL FOUR FILES OR NONE. None is the state before the picture lands: both tables empty, and his card has no `p`. A
 * partial set is refused, because a board whose size is missing would get no picture while the others do -- a gap
 * that looks like a bug on one SKU. Each file must be a baseline JPEG of exactly its size (the on-device decoder
 * cannot read progressive, and the legacy slot clips rather than scales), and its key is deriveBlobKey("SANTA",
 * bytes): the library's own derivation, so the key matches the photo route's shape.
 *
 *   npx tsx scripts/embed-santa-picture.ts           regenerate
 *   npx tsx scripts/embed-santa-picture.ts --check   fail if stale (runs in CI)
 */
import { existsSync, readFileSync, readdirSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { deriveBlobKey, isBaselineJpeg } from "../src/photolicense";
import { jpegSize } from "../src/santa/jpeg";

const HERE = dirname(fileURLToPath(import.meta.url));
const DIR = join(HERE, "..", "santa-picture");
const OUT_KEYS = join(HERE, "..", "src", "santa", "picture-keys.generated.ts");
const OUT_BYTES = join(HERE, "..", "src", "santa", "picture-bytes.generated.ts");

// Label, width, height. "legacy" is what santa.ts looks up when squareSizeFor() returns null; the squares are the
// sizes it returns. In this order in both modules.
const SIZES: readonly [string, number, number][] = [
  ["legacy", 150, 100],
  ["240", 240, 240],
  ["412", 412, 412],
  ["480", 480, 480],
];

function fail(msg: string): never {
  console.error(msg);
  process.exit(2);
}

async function main(): Promise<void> {
  const expected = SIZES.map(([label]) => `${label}.jpg`);
  const present = existsSync(DIR) ? readdirSync(DIR).filter((f) => /\.jpe?g$/i.test(f)).sort() : [];
  if (present.length > 0) {
    const missing = expected.filter((f) => !present.includes(f));
    const extra = present.filter((f) => !expected.includes(f));
    if (missing.length || extra.length) {
      fail(`santa-picture/ must hold all four of ${expected.join(", ")} or none: missing [${missing.join(", ")}], extra [${extra.join(", ")}]`);
    }
  }

  const rows: { label: string; key: string; b64: string; bytes: number }[] = [];
  if (present.length > 0) {
    for (const [label, w, h] of SIZES) {
      const buf = readFileSync(join(DIR, `${label}.jpg`));
      const u8 = new Uint8Array(buf);
      if (!isBaselineJpeg(u8)) fail(`${label}.jpg is not a baseline JPEG (progressive, or not a JPEG)`);
      const size = jpegSize(u8);
      if (!size || size[0] !== w || size[1] !== h) fail(`${label}.jpg is ${size ? `${size[0]}x${size[1]}` : "unreadable"}, not ${w}x${h}`);
      rows.push({ label, key: await deriveBlobKey("SANTA", u8), b64: buf.toString("base64"), bytes: buf.length });
    }
  }

  const keys =
    "// GENERATED FILE -- DO NOT EDIT. Source: proxy/santa-picture/*.jpg, by `npx tsx scripts/embed-santa-picture.ts`;\n" +
    "// CI fails if it is stale. Santa's picture (the Santa registration, section 5): size label -> content-addressed key,\n" +
    "// \"legacy\" for the 150x100 rectangle. Empty until the owner's picture is embedded; then his card carries `p`.\n\n" +
    "export const SANTA_PICTURE_KEYS: Readonly<Record<string, string>> = {\n" +
    rows.map((r) => `  ${JSON.stringify(r.label)}: ${JSON.stringify(r.key)},\n`).join("") +
    "};\n";

  const bytes =
    "// GENERATED FILE -- DO NOT EDIT. Source: proxy/santa-picture/*.jpg, by `npx tsx scripts/embed-santa-picture.ts`;\n" +
    "// CI fails if it is stale. Santa's picture bytes, by key: imported by src/santa/picture.ts alone, which only the\n" +
    "// device Worker's photo route calls, so the screen service's bundle never carries them. Decoded once at module scope.\n\n" +
    "const B64: Record<string, string> = {\n" +
    rows.map((r) => `  ${JSON.stringify(r.key)}: ${JSON.stringify(r.b64)},\n`).join("") +
    "};\n\n" +
    "function decode(b64: string): Uint8Array {\n" +
    "  const bin = atob(b64);\n" +
    "  const out = new Uint8Array(bin.length);\n" +
    "  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);\n" +
    "  return out;\n" +
    "}\n\n" +
    "export const SANTA_PICTURE_BYTES: ReadonlyMap<string, Uint8Array> = new Map(\n" +
    "  Object.entries(B64).map(([k, v]): [string, Uint8Array] => [k, decode(v)]),\n" +
    ");\n";

  const total = rows.reduce((n, r) => n + r.bytes, 0);
  const b64Total = rows.reduce((n, r) => n + r.b64.length, 0);

  if (process.argv.includes("--check")) {
    const lf = (t: string) => t.replace(/\r\n/g, "\n");
    let stale = 0;
    for (const [path, want] of [[OUT_KEYS, keys], [OUT_BYTES, bytes]] as const) {
      const have = existsSync(path) ? readFileSync(path, "utf8") : null;
      if (have === null) {
        console.error(`${path} is missing. Run: npx tsx scripts/embed-santa-picture.ts`);
        stale++;
      } else if (lf(have) !== lf(want)) {
        console.error(`${path} is STALE. Run: npx tsx scripts/embed-santa-picture.ts`);
        stale++;
      }
    }
    if (stale) process.exit(1);
    console.log(`santa picture embed is current (${rows.length} file(s), ${total} B)`);
    return;
  }

  writeFileSync(OUT_KEYS, keys);
  writeFileSync(OUT_BYTES, bytes);
  console.log(`embedded ${rows.length} file(s), ${total} B (${b64Total} B as base64 in the bundle)`);
  for (const r of rows) console.log(`  ${r.label.padEnd(6)} ${String(r.bytes).padStart(7)} B  ${r.key}`);
}

main().catch((e: unknown) => {
  console.error(e instanceof Error ? e.message : String(e));
  process.exit(2);
});

/**
 * render-santa-picture.ts -- the owner's picture (D7) into the four files embed-santa-picture.ts embeds (the Santa
 * registration, section 5 and correction 8). It uses the photo library's OWN renders (photo-render.ts: renderRect,
 * renderSquares), so his picture gets exactly what every library photo gets: baseline JPEG at q82, EXIF stripped, the
 * 150x100 rectangle, and the scrimmed full-bleed squares.
 *
 *   npx tsx scripts/render-santa-picture.ts <source image> [--focus x,y] [--zoom z] [--out <dir>]
 *
 * Writes {legacy,240,412,480}.jpg into proxy/santa-picture/ (or --out, to look at them somewhere else first) and
 * prints each file's size and key. It writes nothing else: no KV, no network.
 *
 * Then LOOK at the four files -- the 240 in the disc, as the C185 alias was checked (photos.ts) -- before running
 * embed-santa-picture.ts. A file nobody looked at is not ready to embed.
 */
import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { deriveBlobKey } from "../src/photolicense";
import { SQUARE_SIZES, renderRect, renderSquares } from "./photo-render";

const HERE = dirname(fileURLToPath(import.meta.url));

function fail(msg: string): never {
  console.error(msg);
  process.exit(2);
}

async function main(): Promise<void> {
  const argv = process.argv.slice(2);
  const opt = (name: string): string | undefined => {
    const i = argv.indexOf(name);
    if (i < 0) return undefined;
    const v = argv[i + 1];
    if (v === undefined || v.startsWith("--")) fail(`${name} needs a value`);
    return v;
  };
  const known = new Set(["--focus", "--zoom", "--out"]);
  const positional = argv.filter((a, i) => !a.startsWith("--") && !known.has(argv[i - 1] ?? ""));
  if (positional.length !== 1) fail("usage: render-santa-picture.ts <source image> [--focus x,y] [--zoom z] [--out <dir>]");
  const source = positional[0] as string;

  let focus: [number, number] | undefined;
  const f = opt("--focus");
  if (f !== undefined) {
    const parts = f.split(",").map(Number);
    if (parts.length !== 2 || parts.some((n) => !Number.isFinite(n) || n < 0 || n > 1)) fail("--focus is x,y, each 0..1");
    focus = [parts[0] as number, parts[1] as number];
  }
  let zoom: number | undefined;
  const z = opt("--zoom");
  if (z !== undefined) {
    zoom = Number(z);
    if (!Number.isFinite(zoom) || zoom < 1) fail("--zoom is a number >= 1");
  }
  const out = opt("--out") ?? join(HERE, "..", "santa-picture");

  const sharp = (await import("sharp")).default as unknown as typeof import("sharp");
  const src = readFileSync(source);
  // kind "hex": it IS him (the card shows it uncaptioned, pk "hex"); target "SANTA" names his keys.
  const row = { kind: "hex", target: "SANTA", ...(focus ? { focus } : {}), ...(zoom !== undefined ? { zoom } : {}) };

  const rect = await renderRect(sharp, src, row);
  const squares = await renderSquares(sharp, src, row);
  const sizes = squares.map((s) => s.size);
  if (sizes.join(",") !== SQUARE_SIZES.join(",")) fail(`renderSquares gave sizes [${sizes.join(", ")}], not [${SQUARE_SIZES.join(", ")}]`);

  mkdirSync(out, { recursive: true });
  const files: [string, Buffer][] = [["legacy.jpg", rect], ...squares.map((s): [string, Buffer] => [`${s.size}.jpg`, s.buf])];
  for (const [name, buf] of files) {
    writeFileSync(join(out, name), buf);
    console.log(`  ${name.padEnd(10)} ${String(buf.length).padStart(7)} B  ${await deriveBlobKey("SANTA", new Uint8Array(buf))}`);
  }
  console.log(`wrote ${files.length} files to ${out}. LOOK at them, then: npx tsx scripts/embed-santa-picture.ts`);
}

main().catch((e: unknown) => {
  console.error(e instanceof Error ? e.message : String(e));
  process.exit(2);
});

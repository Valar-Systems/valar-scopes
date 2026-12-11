// P00-P05 of the Santa registration's picture block (correction 8, from section 5): his picture, in the bundle.
//   P00  the four files: exactly legacy/240/412/480.jpg, each a baseline JPEG of exactly its size
//   P01  each size served byte-exact, fetched by the card's own `p`
//   P02  the card names the key for its square size (the file's content key; pk "hex")
//   P03  no KV read for his keys, and no fetch
//   P04  CONTROL: the same spy sees a library key's KV read (so P03's absence is observable)
//   P05  CONTROL: outside the envelope the empty body carries no `p`, for every size
//
// BEFORE THE PICTURE LANDS (santa-picture/ holds no JPEG, both generated tables are empty): P00-P03 are red, each at
// its first assertion, "the picture is here", and P04-P05 are green. That is the frozen prediction for the commit that
// adds this file, not a defect. The files' bytes come from santa-picture/ through vitest.config.mts, never from the
// generated modules, so P01 compares what is served with the source.
import { env, fetchMock } from "cloudflare:test";
import { afterEach, beforeAll, describe, expect, it, vi } from "vitest";
import files from "virtual:santa-picture-files";
import { deriveBlobKey, isBaselineJpeg } from "../src/photolicense";
import { FULLBLEED_MIN_FW, isValidPhotoKey } from "../src/photos";
import { jpegSize } from "../src/santa/jpeg";
import { STOPS, __resetSantaForTests, hexFor } from "../src/santa/santa";
import { apiRequest, call } from "./helpers";

beforeAll(() => {
  fetchMock.activate();
  fetchMock.disableNetConnect();
});
afterEach(() => vi.restoreAllMocks());

const MID = 1798156800; // 2026-12-25T00:00Z, inside the envelope
const midOffset = () => MID - Math.floor(Date.now() / 1000);
const outsideOffset = () => midOffset() - 14 * 86400; // 2026-12-11, whatever the day: before the envelope
const MXP = STOPS.findIndex((s) => s.code === "MXP");
const FW = String(FULLBLEED_MIN_FW); // the first full-bleed firmware, read from photos.ts rather than typed

/** Each size: its file, its pixels, and the headers a board of that size sends (squareSizeFor's own inputs). */
const SIZES = [
  { file: "legacy.jpg", w: 150, h: 100, headers: {} as Record<string, string> }, // no FW header: the rectangle
  { file: "240.jpg", w: 240, h: 240, headers: { "X-Blip-FW": FW, "X-Blip-Model": "s3-128" } },
  { file: "412.jpg", w: 412, h: 412, headers: { "X-Blip-FW": FW, "X-Blip-Model": "s3-146" } },
  { file: "480.jpg", w: 480, h: 480, headers: { "X-Blip-FW": FW, "X-Blip-Model": "s3-21" } },
];

function bytesOf(name: string): Uint8Array | null {
  const b64 = files[name];
  if (b64 === undefined) return null;
  const bin = atob(b64);
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
}

/** A KV that records every key read (santa-wire.test.ts's spy, without the seamed failure). */
function spyKv(): { kv: KVNamespace; reads: string[] } {
  const base = env.ENRICH_KV;
  const reads: string[] = [];
  const kv = {
    get: (key: string, ...a: unknown[]) => {
      reads.push(key);
      return (base.get as (k: string, ...x: unknown[]) => unknown)(key, ...a);
    },
    getWithMetadata: (key: string, ...a: unknown[]) => {
      reads.push(key);
      return (base.getWithMetadata as (k: string, ...x: unknown[]) => unknown)(key, ...a);
    },
    put: base.put.bind(base),
    list: base.list.bind(base),
    delete: base.delete.bind(base),
  } as unknown as KVNamespace;
  return { kv, reads };
}

/** His card for MXP (NPOL -> MXP) as a board with these headers asks for it, at `offset`. */
async function card(headers: Record<string, string>, offset = midOffset()): Promise<Record<string, unknown>> {
  __resetSantaForTests();
  const res = await call(apiRequest(`/v1/enrich/${hexFor(MXP, 0)}?cs=SANTA&lat=47.40&lon=8.55&trk=180`, headers), {
    SANTA_CLOCK_OFFSET_S: String(offset),
  });
  expect(res.status).toBe(200);
  return (await res.json()) as Record<string, unknown>;
}

describe("Santa's picture (the registration, section 5 and correction 8)", () => {
  it("P00 the four files: exactly legacy/240/412/480.jpg, each a baseline JPEG of exactly its size", () => {
    expect(Object.keys(files).sort(), "the picture is here: all four files").toEqual(SIZES.map((s) => s.file).sort());
    for (const s of SIZES) {
      const b = bytesOf(s.file) as Uint8Array;
      expect(isBaselineJpeg(b), `${s.file} is baseline`).toBe(true);
      expect(jpegSize(b), `${s.file} is ${s.w}x${s.h}`).toEqual([s.w, s.h]);
    }
  });

  it("P01 each size served byte-exact, fetched by the card's own p, with the library's headers", async () => {
    expect(MXP).toBeGreaterThanOrEqual(0);
    for (const s of SIZES) {
      const b = bytesOf(s.file);
      expect(b, `the picture is here: ${s.file}`).not.toBeNull();
      const c = await card(s.headers);
      expect(typeof c.p, `${s.file}: the card has a p`).toBe("string");
      const res = await call(apiRequest(c.p as string));
      expect(res.status).toBe(200);
      expect(res.headers.get("Content-Type")).toBe("image/jpeg");
      expect(res.headers.get("Content-Length")).toBe(String((b as Uint8Array).byteLength));
      expect(res.headers.get("Cache-Control")).toBe("public, max-age=31536000, immutable");
      expect(new Uint8Array(await res.arrayBuffer())).toEqual(b);
    }
  });

  it("P02 the card names the key for its square size: the file's own content key, pk hex", async () => {
    for (const s of SIZES) {
      const b = bytesOf(s.file);
      expect(b, `the picture is here: ${s.file}`).not.toBeNull();
      const key = await deriveBlobKey("SANTA", b as Uint8Array);
      expect(isValidPhotoKey(key)).toBe(true);
      const c = await card(s.headers);
      expect(c.tn).toBe("Reindeer sleigh"); // his card, not the empty body
      expect(c.p).toBe(`/api/v1/blipscope/photo/${key}`);
      expect(c.pk).toBe("hex");
    }
  });

  it("P03 no KV read for his keys, and no fetch", async () => {
    for (const s of SIZES) {
      const b = bytesOf(s.file);
      expect(b, `the picture is here: ${s.file}`).not.toBeNull();
      const key = await deriveBlobKey("SANTA", b as Uint8Array);
      const spy = vi.spyOn(globalThis, "fetch");
      const k = spyKv();
      const res = await call(apiRequest(`/v1/photo/${key}`), { ENRICH_KV: k.kv });
      expect(res.status).toBe(200);
      expect(k.reads.filter((r) => r.startsWith("photo:"))).toEqual([]);
      expect(spy).not.toHaveBeenCalled();
      spy.mockRestore();
    }
  });

  it("P04 CONTROL: a library key reads KV through the same spy (P03's absence is observable)", async () => {
    const k = spyKv();
    await call(apiRequest("/v1/photo/photo:A320-deadbeef"), { ENRICH_KV: k.kv });
    expect(k.reads).toContain("photo:A320-deadbeef");
  });

  it("P05 CONTROL: outside the envelope the empty body carries no p, for every size", async () => {
    for (const s of SIZES) {
      expect(await card(s.headers, outsideOffset())).toEqual({ v: 1, r: "", t: "", tn: "", op: "", o: "", d: "" });
    }
  });
});

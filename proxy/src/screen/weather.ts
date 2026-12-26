// The screen's weather method (registration _handoffs/uk-data/screen-weather-registration-20261217.md, accepted 2026-12-17,
// and its amendment 1): the boards' /wx/cref crop for a place, answered by RPC instead of HTTP.
//
// ONE SOURCE FOR THE CROP. Every step below is the boards' own function from src/wx/, called unchanged and in the order
// handleWx calls it (src/wx/handler.ts): quantise, servedProduct, readLatest, the age limit, cropEtag, the not-modified
// check, frameMeta, cropCellBox, boxMissesGrid / tilesFor / tiledCellAt, encodeBox, CAP_BYTES. This file only replaces the
// Request and the Response: the place arrives as numbers, and the answer is a value. test/screen-weather.test.ts derives
// every expected crop and ETag from handleWx itself, so a step that drifted from the boards' would be red there.
//
// READ-ONLY. The radar bucket is written only by the ingest. The screen holds it as `ReadOnlyR2`, a view with `get` and
// nothing else, so no write can be written here; check-screen.ts P-W2 keeps every mention of the binding to the env type,
// the unbound refusal and this wrap.
//
// NOTHING IS LOGGED. The place, the ETag (it embeds the place) and the frame key are subjects; dispatch counts the call.
import { type Counted, answered, refusal } from "./answer";
import { type Place, parsePlace } from "./details";
import { CAP_BYTES, boxMissesGrid, cropCellBox, encodeBox, quantise } from "../wx/crop";
import { NO_COVERAGE, frameMeta, tileBytes, tileOffset, tiledCellAt, tilesFor } from "../wx/grid";
import { readLatest } from "../wx/handler";
import { cropEtag, frameKey, productById } from "../wx/products";
import { servedProduct } from "../wx/region";

/** The radar bucket as the screen may hold it: reads only. */
export type ReadOnlyR2 = Pick<R2Bucket, "get">;
export const readOnlyR2 = (bucket: R2Bucket): ReadOnlyR2 => ({ get: bucket.get.bind(bucket) });

/** The product the method serves, as the boards' /wx/cref is requested; servedProduct routes it by region. */
const REQUESTED = productById("cref");

/** A weather place: three finite numbers (parsePlace, the snapshot's rule) inside the boards' own bounds
 *  (handler.ts:73-75, on numbers rather than parsed strings). The handler checks it BEFORE the shield, so a place
 *  that can never be answered spends no shield call and no read. */
export function weatherPlace(v: unknown): Place | null {
  const place = parsePlace(v);
  return place && Math.abs(place.lat) <= 90 && Math.abs(place.lon) <= 180 && place.r > 0 ? place : null;
}

/** args = { place: { lat, lon, r }, etag?: string }. Refusals before the picture read nothing. */
export async function weatherAnswer(wx: ReadOnlyR2, raw: unknown, nowS: number = Date.now() / 1000): Promise<Counted> {
  const a = raw && typeof raw === "object" ? (raw as Record<string, unknown>) : {};
  const place = weatherPlace(a.place);
  if (!place) return refusal("place_not_allowed");
  if (!REQUESTED) return refusal("error");
  const q = quantise(place.lat, place.lon, place.r);
  const p = servedProduct(REQUESTED, q.lat, q.lon);

  const rec = await readLatest(wx, p);
  if (!rec || nowS - rec.epoch > p.maxAgeS) return refusal("stale");

  const etag = cropEtag(p, rec.epoch, q.lat2, q.lon2, q.rKm);
  // The served product's device age, on the crop and the not-modified answer alike, as the boards' 200 and 304.
  const age = p.deviceMaxAgeS !== undefined ? { maxAgeS: p.deviceMaxAgeS } : {};
  if (typeof a.etag === "string" && a.etag === etag) {
    return answered({ product: p.id, frame: rec.epoch, etag, notModified: true, ...age });
  }

  const m = frameMeta(p.id, rec.epoch, { ni: rec.ni, nj: rec.nj, la1: rec.la1, lo1: rec.lo1, di: rec.di, dj: rec.dj }, rec.tile);
  const box = cropCellBox(m, q);
  let cellAt: (r: number, c: number) => number;
  if (boxMissesGrid(m, box)) {
    cellAt = () => NO_COVERAGE;
  } else {
    const want = tilesFor(m, box.r0, box.r0 + box.rows - 1, box.c0, box.c0 + box.cols - 1);
    const got = await Promise.all(want.map(async ([ty, tx]) => {
      const o = await wx.get(frameKey(p, rec.epoch), { range: { offset: tileOffset(m, ty, tx), length: tileBytes(m.tile) } });
      return o ? [`${ty}-${tx}`, new Uint8Array(await o.arrayBuffer())] as const : null;
    }));
    if (got.some((t) => !t || t[1].length !== tileBytes(m.tile))) return refusal("stale");
    cellAt = tiledCellAt(m, new Map(got as Array<readonly [string, Uint8Array]>));
  }
  const crop = encodeBox(m, rec.epoch, box, cellAt);
  if (crop.bytes.length > CAP_BYTES) return refusal("place_not_allowed");
  return answered({ product: p.id, frame: rec.epoch, etag, crop: crop.bytes, ...age });
}

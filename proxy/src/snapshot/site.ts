// The website's reader: one question, "what is flying near this place?", answered from the picture the holder holds
// (snapshot plan, site first). No part of it fetches from adsb.fi, however often it is asked.
//
// THE PLACE. A visitor's place is rounded to 2 decimals in their browser, before it is sent. This end REFUSES anything
// finer instead of rounding it: if a finer place ever arrives, the page has a bug and is saying more than the visitor
// was told it would, and quietly rounding it here would hide that. No place is logged, stored or repeated in an answer.
//
// IT NEVER THROWS. Every failure is one of the two refusals below, so the page has two cases to handle and not three.

import type { HeldAircraft } from "./parse";

/** Fixed, so a caller cannot ask for a wider area: 27 NM covers the page's 40 km radar and the margin it keeps. */
export const SITE_DIST_NM = 27;

export type SiteRefusal = { ok: false; error: "bad_place" | "no_snapshot" };

export type SiteAnswer =
  | {
      ok: true;
      /** Nearest first; each carries the holder's kept fields and `dst`, its distance in nautical miles. */
      ac: (HeldAircraft & { dst: number })[];
      /** The picture's own time, exactly as sent, and the same instant in epoch ms. */
      now: number;
      nowMs: number;
      /** How old the picture was when this answer was made. The page decides what is too old to draw. */
      ageMs: number;
      total: number;
    }
  | SiteRefusal;

/** A place on Earth with at most 2 decimals. Takes anything: the caller is another Worker, not this type checker. */
export function isPlace(lat: unknown, lon: unknown): boolean {
  const ok = (v: unknown, max: number) =>
    typeof v === "number" && Number.isFinite(v) && Math.abs(v) <= max && Math.round(v * 100) / 100 === v;
  return ok(lat, 90) && ok(lon, 180);
}

/** Asks the holder, and turns a holder that cannot be reached into the same refusal as one with no picture. */
export async function askHolder(
  holder: { nearby(lat: number, lon: number): Promise<SiteAnswer> },
  lat: unknown,
  lon: unknown,
): Promise<SiteAnswer> {
  if (!isPlace(lat, lon)) return { ok: false, error: "bad_place" };
  try {
    return await holder.nearby(lat as number, lon as number);
  } catch {
    return { ok: false, error: "no_snapshot" };
  }
}

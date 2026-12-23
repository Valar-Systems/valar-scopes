// B2, the build's first staging fetch (snapshot build plan sections 2-3), as a fixed script the holder walks one step
// per alarm. It answers the owner's two open points: a fetch from OUTSIDE Europe (the control holder, "enam"), and the
// size on the wire (three Accept-Encoding variants, read from the headers before the body, beside two anchors).
//
//   steps  0-19  alternate EU / control, 10 each, every one asking gzip (as his PC did and the probe did);
//   steps 20-25  EU only: gzip x2, "br, gzip" x2, no Accept-Encoding header x2;
//   steps 26-27  the anchors, no key: a non-Cloudflare text file and a Cloudflare-zone page. Each must show a
//                compressed encoding or the size reading is void.
//
// Every step starts at least B2_SPACING_MS after the previous one, across BOTH holders, so the agreed rate (one fetch
// per 5 s) holds with a second of margin. The step counter advances BEFORE a step runs, so a holder that dies mid-step
// never repeats one; after the last step the alarm is not re-armed, so a second run needs a new holder name (his word).

import type { EncodingVariant } from "./core";

export const B2_SPACING_MS = 6000;

export const ANCHOR_URLS = [
  "https://raw.githubusercontent.com/Valar-Systems/valar-scopes/main/proxy/FEED-SOURCING.md",
  "https://developers.cloudflare.com/workers/runtime-apis/fetch/",
] as const;

export type B2Step =
  | { role: "eu" | "ctl"; encoding: EncodingVariant }
  | { role: "anchor"; url: (typeof ANCHOR_URLS)[number] };

export const B2_PLAN: readonly B2Step[] = [
  ...Array.from({ length: 20 }, (_, k): B2Step => ({ role: k % 2 === 0 ? "eu" : "ctl", encoding: "gzip" })),
  ...(["gzip", "gzip", "br, gzip", "br, gzip", "none", "none"] as const).map((encoding): B2Step => ({ role: "eu", encoding })),
  ...ANCHOR_URLS.map((url): B2Step => ({ role: "anchor", url })),
];

/**
 * B3 rides on B2: right after the last EU fetch, in the same alarm, the holder runs the every-place check on the picture
 * it has just taken (core.ts, proof). It is not a step: it fetches nothing and the 28 steps are unchanged. The radius is
 * the website's (27 NM covers its 40 km radar and the margin it keeps around it).
 */
export const PROOF_AFTER_STEP = B2_PLAN.map((s) => s.role).lastIndexOf("eu");
export const PROOF_STEP_DEG = 5;
export const PROOF_DIST_NM = 27;

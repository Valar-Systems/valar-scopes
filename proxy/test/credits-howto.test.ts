import { describe, expect, it } from "vitest";
import { handleCredits } from "../src/photos";

// The owner's own wording, 2026-12-24: no aircraft is hidden, only its details. Transcribed byte-exact into this test independently of
// the source constant. The RENDERED /credits response must carry it exactly once: a check of the page, not of a string.
const APPROVED =
  "Hiding an aircraft's details. We keep an aircraft on the map even if its owner asks us to take it off. If our data marks it as being in one of the FAA's privacy programs, LADD or PIA, the radar on our website shows it without its registration, callsign, operator, route or photo. Owners can ask to join LADD at faa.gov/pilots/ladd. A Blipscope doesn't hide those details.";

function count(hay: string, needle: string): number {
  let n = 0;
  for (let i = hay.indexOf(needle); i !== -1; i = hay.indexOf(needle, i + needle.length)) n++;
  return n;
}

const LINK = '<a href="https://www.faa.gov/pilots/ladd" rel="noopener">faa.gov/pilots/ladd</a>';

/** The words a reader sees: the page without the link's two tags. */
function words(body: string): string {
  return body.split(LINK).join("faa.gov/pilots/ladd");
}

function envWith(entries: unknown): Parameters<typeof handleCredits>[0] {
  return { ENRICH_KV: { get: async () => entries } } as unknown as Parameters<typeof handleCredits>[0];
}

describe("/credits: the owner's how-to-ask paragraph, read from the rendered response", () => {
  it("(a) appears exactly once with no manifest", async () => {
    const body = await (await handleCredits(envWith(null))).text();
    expect(count(words(body), APPROVED)).toBe(1);
    expect(count(body, LINK)).toBe(1);
  });

  it("(b) appears exactly once with a one-row manifest", async () => {
    const row = {
      target: "A320", kind: "type", source: "https://commons.wikimedia.org/wiki/File:Example.jpg", author: "Example",
      credit: "Example credit", license: "CC BY 4.0", layer: "auto", autoPicked: true,
    };
    const body = await (await handleCredits(envWith([row]))).text();
    expect(count(words(body), APPROVED)).toBe(1);
    expect(count(body, LINK)).toBe(1);
  });

  it("(c) the old offer to take an aircraft off the website is gone", async () => {
    const body = await (await handleCredits(envWith(null))).text();
    for (const old of ["block list", "removed from the website", "rather it not appear"]) expect(count(body, old), old).toBe(0);
  });

  it("CONTROL: the counter finds a known line of the page exactly once", async () => {
    const body = await (await handleCredits(envWith(null))).text();
    expect(count(body, "<h1>Blipscope credits</h1>")).toBe(1);
  });
});

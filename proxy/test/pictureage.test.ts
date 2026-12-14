import { describe, expect, it } from "vitest";
import { MAX_PICTURE_AGE_S, pictureTimeMs, pictureTooOld } from "../src/pictureage";
import { blipsBody } from "../src/schema";

// The age ceiling's helper (src/pictureage.ts). The paths that use it are graded in blips.test.ts ("ceiling G1-G6").
describe("pictureage", () => {
  const T = 1_765_000_000; // a whole-second picture time

  it("PA1: the t of a blipsBody reads back, in ms", () => {
    expect(pictureTimeMs(blipsBody(T, []))).toBe(T * 1000);
  });

  it("PA2: exactly at the limit is served; one second past is refused", () => {
    const body = blipsBody(T, []);
    expect(pictureTooOld(body, (T + MAX_PICTURE_AGE_S) * 1000, MAX_PICTURE_AGE_S)).toBe(false);
    expect(pictureTooOld(body, (T + MAX_PICTURE_AGE_S + 1) * 1000, MAX_PICTURE_AGE_S)).toBe(true);
  });

  it("PA3: no t, not JSON, or a t that is not a positive whole number is refused", () => {
    const now = (T + 1) * 1000;
    for (const body of ['{"v":1,"n":0,"a":[]}', "not json", "null", '{"t":"1765000000"}', '{"t":-5}', '{"t":1765000000.5}', '{"t":0}']) {
      expect(pictureTooOld(body, now, MAX_PICTURE_AGE_S), body).toBe(true);
    }
  });

  it("PA4 CONTROL: a picture inside the limit is not refused", () => {
    // Without this, a helper that refuses everything would pass PA3.
    expect(pictureTooOld(blipsBody(T, []), (T + 1) * 1000, MAX_PICTURE_AGE_S)).toBe(false);
  });
});

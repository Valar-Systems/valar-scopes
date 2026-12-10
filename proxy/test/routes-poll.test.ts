// routes-poll.test.ts -- POLL1 and POLL3 of the read-after-write fix
// (_handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md, row SAW9). The interval seam exists for the
// selftests only: it is read ONLY when ROUTES_KV_CLI (the fake KV) is set, and it never changes the number of reads.
import { describe, expect, it } from "vitest";
import { POLL, pollIntervalMs } from "../scripts/routes-poll";

describe("routes-poll: the constants and the test seam", () => {
  it("POLL1: 21 reads 15 s apart, so the limit is 300 s", () => {
    expect(POLL).toEqual({ intervalMs: 15_000, reads: 21 });
  });
  it("SAW9: the seam is set and ROUTES_KV_CLI is not, so the interval stays 15,000 ms", () => {
    expect(pollIntervalMs({ ROUTES_POLL_INTERVAL_MS: "1" })).toBe(15_000);
  });
  it("SAW9-ctl: with the fake KV the same seam IS read (so SAW9 is not passing on a seam that never works)", () => {
    expect(pollIntervalMs({ ROUTES_POLL_INTERVAL_MS: "1", ROUTES_KV_CLI: "scripts/routes-fakekv.mjs" })).toBe(1);
  });
});

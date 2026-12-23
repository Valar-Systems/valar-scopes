// routes-poll.test.ts -- POLL1 and POLL3 of the read-after-write fix
// (_handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md, row SAW9). The interval seam exists for the
// selftests only: it is read ONLY when ROUTES_KV_CLI (the fake KV) is set, and it never changes the number of reads.
import { describe, expect, it } from "vitest";
import { POLL, pollIntervalMs, pollReads, pollUntil } from "../scripts/routes-poll";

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

// A3 (_handoffs/uk-data/routes-poll-reads-registration-20261209.frozen.md): what a poll's earlier reads returned.
describe("routes-poll: the reads that did not satisfy a poll, by class", () => {
  const quiet = { intervalMs: 0, sleep: () => {} };
  it("PRV1: older values and not-founds are counted, and the read that satisfied the poll is not", () => {
    const seq: (string | null)[] = ["old", null, "new"];
    const p = pollUntil((n) => seq[n - 1] as string | null, (a) => a === "new",
      { ...quiet, classify: (a) => (a === null ? { absent: 1 } : { older: 1 }) });
    expect(p.ok).toBe(true);
    expect(p.attempt).toBe(3);
    expect(p.seen).toEqual({ older: 1, absent: 1, error: 0 });
  });
  it("PRV2: a read that throws is a read error", () => {
    let n = 0;
    const p = pollUntil(() => { n += 1; if (n === 1) throw new Error("429"); return "new"; }, (a) => a === "new", quiet);
    expect(p.seen).toEqual({ older: 0, absent: 0, error: 1 });
  });
  it("PRV3: the line for a single key", () => {
    expect(pollReads("journal", "reads", { ok: true, attempt: 4, seen: { older: 3, absent: 0, error: 0 } }))
      .toBe("poll reads: journal: 3 earlier reads (older value 3, not found 0, read error 0)");
  });
  it("PRV4: the line for rounds over several keys", () => {
    expect(pollReads("sample", "rounds", { ok: true, attempt: 3, seen: { older: 2, absent: 1, error: 0 } }))
      .toBe("poll reads: sample: 2 earlier rounds (older value 2, not found 1, read error 0)");
  });
  it("PRV5: a timeout counts every read", () => {
    expect(pollReads("seal journal", "reads", { ok: false, attempt: 21, seen: { older: 0, absent: 0, error: 21 } }))
      .toBe("poll reads: seal journal: 21 reads (older value 0, not found 0, read error 21)");
  });
  it("PRV6: a poll satisfied by its first read prints nothing", () => {
    expect(pollReads("values", "rounds", { ok: true, attempt: 1, seen: { older: 0, absent: 0, error: 0 } })).toBeNull();
  });
});

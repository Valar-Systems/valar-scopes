// The snapshot holder's loop and answers, with a fake clock and a fake fetch (snapshot build plan, B0).
//
// C1  the key is in exactly one header (`Authorization: Key <key>`) of the snapshot request, and in no request to the
//     trace URL.
// C2  a PLANTED key appears in no log line, no response header and no response body, across a 200, a 401, a 500, a
//     refused body and a network error whose message quotes the request. The endpoint URL is kept out the same way.
// C2c CONTROL: the detector finds a key that IS present, and the capture is not empty, so C2 cannot pass vacuously.
// C3  the agreed rate: fetch starts at least 5,000 ms apart; never two in flight; SNAP_INTERVAL_MS below 5,000 is
//     raised, never obeyed; a 4xx holds the next fetch for 60 s.
// C4  last-good: after a good fetch, a 500 and a refused body leave the old picture serving with its own honest `now`.
// C5  the proof headers ride on every answer: x-snap-colo from the trace, x-snap-fb-ms, x-snap-now.
// C6  no key, no URL: nothing is fetched at all.
// C8  a fetch that never answers, and a body that never ends, are given up after the limit, and the next fetch runs. A
//     loop that waits for ever would stay "in flight" and never fetch again.
// C9  refused again and again (4xx), the hold grows: 1, 5, 15, then 60 minutes, and stays there. One good fetch puts it
//     back to 1 minute. A 5xx is not a refusal and takes no hold.
// C7  answers: a point query returns adsb.fi's shape with great-circle `dst`, nearest first; bad queries are 400; no
//     snapshot yet is 503; the cells answer agrees with its positions count.

import { describe, expect, it } from "vitest";
import {
  HOLD_4XX_MS,
  MIN_INTERVAL_MS,
  SnapshotCore,
  TRACE_URL,
  type CoreConfig,
  effectiveIntervalMs,
} from "../src/snapshot/core";

const KEY = "PLANTED-SNAPSHOT-KEY-q7Zx";
const URL_ = "https://snapshot.example.invalid/all-planted-path";
const NOW = 1765000000000;

interface Call {
  url: string;
  headers: Record<string, string>;
  at: number;
}

type Reply = { status: number; body?: string; delayMs?: number; throwMsg?: string; headers?: Record<string, string> };

function harness(replies: Reply[], start = NOW) {
  let clock = start;
  const calls: Call[] = [];
  const lines: string[] = [];
  let i = 0;
  const core = new SnapshotCore({
    now: () => clock,
    log: (l) => lines.push(JSON.stringify(l)),
    userAgent: "test-agent",
    fetch: async (url, init) => {
      const headers = { ...(init.headers as Record<string, string>) };
      calls.push({ url, headers, at: clock });
      if (url === TRACE_URL) return new Response("fl=1\nh=x\ncolo=HEL\nloc=ZZ\n");
      const r = replies[Math.min(i++, replies.length - 1)];
      clock += r.delayMs ?? 100;
      if (r.throwMsg) throw new TypeError(r.throwMsg.replace("$HEADERS", JSON.stringify(headers)).replace("$URL", url));
      return new Response(r.body ?? "", { status: r.status, headers: r.headers });
    },
  });
  return {
    core,
    calls,
    lines,
    advance: (ms: number) => {
      clock += ms;
    },
    set: (t: number) => {
      clock = t;
    },
    now: () => clock,
  };
}

const CFG: CoreConfig = { url: URL_, key: KEY, intervalMs: 5000 };

function snap(now: number, n = 3): string {
  const aircraft = Array.from({ length: n }, (_, k) => ({ hex: `c0000${k}`, lat: 10 + k * 0.5, lon: 20, alt_baro: 30000, seen_pos: 1 }));
  return JSON.stringify({ now, aircraft });
}

describe("snapshot holder core", () => {
  it("C1: the key is in one header of the snapshot request, and never sent to the trace URL", async () => {
    const h = harness([{ status: 200, body: snap(NOW) }]);
    await h.core.tick(CFG);
    const snapCalls = h.calls.filter((c) => c.url === URL_);
    const traceCalls = h.calls.filter((c) => c.url === TRACE_URL);
    expect(snapCalls.length).toBe(1);
    expect(traceCalls.length).toBe(1);
    expect(snapCalls[0].headers.Authorization).toBe(`Key ${KEY}`);
    expect(Object.values(snapCalls[0].headers).filter((v) => v.includes(KEY)).length).toBe(1);
    expect(JSON.stringify(traceCalls[0].headers)).not.toContain(KEY);
    expect(snapCalls[0].headers["Accept-Encoding"]).toBe("gzip");
  });

  it("C2 + C2c: a planted key and the endpoint URL appear in no log line, header or body", async () => {
    const h = harness([
      { status: 200, body: snap(NOW) },
      { status: 401, body: `denied for ${KEY}` },
      { status: 500 },
      { status: 200, body: JSON.stringify({ aircraft: [] }) },
      { status: 0, throwMsg: "fetch failed: $URL with $HEADERS" },
    ]);
    for (let k = 0; k < 5; k++) {
      h.set(NOW + k * 120_000);
      await h.core.tick(CFG);
    }
    const res = [h.core.answerPoint(10, 20, 100), h.core.answerCells(5), h.core.answerPoint(200, 0, 1)];
    const surfaces: string[] = [...h.lines];
    for (const r of res) {
      surfaces.push(JSON.stringify([...r.headers.entries()]));
      surfaces.push(await r.text());
    }
    const leaks = (s: string[]) => s.filter((x) => x.includes(KEY) || x.includes(URL_) || x.includes("all-planted-path")).length;
    console.log(`C2 surfaces ${surfaces.length}, log lines ${h.lines.length}, leaks ${leaks(surfaces)}`);
    expect(leaks(surfaces)).toBe(0);
    // CONTROL: the detector fires on a surface that carries the key, and the capture is not empty.
    expect(leaks([`x ${KEY} y`])).toBe(1);
    expect(h.lines.length).toBeGreaterThanOrEqual(5);
    // The network error was logged (redacted), not swallowed.
    expect(h.lines.some((l) => l.includes("network_error") && l.includes("[key]"))).toBe(true);
  });

  it("C3: starts at least 5,000 ms apart, never two in flight, interval floor, 4xx hold", async () => {
    expect(effectiveIntervalMs("1000")).toBe(MIN_INTERVAL_MS);
    expect(effectiveIntervalMs("abc")).toBe(MIN_INTERVAL_MS);
    expect(effectiveIntervalMs(undefined)).toBe(MIN_INTERVAL_MS);
    expect(effectiveIntervalMs("7000")).toBe(7000);

    // A 1 s fetch, then a 7 s fetch, then an early tick, then a 429.
    const h = harness([
      { status: 200, body: snap(NOW), delayMs: 1000 },
      { status: 200, body: snap(NOW + 5000), delayMs: 7000 },
      { status: 429, delayMs: 50 },
    ]);
    const r1 = await h.core.tick({ ...CFG, intervalMs: 1000 });
    expect(r1.outcome).toBe("fetched");
    expect(r1.next).toBe(NOW + 5000);

    h.set(NOW + 2000);
    const early = await h.core.tick(CFG);
    expect(early.outcome).toBe("too_soon");
    expect(early.next).toBe(NOW + 5000);

    h.set(NOW + 5000);
    const slow = h.core.tick(CFG);
    // While the 7 s fetch is in flight, another tick does nothing.
    expect(h.core.isInFlight).toBe(true);
    const during = await h.core.tick(CFG);
    expect(during.outcome).toBe("skip_in_flight");
    const r2 = await slow;
    expect(r2.next).toBe(NOW + 5000 + 7000);

    h.set(r2.next as number);
    const r3 = await h.core.tick(CFG);
    expect(r3.outcome).toBe("http_error");
    expect(r3.next).toBe(h.now() + HOLD_4XX_MS);

    const starts = h.calls.filter((c) => c.url === URL_).map((c) => c.at);
    const gaps = starts.slice(1).map((t, k) => t - starts[k]);
    console.log(`C3 snapshot fetches ${starts.length}, smallest gap ${Math.min(...gaps)} ms`);
    expect(starts.length).toBe(3);
    expect(Math.min(...gaps)).toBeGreaterThanOrEqual(MIN_INTERVAL_MS);
  });

  it("C4: after a good fetch, a 500 and a refused body leave the old picture serving with its honest `now`", async () => {
    const h = harness([
      { status: 200, body: snap(NOW - 1500) },
      { status: 500 },
      { status: 200, body: JSON.stringify({ aircraft: [] }) },
    ]);
    for (let k = 0; k < 3; k++) {
      h.set(NOW + k * 10_000);
      await h.core.tick(CFG);
    }
    const r = h.core.answerPoint(10, 20, 100);
    expect(r.status).toBe(200);
    expect(r.headers.get("x-snap-now")).toBe(String(NOW - 1500));
    const body = (await r.json()) as { now: number };
    expect(body.now).toBe(NOW - 1500);
  });

  it("C8: a fetch or a body that never ends is given up, and the loop goes on", async () => {
    for (const hang of ["headers", "body"] as const) {
      let clock = NOW;
      let calls = 0;
      const lines: Record<string, unknown>[] = [];
      const core = new SnapshotCore({
        now: () => clock,
        log: (l) => lines.push(l),
        userAgent: "test-agent",
        fetchTimeoutMs: 20,
        fetch: async (url) => {
          if (url === TRACE_URL) return new Response("colo=HEL\n");
          if (++calls > 1) return new Response(snap(NOW));
          return hang === "headers" ? new Promise<Response>(() => {}) : new Response(new ReadableStream({ start() {} }));
        },
      });
      const r = await core.tick(CFG);
      expect(r, hang).toEqual({ outcome: "network_error", next: NOW + 5000 });
      expect(String(lines.at(-1)?.err), hang).toContain("no answer in 20 ms");
      expect(core.isInFlight, hang).toBe(false);
      clock = NOW + 5000;
      expect((await core.tick(CFG)).outcome, hang).toBe("fetched");
    }
  });

  it("C9: refused again and again, the hold grows to an hour; one good fetch resets it", async () => {
    const MIN = 60_000;
    const h = harness([
      { status: 401 }, { status: 401 }, { status: 403 }, { status: 429 }, { status: 401 }, { status: 401 },
      { status: 200, body: snap(NOW) }, { status: 500 }, { status: 401 },
    ]);
    const holds: number[] = [];
    for (let k = 0; k < 9; k++) {
      const r = await h.core.tick(CFG);
      holds.push(Math.round(((r.next as number) - h.now()) / MIN));
      h.set(r.next as number);
    }
    console.log(`C9 holds in minutes: ${holds.join(", ")}`);
    expect(holds).toEqual([1, 5, 15, 60, 60, 60, 0, 0, 1]);
    const logged = h.lines.map((l) => JSON.parse(l) as { held_ms?: number }).filter((l) => l.held_ms !== undefined).map((l) => l.held_ms);
    expect(logged).toEqual([1, 5, 15, 60, 60, 60, 0, 1].map((m) => m * MIN));
  });

  it("C5: proof headers on every answer", async () => {
    const h = harness([{ status: 200, body: snap(NOW - 900), delayMs: 25 }]);
    await h.core.tick(CFG);
    for (const r of [h.core.answerPoint(10, 20, 50), h.core.answerCells(5)]) {
      expect(r.headers.get("x-snap-colo")).toBe("HEL");
      expect(r.headers.get("x-snap-fb-ms")).toBe("25");
      expect(r.headers.get("x-snap-now")).toBe(String(NOW - 900));
    }
  });

  it("C6: no key or no URL means no fetch at all", async () => {
    const h = harness([{ status: 200, body: snap(NOW) }]);
    expect((await h.core.tick({ ...CFG, key: undefined })).outcome).toBe("inert_no_key");
    expect((await h.core.tick({ ...CFG, key: "" })).outcome).toBe("inert_no_key");
    expect((await h.core.tick({ ...CFG, url: undefined })).outcome).toBe("inert_no_url");
    expect(h.calls.length).toBe(0);
  });

  it("C7: answers in adsb.fi's shape, nearest first; 400 on a bad query; 503 before the first snapshot", async () => {
    const h = harness([{ status: 200, body: snap(NOW, 5) }]);
    expect(h.core.answerPoint(10, 20, 100).status).toBe(503);
    await h.core.tick(CFG);
    const r = h.core.answerPoint(10, 20, 100);
    const body = (await r.json()) as { ac: { hex: string; dst: number }[]; now: number; total: number };
    expect(body.now).toBe(NOW);
    expect(body.total).toBe(body.ac.length);
    expect(body.ac.length).toBeGreaterThan(0);
    for (let k = 1; k < body.ac.length; k++) expect(body.ac[k].dst).toBeGreaterThanOrEqual(body.ac[k - 1].dst);
    expect(body.ac[0].hex).toBe("c00000");
    expect(body.ac[0].dst).toBe(0);
    for (const [lat, lon, d] of [[91, 0, 10], [0, 181, 10], [0, 0, 0], [0, 0, 251]]) {
      expect(h.core.answerPoint(lat, lon, d).status).toBe(400);
    }
    const cells = (await h.core.answerCells(5).json()) as { sum: number; positions: number; agree: boolean };
    expect(cells.agree).toBe(true);
    expect(cells.sum).toBe(5);
    expect(h.core.answerCells(7).status).toBe(400);
  });
});

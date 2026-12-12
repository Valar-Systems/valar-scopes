import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { env } from "cloudflare:test";
import { actKey, keyGeneration } from "../src/activation";
import * as lib from "../scripts/activation-lib";
import { call } from "./helpers";

/* ===========================================================================
 * R1 (docs/device-activation.md, "A reset that expires"): every reset re-opens an id
 * for a window, 30 minutes unless the owner sets another, and an id left unused past
 * its window reads activated again. A listed row with no window (stock) never lapses.
 * The ids are fakes from scripts/device-id-allowlist.txt.
 * ======================================================================== */

const SECRET = "test-device-secret";
const SITE_SECRET = "test-turnstile-secret";
const TOKEN = "test-provision-token-not-a-real-one";
const ID = "1111222233334444";
const HEX16 = /[0-9a-f]{16}/;
const MIN = 60_000;

beforeEach(() => {
  vi.stubGlobal("fetch", async (input: RequestInfo | URL) => {
    const url = String(input instanceof Request ? input.url : input);
    if (url.includes("challenges.cloudflare.com")) {
      return new Response(JSON.stringify({ success: true, hostname: "scopes.valarsystems.com" }),
        { headers: { "content-type": "application/json" } });
    }
    return new Response("unexpected upstream", { status: 502 });
  });
});
afterEach(() => vi.unstubAllGlobals());

const baseEnv = () => ({ DEVICE_KEY_SECRET: SECRET, TURNSTILE_SECRET_KEY: SITE_SECRET, PROVISION_TOKEN: TOKEN });

async function activate(id: string) {
  const res = await call(new Request("https://proxy.test/blipscope/enroll", {
    method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify({ id, token: "a-token" }),
  }), baseEnv());
  return { status: res.status, body: (await res.json()) as Record<string, unknown> };
}

async function admin(body: unknown) {
  const res = await call(new Request("https://proxy.test/blipscope/activation", {
    method: "POST", headers: { "content-type": "application/json", "X-Provision-Token": TOKEN }, body: JSON.stringify(body),
  }), baseEnv());
  return { status: res.status, body: (await res.json()) as Record<string, unknown> };
}

const raw = (id: string) => env.ENRICH_KV.get(actKey(id));
const rowOf = async (id: string) => JSON.parse((await raw(id)) ?? "null");
const put = (id: string, row: Record<string, unknown>) => env.ENRICH_KV.put(actKey(id), JSON.stringify(row));
const activated = async () => ({ v: 1, state: "activated", listedAt: "2026-11-05T00:00:00Z", activatedAt: "2026-11-05T00:00:00Z",
  resets: 0, gen: await keyGeneration(SECRET) });
const resetRow = (until: number) => ({ v: 1, state: "listed", listedAt: "2026-11-05T00:00:00Z", resets: 1,
  reopenUntil: new Date(until).toISOString() });

describe("a reset that expires", () => {
  it("a reset re-opens the id for its window, and an activation inside it succeeds and closes it", async () => {
    await put(ID, await activated());
    const r = await admin({ op: "reset", ids: [ID] });
    expect(r.status).toBe(200);
    expect(r.body).toMatchObject({ op: "reset", reopened: 1, window_minutes: 30 });
    const open = await rowOf(ID);
    expect(open.state).toBe("listed");
    expect(Math.abs(Date.parse(open.reopenUntil) - (Date.now() + 30 * MIN))).toBeLessThan(2 * MIN);
    expect((await activate(ID)).status).toBe(200);
    const closed = await rowOf(ID);
    expect(closed.state).toBe("activated");
    expect(closed.reopenUntil).toBeUndefined();
  });

  it("a reset left unused past its window reads activated again, and the sign-up page refuses it", async () => {
    await put(ID, resetRow(Date.now() - MIN));
    const a = await activate(ID);
    expect(a.status).toBe(409);
    expect(a.body.error).toBe("already_activated");
    expect(a.body.key).toBeUndefined();
    expect((await admin({ op: "status", ids: [ID] })).body.state).toBe("activated");
  });

  it("the lapse is written back on its first read, under the current generation", async () => {
    await put(ID, resetRow(Date.now() - MIN));
    await admin({ op: "status", ids: [ID] });
    const row = await rowOf(ID);
    expect(row).toMatchObject({ state: "activated", resets: 1, gen: await keyGeneration(SECRET) });
    expect(row.reopenUntil).toBeUndefined();
  });

  it("a listed row with no window never lapses", async () => {
    await put(ID, { v: 1, state: "listed", listedAt: "2026-10-01T00:00:00Z", resets: 0 });
    expect((await activate(ID)).status).toBe(200);
  });

  it("reset's window is 30 minutes by default, or forMinutes from 1 to 1440; anything else is refused and writes nothing", async () => {
    for (const [forMinutes, minutes] of [[undefined, 30], [1, 1], [1440, 1440]] as const) {
      await put(ID, await activated());
      const r = await admin({ op: "reset", ids: [ID], ...(forMinutes === undefined ? {} : { forMinutes }) });
      expect(r.status).toBe(200);
      expect(r.body.window_minutes).toBe(minutes);
      expect(Math.abs(Date.parse((await rowOf(ID)).reopenUntil) - (Date.now() + minutes * MIN))).toBeLessThan(2 * MIN);
    }
    for (const forMinutes of [0, 1441, 2.5, "30", -5]) {
      await put(ID, await activated());
      const before = await raw(ID);
      const r = await admin({ op: "reset", ids: [ID], forMinutes });
      expect(r.status).toBe(400);
      expect(r.body).toEqual({ error: "bad_window" });
      expect(await raw(ID)).toBe(before);
    }
  });

  it("the tool reads --for as minutes or hours, from 1 to 1440, and refuses anything else", () => {
    expect(["45", "45m", "2h", "1", "1440", "24h"].map((s) => lib.parseWindow(s))).toEqual([45, 45, 120, 1, 1440, 1440]);
    for (const s of ["0", "1441", "25h", "-5", "abc", "", "1.5h", "30s"]) expect(lib.parseWindow(s)).toBeNull();
  });

  it("the reset line carries its window and no id", () => {
    const line = lib.summarize("reset", { reopened: 1, already_open: 0, not_listed: 0, window_minutes: 30, id: ID });
    expect(line).not.toBeNull();
    expect(line!).not.toMatch(HEX16);
    expect(line!).toContain("for 30 min");
    // CONTROL: the counts are still there.
    expect(line!).toContain("1 re-opened");
  });
});

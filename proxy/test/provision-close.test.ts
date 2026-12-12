import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { env } from "cloudflare:test";
import fixture from "./fixtures/mint-equivalence.json";
import { deviceIdFromMac, handleProvision, PROVISION_DAILY_CAP } from "../src/provision";
import { actKey, activationState, keyGeneration } from "../src/activation";
import { REVOKED_KEY, resetRevocationCache } from "../src/revocation";
import { call, testEnv, TEST_DEVICE_SECRET } from "./helpers";

/* ===========================================================================
 * F1 (docs/device-activation.md, "The bench mint closes the id it mints"): a board
 * keyed at the bench reads `activated` under the current key generation, so the
 * sign-up page answers it as it answers any activated board. No key leaves the mint
 * unless that row was written. The MACs are the fixture's made-up 02: addresses.
 * ======================================================================== */

const TOKEN = "test-provision-token-not-a-real-one";
const today = () => new Date().toISOString().slice(0, 10);

function mintReq(body: unknown, token: string | null = TOKEN): Request {
  const headers: Record<string, string> = { "Content-Type": "application/json" };
  if (token !== null) headers["X-Provision-Token"] = token;
  return new Request("https://proxy.test/blipscope/provision", { method: "POST", headers, body: JSON.stringify(body) });
}
const mint = (mac: string, token: string | null = TOKEN) => call(mintReq({ mac }, token), { PROVISION_TOKEN: TOKEN });
const rowOf = (id: string) => env.ENRICH_KV.get(actKey(id));
const gen = () => keyGeneration(TEST_DEVICE_SECRET);

let logs: string[] = [];
beforeEach(async () => {
  logs = [];
  vi.spyOn(console, "log").mockImplementation((...a: unknown[]) => { logs.push(a.map(String).join(" ")); });
  await env.ENRICH_KV.delete(`prov:day:${today()}`);
});
afterEach(async () => {
  vi.restoreAllMocks();
  vi.unstubAllGlobals();
  await env.ENRICH_KV.delete(REVOKED_KEY);
  resetRevocationCache();
});

describe("the bench mint closes the id it mints", () => {
  const MAC = fixture.cases[0]!.mac;

  it("a mint with no act: row writes activated under the current generation", async () => {
    const id = await deviceIdFromMac(MAC);
    expect(await rowOf(id)).toBeNull();
    expect((await mint(MAC)).status).toBe(200);
    const row = JSON.parse((await rowOf(id)) ?? "null");
    expect(row).toMatchObject({ v: 1, state: "activated", resets: 0, gen: await gen() });
    expect(typeof row.listedAt).toBe("string");
    expect(typeof row.activatedAt).toBe("string");
    expect(await activationState(testEnv(), id, await gen())).toBe("activated");
  });

  it("a mint of a listed id activates it and keeps listedAt and resets", async () => {
    const id = await deviceIdFromMac(MAC);
    await env.ENRICH_KV.put(actKey(id), JSON.stringify({ v: 1, state: "listed", listedAt: "2026-11-05T00:00:00Z", resets: 2 }));
    expect((await mint(MAC)).status).toBe(200);
    const row = JSON.parse((await rowOf(id)) ?? "null");
    expect(row).toMatchObject({ v: 1, state: "activated", listedAt: "2026-11-05T00:00:00Z", resets: 2, gen: await gen() });
    expect(typeof row.activatedAt).toBe("string");
  });

  it("a second mint of an activated id returns the same key and leaves the row byte-identical", async () => {
    const id = await deviceIdFromMac(MAC);
    const first = (await (await mint(MAC)).json()) as { key: string };
    const after1 = await rowOf(id);
    // A later mint, by at least 5 ms, so a rewrite of the row would always move its activatedAt.
    await new Promise((r) => setTimeout(r, 5));
    const second = (await (await mint(MAC)).json()) as { key: string };
    const after2 = await rowOf(id);
    expect(second.key).toBe(first.key);
    expect(after2).toBe(after1);
  });

  it("a row activated under an earlier generation is closed again under the current one", async () => {
    const id = await deviceIdFromMac(MAC);
    const old = { v: 1, state: "activated", listedAt: "2026-11-05T00:00:00Z", activatedAt: "2026-11-05T00:00:00Z", resets: 0,
      gen: "000000000000" };
    await env.ENRICH_KV.put(actKey(id), JSON.stringify(old));
    expect((await mint(MAC)).status).toBe(200);
    const row = JSON.parse((await rowOf(id)) ?? "null");
    expect(row).toMatchObject({ state: "activated", listedAt: old.listedAt, gen: await gen() });
    expect(row.activatedAt).not.toBe(old.activatedAt);
  });

  it("a refused mint writes no act: row", async () => {
    expect((await mint(MAC, "wrong-token")).status).toBe(403);
    expect((await call(mintReq({ mac: "01:00:5e:00:00:01" }), { PROVISION_TOKEN: TOKEN })).status).toBe(400);
    await env.ENRICH_KV.put(REVOKED_KEY, await deviceIdFromMac(fixture.cases[1]!.mac));
    resetRevocationCache();
    expect((await mint(fixture.cases[1]!.mac)).status).toBe(403);
    await env.ENRICH_KV.put(`prov:day:${today()}`, String(PROVISION_DAILY_CAP));
    expect((await mint(MAC)).status).toBe(429);
    expect((await env.ENRICH_KV.list({ prefix: "act:" })).keys).toEqual([]);
  });

  it("the key is never returned when the close cannot be written", async () => {
    const kv = env.ENRICH_KV;
    const failing = new Proxy(kv, {
      get(target, prop) {
        if (prop === "put") {
          return (key: string, ...rest: unknown[]) => (key.startsWith("act:")
            ? Promise.reject(new Error("EXAMPLE: the KV write failed"))
            : (target.put as (...a: unknown[]) => Promise<void>)(key, ...rest));
        }
        const v = (target as unknown as Record<string | symbol, unknown>)[prop];
        return typeof v === "function" ? (v as (...a: unknown[]) => unknown).bind(target) : v;
      },
    }) as KVNamespace;
    const res = await handleProvision(mintReq({ mac: MAC }), testEnv({ PROVISION_TOKEN: TOKEN, ENRICH_KV: failing }));
    const body = (await res.json()) as Record<string, unknown>;
    expect(res.status).toBe(503);
    expect(body).toEqual({ error: "activation_write_failed" });
    expect(await kv.get(`prov:day:${today()}`)).toBeNull();
    const evts = logs.map((l) => { try { return JSON.parse(l); } catch { return null; } }).filter(Boolean);
    expect(evts.some((o) => o.evt === "provision_mint")).toBe(false);
    expect(evts.some((o) => o.evt === "provision_refused" && o.reason === "activation_write_failed")).toBe(true);
  });

  it("a board keyed at the bench is refused by the sign-up page with already_activated", async () => {
    const id = await deviceIdFromMac(MAC);
    expect((await mint(MAC)).status).toBe(200);
    vi.stubGlobal("fetch", async (input: RequestInfo | URL) => {
      const url = String(input instanceof Request ? input.url : input);
      if (url.includes("challenges.cloudflare.com")) {
        return new Response(JSON.stringify({ success: true, hostname: "scopes.valarsystems.com" }),
          { headers: { "content-type": "application/json" } });
      }
      return new Response("unexpected upstream", { status: 502 });
    });
    const res = await call(new Request("https://proxy.test/blipscope/enroll", {
      method: "POST", headers: { "content-type": "application/json" }, body: JSON.stringify({ id, token: "good-token" }),
    }), { TURNSTILE_SECRET_KEY: "test-turnstile-secret" });
    const body = (await res.json()) as Record<string, unknown>;
    expect(res.status).toBe(409);
    expect(body.error).toBe("already_activated");
    expect(body.key).toBeUndefined();
  });
});

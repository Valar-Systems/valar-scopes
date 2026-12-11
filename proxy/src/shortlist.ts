// shortlist.ts -- at most N aircraft in an answer, for a few listed boards, on ONE model and ONE firmware.
//
// WHY. On firmware 20 three customers' 1.28" boards run short of fast memory and go hours without looking up aircraft
// details. A board keeps about 1,262 B for every aircraft it is sent, so a shorter answer gives memory back without a
// release (the owner, 2026-12-11; _handoffs/map-server/short-list/sl-registration.md). It is a stopgap: the memory fix is
// map-client's, in the next firmware. Delete this file, its call in blips.ts and test/shortlist.test.ts after 31 January 2027.
//
// THE SETTING is the KV key `cfg:short-list`: {"until": <unix seconds>, "boards": {"<label>": <number>, ...}}. A LABEL, never
// a device id: the first 8 hex of SHA-256 over the id (src/devlabel.ts), which the request log already carries instead of it.
// Deleting the key is the way back, with no deploy: every board is at what it asks for again within about 2 minutes.
//
// ANY FAULT IN THE SETTING AND NOBODY IS CUT. It names customers' boards and takes something away from them, so a value that is
// not exactly the shape above is ignored whole, never repaired. The same for a read that fails. `until` is required, so a
// list that nobody remembers still ends.
import type { RequestMetric } from "./metrics";
import type { Env } from "./types";

const KEY = "cfg:short-list";
const MODEL = "s3-128";
const FW = "20";
const MEMO_MS = 60_000;
const MAX_BOARDS = 10;
const MIN_N = 10;
const MAX_N = 39; // under the 40 every board asks for (BLIPS_LIMIT, src/AircraftManager.cpp): 40 would be a list that does nothing

interface ShortList { until: number; boards: Map<string, number> }
type State = "none" | "on" | "ended" | "refused" | "unreadable";

let memo: { list: ShortList | null; at: number } | null = null;
let lastState: State = "none"; // the resting state: a Worker instance that finds no list logs nothing

const isObject = (x: unknown): x is Record<string, unknown> => typeof x === "object" && x !== null;

/** The setting, or null when it is not exactly the registered shape. */
function parse(raw: string): ShortList | null {
  let v: unknown;
  try {
    v = JSON.parse(raw);
  } catch {
    return null;
  }
  if (!isObject(v) || !Number.isInteger(v.until) || !isObject(v.boards)) return null;
  const entries = Object.entries(v.boards);
  if (entries.length < 1 || entries.length > MAX_BOARDS) return null;
  for (const [label, n] of entries) {
    if (!/^[0-9a-f]{8}$/.test(label)) return null;
    if (!Number.isInteger(n) || (n as number) < MIN_N || (n as number) > MAX_N) return null;
  }
  return { until: v.until as number, boards: new Map(entries as Array<[string, number]>) };
}

async function read(env: Env, nowMs: number): Promise<ShortList | null> {
  if (memo && nowMs - memo.at < MEMO_MS) return memo.list;
  let list: ShortList | null = null;
  let state: State;
  try {
    const raw = await env.ENRICH_KV.get(KEY);
    if (raw === null) state = "none";
    else {
      list = parse(raw);
      state = list === null ? "refused" : list.until * 1000 > nowMs ? "on" : "ended";
    }
  } catch {
    state = "unreadable";
  }
  memo = { list, at: nowMs };
  if (state !== lastState) {
    lastState = state;
    console.log(JSON.stringify({ evt: "shortlist", state, boards: list?.boards.size ?? 0 })); // a count, never a label
  }
  return list;
}

/**
 * The limit for this request: what the board asked for, or its number on the list if that is smaller. `meta` is the
 * authenticated request's (index.ts): `devl` exists only for a device whose key was verified. Any other model or firmware
 * returns before the store is read, so the fleet pays nothing and a listed board is free again once it leaves firmware 20.
 */
export async function boardLimit(env: Env, meta: RequestMetric, asked: number, nowMs: number): Promise<number> {
  if (meta.model !== MODEL || meta.fw !== FW || meta.devl === undefined) return asked;
  const list = await read(env, nowMs);
  if (list === null || list.until * 1000 <= nowMs) return asked; // also inside the remembered minute: the end is exact
  const n = list.boards.get(meta.devl);
  return n === undefined ? asked : Math.min(asked, n);
}

export function __resetShortListForTests(o: { keepState?: boolean } = {}): void {
  memo = null;
  if (!o.keepState) lastState = "none";
}

#!/usr/bin/env node
// routes-stalemark.mjs -- TESTS ONLY. The SAW rows' plants (the read-after-write fix,
// _handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md, section 5), in a fake-KV store file
// (routes-fakekv.mjs), each PROVED before it is graded (SAW-C2): the store file's sha256 moved, and what was planted
// reads back from the file exactly as planted. Prints "planted", or "VOID: <why>" with exit 1. A key comes from SM_KEY
// and is never printed.
//
//   node routes-stalemark.mjs old-journal <store> <env> <expect.json>
//       store an OLDER current journal as meta:routes-pending: since = sha256 of the store's meta:routes, source all
//       zeros, runId "OLD01" (never a real runId: those are 5 hex digits), keys the first two changed keys, sorted
//   SM_KEY=<key> node routes-stalemark.mjs mark <store> <env> <stored|null|old-journal> <reads> <now|write> <expect.json>
//       a STALE mark on SM_KEY whose value is the key's value in the store NOW (stored), the fake's not-found (null),
//       or the older journal above (old-journal)
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";

const [mode, store, env, ...rest] = process.argv.slice(2);
const void_ = (why) => { console.log(`VOID: ${why}`); process.exit(1); };
const shaFile = () => createHash("sha256").update(readFileSync(store)).digest("hex");
const load = () => JSON.parse(readFileSync(store, "utf8"));
const oldJournal = (db, expectPath) => {
  const e = JSON.parse(readFileSync(expectPath, "utf8"));
  const meta = db[env]?.["meta:routes"];
  if (typeof meta !== "string") void_("the store has no meta:routes");
  return JSON.stringify({ v: 1, since: createHash("sha256").update(meta).digest("hex"), source: "0".repeat(40), runId: "OLD01",
    keys: [e.changedKeys[0], e.changedKeys[1]].sort() });
};

const h0 = shaFile();
const db = load();
if (mode === "old-journal") {
  const [expectPath] = rest;
  const j = oldJournal(db, expectPath);
  (db[env] ??= {})["meta:routes-pending"] = j;
  writeFileSync(store, JSON.stringify(db));
  if (shaFile() === h0) void_("the store did not change");
  if (load()[env]?.["meta:routes-pending"] !== j) void_("the journal does not read back as planted");
} else if (mode === "mark") {
  const [valueSpec, readsArg, from, expectPath] = rest;
  const key = process.env.SM_KEY ?? "";
  if (key === "") void_("SM_KEY is not set");
  const reads = Number(readsArg);
  if (!Number.isInteger(reads) || (reads < 1 && reads !== -1)) void_("reads must be a positive integer or -1");
  if (from !== "now" && from !== "write") void_("from must be now or write");
  const value = valueSpec === "null" ? null
    : valueSpec === "stored" ? (key in (db[env] ?? {}) ? db[env][key] : void_("stored: the key is not in the store"))
    : valueSpec === "old-journal" ? oldJournal(db, expectPath)
    : void_(`unknown value ${valueSpec}`);
  const want = { value, reads, from };
  ((db.__stale ??= {})[env] ??= {})[key] = want;
  writeFileSync(store, JSON.stringify(db));
  if (shaFile() === h0) void_("the store did not change");
  const got = load().__stale?.[env]?.[key];
  if (JSON.stringify(got) !== JSON.stringify(want)) void_("the mark does not read back as planted");
} else void_(`unknown mode ${mode}`);
console.log("planted");

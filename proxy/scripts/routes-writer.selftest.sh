#!/usr/bin/env bash
# routes-writer.selftest.sh -- the key-level writer's rows, graded through the fake KV only (docs/route-weekly-code.md,
# section 2c): KL1, GR8, RB1, PFX1, GR9a-GR9f, SD1. Run from proxy/. No network, no real namespace: every KV call goes
# to scripts/routes-fakekv.mjs, and FK1 keeps that stand-in off production and CI's refresh job.
#
# Each row asserts the REASON a refusal names, not only its exit code, and a store byte-identity (sha256 of the store
# file) where the row says nothing may be written. Keys are compared inside node and never printed.
set -u
cd "$(dirname "${BASH_SOURCE[0]}")/.."
# BL1 (section 2i; the reviewer, 2026-11-14 07:28Z, after W8's instrument failure #3): where FK1 refuses the fake KV, no
# row can be graded, so refuse to START -- exit 2, FK1's condition named (never a value), before any temp dir or row.
# FK1's own check, so the rule keeps one home. Run with env -u BLIPSCOPE_TOKEN_FILE and no token variable set.
if ! fk1=$(npx --no-install tsx scripts/routes-fk1.ts --check staging 2>&1); then
  echo "SELFTEST BLIND (exit 2): FK1 refuses the fake KV in this environment, so no row can be graded. $fk1"; exit 2
fi
T="$(mktemp -d)"; F="$T/fx"; trap 'rm -rf "$T"' EXIT
# TMP1: every child's temp dirs go to a private dir, so what a run LEAVES can be counted exactly (2026-11-14: the tools
# left 371 dirs, 4.7 GB, in the system temp). Windows node reads TEMP/TMP, POSIX reads TMPDIR.
mkdir -p "$T/tmp"; PT="$(cygpath -w "$T/tmp" 2>/dev/null || echo "$T/tmp")"; export TMPDIR="$T/tmp" TEMP="$PT" TMP="$PT"
# POLL3 (_handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md): every read-after-write poll this file reaches
# waits 1 ms between reads instead of 15 s. Read only with the fake KV (ROUTES_KV_CLI); it never changes the number of reads.
export ROUTES_POLL_INTERVAL_MS=1
npx tsx scripts/routes-fixture.mts "$F" > "$T/fixture.out" 2>&1 || { cat "$T/fixture.out"; echo "SELFTEST FAILED: the fixture did not build"; exit 1; }
# The base store is a mirror built from prev: its meta AND every prev key at its value (the fixture writes it). So "a
# deleted key is gone" and "a changed key holds its new value" can each fail, and the verify's whole-prefix listing
# sees a real-shaped namespace.
cp "$F/store-prev.json" "$F/store.json"

pass=0; fail=0; failed=""
ok()  { echo "PASS $1"; pass=$((pass+1)); }
bad() { echo "FAIL $1: $2"; fail=$((fail+1)); failed="$failed $1"; }
sha() { node -e 'process.stdout.write(require("crypto").createHash("sha256").update(require("fs").readFileSync(process.argv[1])).digest("hex"))' "$1"; }
fresh() { cp "$F/store.json" "$T/s.json"; }
run() { # run <outfile> <args...>: the writer through the fake, stdout+stderr to <outfile>; echoes the exit status
  local o="$1"; shift
  ROUTES_KV_CLI=scripts/routes-fakekv.mjs ROUTES_FAKEKV_STORE="$T/s.json" npx tsx scripts/ingest-routes.ts "$@" > "$o" 2>&1
  echo $?
}
has() { grep -qF -- "$2" "$1"; }
# M1 (the review): GR10 and GR11 compare a WHOLE line, never a fragment ("MISMATCH 1" is a fragment of "MISMATCH 10").
# CMP is the comparator they use; M1c grades CMP itself.
line_is() { grep -qxF -- "$2" "$1"; }
CMP=line_is
receipt() { # receipt <file> <field=value>...: a valid receipt for new.tar.gz on staging, with fields overridden
  local out="$1"; shift
  node -e '
const fs=require("fs"), c=require("crypto"), [F,S,out,...kv]=process.argv.slice(1);
const store=JSON.parse(fs.readFileSync(S,"utf8"));
const r={ v:1, result:"PASS", env:"staging", sourceCommit:"2".repeat(40),
  sourceSha256:c.createHash("sha256").update(fs.readFileSync(F+"/new.tar.gz")).digest("hex"),
  prevSourceCommit:"1".repeat(40),
  prevMetaSha256:c.createHash("sha256").update(store.staging["meta:routes"]).digest("hex"),
  written:70, deleted:25, deletesRefused:false, readback:"not run", checkedAt:new Date().toISOString() };
for (const p of kv) { const i=p.indexOf("="); const k=p.slice(0,i), v=p.slice(i+1); r[k]= v==="true"?true: v==="false"?false: v; }
fs.writeFileSync(out, JSON.stringify(r));
' "$F" "$T/s.json" "$out" "$@"
}
KL=(--key-level --env staging --prev "$F/prev.tar.gz")

# ---- KL1: a key-level write without --no-seal is refused before any KV call -------------------------------------
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/kl1.out" "${KL[@]}" --file "$F/new.tar.gz" --readback off)
if [ "$rc" = 2 ] && has "$T/kl1.out" "(KL1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok KL1; else bad KL1 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- GR8 (stage 2's half) + RB1: --no-seal writes and deletes, and never touches meta:routes -----------------------
fresh; m0=$(node -e 'process.stdout.write(require("crypto").createHash("sha256").update(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]).digest("hex"))' "$T/s.json")
rc=$(run "$T/gr8.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback off --out-written "$T/w.json" --out-deleted "$T/d.json")
v=$(node -e '
const fs=require("fs"), c=require("crypto"), [S,E,W,D,m0]=process.argv.slice(1);
const s=JSON.parse(fs.readFileSync(S,"utf8")).staging, e=JSON.parse(fs.readFileSync(E,"utf8"));
const bad=[];
if (c.createHash("sha256").update(s["meta:routes"]).digest("hex")!==m0) bad.push("meta changed");
for (const k of e.changedKeys) if (s[k]!==JSON.stringify({o:"BBB",d:"CCC"})) bad.push("a changed key not written");
for (const k of e.addedKeys) if (s[k]!==JSON.stringify({o:"CCC",d:"AAA"})) bad.push("an added key not written");
for (const k of e.deletedKeys) if (k in s) bad.push("a deleted key still present");
let w={}, d={}; try { w=JSON.parse(fs.readFileSync(W,"utf8")); d=JSON.parse(fs.readFileSync(D,"utf8")); } catch { bad.push("no out files"); }
if (Object.keys(w.written??{}).length!==e.writes) bad.push("out-written count "+Object.keys(w.written??{}).length);
if ((d.deleted??[]).length!==e.deletes) bad.push("out-deleted count "+(d.deleted??[]).length);
if (w.deletesRefused!==false) bad.push("deletesRefused not false");
console.log(bad.length?[...new Set(bad)].join("; "):"ok");
' "$T/s.json" "$F/expect.json" "$T/w.json" "$T/d.json" "$m0")
if [ "$rc" = 0 ] && [ "$v" = ok ]; then ok GR8; else bad GR8 "exit $rc; $v"; fi
if has "$T/gr8.out" "readback: NOT RUN (the routes-refresh test identity is not set)"; then ok RB1; else bad RB1 "no NOT RUN line"; fi

# ---- PFX1: one key outside the route prefix refuses the whole run, with nothing written --------------------------
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/pfx.out" "${KL[@]}" --file "$F/pfx.tar.gz" --no-seal --readback off)
if [ "$rc" != 0 ] && has "$T/pfx.out" "(PFX1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok PFX1; else bad PFX1 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- GR9a-f: --seal-only refuses a missing or mismatched receipt; the control seals --------------------------------
SO=(--seal-only --env staging --file "$F/new.tar.gz")
gr9() { # gr9 <row> <receipt overrides...>|NONE
  local row="$1"; shift; fresh; h0=$(sha "$T/s.json")
  if [ "$1" = NONE ]; then rc=$(run "$T/$row.out" "${SO[@]}"); else receipt "$T/$row.json" "$@"; rc=$(run "$T/$row.out" "${SO[@]}" --receipt "$T/$row.json"); fi
  if [ "$rc" != 0 ] && has "$T/$row.out" "(GR9)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok "$row"; else bad "$row" "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
}
gr9 GR9a NONE
gr9 GR9b "sourceCommit=$(printf '1%.0s' $(seq 40))"
gr9 GR9c env=production
gr9 GR9e deletesRefused=true
gr9 GR9f prevMetaSha256=0000000000000000000000000000000000000000000000000000000000000000
gr9 GR9g result=FAIL

fresh; receipt "$T/gr9d.json"
rc=$(run "$T/gr9d.out" "${SO[@]}" --receipt "$T/gr9d.json" --source-date 2026-11-12T10:00:00Z)
v=$(node -e '
const fs=require("fs"), [S,E]=process.argv.slice(1);
const m=JSON.parse(JSON.parse(fs.readFileSync(S,"utf8")).staging["meta:routes"]), e=JSON.parse(fs.readFileSync(E,"utf8"));
const bad=[];
if (JSON.stringify(m.shards)!==JSON.stringify(Object.fromEntries(Object.entries(e.newManifest).sort()))) {
  const a=Object.keys(m.shards).sort(), b=Object.keys(e.newManifest).sort();
  if (a.length!==b.length || a.some((k,i)=>k!==b[i] || m.shards[k]!==e.newManifest[k])) bad.push("manifest differs");
}
if (m.sourceCommit!=="2".repeat(40)) bad.push("sourceCommit");
if (m.prevSourceCommit!=="1".repeat(40)) bad.push("prevSourceCommit");
if (m.mode!=="key-level") bad.push("mode");
if (m.readback!=="not run") bad.push("readback");
if (m.written!==70 || m.deleted!==25 || m.pendingDeletes!==0) bad.push("counts");
if (m.rows!==e.rows.new) bad.push("rows");
if (m.sourceCommittedAt!=="2026-11-12T10:00:00Z") bad.push("sourceCommittedAt");
if (!/^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z$/.test(m.builtAt??"")) bad.push("builtAt");
console.log(bad.length?bad.join("; "):"ok");
' "$T/s.json" "$F/expect.json")
if [ "$rc" = 0 ] && [ "$v" = ok ]; then ok GR9d; else bad GR9d "exit $rc; $v"; fi

# ---- SD1: a malformed --source-date is refused, with nothing written ---------------------------------------------
fresh; receipt "$T/sd1.json"; h0=$(sha "$T/s.json")
rc=$(run "$T/sd1.out" "${SO[@]}" --receipt "$T/sd1.json" --source-date yesterday)
if [ "$rc" = 2 ] && has "$T/sd1.out" "(SD1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok SD1; else bad SD1 "exit $rc"; fi

# ---- SOD (B1, the review): --seal-only --dry-run is refused before any KV call, with nothing written ----------------
fresh; receipt "$T/sod.json"; h0=$(sha "$T/s.json")
rc=$(run "$T/sod.out" "${SO[@]}" --receipt "$T/sod.json" --dry-run)
if [ "$rc" = 2 ] && has "$T/sod.out" "(SOD)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok SOD; else bad SOD "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- OV1-OV5 (B2, the review): an override that is not a non-negative integer is refused, never read as NaN ----------
ovr() { # ovr <flag> <value>: true when the writer refuses it, exit 2 with (OVR), and the store is byte-identical
  fresh; local h; h=$(sha "$T/s.json")
  local r; r=$(run "$T/ovr.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run "$1" "$2")
  [ "$r" = 2 ] && has "$T/ovr.out" "(OVR)" && [ "$(sha "$T/s.json")" = "$h" ]
}
if ovr --max-deletes "1,000"; then ok OV1; else bad OV1 "--max-deletes 1,000 was not refused"; fi
if ovr --max-deletes "5x"; then ok OV2; else bad OV2 "--max-deletes 5x was not refused"; fi
if ovr --max-deletes ""; then ok OV3; else bad OV3 "an empty --max-deletes was not refused"; fi
if ovr --max-deletes "-1"; then ok OV4; else bad OV4 "--max-deletes -1 was not refused"; fi
if ovr --allow-removed "5x"; then ok OV5; else bad OV5 "--allow-removed 5x was not refused"; fi
# OV6 (D8, section 2j): --allow-removed takes shard NAMES; the old count form is refused loudly, never read as a name
if ovr --allow-removed "5"; then ok OV6; else bad OV6 "--allow-removed 5 (the old count form) was not refused"; fi

# ---- PFX1d (D2, section 2k): a DRY run counts PFX1 too, so it can predict the refusal a real run would meet ---------
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/pfx1d.out" "${KL[@]}" --file "$F/pfx.tar.gz" --dry-run)
if [ "$rc" = 1 ] && has "$T/pfx1d.out" "(PFX1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok PFX1d; else bad PFX1d "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- FS1, FS2 (D5, section 2k): --force-shard is refused on every key-level path, never silently ignored ----------
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/fs1.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run --force-shard S01)
if [ "$rc" = 2 ] && has "$T/fs1.out" "(FS1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok FS1; else bad FS1 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
fresh; receipt "$T/fs2.json"; h0=$(sha "$T/s.json")
rc=$(run "$T/fs2.out" "${SO[@]}" --receipt "$T/fs2.json" --force-shard S01)
if [ "$rc" = 2 ] && has "$T/fs2.out" "(FS1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok FS2; else bad FS2 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- FM1, FM-ctl (D4, section 2l): the FULL mode never writes production; its staging dry run stays open ----------
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/fm1.out" --env production --file "$F/new.tar.gz")
if [ "$rc" = 2 ] && has "$T/fm1.out" "(FM1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok FM1; else bad FM1 "exit $rc, (FM1) $(has "$T/fm1.out" "(FM1)" && echo printed || echo absent)"; fi
fresh; rc=$(run "$T/fmc.out" --env staging --dry-run --file "$F/new.tar.gz")
if [ "$rc" = 0 ]; then ok FM-ctl; else bad FM-ctl "the full mode's staging dry run exited $rc"; fi

# =================================== W3: the verify, the receipt, and the replay ===================================
vrun() { # vrun <outfile> <args...>: the verify through the fake; echoes the exit status
  local o="$1"; shift
  ROUTES_KV_CLI=scripts/routes-fakekv.mjs ROUTES_FAKEKV_STORE="$T/s.json" npx tsx scripts/verify-routes.ts "$@" > "$o" 2>&1
  echo $?
}
metasha() { node -e 'process.stdout.write(require("crypto").createHash("sha256").update(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]).digest("hex"))' "$1"; }
plantkv() { # plantkv <key-source: changed|deleted> <value>: set the first such key in the store to <value>
  node -e '
const fs=require("fs"), [S,E,which,val]=process.argv.slice(1);
const s=JSON.parse(fs.readFileSync(S,"utf8")), e=JSON.parse(fs.readFileSync(E,"utf8"));
const k=(which==="changed"?e.changedKeys:e.deletedKeys)[0]; s.staging[k]=val; fs.writeFileSync(S, JSON.stringify(s));
' "$T/s.json" "$F/expect.json" "$1" "$2"
}
fresh; run "$T/w3w.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback off --out-written "$T/w.json" --out-deleted "$T/d.json" > /dev/null
cp "$T/s.json" "$T/written.json"; from_written() { cp "$T/written.json" "$T/s.json"; }
V=(--env staging --file "$F/new.tar.gz" --check-values "$T/w.json" --expect-absent "$T/d.json")

# ---- FKW: the writer refuses the fake when a real credential variable is set (FK1 revised, section 2e) -------------
fresh; h0=$(sha "$T/s.json")
rc=$(CLOUDFLARE_API_TOKEN=fkw-planted-not-a-token run "$T/fkw.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run)
if [ "$rc" = 2 ] && has "$T/fkw.out" "(FK1)" && ! has "$T/fkw.out" "fkw-planted" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok FKW; else bad FKW "exit $rc"; fi

# ---- FKV: the verify refuses the fake on production -------------------------------------------------------------
from_written; rc=$(vrun "$T/fkv.out" --env production --file "$F/new.tar.gz")
if [ "$rc" = 2 ] && has "$T/fkv.out" "(FK1)"; then ok FKV; else bad FKV "exit $rc"; fi

# ---- RCP2, GR10m, GR10a: a clean run writes a receipt, and --seal-only seals with it ------------------------------
from_written; rm -f "$T/r.json"; rc=$(vrun "$T/rcp2.out" "${V[@]}" --receipt "$T/r.json")
if has "$T/rcp2.out" "CONTROL (GR10m): a known-correct key against a deliberately wrong value: 1 mismatch (must be exactly 1)"; then ok GR10m; else bad GR10m "no control line"; fi
if has "$T/rcp2.out" "CONTROL (GR10a): the made-up key reads null (must be null)"; then ok GR10a; else bad GR10a "no control line"; fi
sr=$( [ -f "$T/r.json" ] && run "$T/rcp2s.out" "${SO[@]}" --receipt "$T/r.json" || echo none )
sc=$(node -e 'try{process.stdout.write(JSON.parse(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]).sourceCommit??"")}catch{}' "$T/s.json")
if [ "$rc" = 0 ] && [ -f "$T/r.json" ] && [ "$sr" = 0 ] && [ "$sc" = "$(printf '2%.0s' $(seq 40))" ]; then ok RCP2; cp "$T/s.json" "$T/sealed.json"; else bad RCP2 "verify exit $rc, receipt $([ -f "$T/r.json" ] && echo yes || echo no), seal $sr"; fi

# ---- GR10: one written value planted wrong; RCP1: a stale receipt does not survive the failure --------------------
from_written; plantkv changed '{"o":"XXX","d":"YYY"}'; echo '{"stale":true}' > "$T/r.json"
rc=$(vrun "$T/gr10.out" "${V[@]}" --receipt "$T/r.json")
if [ "$rc" = 1 ] && $CMP "$T/gr10.out" "values: checked 70, match 69, MISMATCH 1, ABSENT 0" && [ ! -f "$T/r.json" ]; then ok GR10; else bad GR10 "exit $rc"; fi
if [ ! -f "$T/r.json" ]; then ok RCP1; else bad RCP1 "the stale receipt survived a failed verify"; fi

# ---- GR11: one deleted key planted back ---------------------------------------------------------------------------
from_written; plantkv deleted '{"o":"AAA","d":"BBB"}'; rm -f "$T/r.json"
rc=$(vrun "$T/gr11.out" "${V[@]}" --receipt "$T/r.json")
if [ "$rc" = 1 ] && $CMP "$T/gr11.out" "absence: checked 25, absent 24, PRESENT 1" && [ ! -f "$T/r.json" ]; then ok GR11; else bad GR11 "exit $rc"; fi

# ---- SN1, SN1-ctl (D3's waiver condition, section 2o): each verify counts leftover sentinels, as a count only --------
from_written; node -e 'const fs=require("fs"),S=process.argv[1]; const s=JSON.parse(fs.readFileSync(S,"utf8"));
s.staging["rt:ZZ0A1B2S"]=JSON.stringify({o:"0A1",d:"B2Z"}); fs.writeFileSync(S, JSON.stringify(s));' "$T/s.json"
rc=$(vrun "$T/sn1.out" "${V[@]}")
if [ "$rc" = 0 ] && $CMP "$T/sn1.out" "sentinels: 1 leftover rt:ZZ sentinel key(s)"; then ok SN1; else bad SN1 "exit $rc; the count line $(grep -c '^sentinels:' "$T/sn1.out") time(s)"; fi
from_written; rc=$(vrun "$T/sn0.out" "${V[@]}")
if [ "$rc" = 0 ] && $CMP "$T/sn0.out" "sentinels: 0 leftover rt:ZZ sentinel key(s)"; then ok SN1-ctl; else bad SN1-ctl "exit $rc; the count line $(grep -c '^sentinels:' "$T/sn0.out") time(s)"; fi

# ---- TT1-TTc (O3(a); _handoffs/uk-data/o3a-verify-ttl-registration-20261201.md with Amendment 1) ----------------------
# A mirror-shaped key in the corpus that carries a TTL is a doomed row: the Worker's runtime cache put it over the mirror
# (enrich.ts, resolveRoute), and it expires 24 h later. The verify FAILs on it, before any receipt. A TTL'd key outside
# the corpus, or a bucketed one, is counted and never fails. Each control has a BEHAVIOUR half (-b: the exit and the
# receipt, unchanged by this change) and a LINE half (-l: the new count line, compared whole).
ttlmark() { # ttlmark <changed|key> [value]: mark a key as carrying a TTL in the fake (with a value, also put it there)
  node -e '
const fs=require("fs"), [S,E,which,val]=process.argv.slice(1);
const s=JSON.parse(fs.readFileSync(S,"utf8")), e=JSON.parse(fs.readFileSync(E,"utf8"));
const k = which === "changed" ? e.changedKeys[0] : which;
if (val) s.staging[k] = val;
s.__ttl ??= {}; s.__ttl.staging ??= {}; s.__ttl.staging[k] = 4102444800; fs.writeFileSync(S, JSON.stringify(s));
' "$T/s.json" "$F/expect.json" "$1" "${2:-}"
}
receipt_yn() { [ -f "$1" ] && echo yes || echo no; }
from_written; ttlmark changed; rm -f "$T/r.json"; rc=$(vrun "$T/tt1.out" "${V[@]}" --receipt "$T/r.json")
if [ "$rc" = 1 ] && $CMP "$T/tt1.out" "ttl: mirror-shaped rt: keys with a TTL: 1 (in the corpus 1, outside it 0)" && [ ! -f "$T/r.json" ]; then ok TT1
else bad TT1 "exit $rc, receipt $(receipt_yn "$T/r.json"), the ttl line $(grep -c '^ttl:' "$T/tt1.out") time(s)"; fi
from_written; ttlmark rt:QZ00002 '{"o":"QQA","d":"QQB"}'; rm -f "$T/r.json"; rc=$(vrun "$T/tt2.out" "${V[@]}" --receipt "$T/r.json")
if [ "$rc" = 0 ] && [ -f "$T/r.json" ]; then ok TT2-b; else bad TT2-b "exit $rc, receipt $(receipt_yn "$T/r.json")"; fi
if $CMP "$T/tt2.out" "ttl: mirror-shaped rt: keys with a TTL: 1 (in the corpus 0, outside it 1)"; then ok TT2-l; else bad TT2-l "the ttl line $(grep -c '^ttl:' "$T/tt2.out") time(s)"; fi
from_written; ttlmark rt:QZ00002:2 '{"o":"QQA","d":"QQB"}'; rm -f "$T/r.json"; rc=$(vrun "$T/tt3.out" "${V[@]}" --receipt "$T/r.json")
if [ "$rc" = 0 ] && [ -f "$T/r.json" ]; then ok TT3-b; else bad TT3-b "exit $rc, receipt $(receipt_yn "$T/r.json")"; fi
if $CMP "$T/tt3.out" "ttl: mirror-shaped rt: keys with a TTL: 0 (in the corpus 0, outside it 0)"; then ok TT3-l; else bad TT3-l "the ttl line $(grep -c '^ttl:' "$T/tt3.out") time(s)"; fi
from_written; rm -f "$T/r.json"; rc=$(vrun "$T/ttc.out" "${V[@]}" --receipt "$T/r.json")
if [ "$rc" = 0 ] && [ -f "$T/r.json" ]; then ok TTc-b; else bad TTc-b "exit $rc, receipt $(receipt_yn "$T/r.json")"; fi
if $CMP "$T/ttc.out" "ttl: mirror-shaped rt: keys with a TTL: 0 (in the corpus 0, outside it 0)"; then ok TTc-l; else bad TTc-l "the ttl line $(grep -c '^ttl:' "$T/ttc.out") time(s)"; fi

# ---- N5b (N5): an EMPTY written set says so, instead of skipping GR10m silently ----------------------------------------
from_written; node -e 'const fs=require("fs"),[W,O]=process.argv.slice(1); const w=JSON.parse(fs.readFileSync(W,"utf8")); w.written={}; fs.writeFileSync(O, JSON.stringify(w));' "$T/w.json" "$T/w-empty.json"
rc=$(vrun "$T/n5b.out" --env staging --file "$F/new.tar.gz" --check-values "$T/w-empty.json")
if [ "$rc" = 0 ] && line_is "$T/n5b.out" "CONTROL (GR10m): NOT RUN -- the change wrote no key, so there is nothing to compare"; then ok N5b
else bad N5b "exit $rc; the GR10m line $(grep -c 'CONTROL (GR10m)' "$T/n5b.out") time(s)"; fi

# ---- M1c: the comparator GR10 and GR11 use rejects a near miss (MISMATCH 10 where it wants MISMATCH 1) --------------
printf 'values: checked 70, match 60, MISMATCH 10, ABSENT 0\n' > "$T/m1c.out"
if ! $CMP "$T/m1c.out" "values: checked 70, match 69, MISMATCH 1, ABSENT 0" && ! $CMP "$T/m1c.out" "MISMATCH 1"; then ok M1c; else bad M1c "the comparator accepted MISMATCH 10 as MISMATCH 1"; fi

# ---- UN1-UN3: an unchanged source is replayed, verified, and only then re-sealed ----------------------------------
RP=(--key-level --replay --env staging --prev "$F/prev.tar.gz" --file "$F/new.tar.gz" --out-written "$T/w2.json" --out-deleted "$T/d2.json")
V2=(--env staging --file "$F/new.tar.gz" --check-values "$T/w2.json" --expect-absent "$T/d2.json")
un() { # un <row> <plant: none|changed|deleted>
  local row="$1" p="$2"
  if [ ! -f "$T/sealed.json" ]; then bad "$row" "no sealed store (RCP2 failed)"; return; fi
  cp "$T/sealed.json" "$T/s.json"; [ "$p" = none ] || plantkv "$p" '{"o":"XXX","d":"YYY"}'
  local h0 m0 b0; h0=$(sha "$T/s.json"); m0=$(metasha "$T/s.json")
  b0=$(node -e 'process.stdout.write(JSON.parse(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]).builtAt)' "$T/s.json")
  local rr; rr=$(run "$T/$row-r.out" "${RP[@]}")
  if [ "$rr" != 0 ] || [ "$(sha "$T/s.json")" != "$h0" ]; then bad "$row" "replay exit $rr, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; return; fi
  rm -f "$T/r2.json"; local rv; rv=$(vrun "$T/$row-v.out" "${V2[@]}" --receipt "$T/r2.json")
  if [ "$p" = none ]; then
    local rs; rs=$(run "$T/$row-s.out" "${SO[@]}" --receipt "$T/r2.json")
    local b1; b1=$(node -e 'process.stdout.write(JSON.parse(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]).builtAt)' "$T/s.json")
    if [ "$rv" = 0 ] && [ "$rs" = 0 ] && [ "$b1" != "$b0" ]; then ok "$row"; else bad "$row" "verify $rv, seal $rs, builtAt moved: $([ "$b1" != "$b0" ] && echo yes || echo no)"; fi
  else
    if [ "$rv" = 1 ] && [ ! -f "$T/r2.json" ] && [ "$(metasha "$T/s.json")" = "$m0" ]; then ok "$row"; else bad "$row" "verify $rv, receipt $([ -f "$T/r2.json" ] && echo yes || echo no)"; fi
  fi
}
un UN1 none
un UN2 changed
un UN3 deleted

# =================================== D1 (section 2n): the write-ahead journal ======================================
pending() { # pending <store>: the journal as JSON, or "absent"
  node -e 'const s=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging; process.stdout.write(s["meta:routes-pending"] ?? "absent")' "$1"
}
setpending() { # setpending <store> <since> <keys as JSON>
  node -e 'const fs=require("fs"),[S,since,keys]=process.argv.slice(1); const s=JSON.parse(fs.readFileSync(S,"utf8"));
s.staging["meta:routes-pending"]=JSON.stringify({v:1, since, keys:JSON.parse(keys)}); fs.writeFileSync(S, JSON.stringify(s));' "$1" "$2" "$3"
}
# run A: the new source written and NOT sealed (as after a refused delete, a failed verify or a cancel)
fresh; run "$T/ja.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback off --out-written "$T/jaw.json" --out-deleted "$T/jad.json" > /dev/null
cp "$T/s.json" "$T/after-a.json"

# ---- J4: run A left a current journal: since = sha256(meta), the 95 keys it touched, sorted ---------------------------
j4=$(node -e '
const fs=require("fs"),c=require("crypto"),[S,W,D]=process.argv.slice(1);
const s=JSON.parse(fs.readFileSync(S,"utf8")).staging; const raw=s["meta:routes-pending"]; if(!raw){process.stdout.write("no journal");process.exit(0);}
const j=JSON.parse(raw), want=[...Object.keys(JSON.parse(fs.readFileSync(W,"utf8")).written), ...JSON.parse(fs.readFileSync(D,"utf8")).deleted].sort();
const bad=[]; if(j.v!==1) bad.push("v"); if(j.since!==c.createHash("sha256").update(s["meta:routes"]).digest("hex")) bad.push("since");
if(JSON.stringify(j.keys)!==JSON.stringify(want)) bad.push(`keys ${j.keys?.length} (want ${want.length}, sorted)`);
process.stdout.write(bad.length?bad.join("; "):"ok");' "$T/after-a.json" "$T/jaw.json" "$T/jad.json")
if [ "$j4" = ok ]; then ok J4; else bad J4 "$j4"; fi

# ---- J5: sealing run A's own verified write removes the journal (it existed before the seal, and is gone after) -------
cp "$T/after-a.json" "$T/s.json"; b5=$(pending "$T/s.json" | cut -c1-6)
js5=$(node -e 'const s=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging; const j=s["meta:routes-pending"]; process.stdout.write(j ? require("crypto").createHash("sha256").update(j).digest("hex") : "")' "$T/s.json")
receipt "$T/j5r.json" "journalSha256=$js5"   # J7's field (2n): the journal this receipt verified
rc=$(run "$T/j5.out" "${SO[@]}" --receipt "$T/j5r.json")
if [ "$b5" != absent ] && [ "$rc" = 0 ] && [ "$(pending "$T/s.json")" = absent ]; then ok J5; else bad J5 "journal before the seal: $([ "$b5" != absent ] && echo yes || echo no); seal exit $rc; after: $(pending "$T/s.json" | cut -c1-6)"; fi

# ---- J1-J3: after A is left unsealed, run B with --file prev (the source reverts) restores prev exactly ---------------
cp "$T/after-a.json" "$T/s.json"
rb=$(run "$T/jb.out" "${KL[@]}" --file "$F/prev.tar.gz" --no-seal --readback off --out-written "$T/jbw.json" --out-deleted "$T/jbd.json")
jsub() { # jsub <changedKeys|addedKeys|deletedKeys>: how many of those keys do NOT match prev's mirror
  node -e 'const fs=require("fs"),[S,P,E,which]=process.argv.slice(1);
const s=JSON.parse(fs.readFileSync(S,"utf8")).staging, p=JSON.parse(fs.readFileSync(P,"utf8")).staging, e=JSON.parse(fs.readFileSync(E,"utf8"));
process.stdout.write(String(e[which].filter((k)=>s[k]!==p[k]).length));' "$T/s.json" "$F/store-prev.json" "$F/expect.json" "$1"
}
n1=$(jsub changedKeys); n2=$(jsub addedKeys); n3=$(jsub deletedKeys)
if [ "$rb" = 0 ] && [ "$n1" = 0 ]; then ok J1; else bad J1 "run B exit $rb; $n1 of 30 changed keys not back at prev's value"; fi
if [ "$rb" = 0 ] && [ "$n2" = 0 ]; then ok J2; else bad J2 "run B exit $rb; $n2 of 40 added keys not deleted"; fi
# J3: the deleted keys written back, then B verified and sealed: every rt: key equals prev's mirror, nothing extra, no journal
VB=(--env staging --file "$F/prev.tar.gz" --check-values "$T/jbw.json" --expect-absent "$T/jbd.json")
rm -f "$T/jbr.json"; rv=$(vrun "$T/jbv.out" "${VB[@]}" --receipt "$T/jbr.json")
rs=$( [ -f "$T/jbr.json" ] && run "$T/jbs.out" --seal-only --env staging --file "$F/prev.tar.gz" --receipt "$T/jbr.json" || echo none )
same=$(node -e 'const fs=require("fs"),[S,P]=process.argv.slice(1);
const s=JSON.parse(fs.readFileSync(S,"utf8")).staging, p=JSON.parse(fs.readFileSync(P,"utf8")).staging;
const rt=(o)=>Object.keys(o).filter((k)=>k.startsWith("rt:")).sort(); const a=rt(s), b=rt(p);
process.stdout.write(a.length===b.length && a.every((k,i)=>k===b[i] && s[k]===p[k]) ? "equal" : `differs (${a.length} vs ${b.length} keys)`);' "$T/s.json" "$F/store-prev.json")
if [ "$n3" = 0 ] && [ "$rv" = 0 ] && [ "$rs" = 0 ] && [ "$same" = equal ] && [ "$(pending "$T/s.json")" = absent ]; then ok J3; else bad J3 "$n3 of 25 deleted keys not restored; verify $rv, seal $rs; the rt: set $same; journal $(pending "$T/s.json" | cut -c1-6)"; fi

# ---- J6: a STALE journal (since all zeros) is ignored, with the line, and the counts of the no-journal case -----------
fresh; setpending "$T/s.json" "$(printf '0%.0s' $(seq 64))" '["rt:BA00000"]'
rc=$(run "$T/j6.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run)
# N3 (2q): J6's plan check, ONE comparator shared with its near-miss control J6x ("delete 25" is a fragment of "delete 250")
j6_cmp() { line_is "$1" "plan: write 70; delete 25; seal: never in-run (--seal-only after a verify PASS); PFX1: 0 outside"; }
if [ "$rc" = 0 ] && has "$T/j6.out" "pending: stale, ignored" && j6_cmp "$T/j6.out"; then ok J6; else bad J6 "exit $rc; the stale line $(has "$T/j6.out" "pending: stale, ignored" && echo printed || echo absent)"; fi
grep -E '^plan: write 70; delete 25' "$T/j6.out" | sed 's/delete 25/delete 250/' > "$T/j6x.out"
if [ -s "$T/j6x.out" ] && ! j6_cmp "$T/j6x.out"; then ok J6x; else bad J6x "J6's comparator accepted a plan line reading delete 250 (or no plan line to plant)"; fi

# ---- N1a, N1-ctl (N1; _handoffs/uk-data/n1-journal-buffer-registration-20261201.md): a journal over 1 MiB is READ -----
# readPending's execSync had no maxBuffer, so Node's 1 MiB default applied: a bigger journal threw, JN2 refused, and
# every later run of every kind refused with it. 100,000 keys of ~13 B each is ~1.3 MB.
bigpending() { # bigpending <n>: a CURRENT journal of n mirror-shaped keys that are in neither source
  node -e 'const fs=require("fs"),c=require("crypto"),[S,n]=process.argv.slice(1); const s=JSON.parse(fs.readFileSync(S,"utf8"));
const keys=Array.from({length:Number(n)},(_,i)=>`rt:QZ${String(i).padStart(5,"0")}`);
s.staging["meta:routes-pending"]=JSON.stringify({v:1, since:c.createHash("sha256").update(s.staging["meta:routes"]).digest("hex"), keys});
fs.writeFileSync(S, JSON.stringify(s));' "$T/s.json" "$1"
}
fresh; bigpending 100000; rc=$(run "$T/n1a.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run)
if [ "$rc" = 0 ] && line_is "$T/n1a.out" "pending: 100000 key(s) from unsealed runs (rewrite 0, delete 100000)"; then ok N1a
else bad N1a "exit $rc; JN2 $(has "$T/n1a.out" "(JN2)" && echo refused || echo "not named")"; fi
fresh; bigpending 10; rc=$(run "$T/n1c.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run)
if [ "$rc" = 0 ] && line_is "$T/n1c.out" "pending: 10 key(s) from unsealed runs (rewrite 0, delete 10)"; then ok N1-ctl; else bad N1-ctl "exit $rc"; fi

# ---- N6a, N6b, N6-ctl (N6; _handoffs/uk-data/n5-n6-registrations-20261201.md): a journal key outside the mirror's shape
# is refused at READ (JN2), a count, never the key. The journal is a list of MIRROR keys; anything else is corruption.
n6() { # n6 <row> <key>: a CURRENT journal naming <key>, then a key-level dry run; refused, store byte-identical
  local row="$1" key="$2"; fresh
  setpending "$T/s.json" "$(metasha "$T/s.json")" "[\"$key\"]"; local h0; h0=$(sha "$T/s.json")
  local rc; rc=$(run "$T/$row.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run)
  if [ "$rc" = 1 ] && line_is "$T/$row.out" "REFUSING (JN2): meta:routes-pending names 1 key(s) outside the mirror's shape. Nothing written." \
    && [ "$(sha "$T/s.json")" = "$h0" ]; then ok "$row"
  else bad "$row" "exit $rc; store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
}
n6 N6a meta:routes
n6 N6b rt:AAL1:2
fresh; setpending "$T/s.json" "$(metasha "$T/s.json")" '["rt:QZ00009"]'; rc=$(run "$T/n6c.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run)
if [ "$rc" = 0 ] && line_is "$T/n6c.out" "pending: 1 key(s) from unsealed runs (rewrite 0, delete 1)"; then ok N6-ctl; else bad N6-ctl "exit $rc"; fi

# ---- J7 (2n): an OLD receipt is refused after a newer unsealed run (meta unchanged, so GR9 cannot see it) ---------------
fresh; run "$T/j7a.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback off --out-written "$T/j7w.json" --out-deleted "$T/j7d.json" > /dev/null
rm -f "$T/j7r.json"; v7=$(vrun "$T/j7v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/j7w.json" --expect-absent "$T/j7d.json" --receipt "$T/j7r.json")
run "$T/j7b.out" "${KL[@]}" --file "$F/prev.tar.gz" --no-seal --readback off > /dev/null
m7=$(metasha "$T/s.json"); rc=$( [ -f "$T/j7r.json" ] && run "$T/j7s.out" "${SO[@]}" --receipt "$T/j7r.json" || echo none )
if [ "$v7" = 0 ] && [ "$rc" = 1 ] && has "$T/j7s.out" "(J7)" && [ "$(metasha "$T/s.json")" = "$m7" ]; then ok J7
else bad J7 "verify A $v7; the old receipt's seal exit $rc; (J7) $(has "$T/j7s.out" "(J7)" && echo printed || echo absent); meta unchanged: $([ "$(metasha "$T/s.json")" = "$m7" ] && echo yes || echo no)"; fi

# ---- JR1: --replay with a CURRENT journal refuses (exit 6, JN1): a replay writes nothing and cannot clear it ----------
if [ -f "$T/sealed.json" ]; then
  cp "$T/sealed.json" "$T/s.json"; setpending "$T/s.json" "$(metasha "$T/s.json")" '["rt:BA00000"]'; h0=$(sha "$T/s.json")
  rc=$(run "$T/jr1.out" "${RP[@]}")
  if [ "$rc" = 6 ] && has "$T/jr1.out" "(JN1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok JR1; else bad JR1 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
else bad JR1 "no sealed store (RCP2 failed)"; fi

# =================================== 2q: the backup, its undo, N7 and N2 ============================================
# storecmp <a> <b> [mask]: every env, every key on both sides, every value byte-equal ("equal", or "differs (<n> key(s))").
# The fake's file order follows insertion, so the store is compared key by key, never as one file. With "mask", the
# journal is compared with its runId masked (random per run by J7's design).
storecmp() {
  node -e '
const fs=require("fs"),[A,B,mask]=process.argv.slice(1);
const a=JSON.parse(fs.readFileSync(A,"utf8")), b=JSON.parse(fs.readFileSync(B,"utf8"));
const norm=(k,v)=>{ if(mask==="mask" && k==="meta:routes-pending" && typeof v==="string"){ try{const j=JSON.parse(v); j.runId="MASKED"; return JSON.stringify(j);}catch{return v;} } return v; };
let diff=0;
for (const e of new Set([...Object.keys(a),...Object.keys(b)])) {
  const x=a[e]??{}, y=b[e]??{};
  for (const k of new Set([...Object.keys(x),...Object.keys(y)])) if (!(k in x) || !(k in y) || norm(k,x[k])!==norm(k,y[k])) diff++;
}
process.stdout.write(diff===0?"equal":`differs (${diff} key(s))`);' "$1" "$2" "${3:-}"
}
BKA=(--file "$F/new.tar.gz" --no-seal --readback off)

# ---- BK-W, BK-M, BK-H: run A with --backup: the file holds every touched key's pre-run value, meta and the journal ----
fresh; cp "$T/s.json" "$T/bk-pre.json"; rm -f "$T/bk.json"
rc=$(run "$T/bkw.out" "${KL[@]}" "${BKA[@]}" --backup "$T/bk.json" --out-written "$T/bkw.json" --out-deleted "$T/bkd.json")
cp "$T/s.json" "$T/bk-post.json"   # the post-run store: RS0/RS1's start, where a wrongful restore WOULD change the store
bkw=$(node -e '
const fs=require("fs"),[P,B,W,D]=process.argv.slice(1);
let b,w,d; try{b=JSON.parse(fs.readFileSync(B,"utf8"));}catch{process.stdout.write("no backup file");process.exit(0);}
try{w=Object.keys(JSON.parse(fs.readFileSync(W,"utf8")).written); d=JSON.parse(fs.readFileSync(D,"utf8")).deleted;}catch{process.stdout.write("no out files");process.exit(0);}
const pre=JSON.parse(fs.readFileSync(P,"utf8")).staging, ks=Object.keys(b.keys??{}).sort(), want=[...new Set([...w,...d])].sort();
const bad=[]; if(JSON.stringify(ks)!==JSON.stringify(want)) bad.push(`keys ${ks.length} (want ${want.length})`);
for(const k of ks) if(b.keys[k]!==(k in pre ? pre[k] : null)) { bad.push("an entry is not the pre-run value"); break; }
process.stdout.write(bad.length?bad.join("; "):"ok");' "$T/bk-pre.json" "$T/bk.json" "$T/bkw.json" "$T/bkd.json")
if [ "$rc" = 0 ] && [ "$bkw" = ok ]; then ok BK-W; else bad BK-W "exit $rc; $bkw"; fi
bkm=$(node -e '
const fs=require("fs"),[P,B]=process.argv.slice(1);
let b; try{b=JSON.parse(fs.readFileSync(B,"utf8"));}catch{process.stdout.write("no backup file");process.exit(0);}
const pre=JSON.parse(fs.readFileSync(P,"utf8")).staging, bad=[];
if(b.meta!==pre["meta:routes"]) bad.push("meta is not the pre-run meta:routes");
if(b.journal!==(pre["meta:routes-pending"]??null)) bad.push("journal is not the pre-run journal");
process.stdout.write(bad.length?bad.join("; "):"ok");' "$T/bk-pre.json" "$T/bk.json")
if [ "$bkm" = ok ]; then ok BK-M; else bad BK-M "$bkm"; fi
if [ -f "$T/bk.json" ]; then
  bkn=$(node -e 'const e=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")); process.stdout.write(`${e.writes+e.deletes} key(s) (${e.deletes} to delete, ${e.writes} to write)`)' "$F/expect.json")
  if line_is "$T/bkw.out" "backup: $bkn, meta and journal saved, sha256 $(sha "$T/bk.json")"; then ok BK-H; else bad BK-H "no whole backup line with the file's sha256"; fi
else bad BK-H "no backup file"; fi

# ---- BK0, BK0d: a backup path inside a git work tree, or --backup on a run that deletes nothing, is refused ----------
fresh; h0=$(sha "$T/s.json"); G0="$PWD/routes-bk0-selftest.json"; rm -f "$G0"
rc=$(run "$T/bk0.out" "${KL[@]}" "${BKA[@]}" --backup "$G0")
if [ "$rc" = 2 ] && has "$T/bk0.out" "(BK0)" && [ "$(sha "$T/s.json")" = "$h0" ] && [ ! -e "$G0" ]; then ok BK0; else bad BK0 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
rm -f "$G0"
fresh; rc=$(run "$T/bk0d.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run --backup "$T/bk0d.json")
if [ "$rc" = 2 ] && has "$T/bk0d.out" "(BK0)"; then ok BK0d; else bad BK0d "exit $rc"; fi

# ---- BK1: a key to delete that holds an empty value: the plan and the store disagree, so nothing is written -----------
fresh; plantkv deleted ''; h0=$(sha "$T/s.json")
rc=$(run "$T/bk1.out" "${KL[@]}" "${BKA[@]}" --backup "$T/bk1.json")
if [ "$rc" = 1 ] && has "$T/bk1.out" "(BK1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok BK1; else bad BK1 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- BK-R, BK-X (2q amendment 3): a null is an observation, cross-checked against the plan's classes ----------------
fresh; h0=$(sha "$T/s.json")
rc=$(ROUTES_FAKEKV_BULKGET_OMIT=1 run "$T/bkr.out" "${KL[@]}" "${BKA[@]}" --backup "$T/bkr.json")
if [ "$rc" = 1 ] && has "$T/bkr.out" "(BK-R)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok BK-R; else bad BK-R "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
fresh; node -e 'const fs=require("fs"),[S,E]=process.argv.slice(1); const s=JSON.parse(fs.readFileSync(S,"utf8")), e=JSON.parse(fs.readFileSync(E,"utf8"));
s.staging[e.addedKeys[0]]=JSON.stringify({o:"QQQ",d:"RRR"}); fs.writeFileSync(S, JSON.stringify(s));' "$T/s.json" "$F/expect.json"; h0=$(sha "$T/s.json")
rc=$(run "$T/bkx.out" "${KL[@]}" "${BKA[@]}" --backup "$T/bkx.json")
if [ "$rc" = 1 ] && has "$T/bkx.out" "(BK-X)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok BK-X; else bad BK-X "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- BK3: the over-cap override in a writing run without --backup is refused -----------------------------------------
fresh; h0=$(sha "$T/s.json")
rc=$(run "$T/bk3.out" "${KL[@]}" "${BKA[@]}" --max-deletes 1000)
if [ "$rc" = 2 ] && has "$T/bk3.out" "(BK3)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok BK3; else bad BK3 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- UNDO1, UNDO-ctl: run A backed up, verified and sealed; --restore returns the store to the pre-run snapshot ------
undo_run() { # undo_run <tag>: run A with --backup, then its verify and its seal; the store is left in $T/s.json
  fresh; cp "$T/s.json" "$T/$1-pre.json"; rm -f "$T/$1-bk.json" "$T/$1-r.json"
  run "$T/$1-a.out" "${KL[@]}" "${BKA[@]}" --backup "$T/$1-bk.json" --out-written "$T/$1-w.json" --out-deleted "$T/$1-d.json" > /dev/null
  vrun "$T/$1-v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/$1-w.json" --expect-absent "$T/$1-d.json" --receipt "$T/$1-r.json" > /dev/null
  if [ -f "$T/$1-r.json" ]; then run "$T/$1-s.out" "${SO[@]}" --receipt "$T/$1-r.json" > /dev/null; fi
}
undo_run undo
# the run really executed before the undo (the reviewer, on UNDO1's red-first): its out-files hold the planned counts
ue=$(node -e 'const fs=require("fs"),[W,D,E]=process.argv.slice(1); try{const w=JSON.parse(fs.readFileSync(W,"utf8")),d=JSON.parse(fs.readFileSync(D,"utf8")),e=JSON.parse(fs.readFileSync(E,"utf8"));
process.stdout.write(Object.keys(w.written).length===e.writes && d.deleted.length===e.deletes ? "ran" : "wrong counts");}catch{process.stdout.write("no out files");}' "$T/undo-w.json" "$T/undo-d.json" "$F/expect.json")
# 2r item 9: the seal CHANGED meta before the restore -- it parses and names the new source
us=$(node -e 'try{const m=JSON.parse(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]); process.stdout.write(m.sourceCommit==="2".repeat(40)?"sealed":"not sealed")}catch{process.stdout.write("meta unparsable")}' "$T/s.json")
rr=$(run "$T/undo-x.out" --key-level --env staging --restore "$T/undo-bk.json"); u1=$(storecmp "$T/s.json" "$T/undo-pre.json")
if [ "$ue" = ran ] && [ "$us" = sealed ] && [ "$rr" = 0 ] && [ "$u1" = equal ]; then ok UNDO1; else bad UNDO1 "the run $ue; meta $us; restore exit $rr; the store $u1"; fi
undo_run undoc; uc=$(storecmp "$T/s.json" "$T/undoc-pre.json")
if [ "$uc" != equal ]; then ok UNDO-ctl; else bad UNDO-ctl "the store equals the pre-run snapshot with no restore"; fi

# ---- RS0, RS1e, RS1v (the reviewer's condition): the undo refuses another mode flag, another environment's backup, and
# a file that is not a v1 backup -- each before any KV change. BK-W's own backup is the fixture.
rsfix() { # rsfix <out> <field> <value>: BK-W's backup with one field overridden
  node -e 'const fs=require("fs"),[B,O,f,v]=process.argv.slice(1); const b=JSON.parse(fs.readFileSync(B,"utf8")); b[f]= f==="v" ? Number(v) : v; fs.writeFileSync(O, JSON.stringify(b));' "$T/bk.json" "$1" "$2" "$3"
}
cp "$T/bk-post.json" "$T/s.json"; h0=$(sha "$T/s.json"); rc=$(run "$T/rs0.out" --key-level --env staging --restore "$T/bk.json" --dry-run)
if [ "$rc" = 2 ] && has "$T/rs0.out" "(RS0)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok RS0; else bad RS0 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
cp "$T/bk-post.json" "$T/s.json"; rsfix "$T/rs1e.json" env production; h0=$(sha "$T/s.json"); rc=$(run "$T/rs1e.out" --key-level --env staging --restore "$T/rs1e.json")
if [ "$rc" = 2 ] && has "$T/rs1e.out" "(RS1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok RS1e; else bad RS1e "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
cp "$T/bk-post.json" "$T/s.json"; rsfix "$T/rs1v.json" v 2; h0=$(sha "$T/s.json"); rc=$(run "$T/rs1v.out" --key-level --env staging --restore "$T/rs1v.json")
if [ "$rc" = 2 ] && has "$T/rs1v.out" "(RS1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok RS1v; else bad RS1v "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- RS0b, RS1t (2r items 7a and 8): --restore alone, and a backup of the right types -------------------------------
cp "$T/bk-post.json" "$T/s.json"; h0=$(sha "$T/s.json"); rc=$(run "$T/rs0b.out" --key-level --env staging --restore "$T/bk.json" --max-deletes 1000)
if [ "$rc" = 2 ] && has "$T/rs0b.out" "(RS0)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok RS0b; else bad RS0b "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
node -e 'const fs=require("fs"),[B,O]=process.argv.slice(1); const b=JSON.parse(fs.readFileSync(B,"utf8")); const k=Object.keys(b.keys)[0]; b.keys[k]=5; fs.writeFileSync(O, JSON.stringify(b));' "$T/bk.json" "$T/rs1t.json"
cp "$T/bk-post.json" "$T/s.json"; h0=$(sha "$T/s.json"); rc=$(run "$T/rs1t.out" --key-level --env staging --restore "$T/rs1t.json")
if [ "$rc" = 2 ] && has "$T/rs1t.out" "(RS1)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok RS1t; else bad RS1t "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- RS2, UNDO3 (2r item 7b): a stale backup is refused; an unsealed run's own backup restores (state branch (a)) ----
undo_run rs2; run "$T/rs2-b.out" --key-level --env staging --prev "$F/new.tar.gz" --file "$F/prev.tar.gz" --no-seal --readback off > /dev/null
h0=$(sha "$T/s.json"); rc=$(run "$T/rs2.out" --key-level --env staging --restore "$T/rs2-bk.json")
if [ "$rc" = 2 ] && has "$T/rs2.out" "(RS2)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok RS2; else bad RS2 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
fresh; cp "$T/s.json" "$T/u3-pre.json"; rm -f "$T/u3-bk.json"
run "$T/u3a.out" "${KL[@]}" "${BKA[@]}" --backup "$T/u3-bk.json" > /dev/null
rr=$(run "$T/u3r.out" --key-level --env staging --restore "$T/u3-bk.json"); u3=$(storecmp "$T/s.json" "$T/u3-pre.json")
if [ "$rr" = 0 ] && [ "$u3" = equal ]; then ok UNDO3; else bad UNDO3 "restore exit $rr; the store $u3"; fi

# ---- UNDO2 (2r item 2): a backup taken over a PRIOR journal restores that journal too -----------------------------
fresh; run "$T/u2a.out" "${KL[@]}" "${BKA[@]}" > /dev/null; cp "$T/s.json" "$T/u2-pre.json"; rm -f "$T/u2-bk.json"
pj=$(pending "$T/u2-pre.json" | cut -c1-6)
run "$T/u2b.out" "${KL[@]}" "${BKA[@]}" --backup "$T/u2-bk.json" > /dev/null
rr=$(run "$T/u2r.out" --key-level --env staging --restore "$T/u2-bk.json"); u2=$(storecmp "$T/s.json" "$T/u2-pre.json")
if [ "$pj" != absent ] && [ "$rr" = 0 ] && [ "$u2" = equal ]; then ok UNDO2; else bad UNDO2 "a prior journal: $([ "$pj" != absent ] && echo yes || echo no); restore exit $rr; the store $u2"; fi

# ---- BK-Xc, BK-Xd, BK-T (2r items 3 and 8): a changed or deleted key not found, or a value that is not a string ------
dropkv() { # dropkv <changedKeys|deletedKeys>: remove the first such key from the store
  node -e 'const fs=require("fs"),[S,E,w]=process.argv.slice(1); const s=JSON.parse(fs.readFileSync(S,"utf8")), e=JSON.parse(fs.readFileSync(E,"utf8")); delete s.staging[e[w][0]]; fs.writeFileSync(S, JSON.stringify(s));' "$T/s.json" "$F/expect.json" "$1"
}
fresh; dropkv changedKeys; h0=$(sha "$T/s.json"); rc=$(run "$T/bkxc.out" "${KL[@]}" "${BKA[@]}" --backup "$T/bkxc.json")
if [ "$rc" = 1 ] && has "$T/bkxc.out" "(BK-X)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok BK-Xc; else bad BK-Xc "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
fresh; dropkv deletedKeys; h0=$(sha "$T/s.json"); rc=$(run "$T/bkxd.out" "${KL[@]}" "${BKA[@]}" --backup "$T/bkxd.json")
if [ "$rc" = 1 ] && has "$T/bkxd.out" "(BK-X)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok BK-Xd; else bad BK-Xd "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
fresh; node -e 'const fs=require("fs"),[S,E]=process.argv.slice(1); const s=JSON.parse(fs.readFileSync(S,"utf8")), e=JSON.parse(fs.readFileSync(E,"utf8")); s.staging[e.deletedKeys[0]]=5; fs.writeFileSync(S, JSON.stringify(s));' "$T/s.json" "$F/expect.json"
h0=$(sha "$T/s.json"); rc=$(run "$T/bkt.out" "${KL[@]}" "${BKA[@]}" --backup "$T/bkt.json")
if [ "$rc" = 1 ] && has "$T/bkt.out" "(BK-R)" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok BK-T; else bad BK-T "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- VF1-VF3 (2r item 6): a value-taking flag never swallows the next flag ------------------------------------------
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/vf1.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback --dry-run)
if [ "$rc" = 2 ] && has "$T/vf1.out" "(VF)" && ! has "$T/vf1.out" "(KL1)" && ! has "$T/vf1.out" "no test identity" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok VF1; else bad VF1 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/vf2.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback maybe)
if [ "$rc" = 2 ] && has "$T/vf2.out" "(VF)" && ! has "$T/vf2.out" "(KL1)" && ! has "$T/vf2.out" "no test identity" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok VF2; else bad VF2 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/vf3.out" "${KL[@]}" --file --no-seal --readback off)
if [ "$rc" = 2 ] && has "$T/vf3.out" "(VF)" && ! has "$T/vf3.out" "(KL1)" && ! has "$T/vf3.out" "no test identity" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok VF3; else bad VF3 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi

# ---- BK-SAME, BK-SAME-ctl: the backup cannot change what the run does ----------------------------------------------
fresh; cp "$T/s.json" "$T/same-pre.json"
run "$T/same1.out" "${KL[@]}" "${BKA[@]}" --backup "$T/same.json" --out-written "$T/same1w.json" --out-deleted "$T/same1d.json" > /dev/null; cp "$T/s.json" "$T/same1.json"
fresh; run "$T/same2.out" "${KL[@]}" "${BKA[@]}" --out-written "$T/same2w.json" --out-deleted "$T/same2d.json" > /dev/null; cp "$T/s.json" "$T/same2.json"
ss=$(storecmp "$T/same1.json" "$T/same2.json" mask)
so=$(node -e 'const fs=require("fs"),[a,b,c,d]=process.argv.slice(1); const r=(f)=>{try{return JSON.parse(fs.readFileSync(f,"utf8"));}catch{return null;}};
const w1=r(a),w2=r(b),d1=r(c),d2=r(d); if(!w1||!w2||!d1||!d2){process.stdout.write("no out files");process.exit(0);}
const s=(x)=>JSON.stringify([...x].sort()); process.stdout.write(s(Object.keys(w1.written))===s(Object.keys(w2.written)) && s(d1.deleted)===s(d2.deleted) ? "equal" : "differ");' "$T/same1w.json" "$T/same2w.json" "$T/same1d.json" "$T/same2d.json")
if [ "$ss" = equal ] && [ "$so" = equal ]; then ok BK-SAME; else bad BK-SAME "the stores $ss; the out-files $so"; fi
sc=$(storecmp "$T/same1.json" "$T/same-pre.json" mask)
if [ "$sc" != equal ]; then ok BK-SAME-ctl; else bad BK-SAME-ctl "BK-SAME's comparator found no difference between a run's store and the pre-run snapshot"; fi

# ---- UF1, UF2, UF-ctl (N7): an argument the writer does not know is refused, never ignored ---------------------------
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/uf1.out" "${KL[@]}" "${BKA[@]}" --dryrun)
if [ "$rc" = 2 ] && has "$T/uf1.out" "(UF)" && has "$T/uf1.out" "--dryrun" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok UF1; else bad UF1 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
fresh; h0=$(sha "$T/s.json"); rc=$(run "$T/uf2.out" "${KL[@]}" "${BKA[@]}" --bakup "$T/uf2.json")
if [ "$rc" = 2 ] && has "$T/uf2.out" "(UF)" && has "$T/uf2.out" "--bakup" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok UF2; else bad UF2 "exit $rc, store changed: $([ "$(sha "$T/s.json")" = "$h0" ] && echo no || echo yes)"; fi
fresh; rc=$(run "$T/ufc.out" "${KL[@]}" --file "$F/new.tar.gz" --dry-run)
if [ "$rc" = 0 ]; then ok UF-ctl; else bad UF-ctl "the correctly spelled --dry-run exited $rc"; fi

# ---- J7w, J7w-ctl (N2): with every `kv key get` one byte longer, a run still seals its own receipt, and J7 still refuses an old one
fresh; rm -f "$T/j7wr.json"
ROUTES_FAKEKV_GET_SUFFIX=newline run "$T/j7wa.out" "${KL[@]}" "${BKA[@]}" --out-written "$T/j7ww.json" --out-deleted "$T/j7wd.json" > /dev/null
vw=$(ROUTES_FAKEKV_GET_SUFFIX=newline vrun "$T/j7wv.out" --env staging --file "$F/new.tar.gz" --check-values "$T/j7ww.json" --expect-absent "$T/j7wd.json" --receipt "$T/j7wr.json")
sw=$( [ -f "$T/j7wr.json" ] && ROUTES_FAKEKV_GET_SUFFIX=newline run "$T/j7ws.out" "${SO[@]}" --receipt "$T/j7wr.json" || echo none )
if [ "$vw" = 0 ] && [ "$sw" = 0 ]; then ok J7w; else bad J7w "verify $vw, seal $sw; (J7) $(has "$T/j7ws.out" "(J7)" 2>/dev/null && echo printed || echo absent)"; fi
fresh; rm -f "$T/j7xr.json"
ROUTES_FAKEKV_GET_SUFFIX=newline run "$T/j7xa.out" "${KL[@]}" "${BKA[@]}" --out-written "$T/j7xw.json" --out-deleted "$T/j7xd.json" > /dev/null
ROUTES_FAKEKV_GET_SUFFIX=newline vrun "$T/j7xv.out" --env staging --file "$F/new.tar.gz" --check-values "$T/j7xw.json" --expect-absent "$T/j7xd.json" --receipt "$T/j7xr.json" > /dev/null
ROUTES_FAKEKV_GET_SUFFIX=newline run "$T/j7xb.out" "${KL[@]}" --file "$F/prev.tar.gz" --no-seal --readback off > /dev/null
sx=$( [ -f "$T/j7xr.json" ] && ROUTES_FAKEKV_GET_SUFFIX=newline run "$T/j7xs.out" "${SO[@]}" --receipt "$T/j7xr.json" || echo none )
if [ "$sx" = 1 ] && has "$T/j7xs.out" "(J7)"; then ok J7w-ctl; else bad J7w-ctl "the old receipt's seal exit $sx"; fi

# ---- SR0-SR7 (fix (e), 2026-11-20, registration 64ffb43fea17 + A1): the sample read-back names each kind of miss -----
# k0 is the key at sample position 0, writes[0]: --out-written holds the writes in order. It reaches the fake through the
# environment and is compared inside node; it is never printed. n is min(12, the fixture's writes).
fresh; rm -f "$T/srw.json.sample-failing.json"
rc0=$(run "$T/sr0.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback off --out-written "$T/srw.json" --out-deleted "$T/srd.json")
k0=$(node -e 'try{const w=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).written??{};process.stdout.write(Object.keys(w)[0]??"")}catch{}' "$T/srw.json")
n=$(node -e 'const e=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")); process.stdout.write(String(Math.min(12, e.writes)))' "$F/expect.json")
nm1=$((n - 1))
if [ "$rc0" = 0 ] && line_is "$T/sr0.out" "sample: $n/$n written keys read back byte-identical" && [ -n "$k0" ]; then ok SR0; else bad SR0 "exit $rc0, k0 found: $([ -n "$k0" ] && echo yes || echo no)"; fi
fresh; rc1=$(ROUTES_FAKEKV_GET_FAIL="$k0" run "$T/sr1.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback off --out-written "$T/sr1w.json" --out-deleted "$T/sr1d.json")
fresh; rc2=$(ROUTES_FAKEKV_GET_WRONG="$k0" run "$T/sr2.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback off --out-written "$T/sr2w.json" --out-deleted "$T/sr2d.json")
fresh; rc3=$(ROUTES_FAKEKV_GET_ABSENT="$k0" run "$T/sr3.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback off --out-written "$T/sr3w.json" --out-deleted "$T/sr3d.json")
# The refusal is graded as a WHOLE line (M1): only the local file's path at its end is free.
refusal() { grep -qxE -- "REFUSING: $nm1/$n sampled written keys read back byte-identical \\($2\\); failing sample position\\(s\\) 0; their keys are in a local file, not printed: .+" "$1"; }
if [ "$rc1" = 1 ] && refusal "$T/sr1.out" "MISMATCH 0, ABSENT 0, READ-ERROR 1: rate exit 1"; then ok SR1; else bad SR1 "exit $rc1, the split line not as registered"; fi
if [ "$rc2" = 1 ] && refusal "$T/sr2.out" "MISMATCH 1, ABSENT 0, READ-ERROR 0"; then ok SR2; else bad SR2 "exit $rc2, the split line not as registered"; fi
if [ "$rc3" = 1 ] && refusal "$T/sr3.out" "MISMATCH 0, ABSENT 1, READ-ERROR 0"; then ok SR3; else bad SR3 "exit $rc3, the split line not as registered"; fi
# SR4: the classes are distinct -- SR1 never says MISMATCH 1, SR2 never says READ-ERROR 1, each names exactly one class.
v4=$(node -e '
const fs=require("fs"); const bad=[];
const split=(f)=>{const m=fs.readFileSync(f,"utf8").match(/\(MISMATCH (\d+), ABSENT (\d+), READ-ERROR (\d+)/); return m?m.slice(1).map(Number):null;};
const [s1,s2,s3]=process.argv.slice(1).map(split);
if(!s1||!s2||!s3) bad.push("a split is missing");
else {
  if(s1[0]!==0) bad.push("SR1 counted a MISMATCH"); if(s2[2]!==0) bad.push("SR2 counted a READ-ERROR");
  for(const [i,s] of [s1,s2,s3].entries()) if(s.filter((x)=>x>0).length!==1) bad.push("SR"+(i+1)+" names "+s.filter((x)=>x>0).length+" classes");
}
console.log(bad.length?bad.join("; "):"ok");
' "$T/sr1.out" "$T/sr2.out" "$T/sr3.out")
if [ "$v4" = ok ]; then ok SR4; else bad SR4 "$v4"; fi
# SR5: the not-found rule has one home -- the regex appears exactly once in the writer (the meta read's and readPending's
# behaviour is still graded by their own rows in this file).
c5=$(grep -cF 'not found|does not exist|key .* not' scripts/ingest-routes.ts)
if [ "$c5" = 1 ]; then ok SR5; else bad SR5 "the not-found regex appears $c5 times"; fi
# SR6: each of SR1-SR3 names the failing POSITION and prints no key (routes-refresh-run.sh's masked() keeps callsigns out
# of the CI log, and this output is cat into it).
v6=$(K0="$k0" node -e '
const fs=require("fs"); const k=process.env.K0; const bad=[];
for (const f of process.argv.slice(1)) { const o=fs.readFileSync(f,"utf8");
  if (!/failing sample position\(s\) 0;/.test(o)) bad.push("no position");
  if (k && o.includes(k)) bad.push("a key was printed"); }
console.log(bad.length?[...new Set(bad)].join("; "):"ok");
' "$T/sr1.out" "$T/sr2.out" "$T/sr3.out")
if [ "$v6" = ok ]; then ok SR6; else bad SR6 "$v6"; fi
# SR7 (A1): after SR1's refusal EXITS, the failing-keys file beside --out-written exists and holds exactly k0 at position
# 0. SR7-ctl: the clean SR0 leaves no such file.
v7=$(K0="$k0" node -e '
const fs=require("fs"); const [f,o]=process.argv.slice(1); let a;
try { a=JSON.parse(fs.readFileSync(f,"utf8")); } catch { console.log("no file after exit"); process.exit(0); }
const ok=Array.isArray(a)&&a.length===1&&a[0].pos===0&&a[0].key===process.env.K0;
const named=fs.readFileSync(o,"utf8").includes("sr1w.json.sample-failing.json");
console.log(ok&&named?"ok":(ok?"the path is not printed":"the file does not hold exactly position 0"));
' "$T/sr1w.json.sample-failing.json" "$T/sr1.out")
if [ "$v7" = ok ]; then ok SR7; else bad SR7 "$v7"; fi
if [ ! -e "$T/srw.json.sample-failing.json" ]; then ok SR7-ctl; else bad SR7-ctl "a clean run left a sample-failing file"; fi

# =================================== SAW: read-after-write (the fix of 2026-12-08) ==================================
# _handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md, section 5. Each plant goes through
# routes-stalemark.mjs, which proves it took (SAW-C2) or prints VOID; a VOID row is never a PASS. Every line a row names
# is compared WHOLE (SAW-C3). Keys are chosen and compared inside node and never printed. A FAIL prints what the
# registration's "today" column predicts for the code before the fix, so a red can be read against its prediction.
SM() { node scripts/routes-stalemark.mjs "$@"; }
J=meta:routes-pending
JN2T="REFUSING (JN2): the journal just put did not read back as written within 300 s (21 reads). The route keys are untouched; nothing else written."
J7L="REFUSING (J7): the journal changed since the verified run, so this receipt no longer describes the last writes. Nothing sealed."
pollline() { grep -qxE -- "poll: $2 on attempt $3 after [0-9]+s" "$1"; }   # pollline <out> <site and outcome> <attempt>
yn() { "$@" && echo yes || echo no; }
rtsha() { # rtsha <store>: one sha256 over every rt: key and its value, sorted
  node -e 'const s=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging; const h=require("crypto").createHash("sha256");
for (const k of Object.keys(s).filter((x)=>x.startsWith("rt:")).sort()) h.update(k+"\0"+s[k]+"\0"); process.stdout.write(h.digest("hex"))' "$1"
}
jsha() { # jsha <store>: the sha256 of the stored journal, or "absent"
  node -e 'const j=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes-pending"];
process.stdout.write(j===undefined?"absent":require("crypto").createHash("sha256").update(j).digest("hex"))' "$1"
}
wjs() { # wjs <out-written>: its journalSha256, or "no file"
  node -e 'try{process.stdout.write(String(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).journalSha256))}catch{process.stdout.write("no file")}' "$1"
}
jrel() { # jrel <journalSha256> <the old journal's sha> <the stored journal's sha>: which journal a run's hash names
  if [ "$1" = "no file" ]; then echo "no out-written file"; elif [ "$1" = "$2" ]; then echo "the OLD journal's"
  elif [ "$1" = "$3" ]; then echo "the stored journal's"; else echo "neither"; fi
}
whose() { # whose <store>: the stored journal is "this run's" (source the new commit, a real runId), "the OLD one", or absent
  node -e 'const r=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes-pending"];
if (r===undefined) { process.stdout.write("absent"); process.exit(0); }
const j=JSON.parse(r); process.stdout.write(j.runId==="OLD01" ? "the OLD one" : j.source==="2".repeat(40) ? "this run\x27s" : "another")' "$1"
}
wrun() { # wrun <tag>: the key-level write of new.tar.gz, out files $T/<tag>w.json and $T/<tag>d.json; echoes the exit
  run "$T/$1.out" "${KL[@]}" --file "$F/new.tar.gz" --no-seal --readback off --out-written "$T/$1w.json" --out-deleted "$T/$1d.json"
}
# The plant sites come from a CLEAN run's own write order (--out-written keeps it) and the writer's own stride rule.
# i3: the first SAMPLED write index past 0 holding a changed key (p3 is its sample position); i4: the first UNSAMPLED
# index past 0 holding one, so neither the writer's sample nor the verify's GR10m reads it. Indices only are printed.
fresh; rm -f "$T/saw0w.json"; c0=$(wrun saw0)
read -r i3 p3 i4 < <(node -e '
const fs=require("fs"),[W,E]=process.argv.slice(1); const ks=Object.keys(JSON.parse(fs.readFileSync(W,"utf8")).written??{});
const ch=new Set(JSON.parse(fs.readFileSync(E,"utf8")).changedKeys), stride=Math.max(1,Math.floor(ks.length/12));
const sampled=(i)=>i%stride===0 && i/stride<12;
const i3=ks.findIndex((k,i)=>i>0 && sampled(i) && ch.has(k)), i4=ks.findIndex((k,i)=>i>0 && !sampled(i) && ch.has(k));
console.log(i3, i3<0 ? -1 : i3/stride, i4)' "$T/saw0w.json" "$F/expect.json" 2>/dev/null || echo "-1 -1 -1")
wkey() { node -e 'process.stdout.write(Object.keys(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).written)[Number(process.argv[2])]??"")' "$T/saw0w.json" "$1"; }
SAWBASE=""; [ "$c0" = 0 ] && [ "${i3:--1}" -gt 0 ] && [ "${i4:--1}" -gt 0 ] && SAWBASE=1
echo "SAW sites: clean run exit $c0; sampled changed index $i3 (sample position $p3); unsampled changed index $i4"

# ---- SAW1: an OLDER current journal stored, answering every read-back (the owner's sabotage 1) --------------------
# Today: JN2 passes on the old bytes, the route keys are written, exit 0, journalSha256 the OLD journal's (RED).
fresh; rm -f "$T/saw1w.json"
p=$(SM old-journal "$T/s.json" staging "$F/expect.json"); q=$(SM_KEY=$J SM mark "$T/s.json" staging stored -1 write "$F/expect.json")
if [ -z "$SAWBASE" ] || [ "$p" != planted ] || [ "$q" != planted ]; then bad SAW1 "VOID: the plant did not take ($p; $q; base $c0)"
else
  oj=$(jsha "$T/s.json"); r0=$(rtsha "$T/s.json"); rc=$(wrun saw1)
  if [ "$rc" = 1 ] && line_is "$T/saw1.out" "$JN2T" && pollline "$T/saw1.out" "journal timeout" 21 \
    && [ "$(rtsha "$T/s.json")" = "$r0" ] && [ "$(whose "$T/s.json")" = "this run's" ] && [ ! -e "$T/saw1w.json" ]; then ok SAW1
  else bad SAW1 "exit $rc; route keys $([ "$(rtsha "$T/s.json")" = "$r0" ] && echo untouched || echo written); journalSha256: $(jrel "$(wjs "$T/saw1w.json")" "$oj" "$(jsha "$T/s.json")"); stored journal: $(whose "$T/s.json")"; fi
fi

# ---- SAW2: no journal stored; the journal reads not-found three times after its put (slow but correct) -------------
# Today: `REFUSING (JN2): the journal just put reads back as absent. ...` (RED).
fresh; rm -f "$T/saw2w.json"
q=$(SM_KEY=$J SM mark "$T/s.json" staging null 3 write "$F/expect.json")
if [ -z "$SAWBASE" ] || [ "$q" != planted ]; then bad SAW2 "VOID: the plant did not take ($q; base $c0)"
else
  rc=$(wrun saw2)
  if [ "$rc" = 0 ] && pollline "$T/saw2.out" "journal read back as written" 4 && [ "$(wjs "$T/saw2w.json")" = "$(jsha "$T/s.json")" ]; then ok SAW2
  else bad SAW2 "exit $rc; the absent refusal printed: $(yn line_is "$T/saw2.out" "REFUSING (JN2): the journal just put reads back as absent. The route keys are untouched; nothing else written."); journalSha256: $(jrel "$(wjs "$T/saw2w.json")" - "$(jsha "$T/s.json")")"; fi
fi

# ---- SAW2b: as SAW1, but the old journal answers three reads only -------------------------------------------------
# Today: passes on its single read with the old bytes; journalSha256 the OLD journal's, not the stored one's (RED).
fresh; rm -f "$T/saw2bw.json"
p=$(SM old-journal "$T/s.json" staging "$F/expect.json"); q=$(SM_KEY=$J SM mark "$T/s.json" staging stored 3 write "$F/expect.json")
if [ -z "$SAWBASE" ] || [ "$p" != planted ] || [ "$q" != planted ]; then bad SAW2b "VOID: the plant did not take ($p; $q; base $c0)"
else
  oj=$(jsha "$T/s.json"); rc=$(wrun saw2b)
  if [ "$rc" = 0 ] && pollline "$T/saw2b.out" "journal read back as written" 4 && [ "$(wjs "$T/saw2bw.json")" = "$(jsha "$T/s.json")" ]; then ok SAW2b
  else bad SAW2b "exit $rc; journalSha256: $(jrel "$(wjs "$T/saw2bw.json")" "$oj" "$(jsha "$T/s.json")")"; fi
fi

# ---- SAW3, SAW3b: one SAMPLED written key reads its OLD value after its put: twice (3), or always (3b) -------------
# Today: both refuse with `REFUSING: 11/12 ... (MISMATCH 1, ABSENT 0, READ-ERROR 0); failing sample position(s) <p3>; ...`
# -- SAW3 RED (it asserts a pass). SAW3b asserts that same line AND the poll's timeout line, which does not exist before
# the fix: today it reads "refusal line yes, poll line no". Each row's id is a literal ok/bad call (W8 declares them so).
refusal3() { grep -qxE -- "REFUSING: $nm1/$n sampled written keys read back byte-identical \(MISMATCH 1, ABSENT 0, READ-ERROR 0\); failing sample position\(s\) $p3; their keys are in a local file, not printed: .+" "$1"; }
saw3() { # saw3 <reads> <tag>: "ok" when the FIXED behaviour holds, else what was seen
  fresh; local q rc
  q=$( [ -n "$SAWBASE" ] && SM_KEY="$(wkey "$i3")" SM mark "$T/s.json" staging stored "$1" write "$F/expect.json")
  if [ -z "$SAWBASE" ] || [ "$q" != planted ]; then echo "VOID: the plant did not take ($q; base $c0)"; return; fi
  rc=$(wrun "$2")
  if [ "$1" = 2 ]; then
    if [ "$rc" = 0 ] && line_is "$T/$2.out" "sample: $n/$n written keys read back byte-identical" && pollline "$T/$2.out" "sample matched" 3; then echo ok
    else echo "exit $rc; the MISMATCH 1 refusal at position $p3 printed: $(yn refusal3 "$T/$2.out")"; fi
  elif [ "$rc" = 1 ] && refusal3 "$T/$2.out" && pollline "$T/$2.out" "sample timeout" 21; then echo ok
  else echo "exit $rc; refusal line $(yn refusal3 "$T/$2.out"), poll line $(yn pollline "$T/$2.out" "sample timeout" 21)"; fi
}
v=$(saw3 2 saw3); if [ "$v" = ok ]; then ok SAW3; else bad SAW3 "$v"; fi
v=$(saw3 -1 saw3b); if [ "$v" = ok ]; then ok SAW3b; else bad SAW3b "$v"; fi

# ---- SAW4: one written key that neither the sample nor GR10m reads holds its OLD value for two reads after its put --
# Today: the verify FAILs with `values: checked 70, match 69, MISMATCH 1, ABSENT 0` (RED).
fresh; q=$( [ -n "$SAWBASE" ] && SM_KEY="$(wkey "$i4")" SM mark "$T/s.json" staging stored 2 write "$F/expect.json")
if [ -z "$SAWBASE" ] || [ "$q" != planted ]; then bad SAW4 "VOID: the plant did not take ($q; base $c0)"
else
  rw=$(wrun saw4); rv=$(vrun "$T/saw4v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/saw4w.json" --expect-absent "$T/saw4d.json")
  if [ "$rw" = 0 ] && [ "$rv" = 0 ] && $CMP "$T/saw4v.out" "values: checked 70, match 70, MISMATCH 0, ABSENT 0"; then ok SAW4
  else bad SAW4 "writer $rw; verify $rv; $(grep -E '^values: checked ' "$T/saw4v.out" | head -1)"; fi   # verify prints TWO `values: ` lines (self-loops, then checked)
fi

# ---- SAW5: one deleted key still answers its OLD value for two reads after its delete --------------------------------
# Today: the verify FAILs with `absence: checked 25, absent 24, PRESENT 1` (RED).
fresh; q=$(SM_KEY="$(node -e 'process.stdout.write(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).deletedKeys[0])' "$F/expect.json")" SM mark "$T/s.json" staging stored 2 write "$F/expect.json")
if [ "$q" != planted ]; then bad SAW5 "VOID: the plant did not take ($q)"
else
  rw=$(wrun saw5); rv=$(vrun "$T/saw5v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/saw5w.json" --expect-absent "$T/saw5d.json")
  if [ "$rw" = 0 ] && [ "$rv" = 0 ] && $CMP "$T/saw5v.out" "absence: checked 25, absent 25, PRESENT 0"; then ok SAW5
  else bad SAW5 "writer $rw; verify $rv; $(grep -E '^absence: ' "$T/saw5v.out" | head -1)"; fi
fi

# ---- SAW6, SAW6b: after a PASS receipt, the seal's journal read answers an OLDER current journal: twice (6), always (6b)
# Today: both `REFUSING (J7): ...` -- SAW6 RED (it asserts a seal). SAW6b asserts that same line AND the poll's timeout
# line, which does not exist before the fix: today it reads "J7 line yes, poll line no".
saw6() { # saw6 <reads> <tag>: "ok" when the FIXED behaviour holds, else what was seen
  fresh; rm -f "$T/${2}r.json"; local rw rv q m6 m7 rc
  rw=$(wrun "$2")
  rv=$(vrun "$T/${2}v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/${2}w.json" --expect-absent "$T/${2}d.json" --receipt "$T/${2}r.json")
  if [ "$rw" != 0 ] || [ "$rv" != 0 ] || [ ! -f "$T/${2}r.json" ]; then echo "VOID: the run before the plant did not PASS (writer $rw, verify $rv)"; return; fi
  q=$(SM_KEY=$J SM mark "$T/s.json" staging old-journal "$1" now "$F/expect.json")
  if [ "$q" != planted ]; then echo "VOID: the plant did not take ($q)"; return; fi
  m6=$(metasha "$T/s.json"); rc=$(run "$T/${2}s.out" "${SO[@]}" --receipt "$T/${2}r.json"); m7=$(metasha "$T/s.json")
  if [ "$1" = 2 ]; then
    if [ "$rc" = 0 ] && pollline "$T/${2}s.out" "seal journal matched" 3 && [ "$m7" != "$m6" ]; then echo ok
    else echo "seal exit $rc; J7 line $(yn line_is "$T/${2}s.out" "$J7L"); meta $([ "$m7" = "$m6" ] && echo unchanged || echo sealed)"; fi
  elif [ "$rc" = 1 ] && line_is "$T/${2}s.out" "$J7L" && pollline "$T/${2}s.out" "seal journal timeout" 21 && [ "$m7" = "$m6" ]; then echo ok
  else echo "seal exit $rc; J7 line $(yn line_is "$T/${2}s.out" "$J7L"), poll line $(yn pollline "$T/${2}s.out" "seal journal timeout" 21); meta $([ "$m7" = "$m6" ] && echo unchanged || echo sealed)"; fi
}
v=$(saw6 2 saw6); if [ "$v" = ok ]; then ok SAW6; else bad SAW6 "$v"; fi
v=$(saw6 -1 saw6b); if [ "$v" = ok ]; then ok SAW6b; else bad SAW6b "$v"; fi

# =================================== PR: what each earlier read of a poll returned (A3, 2026-12-09) ==================
# _handoffs/uk-data/routes-poll-reads-registration-20261209.frozen.md, section 3, and its addendum 1. A poll whose first
# read did not satisfy it is followed by ONE line saying what its earlier reads returned: an older value, a not-found or
# a read error. Each plant is proved, or the row reads VOID; every line a row names is compared WHOLE. PR7 is the
# control: a clean run prints no such line.
reads() { line_is "$1" "poll reads: $2"; }   # reads <out> <site and the rest of the line>

# ---- PR1, PR2: the journal's first three reads after its put answer an OLDER journal (1) or a not-found (2) ----------
pr12() { # pr12 <tag> <old|null> <the reads line's rest>: "ok" when both lines are printed, else what was seen
  fresh; local p=planted q rc
  if [ "$2" = old ]; then
    p=$(SM old-journal "$T/s.json" staging "$F/expect.json"); q=$(SM_KEY=$J SM mark "$T/s.json" staging stored 3 write "$F/expect.json")
  else q=$(SM_KEY=$J SM mark "$T/s.json" staging null 3 write "$F/expect.json"); fi
  if [ -z "$SAWBASE" ] || [ "$p" != planted ] || [ "$q" != planted ]; then echo "VOID: the plant did not take ($p; $q; base $c0)"; return; fi
  rc=$(wrun "$1")
  if [ "$rc" = 0 ] && pollline "$T/$1.out" "journal read back as written" 4 && reads "$T/$1.out" "$3"; then echo ok
  else echo "exit $rc; poll line $(yn pollline "$T/$1.out" "journal read back as written" 4); reads line $(yn reads "$T/$1.out" "$3")"; fi
}
v=$(pr12 pr1 old "journal: 3 earlier reads (older value 3, not found 0, read error 0)"); if [ "$v" = ok ]; then ok PR1; else bad PR1 "$v"; fi
v=$(pr12 pr2 null "journal: 3 earlier reads (older value 0, not found 3, read error 0)"); if [ "$v" = ok ]; then ok PR2; else bad PR2 "$v"; fi

# ---- PR3: after a PASS receipt, every one of the seal's journal reads is a read error (the fake's 429) ---------------
PR3R="REFUSING (JN2): could not read meta:routes-pending (exit 1), and this is not a clean not-found. Nothing written."
pr3() { # "ok" when the seal stops on its read errors and says so, else what was seen
  fresh; rm -f "$T/pr3r.json"; local rw rv rc g
  rw=$(wrun pr3)
  rv=$(vrun "$T/pr3v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/pr3w.json" --expect-absent "$T/pr3d.json" --receipt "$T/pr3r.json")
  if [ "$rw" != 0 ] || [ "$rv" != 0 ] || [ ! -f "$T/pr3r.json" ]; then echo "VOID: the run before the plant did not PASS (writer $rw, verify $rv)"; return; fi
  # The plant's own proof: with the hook set, a read of the journal key fails as a rate limit, on this very store.
  ROUTES_FAKEKV_GET_FAIL=$J ROUTES_FAKEKV_STORE="$T/s.json" node scripts/routes-fakekv.mjs kv key get "$J" --binding=ENRICH_KV --env=staging --remote > "$T/pr3g.out" 2>&1; g=$?
  if [ "$g" != 1 ] || ! has "$T/pr3g.out" "429 Too Many Requests"; then echo "VOID: the read error did not take (exit $g)"; return; fi
  rc=$(ROUTES_FAKEKV_GET_FAIL=$J run "$T/pr3s.out" "${SO[@]}" --receipt "$T/pr3r.json")
  if [ "$rc" = 1 ] && line_is "$T/pr3s.out" "$PR3R" && pollline "$T/pr3s.out" "seal journal timeout" 21 \
    && reads "$T/pr3s.out" "seal journal: 21 reads (older value 0, not found 0, read error 21)"; then echo ok
  else echo "exit $rc; refusal $(yn line_is "$T/pr3s.out" "$PR3R"); poll line $(yn pollline "$T/pr3s.out" "seal journal timeout" 21); reads line $(yn reads "$T/pr3s.out" "seal journal: 21 reads (older value 0, not found 0, read error 21)")"; fi
}
v=$(pr3); if [ "$v" = ok ]; then ok PR3; else bad PR3 "$v"; fi

# ---- PR4: the sampled changed key answers its OLD value for two rounds (SAW3's plant) ---------------------------------
PR4R="sample: 2 earlier rounds (older value 2, not found 0, read error 0)"
fresh; q=$( [ -n "$SAWBASE" ] && SM_KEY="$(wkey "$i3")" SM mark "$T/s.json" staging stored 2 write "$F/expect.json")
if [ -z "$SAWBASE" ] || [ "$q" != planted ]; then bad PR4 "VOID: the plant did not take ($q; base $c0)"
else
  rc=$(wrun pr4)
  if [ "$rc" = 0 ] && pollline "$T/pr4.out" "sample matched" 3 && reads "$T/pr4.out" "$PR4R"; then ok PR4
  else bad PR4 "exit $rc; poll line $(yn pollline "$T/pr4.out" "sample matched" 3); reads line $(yn reads "$T/pr4.out" "$PR4R")"; fi
fi

# ---- PR5: the verify reads one written key's OLD value for two rounds (SAW4's plant) ----------------------------------
PR5R="values: 2 earlier rounds (older value 2, not found 0, read error 0)"
fresh; q=$( [ -n "$SAWBASE" ] && SM_KEY="$(wkey "$i4")" SM mark "$T/s.json" staging stored 2 write "$F/expect.json")
if [ -z "$SAWBASE" ] || [ "$q" != planted ]; then bad PR5 "VOID: the plant did not take ($q; base $c0)"
else
  rw=$(wrun pr5); rv=$(vrun "$T/pr5v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/pr5w.json" --expect-absent "$T/pr5d.json")
  if [ "$rw" = 0 ] && [ "$rv" = 0 ] && pollline "$T/pr5v.out" "values matched" 3 && reads "$T/pr5v.out" "$PR5R"; then ok PR5
  else bad PR5 "verify $rv; poll line $(yn pollline "$T/pr5v.out" "values matched" 3); reads line $(yn reads "$T/pr5v.out" "$PR5R")"; fi
fi

# ---- PR6: the verify reads one deleted key's OLD value for two rounds (SAW5's plant) ----------------------------------
PR6R="absence: 2 earlier rounds (older value 2, not found 0, read error 0)"
fresh; q=$(SM_KEY="$(node -e 'process.stdout.write(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).deletedKeys[0])' "$F/expect.json")" SM mark "$T/s.json" staging stored 2 write "$F/expect.json")
if [ "$q" != planted ]; then bad PR6 "VOID: the plant did not take ($q)"
else
  rw=$(wrun pr6); rv=$(vrun "$T/pr6v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/pr6w.json" --expect-absent "$T/pr6d.json")
  if [ "$rw" = 0 ] && [ "$rv" = 0 ] && pollline "$T/pr6v.out" "absence matched" 3 && reads "$T/pr6v.out" "$PR6R"; then ok PR6
  else bad PR6 "verify $rv; poll line $(yn pollline "$T/pr6v.out" "absence matched" 3); reads line $(yn reads "$T/pr6v.out" "$PR6R")"; fi
fi

# ---- PR7: the control -- a clean write and verify print no `poll reads:` line at all -----------------------------------
fresh; rw=$(wrun pr7); rv=$(vrun "$T/pr7v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/pr7w.json" --expect-absent "$T/pr7d.json")
pn=$(cat "$T/pr7.out" "$T/pr7v.out" | grep -c '^poll reads:')
if [ "$rw" = 0 ] && [ "$rv" = 0 ] && [ "$pn" = 0 ]; then ok PR7; else bad PR7 "writer $rw; verify $rv; $pn 'poll reads:' line(s) on a clean run"; fi

# ---- TMP1: the tools leave no temp dir behind; TMP1-ctl: the children really used the private temp -----------------
seen=$(node -e 'process.stdout.write(require("os").tmpdir())')
case "$(echo "$seen" | tr '\\' '/' | tr 'A-Z' 'a-z')" in *"$(basename "$T" | tr 'A-Z' 'a-z')/tmp"*) ok TMP1-ctl ;; *) bad TMP1-ctl "a child's temp is not the private one" ;; esac
left=$(ls -1 "$T/tmp" 2>/dev/null | grep -cE '^(routes|verify)-')
if [ "$left" = 0 ]; then ok TMP1; else bad TMP1 "$left temp dir(s) left behind"; fi

echo "rows: $pass passed, $fail failed"
if [ "$fail" -gt 0 ]; then echo "SELFTEST FAILED:$failed"; exit 1; fi
echo "SELFTEST PASSED ($pass rows)"

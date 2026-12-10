#!/usr/bin/env bash
# routes-repair.selftest.sh -- F1: the attended --repair-missing mode and the verify's --out-missing, graded through the
# fake KV only (_handoffs/uk-data/repair-missing-registration-20261201.md, with its rulings: Q1 the ttl list, Q2 60
# minutes, Q3 an override EQUAL to the listed count). Run from proxy/. No network, no real namespace.
#
# Every refusal must leave the store byte-identical (sha256 of the store file). The happy path must leave the store's
# route keys EXACTLY as the sealed base had them: the repaired key back, nothing else moved, meta untouched.
set -u
cd "$(dirname "${BASH_SOURCE[0]}")/.."
if ! fk1=$(npx --no-install tsx scripts/routes-fk1.ts --check staging 2>&1); then
  echo "SELFTEST BLIND (exit 2): FK1 refuses the fake KV in this environment, so no row can be graded. $fk1"; exit 2
fi
T="$(mktemp -d)"; F="$T/fx"; trap 'rm -rf "$T"' EXIT
mkdir -p "$T/tmp"; PT="$(cygpath -w "$T/tmp" 2>/dev/null || echo "$T/tmp")"; export TMPDIR="$T/tmp" TEMP="$PT" TMP="$PT"
# POLL3 (_handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md): every read-after-write poll this file reaches
# waits 1 ms between reads instead of 15 s. Read only with the fake KV (ROUTES_KV_CLI); it never changes the number of reads.
export ROUTES_POLL_INTERVAL_MS=1
npx tsx scripts/routes-fixture.mts "$F" > "$T/fixture.out" 2>&1 || { cat "$T/fixture.out"; echo "SELFTEST FAILED: the fixture did not build"; exit 1; }

pass=0; fail=0; failed=""
ok()  { echo "PASS $1"; pass=$((pass+1)); }
bad() { echo "FAIL $1: $2"; fail=$((fail+1)); failed="$failed $1"; }
sha() { node -e 'process.stdout.write(require("crypto").createHash("sha256").update(require("fs").readFileSync(process.argv[1])).digest("hex"))' "$1"; }
has() { grep -qF -- "$2" "$1"; }
line_is() { grep -qxF -- "$2" "$1"; }
# RM7: the mode refuses inside GitHub Actions, and CI runs THIS selftest inside GitHub Actions. So every child runs with
# both variables unset, and only RM7's own calls set them.
wr() { # wr <outfile> <args...>: the writer through the fake; echoes the exit status
  local o="$1"; shift
  env -u GITHUB_ACTIONS -u GITHUB_EVENT_NAME ROUTES_KV_CLI=scripts/routes-fakekv.mjs ROUTES_FAKEKV_STORE="$T/s.json" \
    npx tsx scripts/ingest-routes.ts "$@" > "$o" 2>&1
  echo $?
}
wr_gh() { # wr_gh <outfile> <VAR=value> <args...>: the same, with one GitHub variable SET (RM7 only)
  local o="$1" kv="$2"; shift 2
  env -u GITHUB_ACTIONS -u GITHUB_EVENT_NAME "$kv" ROUTES_KV_CLI=scripts/routes-fakekv.mjs ROUTES_FAKEKV_STORE="$T/s.json" \
    npx tsx scripts/ingest-routes.ts "$@" > "$o" 2>&1
  echo $?
}
vr() { # vr <outfile> <args...>: the verify through the fake; echoes the exit status
  local o="$1"; shift
  env -u GITHUB_ACTIONS -u GITHUB_EVENT_NAME ROUTES_KV_CLI=scripts/routes-fakekv.mjs ROUTES_FAKEKV_STORE="$T/s.json" \
    npx tsx scripts/verify-routes.ts "$@" > "$o" 2>&1
  echo $?
}
js() { node -e "$1" "${@:2}"; } # js <program> <args...>: a small node program over the files named

# ---- the sealed base: new written, verified and sealed, so every route key holds new's value and meta is new's seal -----
cp "$F/store-prev.json" "$T/s.json"
r1=$(wr "$T/base-w.out" --key-level --env staging --prev "$F/prev.tar.gz" --file "$F/new.tar.gz" --no-seal --readback off \
  --out-written "$T/bw.json" --out-deleted "$T/bd.json")
r2=$(vr "$T/base-v.out" --env staging --file "$F/new.tar.gz" --check-values "$T/bw.json" --expect-absent "$T/bd.json" --receipt "$T/br.json")
r3=$( [ -f "$T/br.json" ] && wr "$T/base-s.out" --seal-only --env staging --file "$F/new.tar.gz" --receipt "$T/br.json" || echo none )
sc=$(js 'try{process.stdout.write(JSON.parse(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]).sourceCommit??"")}catch{}' "$T/s.json")
if [ "$r1" != 0 ] || [ "$r2" != 0 ] || [ "$r3" != 0 ] || [ "$sc" != "$(printf '2%.0s' $(seq 40))" ]; then
  echo "SELFTEST BLIND (exit 2): the sealed base did not build (write $r1, verify $r2, seal $r3), so no row can be graded"; exit 2
fi
cp "$T/s.json" "$T/sealed.json"
base() { cp "$T/sealed.json" "$T/s.json"; }
NEW12=222222222222

rmkeys() { # rmkeys <n>: remove the first n route keys (sorted) from the store; their names go to $T/removed.json
  js 'const fs=require("fs"),[S,n,out]=process.argv.slice(1); const s=JSON.parse(fs.readFileSync(S,"utf8"));
const ks=Object.keys(s.staging).filter((k)=>/^rt:[A-Z0-9]{2,8}$/.test(k)).sort().slice(0,Number(n));
for (const k of ks) delete s.staging[k]; fs.writeFileSync(S, JSON.stringify(s)); fs.writeFileSync(out, JSON.stringify(ks));' \
    "$T/s.json" "$1" "$T/removed.json"
}
ttlmark_first() { # ttlmark_first: mark the first route key (sorted) as carrying a TTL; its name goes to $T/marked.json
  js 'const fs=require("fs"),[S,out]=process.argv.slice(1); const s=JSON.parse(fs.readFileSync(S,"utf8"));
const k=Object.keys(s.staging).filter((x)=>/^rt:[A-Z0-9]{2,8}$/.test(x)).sort()[0];
s.__ttl ??= {}; s.__ttl.staging ??= {}; s.__ttl.staging[k]=4102444800; fs.writeFileSync(S, JSON.stringify(s)); fs.writeFileSync(out, JSON.stringify([k]));' \
    "$T/s.json" "$T/marked.json"
}
edit_list() { # edit_list <file> <field> <JSON value>: set one field of a --out-missing file
  js 'const fs=require("fs"),[P,k,v]=process.argv.slice(1); const j=JSON.parse(fs.readFileSync(P,"utf8")); j[k]=JSON.parse(v); fs.writeFileSync(P, JSON.stringify(j));' "$1" "$2" "$3"
}
same_routes() { # same_routes: "equal" when the store's route keys and values equal the sealed base's, and no TTL mark is left
  js 'const fs=require("fs"),[S,B]=process.argv.slice(1); const s=JSON.parse(fs.readFileSync(S,"utf8")), b=JSON.parse(fs.readFileSync(B,"utf8"));
const rt=(o)=>Object.keys(o).filter((k)=>k.startsWith("rt:")).sort(); const a=rt(s.staging), c=rt(b.staging);
const marks=Object.keys(s.__ttl?.staging ?? {}).length;
process.stdout.write(a.length===c.length && a.every((k,i)=>k===c[i] && s.staging[k]===b.staging[k]) && marks===0
  && s.staging["meta:routes"]===b.staging["meta:routes"] ? "equal" : `differs (${a.length} vs ${c.length} route keys, ${marks} mark(s))`);' "$T/s.json" "$T/sealed.json"
}
listed() { # listed <file>: "<missing count> <ttl count>" from a --out-missing file
  js 'const j=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")); process.stdout.write(`${j.missing?.length ?? "-"} ${j.ttl?.length ?? "-"}`)' "$1"
}
RM=(--key-level --env staging --file "$F/new.tar.gz")
nobk() { echo "$T/bk-$1.json"; }   # a fresh backup path per row (BK0d refuses an existing one)

# ---- VM1, VM-ctl: the verify lists what is missing, in a file, and prints counts only -------------------------------
base; rmkeys 1; rc=$(vr "$T/vm1.out" --env staging --file "$F/new.tar.gz" --out-missing "$T/m-vm1.json")
same_list=$(js 'const fs=require("fs"); const j=JSON.parse(fs.readFileSync(process.argv[1],"utf8")), r=JSON.parse(fs.readFileSync(process.argv[2],"utf8"));
process.stdout.write(JSON.stringify(j.missing)===JSON.stringify(r) && JSON.stringify(j.ttl)==="[]" && j.v===1 && j.env==="staging" ? "ok" : "differs")' "$T/m-vm1.json" "$T/removed.json" 2>/dev/null || echo "no file")
if [ "$rc" = 1 ] && has "$T/vm1.out" "missing: 1 key(s), ttl: 0 key(s), listed in " && [ "$same_list" = ok ]; then ok VM1
else bad VM1 "exit $rc; the list $same_list"; fi
base; rc=$(vr "$T/vmc.out" --env staging --file "$F/new.tar.gz" --out-missing "$T/m-vmc.json")
if [ "$rc" = 0 ] && has "$T/vmc.out" "missing: 0 key(s), ttl: 0 key(s), listed in " && [ "$(listed "$T/m-vmc.json" 2>/dev/null)" = "0 0" ]; then ok VM-ctl
else bad VM-ctl "exit $rc"; fi

# ---- RM9 (the happy path) and RM-u (its undo) ------------------------------------------------------------------------
# S-RM (Amendment 3, (a)): the sabotage is a removed KEY, so its applied-proof comes FIRST -- the key is absent and the
# store file shrank -- before any verify or repair. A removal that did not apply reads red, never green.
base; b0=$(wc -c < "$T/s.json"); rmkeys 1; b1=$(wc -c < "$T/s.json"); cp "$T/s.json" "$T/after-removal.json"
gone=$(js 'const fs=require("fs"); const s=JSON.parse(fs.readFileSync(process.argv[1],"utf8")), r=JSON.parse(fs.readFileSync(process.argv[2],"utf8"));
process.stdout.write(r.length===1 && !(r[0] in s.staging) ? "absent" : "present")' "$T/s.json" "$T/removed.json")
if [ "$gone" != absent ] || [ "$b1" -ge "$b0" ]; then bad RM9 "removal not applied (key $gone; store $b0 -> $b1 bytes)"
else
  vr "$T/rm9v.out" --env staging --file "$F/new.tar.gz" --out-missing "$T/m-rm9.json" > /dev/null
  rc=$(wr "$T/rm9.out" "${RM[@]}" --repair-missing "$T/m-rm9.json" --backup "$(nobk rm9)")
  rv=$(vr "$T/rm9p.out" --env staging --file "$F/new.tar.gz")
  if [ "$rc" = 0 ] && line_is "$T/rm9.out" "repair-missing: re-put 1 key(s) (missing 1, ttl 0) from the sealed snapshot $NEW12; read back 1/1 byte-identical" \
    && [ "$(same_routes)" = equal ] && [ "$rv" = 0 ]; then ok RM9
  else bad RM9 "exit $rc; the store $(same_routes); verify after $rv"; fi
fi
rc=$(wr "$T/rmu.out" --key-level --env staging --restore "$(nobk rm9)")
back=$(js 'const fs=require("fs"); const s=JSON.parse(fs.readFileSync(process.argv[1],"utf8")).staging, a=JSON.parse(fs.readFileSync(process.argv[2],"utf8")).staging;
const rt=(o)=>Object.keys(o).filter((k)=>k.startsWith("rt:")).sort(); const x=rt(s), y=rt(a);
process.stdout.write(x.length===y.length && x.every((k,i)=>k===y[i] && s[k]===a[k]) ? "as before the repair" : "differs")' "$T/s.json" "$T/after-removal.json")
if [ "$rc" = 0 ] && [ "$back" = "as before the repair" ]; then ok RM-u; else bad RM-u "restore exit $rc; the store $back"; fi

# ---- SAW7 (read-after-write; _handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md section 5): the one
# repaired key reads not-found twice after its put. The mark arms on the put, so RM2's read before it answers truly.
# Today: `REFUSING (RM9): 1 repaired key(s) did not read back byte-identical. ...` (RED: the row asserts the repair).
base; rmkeys 1
vr "$T/saw7v.out" --env staging --file "$F/new.tar.gz" --out-missing "$T/m-saw7.json" > /dev/null
q=$(SM_KEY="$(node -e 'process.stdout.write(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8"))[0]??"")' "$T/removed.json")" \
  node scripts/routes-stalemark.mjs mark "$T/s.json" staging null 2 write "$F/expect.json")
if [ "$q" != planted ]; then bad SAW7 "VOID: the plant did not take ($q)"
else
  rc=$(wr "$T/saw7.out" "${RM[@]}" --repair-missing "$T/m-saw7.json" --backup "$(nobk saw7)")
  if [ "$rc" = 0 ] && line_is "$T/saw7.out" "repair-missing: re-put 1 key(s) (missing 1, ttl 0) from the sealed snapshot $NEW12; read back 1/1 byte-identical"; then ok SAW7
  else bad SAW7 "exit $rc; RM9's refusal printed: $(line_is "$T/saw7.out" "REFUSING (RM9): 1 repaired key(s) did not read back byte-identical. Verify, and do not repair again without a ruling." && echo yes || echo no)"; fi
fi

# ---- the refusals: each exit 2, its own tag, and the store byte-identical -------------------------------------------
refused() { # refused <row> <tag> <outfile> <rc> <h0>
  if [ "$4" = 2 ] && has "$3" "($2)" && [ "$(sha "$T/s.json")" = "$5" ]; then ok "$1"
  else bad "$1" "exit $4, tag ($2) $(has "$3" "($2)" && echo named || echo absent), store changed: $([ "$(sha "$T/s.json")" = "$5" ] && echo no || echo yes)"; fi
}
prep() { base; rmkeys 1; vr "$T/prep.out" --env staging --file "$F/new.tar.gz" --out-missing "$T/m.json" > /dev/null; h0=$(sha "$T/s.json"); }

prep; rc=$(wr "$T/rm0.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm0)" --max-deletes 1000); refused RM0 RM0 "$T/rm0.out" "$rc" "$h0"
# RM0b (Amendment 2): --max-repairs anywhere but --repair-missing is refused, never parsed and then ignored
prep; rc=$(wr "$T/rm0b.out" --key-level --env staging --prev "$F/prev.tar.gz" --file "$F/new.tar.gz" --dry-run --max-repairs 5); refused RM0b RM0 "$T/rm0b.out" "$rc" "$h0"
prep; edit_list "$T/m.json" env '"production"'; rc=$(wr "$T/rm1e.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm1e)"); refused RM1-env RM1 "$T/rm1e.out" "$rc" "$h0"
prep; edit_list "$T/m.json" metaSha256 "\"$(printf '0%.0s' $(seq 64))\""; rc=$(wr "$T/rm1m.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm1m)"); refused RM1-meta RM1 "$T/rm1m.out" "$rc" "$h0"
prep; printf 'not json' > "$T/m.json"; rc=$(wr "$T/rm1x.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm1x)"); refused RM1-shape RM1 "$T/rm1x.out" "$rc" "$h0"
ago() { node -e 'process.stdout.write(JSON.stringify(new Date(Date.now()-Number(process.argv[1])*60000).toISOString()))' "$1"; }
prep; edit_list "$T/m.json" checkedAt "$(ago 61)"; rc=$(wr "$T/rm1a.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm1a)")
if has "$T/rm1a.out" "is 61 minute(s) old"; then refused RM1a RM1 "$T/rm1a.out" "$rc" "$h0"; else bad RM1a "exit $rc; the refusal does not name the age"; fi
prep; edit_list "$T/m.json" checkedAt "$(ago 59)"; rc=$(wr "$T/rm1ac.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm1ac)")
if [ "$rc" = 0 ] && [ "$(same_routes)" = equal ]; then ok RM1a-ctl; else bad RM1a-ctl "exit $rc; the store $(same_routes)"; fi
prep; js 'const fs=require("fs"),[P,S]=process.argv.slice(1); const j=JSON.parse(fs.readFileSync(P,"utf8")), s=JSON.parse(fs.readFileSync(S,"utf8"));
j.missing.push(Object.keys(s.staging).filter((k)=>/^rt:[A-Z0-9]{2,8}$/.test(k)).sort()[0]); fs.writeFileSync(P, JSON.stringify(j));' "$T/m.json" "$T/s.json"
rc=$(wr "$T/rm2.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm2)"); refused RM2 RM2 "$T/rm2.out" "$rc" "$h0"
for pair in "RM3-bucketed:rt:AAL1:2" "RM3-sentinel:rt:ZZ1234AS" "RM3-meta:meta:routes"; do
  row="${pair%%:*}"; key="${pair#*:}"
  prep; edit_list "$T/m.json" missing "[\"$key\"]"; rc=$(wr "$T/$row.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk "$row")"); refused "$row" RM3 "$T/$row.out" "$rc" "$h0"
done
prep; edit_list "$T/m.json" missing '["rt:QZ00002"]'; rc=$(wr "$T/rm4.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm4)"); refused RM4 RM4 "$T/rm4.out" "$rc" "$h0"
prep; rc=$(wr "$T/rm5.out" --key-level --env staging --file "$F/prev.tar.gz" --repair-missing "$T/m.json" --backup "$(nobk rm5)"); refused RM5 RM5 "$T/rm5.out" "$rc" "$h0"
prep; rc=$(wr "$T/rm6.out" "${RM[@]}" --repair-missing "$T/m.json"); refused RM6 RM6 "$T/rm6.out" "$rc" "$h0"
prep; rc=$(wr_gh "$T/rm7a.out" GITHUB_ACTIONS=true "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm7a)"); refused RM7-actions RM7 "$T/rm7a.out" "$rc" "$h0"
prep; rc=$(wr_gh "$T/rm7e.out" GITHUB_EVENT_NAME=workflow_dispatch "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm7e)"); refused RM7-event RM7 "$T/rm7e.out" "$rc" "$h0"
# RM11 (Amendment 1): a CURRENT journal (an unsealed run's writes since the seal) refuses any repair
prep; js 'const fs=require("fs"),c=require("crypto"),S=process.argv[1]; const s=JSON.parse(fs.readFileSync(S,"utf8"));
s.staging["meta:routes-pending"]=JSON.stringify({v:1, since:c.createHash("sha256").update(s.staging["meta:routes"]).digest("hex"), keys:["rt:QZ00003"]});
fs.writeFileSync(S, JSON.stringify(s));' "$T/s.json"; h0=$(sha "$T/s.json")
rc=$(wr "$T/rm11.out" "${RM[@]}" --repair-missing "$T/m.json" --backup "$(nobk rm11)"); refused RM11 RM11 "$T/rm11.out" "$rc" "$h0"

# ---- RM8: the cap of 1,000, and an override that must EQUAL the listed count ----------------------------------------
prep8() { base; rmkeys 1001; vr "$T/prep8.out" --env staging --file "$F/new.tar.gz" --out-missing "$T/m8.json" > /dev/null; h0=$(sha "$T/s.json"); }
prep8; rc=$(wr "$T/rm8.out" "${RM[@]}" --repair-missing "$T/m8.json" --backup "$(nobk rm8)"); refused RM8 RM8 "$T/rm8.out" "$rc" "$h0"
prep8; rc=$(wr "$T/rm8b.out" "${RM[@]}" --repair-missing "$T/m8.json" --backup "$(nobk rm8b)" --max-repairs 1000); refused RM8b RM8 "$T/rm8b.out" "$rc" "$h0"
prep8; rc=$(wr "$T/rm8c.out" "${RM[@]}" --repair-missing "$T/m8.json" --backup "$(nobk rm8c)" --max-repairs 2000); refused RM8c RM8 "$T/rm8c.out" "$rc" "$h0"
prep8; rc=$(wr "$T/rm8k.out" "${RM[@]}" --repair-missing "$T/m8.json" --backup "$(nobk rm8k)" --max-repairs 1001)
if [ "$rc" = 0 ] && has "$T/rm8k.out" "max-repairs: 1001 (override, = listed)" \
  && line_is "$T/rm8k.out" "repair-missing: re-put 1001 key(s) (missing 1001, ttl 0) from the sealed snapshot $NEW12; read back 1001/1001 byte-identical" \
  && [ "$(same_routes)" = equal ]; then ok RM8-ctl
else bad RM8-ctl "exit $rc; the store $(same_routes)"; fi

# ---- RM10 (Q1): a TTL'd corpus key is listed under ttl and re-put with no mark --------------------------------------
base; ttlmark_first; rc0=$(vr "$T/rm10v.out" --env staging --file "$F/new.tar.gz" --out-missing "$T/m10.json")
rc=$(wr "$T/rm10.out" "${RM[@]}" --repair-missing "$T/m10.json" --backup "$(nobk rm10)")
if [ "$rc0" = 1 ] && [ "$(listed "$T/m10.json" 2>/dev/null)" = "0 1" ] && [ "$rc" = 0 ] \
  && line_is "$T/rm10.out" "repair-missing: re-put 1 key(s) (missing 0, ttl 1) from the sealed snapshot $NEW12; read back 1/1 byte-identical" \
  && [ "$(same_routes)" = equal ]; then ok RM10
else bad RM10 "verify $rc0 (listed $(listed "$T/m10.json" 2>/dev/null || echo none)); repair $rc; the store $(same_routes)"; fi

echo "rows: $pass passed, $fail failed"
if [ "$fail" -gt 0 ]; then echo "SELFTEST FAILED:$failed"; exit 1; fi
echo "SELFTEST PASSED ($pass rows)"

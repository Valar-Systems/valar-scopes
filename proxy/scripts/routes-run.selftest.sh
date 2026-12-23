#!/usr/bin/env bash
# routes-run.selftest.sh -- the run script, end to end, through the fake KV only (docs/route-weekly-code.md, section 2f,
# RR1-RR5). The same synthetic fixture as routes-writer.selftest.sh. No network: the source comes from ROUTES_SOURCE_DIR
# and main's sha from ROUTES_RUN_GH, and FK1 refuses both hooks wherever a real credential is in reach.
set -u
cd "$(dirname "${BASH_SOURCE[0]}")/.."
# BL2 (section 2i; the reviewer, 2026-11-14 07:28Z, after W8's instrument failure #3): where FK1 refuses the fake KV, no
# row can be graded, so refuse to START -- exit 2, FK1's condition named (never a value), before any temp dir or row.
# FK1's own check, so the rule keeps one home. Run with env -u BLIPSCOPE_TOKEN_FILE and no token variable set.
if ! fk1=$(npx --no-install tsx scripts/routes-fk1.ts --check staging 2>&1); then
  echo "SELFTEST BLIND (exit 2): FK1 refuses the fake KV in this environment, so no row can be graded. $fk1"; exit 2
fi
T="$(mktemp -d)"; F="$T/fx"; trap 'rm -rf "$T"' EXIT
# TMP1: every child's temp dirs go to a private dir, so what a run LEAVES can be counted exactly (see the writer's).
mkdir -p "$T/tmp"; PT="$(cygpath -w "$T/tmp" 2>/dev/null || echo "$T/tmp")"; export TMPDIR="$T/tmp" TEMP="$PT" TMP="$PT"
# POLL3 (_handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md): every read-after-write poll this file reaches
# waits 1 ms between reads instead of 15 s. Read only with the fake KV (ROUTES_KV_CLI); it never changes the number of reads.
export ROUTES_POLL_INTERVAL_MS=1
npx tsx scripts/routes-fixture.mts "$F" > "$T/fixture.out" 2>&1 || { cat "$T/fixture.out"; echo "SELFTEST FAILED: the fixture did not build"; exit 1; }
P1=$(printf '1%.0s' $(seq 40)); P2=$(printf '2%.0s' $(seq 40))
mkdir -p "$T/src"; cp "$F/prev.tar.gz" "$T/src/$P1.tar.gz"; cp "$F/new.tar.gz" "$T/src/$P2.tar.gz"
printf '{"sha":"%s","date":"2026-11-12T10:00:00Z"}' "$P2" > "$T/gh.json"
# A store whose meta is a key-level seal of prev (sourceCommit = prev), as the attended first run would leave it.
node -e '
const fs=require("fs"), [F,out,p1]=process.argv.slice(1);
const s=JSON.parse(fs.readFileSync(F+"/store-prev.json","utf8")), m=JSON.parse(s.staging["meta:routes"]);
m.sourceCommit=p1; m.mode="key-level"; s.staging["meta:routes"]=JSON.stringify(m); fs.writeFileSync(out, JSON.stringify(s));
' "$F" "$T/store-kl.json" "$P1"

pass=0; fail=0; failed=""
ok()  { echo "PASS $1"; pass=$((pass+1)); }
bad() { echo "FAIL $1: $2"; fail=$((fail+1)); failed="$failed $1"; }
sha() { node -e 'process.stdout.write(require("crypto").createHash("sha256").update(require("fs").readFileSync(process.argv[1])).digest("hex"))' "$1"; }
meta() { node -e 'const m=JSON.parse(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]); process.stdout.write(String(m[process.argv[2]]??"-"))' "$T/s.json" "$1"; }
run() { # run <outfile> [VAR=value ...]: the run script on staging through the fake; echoes the exit status
  local o="$1"; shift
  env -u ROUTES_FREEZE_UNTIL ROUTES_KV_CLI=scripts/routes-fakekv.mjs ROUTES_FAKEKV_STORE="$T/s.json" ROUTES_SOURCE_DIR="$T/src" \
    ROUTES_RUN_GH="$T/gh.json" "$@" bash scripts/routes-refresh-run.sh staging > "$o" 2>&1
  echo $?
}
has() { grep -qF -- "$2" "$1"; }

# ---- RR1: a changed source is written, verified and sealed -----------------------------------------------------------
cp "$T/store-kl.json" "$T/s.json"
rc=$(run "$T/rr1.out")
if [ "$rc" = 0 ] && has "$T/rr1.out" "routes-refresh: sealed staging at source 222222222222" && [ "$(meta sourceCommit)" = "$P2" ] \
  && [ "$(meta prevSourceCommit)" = "$P1" ] && [ "$(meta sourceCommittedAt)" = "2026-11-12T10:00:00Z" ]; then ok RR1; cp "$T/s.json" "$T/sealed.json"
else bad RR1 "exit $rc; sourceCommit $(meta sourceCommit | cut -c1-12)"; fi

# ---- RR2: the same source again replays, verifies and re-seals (builtAt moves) --------------------------------------
if [ -f "$T/sealed.json" ]; then
  cp "$T/sealed.json" "$T/s.json"; b0=$(meta builtAt)
  rc=$(run "$T/rr2.out")
  if [ "$rc" = 0 ] && has "$T/rr2.out" "replaying the last change" && [ "$(meta builtAt)" != "$b0" ] && [ "$(meta sourceCommit)" = "$P2" ]; then ok RR2
  else bad RR2 "exit $rc"; fi
else bad RR2 "no sealed store (RR1 failed)"; fi

# ---- RR3: a value that stays wrong through the one repair is verify-fail, with meta untouched -----------------------
cp "$T/store-kl.json" "$T/s.json"; m0=$(node -e 'process.stdout.write(require("crypto").createHash("sha256").update(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]).digest("hex"))' "$T/s.json")
PLANT="node -e 'const fs=require(\"fs\"),S=process.argv[1],E=process.argv[2];const s=JSON.parse(fs.readFileSync(S,\"utf8\")),e=JSON.parse(fs.readFileSync(E,\"utf8\"));s.staging[e.changedKeys[0]]=JSON.stringify({o:\"XXX\",d:\"YYY\"});fs.writeFileSync(S,JSON.stringify(s));' '$T/s.json' '$F/expect.json'"
rc=$(run "$T/rr3.out" ROUTES_RUN_PLANT="$PLANT")
m1=$(node -e 'process.stdout.write(require("crypto").createHash("sha256").update(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]).digest("hex"))' "$T/s.json")
if [ "$rc" = 1 ] && has "$T/rr3.out" "one repair" && has "$T/rr3.out" "routes-refresh: FAILED, class verify-fail" \
  && has "$T/rr3.out" "Route refresh, staging: verify-fail" && [ "$m1" = "$m0" ]; then ok RR3
else bad RR3 "exit $rc, meta unchanged: $([ "$m1" = "$m0" ] && echo yes || echo no)"; fi

# ---- RR4: a meta with no sourceCommit is a first run, refused before any write ---------------------------------------
cp "$F/store-prev.json" "$T/s.json"; h0=$(sha "$T/s.json")
rc=$(run "$T/rr4.out")
if [ "$rc" = 1 ] && has "$T/rr4.out" "class meta-not-key-level" && [ "$(sha "$T/s.json")" = "$h0" ]; then ok RR4; else bad RR4 "exit $rc"; fi

# ---- RR6 (D1, section 2n): an unchanged source with a CURRENT journal does not replay -------------------------------
# The journal names an orphan an unsealed run left behind: rt:QZ00001, in neither source, so the last change's verify
# cannot see it. Today the script replays, the verify passes, and the orphan survives the re-seal. With the journal, the
# script runs the key-level write for the same source, which deletes the orphan, then verifies and seals.
if [ -f "$T/sealed.json" ]; then
  cp "$T/sealed.json" "$T/s.json"
  node -e 'const fs=require("fs"),c=require("crypto"),S=process.argv[1]; const s=JSON.parse(fs.readFileSync(S,"utf8"));
s.staging["rt:QZ00001"]=JSON.stringify({o:"QQQ",d:"ZZZ"});
s.staging["meta:routes-pending"]=JSON.stringify({v:1, since:c.createHash("sha256").update(s.staging["meta:routes"]).digest("hex"), keys:["rt:QZ00001"]});
fs.writeFileSync(S, JSON.stringify(s));' "$T/s.json"
  rc=$(run "$T/rr6.out")
  left=$(node -e 'const s=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging; process.stdout.write(`${"rt:QZ00001" in s ? "orphan" : "gone"} ${"meta:routes-pending" in s ? "journal" : "no-journal"}`)' "$T/s.json")
  if [ "$rc" = 0 ] && ! has "$T/rr6.out" "replaying the last change" && [ "$left" = "gone no-journal" ] && [ "$(meta sourceCommit)" = "$P2" ]; then ok RR6
  else bad RR6 "exit $rc; replayed: $(has "$T/rr6.out" "replaying the last change" && echo yes || echo no); after: $left"; fi
else bad RR6 "no sealed store (RR1 failed)"; fi

# ---- TT-run (O3(a); _handoffs/uk-data/o3a-verify-ttl-registration-20261201.md, Amendment 1) ---------------------------
# K2 of the TTL'd rt: puts decision: the Worker's runtime cache puts a TTL'd value over a key this run just wrote. A
# ONE-SHOT plant (a flag file) marks changedKeys[0] with a TTL after the FIRST write only. The first verify must FAIL
# on it, the one repair re-puts the key (a put clears the mark, as in real KV), and the second verify passes and seals.
cp "$T/store-kl.json" "$T/s.json"; rm -f "$T/tt-once"
PLANT1="node -e 'const fs=require(\"fs\"),S=process.argv[1],E=process.argv[2],O=process.argv[3];if(fs.existsSync(O))process.exit(0);const s=JSON.parse(fs.readFileSync(S,\"utf8\")),e=JSON.parse(fs.readFileSync(E,\"utf8\"));s.__ttl??={};s.__ttl.staging??={};s.__ttl.staging[e.changedKeys[0]]=4102444800;fs.writeFileSync(S,JSON.stringify(s));fs.writeFileSync(O,\"1\");' '$T/s.json' '$F/expect.json' '$T/tt-once'"
rc=$(run "$T/ttrun.out" ROUTES_RUN_PLANT="$PLANT1")
mark=$(node -e 'const fs=require("fs"); const s=JSON.parse(fs.readFileSync(process.argv[1],"utf8")), e=JSON.parse(fs.readFileSync(process.argv[2],"utf8"));
process.stdout.write(typeof s.__ttl?.staging?.[e.changedKeys[0]] === "number" ? "marked" : "clear")' "$T/s.json" "$F/expect.json")
reps=$(grep -c "verify FAILED: one repair" "$T/ttrun.out")
if [ "$rc" = 0 ] && [ "$reps" = 1 ] && has "$T/ttrun.out" "routes-refresh: sealed staging at source 222222222222" && [ "$mark" = clear ] \
  && [ -f "$T/tt-once" ]; then ok TT-run
else bad TT-run "exit $rc; repairs $reps; the mark $mark; the plant ran: $([ -f "$T/tt-once" ] && echo yes || echo no)"; fi

# ---- N5a (N5; _handoffs/uk-data/n5-n6-registrations-20261201.md): after a conversion, prevSourceCommit stays the last
# REAL change's, so the next unchanged-source run replays that change and its verify checks something (GR10m runs) -----
if [ -f "$T/sealed.json" ]; then
  cp "$T/sealed.json" "$T/s.json"
  node -e 'const fs=require("fs"),c=require("crypto"),S=process.argv[1]; const s=JSON.parse(fs.readFileSync(S,"utf8"));
s.staging["rt:QZ00001"]=JSON.stringify({o:"QQQ",d:"ZZZ"});
s.staging["meta:routes-pending"]=JSON.stringify({v:1, since:c.createHash("sha256").update(s.staging["meta:routes"]).digest("hex"), keys:["rt:QZ00001"]});
fs.writeFileSync(S, JSON.stringify(s));' "$T/s.json"
  rc1=$(run "$T/n5a1.out"); p=$(meta prevSourceCommit)
  rc2=$(run "$T/n5a2.out")
  if [ "$rc1" = 0 ] && [ "$p" = "$P1" ] && [ "$rc2" = 0 ] \
    && has "$T/n5a2.out" "replay: the last change re-emitted for the verify -- written 70, deleted 25; nothing written or deleted now" \
    && has "$T/n5a2.out" "CONTROL (GR10m): a known-correct key against a deliberately wrong value: 1 mismatch (must be exactly 1)"; then ok N5a
  else bad N5a "conversion $rc1, prevSourceCommit $([ "$p" = "$P1" ] && echo P1 || echo "${p:0:12}"), replay $rc2"; fi
else bad N5a "no sealed store (RR1 failed)"; fi

# ---- RR5: a future freeze ends green with the stated line, and reads no KV at all -----------------------------------
cp "$T/store-kl.json" "$T/s.json"
rc=$(run "$T/rr5.out" ROUTES_FREEZE_UNTIL=2099-01-01T00:00:00Z ROUTES_KV_CLI=scripts/no-such-kv-cli.mjs)
if [ "$rc" = 0 ] && has "$T/rr5.out" "freeze: SKIP -- frozen until 2099-01-01T00:00:00Z" && has "$T/rr5.out" "routes-refresh: frozen, nothing done"; then ok RR5
else bad RR5 "exit $rc"; fi

# =================================== SAW: read-after-write and the report (the fix of 2026-12-08) =====================
# _handoffs/uk-data/routes-raw-fix-registration-20261208.frozen.md, section 5: SAW1d and the reporter rows SAW8-SAW8c.
# Each plant is proved before it is graded (SAW-C2; routes-stalemark.mjs, or the row's own proof); a VOID row is never
# a PASS. Lines are compared WHOLE (SAW-C3). A FAIL prints what the registration's "today" column predicts.
SM() { node scripts/routes-stalemark.mjs "$@"; }
line_is() { grep -qxF -- "$2" "$1"; }
yn() { "$@" && echo yes || echo no; }
JN2T="REFUSING (JN2): the journal just put did not read back as written within 300 s (21 reads). The route keys are untouched; nothing else written."
metash() { node -e 'process.stdout.write(require("crypto").createHash("sha256").update(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging["meta:routes"]).digest("hex"))' "$T/s.json"; }
rtsha() { # rtsha: one sha256 over every rt: key of $T/s.json and its value, sorted
  node -e 'const s=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).staging; const h=require("crypto").createHash("sha256");
for (const k of Object.keys(s).filter((x)=>x.startsWith("rt:")).sort()) h.update(k+"\0"+s[k]+"\0"); process.stdout.write(h.digest("hex"))' "$T/s.json"
}
counts() { local c; c=$(grep -E '^Counts: ' "$1" | tr '\n' '|'); echo "${c:-none}"; }   # every Counts line of the notice
onecount() { [ "$(grep -cE '^Counts: ' "$1")" = 1 ] && line_is "$1" "$2"; }       # exactly one, and it is this line
cls() { grep -oE '^routes-refresh: FAILED, class [a-z0-9-]+$' "$1" | head -1 | sed 's/.* class //'; }

# ---- SAW1d: the journal's put is silently DROPPED over a stored OLDER current journal, through the run script -------
# Today: the run SEALS (exit 0, `routes-refresh: sealed staging ...`) with a journal that never held its keys (RED).
cp "$T/store-kl.json" "$T/s.json"
p=$(SM old-journal "$T/s.json" staging "$F/expect.json")
# The hook's own proof (SAW-C2), on a scratch copy: a bulk put under ROUTES_FAKEKV_DROP_KEY drops that key and only it.
cp "$T/s.json" "$T/dk.json"; printf '[{"key":"meta:routes-pending","value":"x"},{"key":"rt:QZ00002","value":"y"}]' > "$T/dk-put.json"
ROUTES_FAKEKV_STORE="$T/dk.json" ROUTES_FAKEKV_DROP_KEY=meta:routes-pending node scripts/routes-fakekv.mjs kv bulk put "$T/dk-put.json" \
  --binding=ENRICH_KV --env=staging --remote > /dev/null 2>&1
dk=$(node -e 'const fs=require("fs"); const a=JSON.parse(fs.readFileSync(process.argv[1],"utf8")).staging, b=JSON.parse(fs.readFileSync(process.argv[2],"utf8")).staging;
process.stdout.write(a["meta:routes-pending"]===b["meta:routes-pending"] && a["rt:QZ00002"]==="y" ? "drops it" : "does not")' "$T/dk.json" "$T/s.json")
if [ "$p" != planted ] || [ "$dk" != "drops it" ]; then bad SAW1d "VOID: the plant did not take ($p; the hook $dk)"
else
  r0=$(rtsha); m0=$(metash); rc=$(run "$T/saw1d.out" ROUTES_FAKEKV_DROP_KEY=meta:routes-pending)
  if [ "$rc" = 1 ] && [ "$(cls "$T/saw1d.out")" = run-failed ] && line_is "$T/saw1d.out" "$JN2T" && [ "$(rtsha)" = "$r0" ] \
    && [ "$(metash)" = "$m0" ] && onecount "$T/saw1d.out" "Counts: held 0, gone 0."; then ok SAW1d
  else bad SAW1d "exit $rc; sealed $(yn has "$T/saw1d.out" "routes-refresh: sealed staging at source 222222222222"); route keys $([ "$(rtsha)" = "$r0" ] && echo untouched || echo written); meta $([ "$(metash)" = "$m0" ] && echo unchanged || echo changed); Counts: $(counts "$T/saw1d.out")"; fi
fi

# ---- SAW8: today's incident made permanent: the journal never reads back (the owner's sabotage 3) ------------------
# Today: run-failed, and the notice says `Counts: written 70.` -- a plan count, read back from nothing (RED).
cp "$T/store-kl.json" "$T/s.json"
q=$(SM_KEY=meta:routes-pending SM mark "$T/s.json" staging null -1 write "$F/expect.json")
if [ "$q" != planted ]; then bad SAW8 "VOID: the plant did not take ($q)"
else
  rc=$(run "$T/saw8.out")
  if [ "$rc" = 1 ] && [ "$(cls "$T/saw8.out")" = run-failed ] && line_is "$T/saw8.out" "$JN2T" && onecount "$T/saw8.out" "Counts: held 0, gone 0."; then ok SAW8
  else bad SAW8 "exit $rc; class $(cls "$T/saw8.out"); Counts: $(counts "$T/saw8.out")"; fi
fi

# ---- SAW8b: route puts that drop keys (every 7th; the 1-item journal put survives), so the sample fails --------------
# Today: `Counts: written 70.` (RED). Fixed: held and gone are what THIS TEST counts in the store file itself.
cp "$T/store-kl.json" "$T/s.json"; rc=$(run "$T/saw8b.out" ROUTES_FAKEKV_DROP=7)
read -r h g < <(node -e 'const fs=require("fs"); const s=JSON.parse(fs.readFileSync(process.argv[1],"utf8")).staging, e=JSON.parse(fs.readFileSync(process.argv[2],"utf8"));
const c=JSON.stringify({o:"BBB",d:"CCC"}), a=JSON.stringify({o:"CCC",d:"AAA"});
console.log(e.changedKeys.filter((k)=>s[k]===c).length + e.addedKeys.filter((k)=>s[k]===a).length, e.deletedKeys.filter((k)=>!(k in s)).length)' "$T/s.json" "$F/expect.json")
if [ "${h:-0}" -le 0 ] || [ "$h" -ge 70 ]; then bad SAW8b "VOID: the drop did not take as planted (the store holds $h of 70 writes)"
elif [ "$rc" = 1 ] && [ "$(cls "$T/saw8b.out")" = run-failed ] && onecount "$T/saw8b.out" "Counts: held $h, gone $g."; then ok SAW8b
else bad SAW8b "exit $rc; class $(cls "$T/saw8b.out"); the store holds $h of 70 writes, $g of 25 deletes gone; Counts: $(counts "$T/saw8b.out")"; fi

# ---- SAW8c: a G1 refusal (the plan line is printed BEFORE G1), so nothing was written and there is no plan file -----
# Today: refused-g1 with `Counts: written <plan>.` (RED). The G1 source: new.tar.gz without its C shards (260,000 rows).
P4=$(printf '4%.0s' $(seq 40)); rm -rf "$T/g1"; mkdir -p "$T/g1"
tar xzf "$F/new.tar.gz" -C "$T/g1" && mv "$T/g1/standing-data-$P2" "$T/g1/standing-data-$P4" && rm -rf "$T/g1/standing-data-$P4/routes/schema-01/C" \
  && tar czf "$T/src/$P4.tar.gz" -C "$T/g1" "standing-data-$P4"
gc=$(tar tzf "$T/src/$P4.tar.gz" 2>/dev/null | grep -c "^standing-data-$P4/routes/schema-01/C/"); gb=$(tar tzf "$T/src/$P4.tar.gz" 2>/dev/null | grep -c "^standing-data-$P4/routes/schema-01/B/.*-all.csv$")
printf '{"sha":"%s","date":"2026-11-12T10:00:00Z"}' "$P4" > "$T/gh-g1.json"
cp "$T/store-kl.json" "$T/s.json"; h0=$(sha "$T/s.json")
if [ "$gc" != 0 ] || [ "${gb:-0}" = 0 ]; then bad SAW8c "VOID: the G1 source is not as planted (C entries $gc, B shards $gb)"
else
  rc=$(run "$T/saw8c.out" ROUTES_RUN_GH="$T/gh-g1.json")
  if [ "$rc" = 1 ] && [ "$(cls "$T/saw8c.out")" = refused-g1 ] && [ "$(grep -cE '^Counts: ' "$T/saw8c.out")" = 0 ]; then ok SAW8c
  else bad SAW8c "exit $rc; class $(cls "$T/saw8c.out"); Counts: $(counts "$T/saw8c.out"); store $([ "$(sha "$T/s.json")" = "$h0" ] && echo unchanged || echo changed)"; fi
fi

# ---- TMP1: the run leaves no temp dir behind (its own mktemp is trapped; the tools' are removed on exit) -------------
seen=$(node -e 'process.stdout.write(require("os").tmpdir())')
case "$(echo "$seen" | tr '\\' '/' | tr 'A-Z' 'a-z')" in *"$(basename "$T" | tr 'A-Z' 'a-z')/tmp"*) ok TMP1-ctl ;; *) bad TMP1-ctl "a child's temp is not the private one" ;; esac
left=$(ls -1 "$T/tmp" 2>/dev/null | grep -cE '^(routes|verify)-|^tmp\.')
if [ "$left" = 0 ]; then ok TMP1; else bad TMP1 "$left temp dir(s) left behind"; fi

echo "rows: $pass passed, $fail failed"
if [ "$fail" -gt 0 ]; then echo "SELFTEST FAILED:$failed"; exit 1; fi
echo "SELFTEST PASSED ($pass rows)"

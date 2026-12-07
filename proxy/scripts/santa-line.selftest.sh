#!/usr/bin/env bash
# santa-line.selftest.sh -- grades santa_line (santa-line.sh) on every case it must tell apart, comparing each WHOLE
# output line and the return code. CONTROL first: a correct production body passes.
set -u
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/santa-line.sh"
pass=0; fail=0
check() { # name, body, expected line, expected rc
  local got rc
  got="$(santa_line "$2")"; rc=$?
  if [ "$got" = "$3" ] && [ "$rc" = "$4" ]; then pass=$((pass+1)); printf 'PASS %s\n' "$1"
  else fail=$((fail+1)); printf 'FAIL %s: got [%s] rc=%s, want [%s] rc=%s\n' "$1" "$got" "$rc" "$3" "$4"; fi
}
check "CONTROL production before" '{"ok":true,"santa":{"state":"before","kill":"unread","offsetS":0},"x":1}' \
  '     santa state=before kill=unread offsetS=0' 0
check "open and running" '{"santa":{"state":"open","kill":"run","offsetS":0}}' '     santa state=open kill=run offsetS=0' 0
check "killed" '{"santa":{"state":"open","kill":"killed","offsetS":0}}' '     santa state=open kill=killed offsetS=0' 0
check "an offset in production" '{"santa":{"state":"open","kill":"run","offsetS":1530000}}' \
  'FAIL santa state=open kill=run offsetS=1530000' 1
check "a negative offset" '{"santa":{"state":"before","kill":"unread","offsetS":-60}}' \
  'FAIL santa state=before kill=unread offsetS=-60' 1
check "an unknown state" '{"santa":{"state":"maybe","kill":"run","offsetS":0}}' 'FAIL santa: unreadable santa field' 1
check "no offset" '{"santa":{"state":"open","kill":"run"}}' 'FAIL santa: unreadable santa field' 1
check "no field" '{"ok":true,"commit":"abc"}' 'WARN santa: /healthz has no santa field' 0
check "empty body" '' 'WARN santa: /healthz has no santa field' 0

# Smoke sources the line once and calls it once, on a line that COUNTS a FAIL (unlike the information-only lines): a
# production offset must turn the smoke red, not only print.
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SMOKE="$HERE/smoke-prod.sh"
structure() { # name, observed count, wanted count
  if [ "$2" = "$3" ]; then pass=$((pass+1)); printf 'PASS %s\n' "$1"
  else fail=$((fail+1)); printf 'FAIL %s: %s, want %s\n' "$1" "$2" "$3"; fi
}
structure "smoke sources santa-line.sh once" "$(grep -c 'santa-line.sh' "$SMOKE")" 1
structure "smoke calls santa_line once, counting a FAIL" \
  "$(grep -cxF 'santa_line "$HEALTH_BODY" || fail=$((fail+1))' "$SMOKE")" 1
structure "smoke names santa_line nowhere else" "$(grep -c 'santa_line' "$SMOKE")" 1

# PLANT: the offset FAIL removed must change the production-offset case (proves that case is what catches it).
tmp="$(mktemp)"
sed 's/if \[ "\$off" != "0" \]; then/if [ "$off" = "never" ]; then/' "$HERE/santa-line.sh" > "$tmp"
if cmp -s "$tmp" "$HERE/santa-line.sh"; then
  fail=$((fail+1)); printf 'FAIL plant: the plant did not apply (the file is unchanged)\n'
else
  sab="$( . "$tmp"; santa_line '{"santa":{"state":"open","kill":"run","offsetS":1530000}}' )"; src=$?
  if [ "$sab" = 'FAIL santa state=open kill=run offsetS=1530000' ] && [ "$src" = 1 ]; then
    fail=$((fail+1)); printf 'FAIL plant: the planted copy still FAILs the offset\n'
  else
    pass=$((pass+1)); printf 'PASS plant: offset FAIL removed, the case changed to [%s] rc=%s -- detected\n' "$sab" "$src"
  fi
fi
rm -f "$tmp"
printf '%s passed, %s failed\n' "$pass" "$fail"
[ "$fail" = 0 ] && [ "$pass" -gt 0 ]

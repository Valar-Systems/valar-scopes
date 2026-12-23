#!/usr/bin/env bash
# Selftest for chain-verdict.sh (smoke-prod.sh section 2, the relay row). Canned inputs only: no request is made.
# The WHOLE case list must equal the expected one (no fragment matching). Then one plant, written to a copy and proven
# applied (the copy differs, and both markers were there) before its result is read, must turn exactly its cases:
#   P-CV  the data-mode branch dropped  -> exactly C4, C5 and C6 (data mode graded by the relay rule again)
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
V="$HERE/chain-verdict.sh"
[ -f "$V" ] || { printf 'SELFTEST BLIND: chain-verdict.sh is missing\n'; exit 2; }
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

HZ_DATA='{"ok":true,"commit":"x","upstreams":[{"id":"adsb_fi","enabled":true,"state":"closed","via":"data"},{"id":"adsb_fi_b","enabled":false,"state":"closed"},{"id":"adsb_lol","enabled":true,"state":"closed"}]}'
HZ_RELAY='{"ok":true,"commit":"x","upstreams":[{"id":"adsb_fi","enabled":true,"state":"closed"},{"id":"adsb_fi_b","enabled":true,"state":"closed"}]}'
HZ_NOFI='{"ok":true,"commit":"x","upstreams":[{"id":"adsb_lol","enabled":true,"state":"closed"}]}'

cases() {   # $1: the verdict file to source; one line per case
  ( . "$1"
    v() { local out rc; out="$(chain_verdict "$@")"; rc=$?; printf '%s %s' "$rc" "$(printf '%s\n' "$out" | head -1)"; }
    printf 'C1: %s\n' "$(v relay 0 6 ' adsb_fi adsb_fi_b')"
    printf 'C2: %s\n' "$(v relay 0 6 ' adsb_fi')"
    printf 'C3: %s\n' "$(v relay 1 6 ' adsb_fi adsb_fi_b')"
    printf 'C4: %s\n' "$(v data 0 6 ' adsb_fi')"
    printf 'C5: %s\n' "$(v data 0 6 ' adsb_fi adsb_lol')"
    printf 'C6: %s\n' "$(v data 0 6 ' adsb_fi adsb_fi_b')"
    printf 'C7: %s\n' "$(v unknown 0 6 ' adsb_fi')"
    printf 'C8: %s\n' "$(v data 1 6 ' adsb_fi')"
    printf 'H1: %s\n' "$(chain_mode "$HZ_DATA")"
    printf 'H2: %s\n' "$(chain_mode "$HZ_RELAY")"
    printf 'H3: %s\n' "$(chain_mode 'not json')"
    printf 'H4: %s\n' "$(chain_mode "$HZ_NOFI")"
  )
}

cat > "$T/want" <<'EOF'
C1: 0 RESULT: PASS
C2: 1 RESULT: FAIL -- only one relay answered. Either its partner is down (check the
C3: 1 RESULT: FAIL -- 1 of 6 tiles were stale or errored.
C4: 0 RESULT: PASS (data mode: adsb.fi's Data API answered every tile; one source by design)
C5: 1 RESULT: FAIL -- data mode, but not every tile came from adsb_fi (seen: adsb_fi adsb_lol).
C6: 1 RESULT: FAIL -- data mode, but not every tile came from adsb_fi (seen: adsb_fi adsb_fi_b).
C7: 1 RESULT: FAIL -- only one relay answered. Either its partner is down (check the
C8: 1 RESULT: FAIL -- 1 of 6 tiles were stale or errored.
H1: data
H2: relay
H3: unknown
H4: relay
EOF

differ() {  # the ids of the case lines in $1 that differ from want, space-separated
  paste -d'\n' "$T/want" "$1" | awk 'NR%2==1{w=$0; next} $0!=w{split(w,a,":"); printf "%s ", a[1]}'
}

bad=0
cases "$V" > "$T/got"
if cmp -s "$T/want" "$T/got"; then printf 'PASS  the whole case list (%s lines)\n' "$(wc -l < "$T/want")"
else printf 'FAIL  the case list differs at: %s\n' "$(differ "$T/got")"; diff "$T/want" "$T/got" | sed 's/^/      /'; bad=$((bad+1)); fi

# P-CV: the data-mode branch dropped.
n_mark="$(grep -c -E '^  # (DATA MODE BEGIN|DATA MODE END)$' "$V")"
awk '/^  # DATA MODE BEGIN$/{skip=1; next} /^  # DATA MODE END$/{skip=0; next} !skip' "$V" > "$T/pcv.sh"
if [ "$n_mark" != 2 ] || cmp -s "$V" "$T/pcv.sh"; then
  printf 'FAIL  P-CV did not apply (markers %s, copy differs: %s)\n' "$n_mark" "$(cmp -s "$V" "$T/pcv.sh" && echo no || echo yes)"; bad=$((bad+1))
else
  cases "$T/pcv.sh" > "$T/got-pcv"
  turned="$(differ "$T/got-pcv")"
  if [ "$turned" = "C4 C5 C6 " ]; then printf 'PASS  P-CV turned exactly: %s\n' "$turned"
  else printf 'FAIL  P-CV turned: %s(wanted C4 C5 C6)\n' "${turned:-nothing }"; bad=$((bad+1)); fi
fi

[ "$bad" = 0 ] && { printf 'SELFTEST PASSED\n'; exit 0; }
printf 'SELFTEST FAILED (%s)\n' "$bad"; exit 1

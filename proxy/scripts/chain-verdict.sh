# chain-verdict.sh -- smoke-prod.sh section 2's relay row, as functions a selftest can grade
# (chain-verdict.selftest.sh). Sourced, never run. No request is made here.
#
#   chain_mode "<the /healthz body>"   prints data | relay | unknown
#     data     the adsb_fi row says "via":"data": adsb.fi's paid Data API, one source by design
#     relay    any other readable body: adsb.fi through the two relays (adsb_fi, adsb_fi_b)
#     unknown  not a /healthz body at all (no "upstreams" array); graded by relay mode's rule, and printed
#
#   chain_verdict <mode> <failed tiles> <tiles> "<upstream ids seen, space-separated>"
#     prints the RESULT lines; returns 0 for PASS, 1 for FAIL
chain_mode() {
  local body="$1" row
  case "$body" in *'"upstreams":['*) ;; *) echo unknown; return 0 ;; esac
  row="$(printf '%s' "$body" | grep -oE '\{[^{}]*"id":"adsb_fi"[^{}]*\}' | head -1)"
  case "$row" in *'"via":"data"'*) echo data ;; *) echo relay ;; esac
}

chain_verdict() {
  local mode="$1" bad="$2" n="$3" ups="$4" distinct
  # shellcheck disable=SC2086
  distinct="$(printf '%s\n' $ups | grep -c .)"
  if [ "$bad" -gt 0 ]; then
    printf 'RESULT: FAIL -- %d of %d tiles were stale or errored.\n' "$bad" "$n"
    return 1
  fi
  # DATA MODE BEGIN
  # adsb.fi's paid Data API (adsb_fi.ts, data mode): ONE source by design, so "two relays" cannot be asked of it.
  # What it can be asked: did adsb_fi answer EVERY tile? An adsb_lol tile means the paid route failed that tile
  # (a hold, a refusal); an adsb_fi_b tile means the relay route is on when data mode says it is off.
  if [ "$mode" = data ]; then
    # shellcheck disable=SC2086
    if [ "$(printf '%s\n' $ups | sort -u | tr '\n' ' ')" = "adsb_fi " ]; then
      printf "RESULT: PASS (data mode: adsb.fi's Data API answered every tile; one source by design)\n"
      return 0
    fi
    # shellcheck disable=SC2086
    printf 'RESULT: FAIL -- data mode, but not every tile came from adsb_fi (seen:%s).\n' "$(printf ' %s' $ups)"
    printf '        adsb_lol means the paid route failed a tile; adsb_fi_b means the relay route is on.\n'
    return 1
  fi
  # DATA MODE END
  if [ "${distinct:-0}" -lt 2 ]; then
    printf 'RESULT: FAIL -- only one relay answered. Either its partner is down (check the\n'
    printf '        other relay directly) or partitioning is off (check UPSTREAM_FEED_ORDER).\n'
    printf '        Serving is FINE right now -- this is the failover leg being unproven.\n'
    return 1
  fi
  printf 'RESULT: PASS\n'
  return 0
}

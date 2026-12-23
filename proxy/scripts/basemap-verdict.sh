# basemap_verdict <http status> <body file> <header file>: one line, "PASS -- ..." or "FAIL -- ...", for the smoke's
# /basemap check (docs/basemap-route.md §9, D0 and D3; docs/basemap-deploy.md, Q5 as ruled). Sourced by smoke-prod.sh;
# graded by basemap-verdict.selftest.sh, which CI runs. Needs BASEMAP_PROXY_DIR (the proxy/ checkout, for npx tsx).
#
#   503 not_configured                          PASS  no BASEMAP binding: the inert answer (D0)
#   200, BMPK magic, an ETag, validate() kOk    PASS  wired (D3, D4)
#   200 that validate() refuses                 FAIL  the device's reader would refuse it too
#   200 without the magic, or without an ETag   FAIL
#   anything else (404, 503 basemap_unavailable, a 5xx, no answer)   FAIL, never "not yet"
#
# The body is binary, so it is never printed.

# The proxy's own validator, so the smoke refuses exactly what the device would. Fails closed: no checkout, no PASS.
_bm_validate() {
  if [ -z "${BASEMAP_PROXY_DIR:-}" ] || [ ! -f "$BASEMAP_PROXY_DIR/scripts/basemap-validate.ts" ]; then printf 'NO_VALIDATOR'; return; fi
  ( cd "$BASEMAP_PROXY_DIR" && npx --no tsx scripts/basemap-validate.ts "$1" 2>/dev/null ) | head -1
}

basemap_verdict() {
  local status="$1" body="$2" hdr="$3" err magic etag st
  err="$(grep -oE '"error":"[a-z_]+"' "$body" 2>/dev/null | head -1)"
  if [ "$status" = "503" ] && [ "$err" = '"error":"not_configured"' ]; then
    printf 'PASS -- not wired (no BASEMAP binding): the inert answer\n'; return
  fi
  if [ "$status" != "200" ]; then
    printf 'FAIL -- HTTP %s %s: neither the inert answer nor a package\n' "$status" "$err"; return
  fi
  magic="$(head -c 4 "$body" 2>/dev/null | tr -cd 'A-Z')"
  etag="$(grep -i '^etag:' "$hdr" 2>/dev/null | tr -d '\r' | cut -d' ' -f2-)"
  if [ "$magic" != "BMPK" ]; then
    printf 'FAIL -- a 200 without BMPK magic\n'; return
  fi
  if [ -z "$etag" ]; then
    printf 'FAIL -- a 200 package without an ETag\n'; return
  fi
  st="$(_bm_validate "$body")"
  if [ "$st" != "kOk" ]; then
    printf 'FAIL -- a 200 package the validator refuses (%s): the device would refuse it too\n' "${st:-no status}"; return
  fi
  printf 'PASS -- wired: a BMPK package, ETag %s, validate() kOk\n' "$etag"
}

# A response's Retry-After, as sent (empty when there is none).
_bm_retry_after() {
  grep -i '^retry-after:' "$1" 2>/dev/null | head -1 | tr -d '\r' | sed 's/^[^:]*:[[:space:]]*//; s/[[:space:]]*$//'
}

# basemap_poll <body file> <header file>: asks, and while the answer is 202 waits that answer's Retry-After and asks
# again, at most 12 asks; prints one line per ask, then the FINAL answer's basemap_verdict line. A never-built place
# answers 202 for its first ask (proxy/src/basemap/handler.ts: SYNC_WAIT_MS, RETRY_AFTER_S), so a single ask read a
# correct first ask as FAIL on D4's first run (2026-11-30, S4-9). Riding the 202 is what a device does.
#   twelve 202s                                  FAIL  still building after 12 tries
#   a 202 with no Retry-After, or one that is
#   not a whole number of seconds 1..60          FAIL  never defaulted or clamped: a 202 nobody can ride is a broken contract
# The cap is checked before the Retry-After: on the last ask there is no next ask to ride it to.
# BASEMAP_FETCH (required) names the fetch: called as <fetch> <body file> <header file>, it writes both files and prints
# the HTTP status. BASEMAP_SLEEP (default: sleep) is the wait. basemap-verdict.selftest.sh sets both to fakes.
basemap_poll() {
  local body="$1" hdr="$2" fetch="${BASEMAP_FETCH:-}" nap="${BASEMAP_SLEEP:-sleep}" n st ra
  local max=12
  if [ -z "$fetch" ]; then printf 'FAIL -- basemap_poll has no fetch (BASEMAP_FETCH is unset)\n'; return; fi
  for (( n = 1; n <= max; n++ )); do
    st="$("$fetch" "$body" "$hdr")"
    ra="$(_bm_retry_after "$hdr")"
    printf 'ask %d: HTTP %s, retry-after %s\n' "$n" "$st" "${ra:-<none>}"
    if [ "$st" != "202" ]; then basemap_verdict "$st" "$body" "$hdr"; return; fi
    if [ "$n" -ge "$max" ]; then break; fi
    if [ -z "$ra" ]; then printf 'FAIL -- a 202 without Retry-After: nothing can ride it\n'; return; fi
    if ! [[ "$ra" =~ ^[1-9][0-9]?$ ]] || [ "$ra" -gt 60 ]; then
      printf 'FAIL -- a 202 whose Retry-After is out of range (%s; the contract is whole seconds, 1 to 60)\n' "$ra"; return
    fi
    "$nap" "$ra"
  done
  printf 'FAIL -- still building after %d tries (every answer a 202)\n' "$max"
}

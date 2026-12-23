#!/usr/bin/env bash
# Staging only, never merged. Reads /squawkcount for each feed and tile, twice, as the test identity
# (docs/test-identity.md), and prints one JSON line of counts per read. 12 requests, about 45 s.
#   export BLIPSCOPE_TOKEN_FILE=...; BASE=https://scopes-staging.valarsystems.com bash scripts/squawk-count.sh
set -uo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
case "${BASE:-}" in https://scopes-staging.valarsystems.com) ;; *) echo "REFUSED: BASE must be staging" >&2; exit 2 ;; esac
. "$SCRIPT_DIR/test-identity.sh"; test_identity_or_reexec "$SCRIPT_DIR/squawk-count.sh" "$@"; blip_auth_curl
# One feed's six reads, 5 s apart. The two feeds are different hosts, so they run side by side.
read_feed() {
  local feed="$1" round tile out rc b
  for round in 1 2; do
    for tile in lax jfk fra; do
      out="$(curl -sS --max-time 25 -w '\n%{http_code}' "${AUTH[@]}" "$BASE/api/v1/blipscope/squawkcount?feed=$feed&tile=$tile")"; rc=$?
      b="${out%$'\n'*}"
      printf '{"at":"%s","feed":"%s","tile":"%s","round":%s,"curl":%s,"http":"%s","body":%s}\n' \
        "$(date -u +%FT%TZ)" "$feed" "$tile" "$round" "$rc" "${out##*$'\n'}" "${b:-null}"
      sleep 5
    done
  done
}
read_feed adsb_fi & read_feed adsb_lol & wait

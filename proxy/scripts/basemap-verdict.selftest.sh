#!/usr/bin/env bash
# Selftest for basemap-verdict.sh (docs/basemap-deploy.md, the D0 + D2 PR's smoke row). Seven canned answers; the
# WHOLE verdict list must equal the expected one (no fragment matching). Then the sabotage -- the validate() call
# skipped -- must change exactly case 3 (a 200 with BMPK magic and an ETag that the validator refuses as kCrc) to PASS,
# and the selftest must see it: if the sabotage changes nothing, it did not apply, and that is a failure too.
# Then basemap_poll, the smoke's ride through a 202: seven canned sequences (C1-C6, C5 in two), each compared whole.
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
export BASEMAP_PROXY_DIR="$(cd "$HERE/.." && pwd)"
FX="$HERE/../../test/fixtures/wx/basemap"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT

printf '{"error":"not_configured"}' > "$T/notconf.json"
printf '{"error":"not_found"}' > "$T/notfound.json"
printf '{"error":"basemap_unavailable"}' > "$T/unavail.json"
: > "$T/empty.bin"
printf 'HTTP/1.1 200 OK\r\ncontent-type: application/octet-stream\r\netag: "bm1-1-0123456789ab-0123456789abcdef01234567"\r\n\r\n' > "$T/etag.hdr"
printf 'HTTP/1.1 200 OK\r\ncontent-type: application/octet-stream\r\n\r\n' > "$T/noetag.hdr"
printf 'HTTP/1.1 503 Service Unavailable\r\ncontent-type: application/json\r\n\r\n' > "$T/json.hdr"
for f in syn-min neg-crc; do
  [ -f "$FX/$f.bmpk" ] || { printf 'SELFTEST BLIND: fixture %s.bmpk is missing\n' "$f"; exit 2; }
done

# status | body | headers
CASES=(
  "503|$T/notconf.json|$T/json.hdr"
  "200|$FX/syn-min.bmpk|$T/etag.hdr"
  "200|$FX/neg-crc.bmpk|$T/etag.hdr"
  "200|$FX/syn-min.bmpk|$T/noetag.hdr"
  "404|$T/notfound.json|$T/json.hdr"
  "503|$T/unavail.json|$T/json.hdr"
  "200|$T/empty.bin|$T/etag.hdr"
)
EXPECT="PASS PASS FAIL FAIL FAIL FAIL FAIL"
SABOTAGED="PASS PASS PASS FAIL FAIL FAIL FAIL"

verdicts() {   # $1: the verdict file to source
  ( . "$1"; for c in "${CASES[@]}"; do IFS='|' read -r s b h <<< "$c"; basemap_verdict "$s" "$b" "$h" | cut -d' ' -f1; done ) | tr '\n' ' ' | sed 's/ $//'
}

rc=0
got="$(verdicts "$HERE/basemap-verdict.sh")"
printf 'real      : %s\nexpected  : %s\n' "$got" "$EXPECT"
[ "$got" = "$EXPECT" ] || { printf 'SELFTEST FAIL: the verdicts differ\n'; rc=1; }

sab="$T/sabotaged.sh"
sed 's/_bm_validate "\$body"/echo kOk/' "$HERE/basemap-verdict.sh" > "$sab"
if cmp -s "$sab" "$HERE/basemap-verdict.sh"; then
  printf 'SELFTEST FAIL: the sabotage did not apply (the file is unchanged)\n'; rc=1
else
  got="$(verdicts "$sab")"
  printf 'sabotaged : %s\nexpected  : %s\n' "$got" "$SABOTAGED"
  [ "$got" = "$SABOTAGED" ] || { printf 'SELFTEST FAIL: the sabotage did not turn exactly case 3\n'; rc=1; }
fi

# ---- basemap_poll: the smoke rides a 202 the way a device does (docs/basemap-deploy.md, D4 Tuesday's Fix 1) ----------
# A fake fetch serves canned answers in order (the last one again past the end) and counts the asks; a fake sleep
# records each wait. Nothing here sleeps or touches the network. Each case compares the poll's WHOLE output, its ask
# count and its waits against one expected line.
printf '{"status":"building"}' > "$T/building.json"
printf 'HTTP/1.1 202 Accepted\r\ncontent-type: application/json\r\nretry-after: 15\r\ncache-control: no-cache\r\n\r\n' > "$T/ra15.hdr"
printf 'HTTP/1.1 202 Accepted\r\ncontent-type: application/json\r\ncache-control: no-cache\r\n\r\n' > "$T/rano.hdr"
printf 'HTTP/1.1 202 Accepted\r\ncontent-type: application/json\r\nretry-after: 0\r\n\r\n' > "$T/ra0.hdr"
printf 'HTTP/1.1 202 Accepted\r\ncontent-type: application/json\r\nRetry-After: 3600\r\n\r\n' > "$T/ra3600.hdr"
fake_fetch() {   # <body out> <header out>: prints the canned status
  local k line s b h
  echo x >> "$T/asks"; k="$(wc -l < "$T/asks" | tr -d ' ')"
  line="$(sed -n "${k}p" "$T/seq")"; [ -n "$line" ] || line="$(tail -1 "$T/seq")"
  IFS='|' read -r s b h <<< "$line"; cp "$b" "$1"; cp "$h" "$2"; printf '%s' "$s"
}
fake_sleep() { printf '%s ' "$1" >> "$T/sleeps"; }
poll_case() {    # $1: the verdict file; $2...: the canned answers, status|body|headers, in order
  ( . "$1"; : > "$T/asks"; : > "$T/sleeps"; printf '%s\n' "${@:2}" > "$T/seq"
    out="$(BASEMAP_FETCH=fake_fetch BASEMAP_SLEEP=fake_sleep basemap_poll "$T/pbody" "$T/phdr")"
    printf '%s || asks %s || sleeps [%s]' "$(printf '%s' "$out" | tr '\n' '/')" "$(wc -l < "$T/asks" | tr -d ' ')" "$(sed 's/ $//' "$T/sleeps")" )
}
A202="202|$T/building.json|$T/ra15.hdr"
PKG='PASS -- wired: a BMPK package, ETag "bm1-1-0123456789ab-0123456789abcdef01234567", validate() kOk'
twelve=""; for i in 1 2 3 4 5 6 7 8 9 10 11 12; do twelve="${twelve}ask $i: HTTP 202, retry-after 15/"; done
POLL_NAMES=(C1 C2 C3 C4 C5a C5b C6)
POLL_SEQS=(
  "$A202;200|$FX/syn-min.bmpk|$T/etag.hdr"
  "$A202;$A202;$A202;$A202;$A202;$A202;$A202;$A202;$A202;$A202;$A202;$A202"
  "503|$T/notconf.json|$T/json.hdr"
  "202|$T/building.json|$T/rano.hdr"
  "202|$T/building.json|$T/ra0.hdr"
  "202|$T/building.json|$T/ra3600.hdr"
  "$A202;404|$T/notfound.json|$T/json.hdr"
)
POLL_WANT=(
  "ask 1: HTTP 202, retry-after 15/ask 2: HTTP 200, retry-after <none>/$PKG || asks 2 || sleeps [15]"
  "${twelve}FAIL -- still building after 12 tries (every answer a 202) || asks 12 || sleeps [15 15 15 15 15 15 15 15 15 15 15]"
  "ask 1: HTTP 503, retry-after <none>/PASS -- not wired (no BASEMAP binding): the inert answer || asks 1 || sleeps []"
  "ask 1: HTTP 202, retry-after <none>/FAIL -- a 202 without Retry-After: nothing can ride it || asks 1 || sleeps []"
  "ask 1: HTTP 202, retry-after 0/FAIL -- a 202 whose Retry-After is out of range (0; the contract is whole seconds, 1 to 60) || asks 1 || sleeps []"
  "ask 1: HTTP 202, retry-after 3600/FAIL -- a 202 whose Retry-After is out of range (3600; the contract is whole seconds, 1 to 60) || asks 1 || sleeps []"
  "ask 1: HTTP 202, retry-after 15/ask 2: HTTP 404, retry-after <none>/FAIL -- HTTP 404 \"error\":\"not_found\": neither the inert answer nor a package || asks 2 || sleeps [15]"
)
poll_failed() {  # $1: the verdict file. Prints the names of the cases that differ, or "none"
  local i got bad="" seq
  for i in "${!POLL_NAMES[@]}"; do
    IFS=';' read -r -a seq <<< "${POLL_SEQS[$i]}"
    got="$(poll_case "$1" "${seq[@]}")"
    if [ "$got" != "${POLL_WANT[$i]}" ]; then
      bad="$bad ${POLL_NAMES[$i]}"
      printf '  %s differs\n    got  : %s\n    want : %s\n' "${POLL_NAMES[$i]}" "$got" "${POLL_WANT[$i]}" >&2
    fi
  done
  if [ -n "$bad" ]; then printf '%s' "${bad# }"; else printf 'none'; fi
}
got="$(poll_failed "$HERE/basemap-verdict.sh")"
printf 'poll cases: %d; differing: %s\n' "${#POLL_NAMES[@]}" "$got"
[ "$got" = "none" ] || { printf 'SELFTEST FAIL: basemap_poll differs on %s\n' "$got"; rc=1; }

# The poll's sabotages, each in a temp copy (the real file is never written). Each must APPLY -- its needle in the file
# exactly once, gone from the copy, the copy different -- before it is read, and must turn exactly its registered cases.
poll_sabotage() {   # $1: name; $2: needle; $3: replacement; $4: the cases it must turn, as poll_failed prints them
  local copy="$T/sab-$1.sh" n src got
  n="$(grep -cF -- "$2" "$HERE/basemap-verdict.sh")"
  if [ "$n" != "1" ]; then printf 'SELFTEST FAIL: sabotage %s did not apply (its needle is in the file %s times, not once)\n' "$1" "$n"; rc=1; return; fi
  src="$(cat "$HERE/basemap-verdict.sh")"
  printf '%s\n' "${src/"$2"/"$3"}" > "$copy"
  if [ "$(grep -cF -- "$2" "$copy")" != "0" ] || cmp -s "$copy" "$HERE/basemap-verdict.sh"; then
    printf 'SELFTEST FAIL: sabotage %s did not apply (the copy still holds its needle, or is unchanged)\n' "$1"; rc=1; return
  fi
  got="$(poll_failed "$copy" 2>/dev/null)"
  printf 'sabotage %s: differing %s; registered %s\n' "$1" "$got" "$4"
  [ "$got" = "$4" ] || { printf 'SELFTEST FAIL: sabotage %s did not turn exactly %s\n' "$1" "$4"; rc=1; }
}
poll_sabotage A-cap-1 'local max=12' 'local max=1' "C1 C2 C4 C5a C5b C6"
poll_sabotage B-cap-13 'local max=12' 'local max=13' "C2"
poll_sabotage C-ra-default \
  "if [ -z \"\$ra\" ]; then printf 'FAIL -- a 202 without Retry-After: nothing can ride it\\n'; return; fi" \
  'ra="${ra:-15}"' "C4"

[ "$rc" -eq 0 ] && printf 'SELFTEST PASSED\n'
exit "$rc"

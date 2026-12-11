# santa_line <healthz body>: smoke's one Santa line (the Santa registration, section 8). Sourced by smoke-prod.sh,
# which passes the /healthz body it already fetched; graded by santa-line.selftest.sh.
#
#        santa state=<before|open|after> kill=<unread|run|killed|error> offsetS=0     production as it must be
#   FAIL santa state=... offsetS=<n>                                                 a clock offset in production
#   FAIL santa: unreadable santa field                                               a field present but not parseable
#   WARN santa: /healthz has no santa field                                          a Worker from before Santa
#
# Returns 1 on a FAIL and 0 otherwise. The offset exists for the staging rehearsal only (W12 keeps it out of
# wrangler.toml); this line is the check on the running system, because the config is a statement of intent.
santa_line() {
  local body="$1" block state kill off
  block="$(printf '%s' "$body" | grep -oE '"santa":\{[^{}]*\}' | head -1)"
  if [ -z "$block" ]; then
    printf 'WARN santa: /healthz has no santa field\n'; return 0
  fi
  state="$(printf '%s' "$block" | grep -oE '"state":"(before|open|after)"' | cut -d'"' -f4)"
  kill="$(printf '%s' "$block" | grep -oE '"kill":"(unread|run|killed|error)"' | cut -d'"' -f4)"
  off="$(printf '%s' "$block" | grep -oE '"offsetS":-?[0-9]+' | cut -d: -f2)"
  if [ -z "$state" ] || [ -z "$kill" ] || [ -z "$off" ]; then
    printf 'FAIL santa: unreadable santa field\n'; return 1
  fi
  if [ "$off" != "0" ]; then
    printf 'FAIL santa state=%s kill=%s offsetS=%s\n' "$state" "$kill" "$off"; return 1
  fi
  printf '     santa state=%s kill=%s offsetS=%s\n' "$state" "$kill" "$off"
  return 0
}

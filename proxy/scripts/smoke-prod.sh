#!/usr/bin/env bash
# smoke-prod.sh -- post-deploy smoke test for the Blipscope proxy.
#
# IF IT IS NOT IN THIS SCRIPT, NOBODY IS CHECKING IT IN PRODUCTION.
#
# The unit suite runs in-process against miniflare, and CI's --check gates prove
# fonts/ and pages/ agree with their generated modules. Neither one ever resolves
# scopes.valarsystems.com. This script is the ONLY thing that touches the real
# deployment, so a surface absent from here has no production coverage at all --
# not weak coverage, none.
#
# That gap has now been demonstrated twice, both found by hand rather than by a
# test, and both silent:
#
#   1. The self-hosted webfonts. test/leaderboard.test.ts asserts all three serve
#      with the right type and magic bytes -- in miniflare. Had the embed lost a
#      font in the deployed Worker, every visitor's browser would have quietly
#      fallen back to system type and the page would still have looked fine to
#      anyone who had not seen the real one.
#   2. The edition-namespaced move (#142). /leaderboard became
#      /blipscope/leaderboard with a 301 behind it. Nothing here requested either
#      path, so neither the new page nor the redirect keeping old bookmarks alive
#      was ever confirmed against production.
#
# So: when a public surface ships, add it here in the same PR. The checks below
# assert more than a status code on purpose -- a 200 that serves the WRONG thing
# is exactly the failure a status-only probe cannot see.
#
# It signs in ONLY as the test identity (docs/test-identity.md), read from the token
# file, and is NEVER printed, logged, echoed or put on a command line; only the
# header names appear in output. Run it yourself:
#
#   export BLIPSCOPE_TOKEN_FILE=~/.config/blipscope/tokens   # holds test-device, test-key, test-key-staging
#   ./scripts/smoke-prod.sh               # defaults to production
#   BASE=https://scopes-staging.valarsystems.com ./scripts/smoke-prod.sh   # uses test-key-staging
#
# BLIP_KEY / BLIP_DEVICE are REFUSED: these checks never sign in as a board. A
# bare X-Blip-Key has not been a credential since the shared BLIP_KEYS list was
# removed (2026-08-13), so the id always travels with it. See the AUTH block
# below. The run announces which credential it expects and asserts it before any
# check that depends on it.
#
# NOTE ON ENVIRONMENTS: staging has its OWN DEVICE_KEY_SECRET, which is why the
# test identity holds a separate staging key (test-key-staging) for the same id.
#
# Prints PASS/FAIL per check plus the raw response body for eyeballing.

set -uo pipefail

# THE TEST IDENTITY (docs/test-identity.md). This script runs ONLY as it, never as a board: test-identity.sh re-runs it
# once through with-test-identity.mts, which refuses BLIP_KEY/BLIP_DEVICE, a records-device id and any missing test
# field before the first request, and passes test-device + test-key (test-key-staging for staging) in the environment
# only. blip_auth_curl then sends the key to curl on STDIN (-K -), never as an argument. The directory is resolved here,
# before anything changes it, so this works from the repo root and from proxy/ alike. No value is ever printed.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
. "$SCRIPT_DIR/test-identity.sh"
test_identity_or_reexec "$SCRIPT_DIR/$(basename "${BASH_SOURCE[0]}")" "$@"
blip_auth_curl

BASE="${BASE:-https://scopes.valarsystems.com}"
KEY="${TEST_IDENTITY_KEY:-}"
# Bend, OR -- the reference tile used throughout the checklist.
LAT="${LAT:-44.06}"
LON="${LON:--121.32}"
R="${R:-160}"

if [ -z "$KEY" ]; then
  echo "No test identity key (docs/test-identity.md: mint it with scripts/mint-test-identity.ts)." >&2
  exit 2
fi

# ---- WHICH CREDENTIAL THIS SCRIPT AUTHENTICATES WITH ------------------------
#
# The shared BLIP_KEYS list was removed 2026-08-13, so a bare X-Blip-Key is no
# longer a credential at all: the only accepted form is a per-device key PLUS the
# X-Blip-Device id it was minted for. This script is the only thing checking
# production, so it was made to survive that change rather than discover it.
#
# The id is therefore REQUIRED, and it is the TEST identity's (docs/test-identity.md):
# every authed call below carries it.
#
# ONE ARRAY, used at every authed call site, so a header cannot be added to some
# requests and forgotten on others -- which is how you get a script that proves
# the device path works on the two endpoints someone remembered. The array is now a
# marker, (--blip-auth), set by blip_auth_curl: the curl function it defines sends
# both headers on stdin (-K -), so neither value is ever a process argument.
DEVICE="${TEST_IDENTITY_DEVICE:-}"
if [ -z "$DEVICE" ]; then
  # Refuse rather than run. Without the id every authed check below 401s, and a
  # wall of failures reads as "production is down" when it means "the identity is
  # missing" -- the most expensive way to learn that.
  echo "No test identity device (docs/test-identity.md: mint it with scripts/mint-test-identity.ts)." >&2
  exit 2
fi

# What the auth path is EXPECTED to be, asserted below rather than assumed.
# Only "device" is reachable now; the variable survives so the assertion stays
# an assertion rather than becoming a hardcoded string nobody re-reads, and so
# the next credential migration has somewhere to express itself.
EXPECT_AUTH="${BLIP_EXPECT_AUTH:-device}"

pass=0
fail=0

# hit <name> <expected-status> <curl args...>
#
# CALLERS MUST NOT PASS -w / --write-out. This composes its own to append the
# status code, and curl lets the LAST one win -- so a caller's --write-out
# silently replaces it, `status` parses as whatever that emitted, and the check
# can then never pass. That is not hypothetical: it is what made the /v1/photo
# check below fail against a photo the Worker was serving correctly.
# For "is this asset served properly", use `asset` instead; it is built for it.
hit() {
  local name="$1" want="$2"; shift 2
  local body status
  body="$(curl -s -w $'\n%{http_code}' --max-time 25 "$@")"
  status="${body##*$'\n'}"
  body="${body%$'\n'*}"
  printf '\n===== %s =====\n' "$name"
  printf 'expect HTTP %s, got %s\n' "$want" "$status"
  printf -- '--- body ---\n%s\n' "$body"
  if [ "$status" = "$want" ]; then
    printf 'RESULT: PASS\n'; pass=$((pass+1))
  else
    printf 'RESULT: FAIL\n'; fail=$((fail+1))
  fi
  LAST_BODY="$body"
  LAST_STATUS="$status"
}

skipped=0
skip() {
  printf '\n===== %s =====\nRESULT: SKIPPED -- %s\n' "$1" "$2"
  skipped=$((skipped+1))
}

# asset <name> <expected-content-type-prefix> <url>
#
# Status + Content-Type + non-empty body, and deliberately NOT `hit`: a woff2
# body is binary and must never be dumped to a terminal. All three assertions
# earn their place, because a font has three separate silent failure modes --
# a 404 (page falls back to system type), a wrong Content-Type (some browsers
# refuse to apply the face), and a zero-length or truncated body (the embed
# dropped it). Any one of them looks perfectly normal to a visitor who has
# never seen the page rendered correctly.
#
# The type match is a PREFIX so "text/html" accepts "text/html; charset=utf-8".
asset() {
  local name="$1" want_type="$2" url="$3"; shift 3
  local out status ctype bytes ok_type
  # Trailing "$@" carries caller extras (an auth header, say). Safe here in a way
  # it is not for `hit`: the -w below is the LAST one on the line, so nothing a
  # caller passes can displace it.
  out="$(curl -s -o /dev/null --max-time 25 "$@" -w '%{http_code}|%{content_type}|%{size_download}' "$url")"
  status="${out%%|*}"; out="${out#*|}"
  ctype="${out%%|*}"; bytes="${out##*|}"
  case "$ctype" in "$want_type"*) ok_type=1 ;; *) ok_type=0 ;; esac
  printf '\n===== %s =====\n' "$name"
  printf 'expect HTTP 200 / %s* / >0 bytes\n' "$want_type"
  printf 'got    HTTP %s / %s / %s bytes\n' "$status" "$ctype" "$bytes"
  if [ "$status" = "200" ] && [ "$ok_type" = "1" ] && [ "${bytes:-0}" -gt 0 ] 2>/dev/null; then
    printf 'RESULT: PASS\n'; pass=$((pass+1))
  else
    printf 'RESULT: FAIL\n'; fail=$((fail+1))
  fi
}

# contains <name> <expected-status> <marker> <url>
#
# Status AND a marker string the body must contain. A page that 200s while
# serving the wrong content -- a stale embed, an error page with a cheerful
# status, another edition's surface -- is invisible to a status-only probe,
# which is the whole reason this helper exists. Pick markers that ONLY the
# correct response can have.
contains() {
  local name="$1" want="$2" marker="$3" url="$4"
  local body status ok_marker
  body="$(curl -s -w $'\n%{http_code}' --max-time 25 "$url")"
  status="${body##*$'\n'}"
  body="${body%$'\n'*}"
  case "$body" in *"$marker"*) ok_marker=1 ;; *) ok_marker=0 ;; esac
  printf '\n===== %s =====\n' "$name"
  printf 'expect HTTP %s and body containing: %s\n' "$want" "$marker"
  printf 'got    HTTP %s, marker %s\n' "$status" "$([ "$ok_marker" = 1 ] && echo present || echo MISSING)"
  if [ "$status" = "$want" ] && [ "$ok_marker" = "1" ]; then
    printf 'RESULT: PASS\n'; pass=$((pass+1))
  else
    # Only on failure, and capped: enough to see what came back instead without
    # burying the summary under a full page of HTML.
    printf -- '--- first 400 bytes of body ---\n%.400s\n' "$body"
    printf 'RESULT: FAIL\n'; fail=$((fail+1))
  fi
}

# redirects_to <name> <expected-location> <url>
#
# Asserts the 301 itself, NOT the destination -- curl is told not to follow.
# The redirect is the compatibility layer for bookmarks and printed links made
# before #142; if it quietly disappeared, every check that requests the CURRENT
# path would still pass while old links died. That is precisely the failure this
# script existed to catch and did not.
redirects_to() {
  local name="$1" want_loc="$2" url="$3"
  local out status loc
  out="$(curl -s -o /dev/null --max-time 25 -w '%{http_code}|%{redirect_url}' "$url")"
  status="${out%%|*}"; loc="${out#*|}"
  printf '\n===== %s =====\n' "$name"
  printf 'expect HTTP 301 -> %s\n' "$want_loc"
  printf 'got    HTTP %s -> %s\n' "$status" "${loc:-<none>}"
  if [ "$status" = "301" ] && [ "$loc" = "$want_loc" ]; then
    printf 'RESULT: PASS\n'; pass=$((pass+1))
  else
    printf 'RESULT: FAIL\n'; fail=$((fail+1))
  fi
}

echo "smoke-prod against $BASE  (key sent as X-Blip-Key; value never printed)"
echo "auth: expecting X-Blip-Auth: $EXPECT_AUTH${DEVICE:+  (device id supplied)}"

# 1. public health
hit "/healthz" 200 "$BASE/healthz"

# WHICH CREDENTIAL THIS SCRIPT IS RUNNING ON, asserted before anything that
# depends on it.
#
# The corollary in CLAUDE.md: when a check protects a property, confirm the
# check's own environment has that property. With BLIP_KEYS gone, every
# check below is meant to be exercising the per-device path -- and if this script
# were somehow still authenticating on a shared credential, all of them would
# pass while proving nothing about the only auth path that now exists. That is
# the failure mode this script exists to not have.
#
# Run FIRST because everything downstream is downstream of it: a wrong answer
# here makes the rest of the run uninterpretable rather than merely wrong.
auth_path_check() {
  local got
  got="$(curl -s -o /dev/null -D- --max-time 25 "${AUTH[@]}" "$BASE/v1/config" \
         | tr -d '\r' | grep -i '^x-blip-auth:' | cut -d' ' -f2)"
  printf '\n===== auth path (X-Blip-Auth) =====\n'
  printf 'expect %s, got %s\n' "$EXPECT_AUTH" "${got:-<no header>}"
  if [ "$got" = "$EXPECT_AUTH" ]; then
    printf 'RESULT: PASS\n'; pass=$((pass+1))
  else
    if [ -z "$got" ]; then
      printf 'NOTE: no header at all means auth never ran -- a 401, or a Worker\n'
      printf '      predating the X-Blip-Auth change.\n'
    fi
    printf 'RESULT: FAIL\n'; fail=$((fail+1))
  fi
}
auth_path_check

# The build stamp, which is the answer to "what commit is this actually running?".
# A DEPLOYED Worker reporting "dev" means someone ran `wrangler deploy` by hand
# instead of scripts/deploy.sh, bypassing the dirty-tree and unpushed-commit
# guards -- so the running code may correspond to no commit at all. That is the
# one thing about a deployment that cannot be reconstructed after the fact, which
# is why it is checked here rather than trusted.
#
# The TOP-LEVEL "commit" only, and the decision, both from healthz-commit.sh (docs/healthz-commit-read.md): a grep
# for "commit" also matched basemap.commit, and on a two-line value this check passed a "dev", "-dirty" or missing
# stamp. The printed lines are unchanged.
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/healthz-commit.sh"
COMMIT="$(printf '%s' "${LAST_BODY:-}" | healthz_commit)"
printf '\n===== /healthz build stamp =====\n'
printf 'commit reported: %s\n' "${COMMIT:-<absent>}"
case "$(stamp_verdict "$COMMIT")" in
  PASS)
    printf 'RESULT: PASS\n'; pass=$((pass+1)) ;;
  FAIL-dirty)
    printf 'RESULT: FAIL -- deployed from a DIRTY tree (ALLOW_DIRTY=1). This bundle\n'
    printf '        contains changes that are in no commit and no PR.\n'
    fail=$((fail+1)) ;;
  *)
    printf 'RESULT: FAIL -- expected a commit SHA from scripts/deploy.sh.\n'
    printf '        "dev" or absent means a hand-run `wrangler deploy` bypassed the guards.\n'
    fail=$((fail+1)) ;;
esac

# WHICH UPSTREAMS PRODUCTION ACTUALLY HAS ON, read off the live Worker.
#
# This exists because the unit test that looks like it covers this cannot. It
# builds an Env by hand, so it asserts the code DEFAULTS -- and its old name,
# "ships with adsb.lol as the only enabled position source", stayed green while
# becoming false, because production enables adsb.fi through wrangler.toml and no
# hand-built env can see that. Input from the test's own side of the contract.
#
# /healthz reports feedHealth(env) from the deployed bindings, so this is the
# other side: the running Worker's own answer, not a restatement of intent.
#
# The assertion is deliberately two-sided. "adsb_fi present" alone would also
# pass if every feed were listed as enabled; "airplanes_live absent" alone would
# pass on a Worker with no upstreams at all. Together they pin the actual posture:
# the primary is on, and the operator-PROHIBITED source is not.
#
# Its OWN fetch rather than a reuse of $LAST_BODY. Reusing it is what made the
# hex-candidate gate report "no live hex available" on a sky holding fourteen
# aircraft (see section 4b), and this check would fail the same silent way: an
# overwritten body yields no match, which is indistinguishable here from a
# genuinely wrong upstream posture. One extra request buys an unambiguous read.
printf '\n===== /healthz upstream posture =====\n'
HEALTH_BODY="$(curl -s --max-time 15 "$BASE/healthz")"
UPSTREAMS="$(printf '%s' "$HEALTH_BODY" | grep -oE '"upstreams":\[.*\]')"
FI_ON="$(printf '%s' "$UPSTREAMS" | grep -oE '"id":"adsb_fi","enabled":(true|false)' | head -1)"
AL_ON="$(printf '%s' "$UPSTREAMS" | grep -oE '"id":"airplanes_live","enabled":(true|false)' | head -1)"
printf 'adsb_fi        : %s   (expect enabled -- the chain primary)\n' "${FI_ON:-<absent>}"
printf 'airplanes_live : %s   (expect NOT enabled -- prohibited by operator)\n' "${AL_ON:-<absent>}"
if [ "$FI_ON" = '"id":"adsb_fi","enabled":true' ] \
   && [ "$AL_ON" = '"id":"airplanes_live","enabled":false' ]; then
  printf 'RESULT: PASS\n'; pass=$((pass+1))
else
  printf 'RESULT: FAIL -- production is not running the upstream posture we think it is.\n'
  printf '        adsb.fi off means positions fall back to adsb.lol, which 429s us hard.\n'
  printf '        airplanes_live on would be a written-refusal breach. Check wrangler.toml.\n'
  fail=$((fail+1))
fi

# opuk's covered share (docs/wx-opuk.md, K9): read from the /healthz body fetched above. A frame whose share is 0
# or missing means the UK is served "no coverage" everywhere, which a 200 crop would never show. The verdict and
# its cases live in wx-opuk-verdict.sh, graded by wx-opuk-verdict.selftest.sh in CI.
printf '\n===== /healthz wx.opuk covered share =====\n'
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/wx-opuk-verdict.sh"
OPUK_VERDICT="$(wx_opuk_verdict "$HEALTH_BODY")"
printf 'RESULT: %s\n' "$OPUK_VERDICT"
case "$OPUK_VERDICT" in PASS*) pass=$((pass+1)) ;; *) fail=$((fail+1)) ;; esac

# Every weather product, routed or not (docs/wx-healthz-products.md, Q-HZ1): one line each from the /healthz body
# fetched above (no new request), a stale one marked WARN. Information only: it touches neither pass nor fail, so a
# WARN never changes this script's exit code. The lines and that promise are graded by wx-products-lines.selftest.sh.
printf '\n===== /healthz wx, every product =====\n'
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/wx-products-lines.sh"
wx_products_section "$HEALTH_BODY"

# The site feed's malformed-flags count (the owner, 2026-11-25: "count every aircraft hidden for this reason, so a
# change in the feed's format shows as a jump"): bad/n in the last served snapshot, from the /healthz body fetched above
# (no new request), WARN when bad is not 0 or the block is missing. Information only, like the wx lines: it touches
# neither pass nor fail. The line and that promise are graded by sitefeed-line.selftest.sh in CI.
printf '\n===== /healthz site feed, malformed flags =====\n'
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/sitefeed-line.sh"
sitefeed_line "$HEALTH_BODY"

# Santa (src/santa/santa.ts; his registration, section 8), from the /healthz body fetched above (no new request): his
# envelope state, the kill read and the clock offset. A non-zero offsetS is a FAIL -- the staging rehearsal's clock
# must never reach production, and this is the check on the running system, not the config -- and so is a field
# present but unreadable. A Worker from before Santa has no field: WARN, information only. Graded by
# santa-line.selftest.sh in CI.
printf '\n===== /healthz santa =====\n'
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/santa-line.sh"
santa_line "$HEALTH_BODY" || fail=$((fail+1))

# The rt: route mirror's age (docs/route-mirror-age.md), from the /healthz body fetched above (no new request). The
# limit is the body's own maxAgeDays: 10 days (the owner, 2026-11-13; docs/route-age-alert.md). FAIL mode since the
# approved refresh of 2026-11-13 landed and was verified: a PASS counts as a pass and anything else -- stale, no age, no
# field, an unreadable body -- as a FAIL. A deploy registration grades this line as its OWN row and never rolls back an
# unrelated deploy over it: a rollback cannot change the data's age (ruled 2026-11-13). Warn mode (information only)
# stays in routes-age-verdict.sh for the selftest. The verdict and its cases are graded by routes-age-verdict.selftest.sh
# in CI, which also checks (SV7, SV8) that this script sets fail mode once and counts it.
printf '\n===== /healthz routes mirror age =====\n'
ROUTES_AGE_MODE="fail"
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/routes-age-verdict.sh"
RA_TMP="$(mktemp)"
printf '%s' "$HEALTH_BODY" > "$RA_TMP"
RA_VERDICT="$(routes_age_verdict "$RA_TMP" "$ROUTES_AGE_MODE")"
rm -f "$RA_TMP"
printf 'RESULT: %s   (mode %s)\n' "$RA_VERDICT" "$ROUTES_AGE_MODE"
if [ "$ROUTES_AGE_MODE" = "fail" ]; then
  case "$RA_VERDICT" in PASS*) pass=$((pass+1)) ;; *) fail=$((fail+1)) ;; esac
fi

# Weather (docs/wx-server.md). Until Daniel binds a WX bucket the route is deliberately inert, and the ONLY
# passing answers are: 503 not_configured (not wired yet), or 200 with a WXC1 crop and an ETag (wired). A
# 404 means the deployed Worker has no /wx route; a 503 wx_stale means it is wired and the ingest is not
# keeping up -- both are failures, never "not yet". The body is binary, so it is never dumped.
printf '\n===== /wx/cref (the device'"'"'s own query) =====\n'
WX_TMP="$(mktemp)"
WX_HDR="$(mktemp)"
WX_STATUS="$(curl -s --max-time 25 -o "$WX_TMP" -D "$WX_HDR" -w '%{http_code}' "${AUTH[@]}" \
  "$BASE/api/v1/blipscope/wx/cref?lat=$LAT&lon=$LON&r=$R")"
WX_MAGIC="$(head -c 4 "$WX_TMP" 2>/dev/null | tr -cd 'A-Z0-9')"
WX_ERR="$(grep -oE '"error":"[a-z_]+"' "$WX_TMP" 2>/dev/null | head -1)"
WX_ETAG="$(grep -i '^etag:' "$WX_HDR" | tr -d '\r' | cut -d' ' -f2-)"
printf 'HTTP %s, %s bytes, magic [%s], error [%s], ETag [%s]\n' "$WX_STATUS" "$(wc -c < "$WX_TMP" | tr -d ' ')" "$WX_MAGIC" "$WX_ERR" "$WX_ETAG"
if [ "$WX_STATUS" = "503" ] && [ "$WX_ERR" = '"error":"not_configured"' ]; then
  printf 'RESULT: PASS -- not wired yet (no WX bucket bound): the inert answer\n'; pass=$((pass+1))
elif [ "$WX_STATUS" = "200" ] && [ "$WX_MAGIC" = "WXC1" ] && [ -n "$WX_ETAG" ]; then
  printf 'RESULT: PASS -- wired: a WXC1 crop with an ETag\n'; pass=$((pass+1))
else
  printf 'RESULT: FAIL -- neither the inert answer nor a crop\n'; fail=$((fail+1))
fi
rm -f "$WX_TMP" "$WX_HDR"

# The basemap (docs/basemap-route.md §9; docs/basemap-deploy.md, Q5). Until the proxy's BASEMAP binding exists (D3,
# D4) the ONLY passing answers are 503 not_configured, or a 200 BMPK package with an ETag that the proxy's own
# validate() accepts -- so the smoke refuses exactly what the device would. The verdict lives in basemap-verdict.sh,
# graded by basemap-verdict.selftest.sh in CI. The body is binary, so it is never dumped.
printf '\n===== /basemap (the smoke'"'"'s own lat and lon, Weatherscope'"'"'s query) =====\n'
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/basemap-verdict.sh"
BASEMAP_PROXY_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# The query a device sends: Weatherscope's, from tools/weatherscope/basemap/make_package.py (R_MM, TOLERANCE_MM,
# LEVELS_MM x LEVEL_N) and docs/basemap-route.md §3 (all six layers). The route REQUIRES eps and layers, and levels with
# terrain: with only lat, lon and r this check could pass only on the inert 503, and read 400 bad_eps once a binding
# existed (docs/smoke-basemap-query.md). test/smoke-basemap-query.test.ts reads this URL and make_package.py.
BM_R=97
BM_EPS=100584
BM_LAYERS="water,rivers,roads,peaks,places,terrain"
BM_LEVELS="24743664:246,49487328:246,98974656:246"
BM_TMP="$(mktemp)"
BM_HDR="$(mktemp)"
# A place nobody has asked for answers 202 "building, come back after Retry-After" on its first ask, so the smoke rides
# it the way a device does: basemap_poll (basemap-verdict.sh) asks at most 12 times, waiting each 202's Retry-After
# (a cold place adds at most 11 x 15 s), prints every ask, and grades the FINAL answer. One ask read a correct 202 as
# FAIL on D4's first run (2026-11-30). The fetch writes BM_TMP and BM_HDR afresh on every ask.
_bm_fetch() {
BM_STATUS="$(curl -s --max-time 30 -o "$BM_TMP" -D "$BM_HDR" -w '%{http_code}' "${AUTH[@]}" \
  "$BASE/api/v1/blipscope/basemap?lat=$LAT&lon=$LON&r=$BM_R&eps=$BM_EPS&layers=$BM_LAYERS&levels=$BM_LEVELS")"
printf '%s' "$BM_STATUS"
}
BM_OUT="$(BASEMAP_FETCH=_bm_fetch basemap_poll "$BM_TMP" "$BM_HDR")"
printf '%s\n' "$BM_OUT" | sed '$d'
printf '%s bytes in the final answer\n' "$(wc -c < "$BM_TMP" | tr -d ' ')"
BM_VERDICT="$(printf '%s\n' "$BM_OUT" | tail -1)"
printf 'RESULT: %s\n' "$BM_VERDICT"
case "$BM_VERDICT" in PASS*) pass=$((pass+1)) ;; *) fail=$((fail+1)) ;; esac
rm -f "$BM_TMP" "$BM_HDR"

# 2. blips over Bend
hit "/v1/blips (Bend ${LAT},${LON} r=${R})" 200 \
  "${AUTH[@]}" "$BASE/v1/blips?lat=$LAT&lon=$LON&r=$R&limit=40"

# Pull a live hex out of that response: rows are
# [hex, cs, lat, lon, alt, gs, track, vrate, category, age].
# Distinguish the two very different reasons we might not have one -- conflating
# them once made a 401 read as "the sky is empty", which is exactly backwards.
HEX=""
# Capture the WHOLE candidate list here, while $LAST_BODY is still the blips
# response. Section 4b needs several hexes, not one, and by the time it runs
# $LAST_BODY has been overwritten several times over -- most recently by a JPEG.
# Re-parsing it down there silently yielded zero candidates and reported the gate
# as "no live hex available at all" on a sky holding fourteen aircraft.
HEX_CANDIDATES=""
if [ "$LAST_STATUS" = "200" ]; then
  HEX_CANDIDATES="$(printf '%s' "$LAST_BODY" | grep -oE '\["[0-9a-f~]{6}"' | tr -d '["' | head -12)"
fi
if [ "$LAST_STATUS" != "200" ]; then
  skip "/v1/enrich" "/v1/blips returned $LAST_STATUS, so there is no hex to enrich. Fix that FIRST -- this check did not run and is not passing."
elif ! HEX="$(printf '%s' "$LAST_BODY" | grep -oE '\["[0-9a-f~]{6}"' | head -1 | tr -d '["')" || [ -z "$HEX" ]; then
  HEX=""
  skip "/v1/enrich" "/v1/blips returned 200 with zero aircraft -- a genuinely empty tile right now, not a proxy fault. Re-run when there is traffic over Bend."
else
  hit "/v1/enrich/$HEX (live hex from the blips response)" 200 \
    "${AUTH[@]}" "$BASE/v1/enrich/$HEX"
fi

# 2b. THE UPSTREAM CHAIN: is the served picture fresh, and are both relays serving?
#
# WHY THIS EXISTS. The freshness failover -- the chain declining to stop on a relay
# that answers HTTP 200 carrying a stale picture -- is covered by three tests in
# test/blips.test.ts and had never fired in production as of 2026-08-08. Those tests
# run in miniflare against a mock. Nothing here ever touched the mechanism against the
# real deployment, and it is a mechanism that ONLY matters when something is already
# wrong, which is the worst kind of thing to find broken at the moment you need it.
#
# WHAT THIS ACTUALLY ASSERTS, deliberately narrower than "failover works":
#   1. Every probed tile comes back with a picture inside the degraded threshold. The
#      original bug was relay-a returning a stale 200 and the chain stopping there; if
#      that regresses, the age crosses the line here and this fails.
#   2. More than one relay id appears across the probes. Tile partitioning puts BOTH
#      relays in the normal serving path, so a dead or misconfigured relay-b stops
#      being invisible -- under the failover-only chain relay-b served 0.4 % of Worker
#      traffic and could have been down for weeks with no symptom at all.
#
# WHAT IT DOES NOT ASSERT: that a stale relay actually triggers a failover. Forcing
# that in production means deliberately degrading a live relay, which is not worth it.
# This is the strongest honest check that breaks nothing -- do not let it be read as
# proof the failover fires.
#
# The age ceiling is 90 s: comfortably above the 45 s degraded threshold (so a healthy
# fetch never trips it) and far below the 600 s SWR ceiling. A tile served as X-Cache
# STALE can legitimately be older than 90 s, so X-Cache is printed on every line --
# check it before treating a single breach as an upstream fault.
MAX_AGE_S="${MAX_AGE_S:-90}"
# Spread over real metros, which is both where aircraft are and where the pilot boards
# will be. Several tiles, because ONE tile only ever exercises ONE relay under
# partitioning -- a single probe could pass with the other relay dead.
CHAIN_TILES="47.40,8.55 51.47,-0.45 40.64,-73.78 33.94,-118.41 35.55,139.78 -33.94,151.18"
CHAIN_UPSTREAMS=""
chain_fail=0
chain_n=0
chain_ac_total=0
chain_ac_tiles=0
chain_ok=0
printf '\n===== upstream chain (freshness + both relays serving) =====\n'
printf 'expect: every tile fresh within %ss, and >1 distinct relay across the probes (data mode: adsb_fi on every tile)\n' "$MAX_AGE_S"
for t in $CHAIN_TILES; do
  tlat="${t%%,*}"; tlon="${t##*,}"
  hdrs="$(mktemp)"; body="$(curl -s -D "$hdrs" --max-time 25 \
    "${AUTH[@]}" "$BASE/v1/blips?lat=$tlat&lon=$tlon&r=40&limit=50")"
  st="$(awk 'NR==1{print $2}' "$hdrs")"
  up="$(tr -d '\r' < "$hdrs" | awk -F': ' 'tolower($1)=="x-upstream"{print $2}')"
  ch="$(tr -d '\r' < "$hdrs" | awk -F': ' 'tolower($1)=="x-cache"{print $2}')"
  rm -f "$hdrs"
  # Picture timestamp: {"v":1,"t":<epoch seconds>,...}. Its absence is itself a fault.
  pt="$(printf '%s' "$body" | grep -oE '"t":[0-9]+' | head -1 | cut -d: -f2)"
  chain_n=$((chain_n+1))
  if [ "$st" != "200" ] || [ -z "$pt" ]; then
    printf '  %-16s HTTP %-4s upstream=%-12s cache=%-6s age=?     FAIL\n' "$tlat,$tlon" "$st" "${up:-none}" "${ch:-none}"
    chain_fail=$((chain_fail+1)); continue
  fi
  # COUNT ONLY WHAT WAS VALIDATED, and only past this point. Above it the
  # response is not yet known to be a picture at all.
  #
  # This ordering is not cosmetic. While writing this check I ran the probe by
  # hand, got zero aircraft on all six tiles, and nearly reported a fleet-wide
  # outage -- it was a 401, because I had sent X-Blip-Key without X-Blip-Device.
  # A refusal read as an empty sky is precisely the bug class this section
  # exists to catch, and counting before validating would have built it in.
  ac="$(printf '%s' "$body" | grep -oE '"a":\[.*' | grep -oE '\[\[|\],\[' | grep -c . || true)"
  chain_ac_total=$((chain_ac_total + ${ac:-0}))
  [ "${ac:-0}" -gt 0 ] && chain_ac_tiles=$((chain_ac_tiles+1))
  chain_ok=$((chain_ok+1))
  age=$(( $(date -u +%s) - pt ))
  # A SMALL NEGATIVE AGE IS CLOCK SKEW, NOT A DEFECT. `age` subtracts the
  # upstream's own timestamp from THIS workstation's clock, and those are two
  # independent NTP-disciplined machines -- so a tile fetched the instant it was
  # produced can legitimately land a second or two in the "future".
  #
  # Observed 2026-08-20 on the first run after six days dark: six fresh MISS
  # tiles came back 0,0,1,1,1,-1. The -1 failed, and the run reported the only
  # production check we have as broken over a one-second difference between
  # adsb.fi's clock and this laptop's.
  #
  # That is the muted-alarm failure mode: a check that fires for a reason
  # unrelated to what it watches gets ignored, and then it watches nothing. The
  # tolerance is deliberately SMALL -- a large negative still fails, because a
  # timestamp far in the future is a real signal (a bogus upstream `now`, or a
  # feed replaying old data with a forward-stamped clock).
  SKEW_TOLERANCE_S=5
  if [ "$age" -gt "$MAX_AGE_S" ]; then
    printf '  %-16s HTTP %-4s upstream=%-12s cache=%-6s age=%-4ss FAIL (stale)\n' "$tlat,$tlon" "$st" "${up:-none}" "${ch:-none}" "$age"
    chain_fail=$((chain_fail+1))
  elif [ "$age" -lt "-$SKEW_TOLERANCE_S" ]; then
    # Named separately because "stale" is the WRONG WORD for a future timestamp,
    # and reading it cost real time: it sends you looking for an old tile when
    # the condition is the opposite one.
    printf '  %-16s HTTP %-4s upstream=%-12s cache=%-6s age=%-4ss FAIL (timestamp in the future, beyond %ss skew tolerance)\n' "$tlat,$tlon" "$st" "${up:-none}" "${ch:-none}" "$age" "$SKEW_TOLERANCE_S"
    chain_fail=$((chain_fail+1))
  else
    printf '  %-16s HTTP %-4s upstream=%-12s cache=%-6s age=%-4ss ok\n' "$tlat,$tlon" "$st" "${up:-none}" "${ch:-none}" "$age"
  fi
  case " $CHAIN_UPSTREAMS " in *" ${up:-none} "*) ;; *) CHAIN_UPSTREAMS="$CHAIN_UPSTREAMS ${up:-none}" ;; esac
done
# shellcheck disable=SC2086
CHAIN_DISTINCT="$(printf '%s\n' $CHAIN_UPSTREAMS | grep -c .)"
# ---------------------------------------------------------------------------
# THE SKY MUST NOT BE EMPTY.
#
# Everything above passes on a feed returning ZERO AIRCRAFT: the tiles were
# fetched with limit=1 and only the picture TIMESTAMP was read, so a throttled
# or broken upstream answering 200 with an empty array looked identical to a
# working one. That is the failure that hid adsb.lol routeset for seven weeks,
# and the one CLAUDE.md already records for anonymous adsb.lol calls, where a
# throttled 200 with ac:[] reads as an empty sky.
#
# ASSERTED ON THE TOTAL, NOT PER TILE, deliberately. The six tiles span every
# time zone on purpose, so at any UTC hour some are legitimately quiet.
# Measured 2026-08-25 18:10 UTC:
#
#   Heathrow 34   JFK 50   LAX 50   Zurich 12   Tokyo 1   Sydney 2
#
# Tokyo and Sydney were at 03:10 and 04:10 local. A per-tile floor fails on both,
# and an alarm that fires for a reason unrelated to what it watches gets ignored
# -- and then it watches nothing.
#
# The floor is 10 against a measured 149, and is NOT tuned to that margin: the
# failure being caught serves NOTHING, which reads 0. Anything between 1 and 9
# across six major metros already deserves a look.
#
# The second condition stops one busy tile masking five dead ones.
#
# Force the failing branch to check this gate still works:  CHAIN_AC_FLOOR=99999
# ---------------------------------------------------------------------------
CHAIN_AC_FLOOR=${CHAIN_AC_FLOOR:-10}
printf 'aircraft seen: %d across %d tiles, %d tiles non-empty (floor %d, need >=2 non-empty)\n' \
  "$chain_ac_total" "$chain_n" "$chain_ac_tiles" "$CHAIN_AC_FLOOR"
if [ "$chain_ok" -lt 2 ]; then
  printf 'RESULT: FAIL -- CANNOT JUDGE THE SKY: only %d of %d tiles returned a\n' \
    "$chain_ok" "$chain_n"
  printf '        well-formed picture. That is a refusal or a transport fault, NOT an\n'
  printf '        empty sky -- read the per-tile HTTP codes above. A probe reporting\n'
  printf '        absence must first prove it can observe presence.\n'
  fail=$((fail+1))
elif [ "$chain_ac_total" -lt "$CHAIN_AC_FLOOR" ] || [ "$chain_ac_tiles" -lt 2 ]; then
  printf 'RESULT: FAIL -- the feed is serving an EMPTY SKY (%d aircraft across %d tiles).\n' \
    "$chain_ac_total" "$chain_n"
  printf '        The timestamps above may look perfectly fresh. That is the point:\n'
  printf '        a throttled upstream answers 200, an empty array, and a current clock.\n'
  fail=$((fail+1))
fi

printf 'relays seen across %d tiles:%s (%s distinct)\n' "$chain_n" "$CHAIN_UPSTREAMS" "$CHAIN_DISTINCT"
# The verdict lives in chain-verdict.sh (graded by chain-verdict.selftest.sh in CI). In RELAY mode it is the rule
# this block always had, word for word: two distinct relays, or FAIL. In DATA mode (adsb.fi's paid Data API, read
# from /healthz's adsb_fi row) one source is the design, so the question becomes: did adsb_fi answer every tile?
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/chain-verdict.sh"
CHAIN_MODE="$(chain_mode "$HEALTH_BODY")"
printf 'mode, from /healthz: %s\n' "$CHAIN_MODE"
if chain_verdict "$CHAIN_MODE" "$chain_fail" "$chain_n" "$CHAIN_UPSTREAMS"; then
  pass=$((pass+1))
else
  fail=$((fail+1))
fi

# 2c. ENRICH ON A FIXED HEX. Section 2's row follows the sky and grades the status only, so a deploy's before-run and
#     after-run can enrich different aircraft, and a grader can then only call them "not comparable". 2c asks ONE hex
#     in both runs and grades the ANSWER, with a control that must read NOT FOUND from the body. The hex is
#     SMOKE_FIXED_HEX when the deploy runner hands over the hex the before-run's "2c hex:" line printed, else this
#     run's T1 hex; the row names carry the hex only. The verdicts and their reasons live in enrich-fixed-verdict.sh,
#     graded by enrich-fixed-verdict.selftest.sh in CI. Bodies go to files and are never printed: only statuses, v, r,
#     t, tn, pk and p reach the output, never op.
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/enrich-fixed-verdict.sh"
EF_PICK="$(enrich_fixed_hex "${SMOKE_FIXED_HEX:-}" "${HEX:-}")"
case "$EF_PICK" in
  REFUSED*)
    skip "2c /v1/enrich (fixed hex)" "SMOKE_FIXED_HEX is not 6 lowercase hex digits (its length is ${EF_PICK#REFUSED }), so no 2c request was made. The runner's handoff is broken: fix it, then re-run." ;;
  NONE*)
    skip "2c /v1/enrich (fixed hex)" "${EF_PICK#NONE }, so 2c has no hex and made no request." ;;
  *)
    EF_HEX="${EF_PICK%% *}"
    EF_SRC="${EF_PICK#* }"; [ "$EF_SRC" = "T1" ] && EF_SRC="this run's T1"
    printf '\n2c hex: %s (source: %s)\n' "$EF_HEX" "$EF_SRC"
    EF_DIR="$(mktemp -d)"
    ef_row() {   # <name> <http status> <verdict line>: one row, counted like every other
      printf '\n===== %s =====\nHTTP %s\nRESULT: %s\n' "$1" "$2" "$3"
      case "$3" in PASS*) pass=$((pass+1)) ;; *) fail=$((fail+1)) ;; esac
    }
    EF_S0="$(curl -s --max-time 25 -o "$EF_DIR/e0" -w '%{http_code}' "${AUTH[@]}" "$BASE/v1/enrich/$EF_HEX")"
    ef_row "2c-E0 /v1/enrich/$EF_HEX" "$EF_S0" "$(enrich_fixed_row "$EF_S0" "$EF_DIR/e0")"
    EF_S6="$(curl -s --max-time 25 -o "$EF_DIR/e6" -w '%{http_code}' "${AUTH[@]}" \
      -H "X-Blip-FW: 6" -H "X-Blip-Model: s3-128" "$BASE/v1/enrich/$EF_HEX")"
    ef_row "2c-E6 /v1/enrich/$EF_HEX (FW 6, s3-128)" "$EF_S6" "$(enrich_fixed_row "$EF_S6" "$EF_DIR/e6")"
    EF_S7="$(curl -s --max-time 25 -o "$EF_DIR/e7" -w '%{http_code}' "${AUTH[@]}" \
      -H "X-Blip-FW: 7" -H "X-Blip-Model: s3-128" "$BASE/v1/enrich/$EF_HEX")"
    ef_row "2c-E7 /v1/enrich/$EF_HEX (FW 7, s3-128)" "$EF_S7" "$(enrich_fixed_row "$EF_S7" "$EF_DIR/e7")"
    EF_SK="$(curl -s --max-time 25 -o "$EF_DIR/k" -w '%{http_code}' "${AUTH[@]}" "$BASE/v1/enrich/~$EF_HEX")"
    ef_row "2c-K /v1/enrich/~$EF_HEX (control: must read NOT FOUND)" "$EF_SK" "$(enrich_fixed_control "$EF_SK" "$EF_DIR/k")"
    enrich_fixed_answer "$EF_HEX" "$EF_DIR/e0" "$EF_DIR/e6" "$EF_DIR/e7"
    rm -rf "$EF_DIR"
    ;;
esac

# 3. config for every model slug the firmware can send (variant::SLUG values).
#    Note s3-128 / s3-175-amoled have no MODEL_DEFAULTS row -- they resolve to the
#    BASE config, which is correct, not a miss.
for slug in s3-146 s3-21 s3-128 c3-128 s3-175-amoled; do
  hit "/v1/config (model=$slug)" 200 \
    "${AUTH[@]}" -H "X-Blip-Model: $slug" "$BASE/v1/config"
done

# 4. a seeded type photo. The photo key is only discoverable through an enrich
#    (the device never guesses one), so fetch the pointer exactly the way a device
#    does: enrich a live hex, read `p`, then GET it.
P=""
if [ -n "${HEX:-}" ]; then
  P="$(curl -s --max-time 25 "${AUTH[@]}" "$BASE/v1/enrich/$HEX" | grep -oE '"p":"[^"]+"' | head -1 | cut -d'"' -f4)"
fi
if [ -n "$P" ]; then
  # `asset`, not `hit`: the body is a JPEG and must not reach a terminal, and the
  # old call passed --write-out to hit() to suppress it -- which overrode hit's own
  # -w and left `status` holding "image/jpeg 1249 bytes". It could never equal 200,
  # so this check reported FAIL for a photo the Worker was serving perfectly. It
  # had never actually run before 2026-08-08 (no live hex, so it always SKIPPED),
  # which is how a check that cannot pass survived this long.
  asset "/v1/photo (via enrich pointer $P)" "image/" "$BASE$P" "${AUTH[@]}"
elif [ -n "${HEX:-}" ]; then
  skip "/v1/photo" "live hex $HEX resolved no photo pointer (that type has no stock photo). Not a failure -- but /v1/photo went untested."
else
  skip "/v1/photo" "no live hex available, so the pointer could not be resolved. /v1/photo went UNTESTED."
fi

# 4b. THE FULL-BLEED PHOTO GATE (#209). The proxy hands a device a photo PATH and
#     the device fetches whatever it is given, so the choice of artifact is made
#     here and nowhere else. Firmware up to FW 6 draws into a fixed 150x100 slot
#     with a drawJpg call that CLIPS rather than scales: hand one of those a 240
#     square and it renders the top-left corner of the image, on every card, with
#     a 200 on the wire and nothing in any log.
#
#     Status is therefore useless as a check here -- both variants 200 -- and so
#     is the blob key, which is opaque. This asserts the DIMENSIONS OF THE PIXELS
#     ACTUALLY SERVED, because the only difference that matters is invisible in
#     every other signal. Both directions are pinned: new firmware must get 240,
#     and old firmware must STILL get 150x100, which is the half that protects
#     every device already in the field.
#
#     Observed on the bench 2026-08-10, and the reason this check exists: square
#     blobs were being written under keys the serving validator rejected, so the
#     proxy silently fell back to rectangles for everyone. Nothing failed. It just
#     quietly did not work.

# jpeg_dims <file> -- "WxH" from the first SOF marker, or "unknown". Pure bash +
# od so the script keeps its only dependency on curl. Scans a bounded prefix:
# the SOF sits within the first few hundred bytes of a baseline JPEG, and walking
# 12 KB of hex a byte at a time in bash is slow enough to notice.
jpeg_dims() {
  local hex i m len
  hex="$(od -An -v -tx1 "$1" 2>/dev/null | tr -d ' \n')"
  len=${#hex}
  [ "$len" -gt 4000 ] && len=4000
  for (( i=0; i<len-18; i+=2 )); do
    if [ "${hex:$i:2}" = "ff" ]; then
      m="${hex:$((i+2)):2}"
      case "$m" in
        c0|c1|c2)
          printf '%dx%d' $((16#${hex:$((i+14)):4})) $((16#${hex:$((i+10)):4}))
          return ;;
      esac
    fi
  done
  printf 'unknown'
}

# variant_photo <hex> <fw> <model> -- the photo path the proxy hands that device,
# or "". The hex is a PARAMETER and not the ambient $HEX: the caller below probes
# several candidates, and `VAR=x somefunc` leaks or restores VAR depending on
# whether bash is in POSIX mode, so relying on it would make this gate's target
# depend on how the script was invoked.
variant_photo() {
  curl -s --max-time 25 "${AUTH[@]}" \
    -H "X-Blip-FW: $2" -H "X-Blip-Model: $3" \
    "$BASE/v1/enrich/$1" | grep -oE '"p":"[^"]+"' | head -1 | cut -d'"' -f4
}

# WHICH hex this gate runs against is not a detail. It used to take the single
# first row of the blips response, so whether the most important check in this
# file executed at all was decided by which aircraft happened to be closest to
# Bend -- and a typeless airframe, an SH36 or a C152 all resolve no photo. A
# survey of 14 live hexes on 2026-08-10 found 3 of them in that state, so the
# gate was skipping roughly a fifth of runs for a reason that had nothing to do
# with the thing it tests.
#
# So it SEARCHES the response instead of accepting its first row: walk the live
# hexes until one resolves a photo. Still real traffic through the real path --
# no synthetic fixture that could drift away from what devices actually ask for
# -- but coverage no longer depends on the order aircraft happen to be in.
GATE_HEX=""; P_OLD=""; P_NEW=""; TRIED=0
for CAND in $HEX_CANDIDATES; do
  TRIED=$((TRIED+1))
  CAND_P="$(variant_photo "$CAND" 6 s3-128)"
  if [ -n "$CAND_P" ]; then
    GATE_HEX="$CAND"
    P_OLD="$CAND_P"
    P_NEW="$(variant_photo "$CAND" 7 s3-128)"
    break
  fi
done

printf '\n===== /v1/enrich photo variant gate (FW 6 vs FW 7) =====\n'
if [ -z "$GATE_HEX" ]; then
  if [ "$TRIED" = "0" ]; then
    skip "photo variant gate" "no live hex available at all. The FW-gated photo variant went UNTESTED in production."
  else
    # Distinct from "no traffic", and worth its own wording: aircraft WERE overhead
    # and not one of them resolved a photo. With 213 types in the library that is
    # improbable enough to be worth looking at, but it is not provably a fault --
    # a quiet field can legitimately hold nothing but unphotographed types -- so it
    # reports as skipped with the count, not as a pass and not as a failure.
    skip "photo variant gate" "tried all $TRIED live hexes and none resolved a photo. Not provably a fault, but with 213 types ingested it is worth checking the library rather than assuming a quiet sky."
  fi
else
  printf 'gate hex: %s (row %d of the live response -- the first with a photo)\n' "$GATE_HEX" "$TRIED"
  printf 'FW 6 -> %s\n' "${P_OLD:-<none>}"
  printf 'FW 7 -> %s\n' "${P_NEW:-<none>}"

  TMP_OLD="$(mktemp)"; TMP_NEW="$(mktemp)"
  curl -s --max-time 25 "${AUTH[@]}" -o "$TMP_OLD" "$BASE$P_OLD"
  D_OLD="$(jpeg_dims "$TMP_OLD")"
  printf 'FW 6 pixels: %s (must be 150x100 -- this is what the field runs)\n' "$D_OLD"

  if [ "$D_OLD" = "150x100" ]; then
    printf 'RESULT: PASS\n'; pass=$((pass+1))
  else
    printf 'RESULT: FAIL -- fielded firmware would clip this to its top-left corner\n'; fail=$((fail+1))
  fi

  # A missing square is a legitimate state mid-ingest: the proxy serves NO photo
  # rather than a rectangle it cannot place, and the card shows its silhouette.
  # Report it as SKIPPED, never as PASS -- "the gate did nothing" and "the gate
  # worked" must not print the same word.
  if [ -z "$P_NEW" ]; then
    skip "photo variant gate (FW 7 square)" "no square ingested for this type yet; proxy correctly served no photo rather than a rectangle. The FW 7 half went UNTESTED."
  else
    curl -s --max-time 25 "${AUTH[@]}" -o "$TMP_NEW" "$BASE$P_NEW"
    D_NEW="$(jpeg_dims "$TMP_NEW")"
    printf 'FW 7 pixels: %s (must be square, and NOT the same blob as FW 6)\n' "$D_NEW"
    case "$D_NEW" in
      240x240|412x412|480x480) sq=1 ;;
      *) sq=0 ;;
    esac
    if [ "$sq" = "1" ] && [ "$P_NEW" != "$P_OLD" ]; then
      printf 'RESULT: PASS\n'; pass=$((pass+1))
    else
      printf 'RESULT: FAIL -- full-bleed firmware is not being served a square\n'; fail=$((fail+1))
    fi
  fi
  rm -f "$TMP_OLD" "$TMP_NEW"
fi

# 5. THE PUBLIC WEB SURFACE. Everything below is unauthenticated -- it needs no
#    key and is what a customer's browser actually loads. None of it was checked
#    here before; see the two silent failures named in the header.

# Public, so it works regardless of auth -- proves the photo library rendered at
# ingest. Deliberately its OWN check rather than a stand-in for /v1/photo: passing
# this while /v1/photo was skipped must not read as "the photo path works".
#
# Also a LICENCE OBLIGATION, not a nicety: the stock photos are CC-BY, and the
# attribution they require is this page. If it stops serving, the photos on every
# device in the field are being used out of compliance.
contains "/credits (public; photo library + CC-BY attribution)" 200 "Blipscope credits" "$BASE/credits"

# The weather radar's attribution (docs/wx-server.md, N1-N4). /wx serves crops derived from NOAA MRMS, so the
# credits page must say so, in exactly these bytes: the template holds them on one line with no markup inside.
contains "/credits carries the NOAA MRMS line" 200 \
  "Weather radar derived from NOAA MRMS data. Not endorsed by NOAA." "$BASE/credits"

# OPERA's CC BY 4.0 attribution (docs/wx-opuk.md M5), before /wx serves opuk anywhere: the same bytes as the
# template, on one line with no markup inside (the degree sign as &deg;, so the bytes are ASCII).
contains "/credits carries the OPERA line" 200 \
  "Weather radar outside the US: EUMETNET OPERA CIRRUS maximum-reflectivity composite, created by Meteo France, licensed under CC BY 4.0 (https://creativecommons.org/licenses/by/4.0/). Reprojected to a 0.01&deg; grid and binned to 5 dBZ steps by Valar Systems. Not endorsed by EUMETNET." "$BASE/credits"

# The basemap's attribution (docs/basemap-attribution.md; renderCreditsHtml in proxy/src/photolicense.ts): the four US
# government sources, the terrain and SRTM's notice (its bytes after the copyright sign, so this file stays ASCII).
# Production has carried them since a deploy took D3's code; nothing checked them until 2026-11-25 (docs/basemap-deploy.md,
# Q-D3b). test/smoke-credits.test.ts reads these lines and the template, so a needle cannot drift from the page.
contains "/credits carries the basemap's TIGER/Line line" 200 "TIGER/Line 2024" "$BASE/credits"
contains "/credits carries the basemap's Gazetteer and SUB-EST2024 line" 200 "Gazetteer and SUB-EST2024" "$BASE/credits"
contains "/credits carries the basemap's GNIS line" 200 "USGS GNIS Domestic Names" "$BASE/credits"
contains "/credits carries the basemap's terrain line" 200 "Basemap terrain from AWS Terrain Tiles (Terrarium, zoom 9)." "$BASE/credits"
contains "/credits carries the basemap's SRTM notice" 200 "COPYRIGHT 2000 BY THE UNITED STATES GOVERNMENT. NO COPYRIGHT CLAIMED UNDER TITLE 17 U.S.C." "$BASE/credits"

# The self-hosted webfonts. Requested BY PATH rather than scraped out of the page
# so this still fails loudly if the page stops asking for them (which would mean
# the page changed, not that the fonts are fine).
for font in inter mono grotesk; do
  asset "/fonts/$font.woff2 (self-hosted webfont)" "font/woff2" "$BASE/fonts/$font.woff2"
done

# The leaderboard page and its JSON, at the CURRENT edition-namespaced paths.
# Markers: the page's <title>, and the scoring version in the JSON -- a board
# served with the wrong scoring model is a correctness bug the status hides.
contains "/blipscope/leaderboard (page)" 200 "Blipscope Spotting Leaderboard" \
  "$BASE/blipscope/leaderboard"
contains "/blipscope/leaderboard.json (data)" 200 '"scoring":"claims-v2"' \
  "$BASE/blipscope/leaderboard.json"

# The deprecated path must keep 301ing to the namespaced one. Retire this check
# only when the redirect itself is retired -- see "When the aliases can be
# deleted" in docs/web-url-convention.md.
redirects_to "/leaderboard -> /blipscope/leaderboard (301 kept alive)" \
  "$BASE/blipscope/leaderboard" "$BASE/leaderboard"

# The edition hub and the Blipscope support page. The root answered 404 with a
# JSON error object until these shipped, so anyone who trimmed a path -- or
# followed the store's redirect -- landed on a machine error.
contains "/ (edition hub)" 200 "Valar Scopes" "$BASE/"
contains "/blipscope/support (support page)" 200 "Blipscope Support" "$BASE/blipscope/support"

# The support page is where the STORE sends buyers, so it is the one page whose
# absence a customer notices before we do. Checked as its own line rather than
# folded into the check above: the destination of an external redirect we do not
# control deserves to fail by name.
contains "/blipscope/support (Shopify redirect destination)" 200 "Still stuck" \
  "$BASE/blipscope/support"

# The support page's TEXT against the repo's own file (scripts/check-support-text.mjs): every line changed since the
# commit production ran BEFORE this deploy is live, no retired privacy claim is back, and the freeze phrase and the site
# links match. COUNTED. It needs SMOKE_SUPPORT_BASE, that earlier commit (D4's D0 before-run and S4-9 pass P0); without
# it, one SKIPPED row, because "which lines changed" has no answer. Read at least 300 s after a deploy: the page carries
# a 300 s cache (staticPage), and a stale page reads like a FAIL. Offline, `--serve-rev <base>` computes the before-run.
if [ -n "${SMOKE_SUPPORT_BASE:-}" ]; then
  ST_OUT="$(node "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/check-support-text.mjs" --base "$SMOKE_SUPPORT_BASE" --url "$BASE/blipscope/support" 2>&1)"; ST_RC=$?
  printf '\n===== /blipscope/support text vs the repo (base %s) =====\n%s\n' "${SMOKE_SUPPORT_BASE:0:12}" "$ST_OUT"
  if [ "$ST_RC" -eq 0 ]; then printf 'RESULT: PASS\n'; pass=$((pass+1)); else printf 'RESULT: FAIL (exit %s)\n' "$ST_RC"; fail=$((fail+1)); fi
else
  skip "/blipscope/support text vs the repo" "SMOKE_SUPPORT_BASE is not set (the commit production ran before this deploy), so no changed lines can be named"
fi

# NO /missileer/support CHECK, and deliberately not a skip() either. Missileer is
# still in development and does not need a support page yet, so there is nothing
# here that went unverified -- counting it as SKIPPED would inflate the skip tally
# and dilute the summary's "skipped checks did NOT run" warning, which has to keep
# meaning "something we should have checked, and didn't".
#
# When that page ships it lands in valar-eam-feed (this Worker proxies the whole
# /missileer/* prefix to that origin), and the check belongs here in the same
# change as the hub link -- which test/pages.test.ts asserts is currently absent,
# so the page and the link cannot drift apart.

# ---- device enrollment (docs/device-enrollment.md) --------------------------
#
# WHY THE URLS ARE EXTRACTED FROM THE FIRMWARE AND NOT TYPED HERE. Enrollment
# first shipped with the device popup opening scopes.valarsystems.com/enroll
# while the Worker routed only /blipscope/enroll -- a 404 sitting behind sixteen
# passing tests, because every test requested the path the tests had picked.
# Transcribing the URL into this file would reproduce that mistake exactly one
# layer further out. So this reads the strings out of the firmware source and
# fetches each one: the artifact, not the intent.
#
# Redirects are FOLLOWED here, unlike the leaderboard check above, because the
# question is "does what the device tells a customer to type reach the page" --
# a question about the whole hop chain. The 301 itself is pinned in
# proxy/test/enroll.test.ts.
CFG_SRC="$(git rev-parse --show-toplevel 2>/dev/null)/src/ConfigurationWebServer.cpp"
if [ -r "$CFG_SRC" ]; then
  # Only the ENROL paths: the firmware also names /blipscope/locate (v15), a different
  # page with its own check below -- sweeping it in here would demand the enrol page's
  # marker from it and fail a correct deploy.
  ALL_PATHS="$(grep -oE 'scopes\.valarsystems\.com/[A-Za-z0-9/_.-]*' "$CFG_SRC" \
                  | sed 's|^scopes\.valarsystems\.com||' | sort -u)"
  ENROLL_PATHS="$(printf '%s\n' "$ALL_PATHS" | grep -E 'enroll' || true)"
  LOCATE_PATHS="$(printf '%s\n' "$ALL_PATHS" | grep -E '/locate$' || true)"
  if [ -z "$ENROLL_PATHS" ]; then
    printf '\n===== enrol URLs found in firmware =====\n'
    printf 'expect at least one scopes.valarsystems.com/... in %s\n' "${CFG_SRC##*/}"
    printf 'got    none -- either the config page stopped offering enrollment,\n'
    printf '       or this pattern stopped matching it. Both are worth knowing.\n'
    printf 'RESULT: FAIL\n'; fail=$((fail+1))
  fi
  for p in $ENROLL_PATHS; do
    body="$(curl -sL -w $'\n%{http_code}' --max-time 25 "$BASE$p?id=a1b2c3d4e5f6a7b8")"
    status="${body##*$'\n'}"; body="${body%$'\n'*}"
    printf '\n===== firmware enrol URL %s (followed) =====\n' "$p"
    printf 'expect HTTP 200 and the enrol page\n'
    case "$body" in
      *"Verify your device"*) marker=1 ;;
      *) marker=0 ;;
    esac
    printf 'got    HTTP %s, page marker %s\n' "$status" \
      "$([ "$marker" = 1 ] && echo present || echo MISSING)"
    if [ "$status" = "200" ] && [ "$marker" = "1" ]; then
      printf 'RESULT: PASS\n'; pass=$((pass+1))
    else
      printf -- '--- first 400 bytes ---\n%.400s\n' "$body"
      printf 'RESULT: FAIL\n'; fail=$((fail+1))
    fi
  done
  # "Use my location" (v15 item 5): the helper the config page opens, fetched by the
  # firmware's OWN string. 200, the page, and a CSP whose default-src is 'none' -- the
  # header that keeps the position from leaving the browser in any subresource.
  if [ -z "$LOCATE_PATHS" ]; then
    printf '\n===== locate URL found in firmware =====\n'
    printf 'expect scopes.valarsystems.com/blipscope/locate in %s\n' "${CFG_SRC##*/}"
    printf 'got    none -- the button is gone, or this pattern stopped matching it\n'
    printf 'RESULT: FAIL\n'; fail=$((fail+1))
  fi
  for p in $LOCATE_PATHS; do
    hdrs="$(curl -s -D - -o /dev/null --max-time 25 "$BASE$p?o=http%3A%2F%2Fblipscope.local")"
    body="$(curl -s --max-time 25 "$BASE$p?o=http%3A%2F%2Fblipscope.local")"
    status="$(printf '%s' "$hdrs" | head -1 | grep -oE ' [0-9]{3}' | tr -d ' ')"
    csp="$(printf '%s' "$hdrs" | grep -i '^content-security-policy:' | tr -d '\r')"
    printf '\n===== firmware locate URL %s =====\n' "$p"
    printf "expect HTTP 200, the locate page, and default-src 'none' in the CSP\n"
    case "$body" in *"Use my location"*) marker=1 ;; *) marker=0 ;; esac
    case "$csp" in *"default-src 'none'"*) cspok=1 ;; *) cspok=0 ;; esac
    printf 'got    HTTP %s, page marker %s, CSP %s\n' "$status" \
      "$([ "$marker" = 1 ] && echo present || echo MISSING)" "$([ "$cspok" = 1 ] && echo ok || echo MISSING)"
    if [ "$status" = "200" ] && [ "$marker" = "1" ] && [ "$cspok" = "1" ]; then
      printf 'RESULT: PASS\n'; pass=$((pass+1))
    else
      printf -- '--- CSP: %s\n' "$csp"
      printf 'RESULT: FAIL\n'; fail=$((fail+1))
    fi
  done
else
  printf '\n===== firmware enrol URLs =====\nRESULT: SKIP (no checkout: %s)\n' "$CFG_SRC"
  skipped=$((skipped+1))
fi

# THE SITEKEY REACHED THE MARKUP. An unset TURNSTILE_SITEKEY renders the page in
# its "cannot verify" state, which is indistinguishable from a blocked network --
# so without this check a deployment missing the binding looks like a customer
# ISP problem. Turnstile sitekeys start "0x"; an empty attribute cannot match.
contains "enrol page carries a real sitekey (TURNSTILE_SITEKEY is bound)" 200 \
  'data-sitekey="0x' "$BASE/blipscope/enroll?id=a1b2c3d4e5f6a7b8"

# ---- provisioning mint (docs/provisioning-mint.md) ----------------------------
#
# The path is read out of the BENCH's own client (scripts/provision_one.py), for
# the same reason the enrol URLs are read out of the firmware: a path typed here
# would be the test's assumption, not the contract. No token is sent, so nothing
# is minted; what is proven is that the route exists and refuses (403), and that
# it is POST-only (a GET is 405, never a page).
PROV_SRC="$(git rev-parse --show-toplevel 2>/dev/null)/scripts/provision_one.py"
MINT_PATH="$( [ -r "$PROV_SRC" ] && grep -oE '^MINT_PATH = "[^"]+"' "$PROV_SRC" | sed -E 's/.*"([^"]+)"/\1/' )"
if [ -n "$MINT_PATH" ]; then
  code="$(curl -s -o /dev/null -w '%{http_code}' --max-time 25 -X POST -H 'Content-Type: application/json' \
          --data '{"mac":"02:00:00:00:00:01"}' "$BASE$MINT_PATH")"
  printf '\n===== bench mint path %s, POST with NO token =====\nexpect HTTP 403\ngot    HTTP %s\n' "$MINT_PATH" "$code"
  if [ "$code" = "403" ]; then printf 'RESULT: PASS\n'; pass=$((pass+1)); else printf 'RESULT: FAIL\n'; fail=$((fail+1)); fi
  code="$(curl -s -o /dev/null -w '%{http_code}' --max-time 25 "$BASE$MINT_PATH")"
  printf '\n===== bench mint path %s, GET =====\nexpect HTTP 405\ngot    HTTP %s\n' "$MINT_PATH" "$code"
  if [ "$code" = "405" ]; then printf 'RESULT: PASS\n'; pass=$((pass+1)); else printf 'RESULT: FAIL\n'; fail=$((fail+1)); fi
else
  printf '\n===== bench mint path =====\nexpect MINT_PATH in scripts/provision_one.py\nRESULT: FAIL (not found -- the bench client moved, or this pattern stopped matching)\n'
  fail=$((fail+1))
fi

# NO SOLVE, NO KEY -- asserted against production, with a token that cannot pass.
#
# This is also the only thing that proves BOTH secrets are actually on the
# deployment: handleEnroll answers 503 not_configured when DEVICE_KEY_SECRET or
# TURNSTILE_SECRET_KEY is missing, so a 403 here means the endpoint got as far as
# asking Cloudflare and was told no. A 503 would mean the gate is not running at
# all, which is exactly the state that looks fine until someone tries to enroll.
enroll_post() {
  local name="$1" want="$2" marker="$3" payload="$4"
  local body status ok
  body="$(curl -s -w $'\n%{http_code}' --max-time 25 -X POST \
          -H 'content-type: application/json' -d "$payload" "$BASE/blipscope/enroll")"
  status="${body##*$'\n'}"; body="${body%$'\n'*}"
  case "$body" in *"$marker"*) ok=1 ;; *) ok=0 ;; esac
  printf '\n===== %s =====\n' "$name"
  printf 'expect HTTP %s containing %s\n' "$want" "$marker"
  printf 'got    HTTP %s / %s\n' "$status" "$body"
  # A key in the body is the one outcome that must never happen here, whatever
  # the status says -- checked separately so a 200 with a key can never be read
  # as a passing status code.
  case "$body" in
    *'"key"'*) printf 'FATAL: a key was returned without a solve.\n'; ok=0 ;;
  esac
  if [ "$status" = "$want" ] && [ "$ok" = "1" ]; then
    printf 'RESULT: PASS\n'; pass=$((pass+1))
  else
    printf 'RESULT: FAIL\n'; fail=$((fail+1))
  fi
}
# THE PROBE ID IS RANDOM, generated here and never committed (docs/smoke-enroll-check.md). A committed id has
# to sit on scripts/device-id-allowlist.txt, and production refuses every listed id BEFORE the Turnstile gate this
# check is about (proxy/src/enroll.ts, refusesFakeId) -- so the fixed id that used to be here answered
# fake_device_id on every production run from 2026-09-23 (e4c768a) until this fix. A random, unregistered id
# passes the shape check and the fake-id refusal and reaches the gate. That path writes nothing: the ledger and
# the day counter are written only after a solve verifies. It costs one Turnstile siteverify call.
# SMOKE_ENROLL_ID / SMOKE_ENROLL_TOKEN exist ONLY to rehearse the check red (S-E1: the old fixed id; S-E2: an
# empty token). Unset, the check uses a fresh random id and the unsolved token.
SMOKE_ALLOWLIST="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../../scripts/device-id-allowlist.txt"
enroll_probe_id() {
  local id tries=0
  while [ "$tries" -lt 5 ]; do
    id="$(od -An -N8 -tx1 /dev/urandom | tr -d ' \n')"
    if [ "${#id}" -eq 16 ] && ! grep -qix "$id" "$SMOKE_ALLOWLIST" 2>/dev/null; then printf '%s' "$id"; return 0; fi
    tries=$((tries+1))
  done
  return 1
}
if [ -n "${SMOKE_ENROLL_ID:-}" ]; then ENROLL_ID="$SMOKE_ENROLL_ID"; else ENROLL_ID="$(enroll_probe_id)"; fi
ENROLL_TOKEN="${SMOKE_ENROLL_TOKEN-not-a-real-solve}"
if [ "${#ENROLL_ID}" -ne 16 ]; then
  printf '\n===== enroll POST, unsolved token =====\nRESULT: FAIL -- no probe id could be generated (od /dev/urandom)\n'; fail=$((fail+1))
else
  [ -f "$SMOKE_ALLOWLIST" ] || printf 'note: %s not found; the probe id was not screened against the fake allowlist\n' "$SMOKE_ALLOWLIST"
  enroll_post "enroll POST, unsolved token -> 403 (both secrets bound, gate live; random probe id)" \
    403 '"unverified"' "{\"id\":\"$ENROLL_ID\",\"token\":\"$ENROLL_TOKEN\"}"
fi
enroll_post "enroll POST, malformed id -> 400 (id shape checked before anything)" \
  400 '"bad_request"' '{"id":"../../etc","token":"not-a-real-solve"}'

# =============================================================================
# THE ROUTE SOURCE
#
# The adsb.lol /api/0/routeset probe that lived here was DELETED at the cutover
# on 2026-08-26. Not disabled, not warned-down: the endpoint is no longer a
# dependency, so a check on it would report the health of something we do not
# use -- and a red line nobody can act on is how a whole suite gets ignored.
#
# What replaced it is stronger, because it asserts OUR data rather than a third
# party being up: routes come from our own CC0 mirror in KV (619,103 rt: keys,
# rule rev 3), and `npm run verify:routes` enumerates the entire namespace and
# diffs it per shard against the corpus, with a value assertion on top. The mirror's
# AGE is judged above, in the /healthz routes block (docs/route-mirror-age.md): until
# 2026-11 nothing read meta:routes, and the mirror sat 79 days old unremarked.
#
# The history stays, because it is the reason the mirror exists: routeset
# returned 201 Created with an EMPTY body from 2026-07-08 for seven weeks and
# nothing said so. Every route fell through to adsbdb, which we had no written
# permission to use commercially, while /healthz reported every upstream
# "closed" -- chain.ts records an alive-but-empty response as breaker SUCCESS,
# which is right for a breaker and exactly why a breaker cannot be the only
# check. The failure was in CONTENT, and only a content check could see it.
# =============================================================================


# The support page's links to our own site (scripts/check-support-links.mjs; its cases are graded by its --selftest in
# CI). INFORMATION ONLY, and deliberately not counted in PASS/FAIL/SKIPPED: the site is not the proxy, so a site outage
# must not turn a proxy deploy's smoke red. It is here so the person deploying SEES whether the support page links to a
# live page with the same terms. CI runs the same check only on a change to a link-bearing file.
printf '\n===== the support page links (valarscopes.com) =====\n'
SL_OUT="$(node "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/check-support-links.mjs" 2>&1)"; SL_RC=$?
printf '%s\n' "$SL_OUT"
case "$SL_RC" in
  0) SL_V="PASS" ;; 1) SL_V="FAILED" ;; 2) SL_V="BLIND" ;; 3) SL_V="OUTSIDE" ;; *) SL_V="ERROR (exit $SL_RC)" ;;
esac
printf 'RESULT: INFO -- %s (information only; not counted)\n' "$SL_V"

printf '\n================ SUMMARY ================\n'
printf 'PASS: %d   FAIL: %d   SKIPPED: %d\n' "$pass" "$fail" "$skipped"
if [ "$skipped" -gt 0 ]; then
  printf 'NOTE: skipped checks did NOT run. Do not read this as a clean pass.\n'
fi
[ "$fail" -eq 0 ] || exit 1

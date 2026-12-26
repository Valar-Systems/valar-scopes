#!/usr/bin/env bash
# The merge rule for all sessions (Q-M1, ruled 2026-11-06 ~04:22Z), for one approved PR, with the merge claim
# (docs/session-claims.md, ruled 2026-11-07):
#   0. the PR's own base must be the stated <base> (default main), which must exist on origin; otherwise refuse, before
#      any CI wait or claim (docs/merge-by-rule-base.md, ruled 2026-11-11: `gh pr merge` merges into the PR's own base,
#      so every read below is of that base -- this script once read main while merging elsewhere);
#   1. H = the base's head; H's CI must be FINISHED and GREEN, and ci-wait.sh's EXIT CODE says which (0 green, 1 red,
#      3 not finished, 4 a job of an unknown url shape, 2 the rig); every code but 0 refuses. H's CI is the base's OWN push CI: the push-event runs with head_sha == H and
#      head_branch == <base>, decided from those RUNS (all completed, the set stable over two reads 60 s apart, none
#      red) and tallied from their JOBS, so a release, tag-push or schedule run on H, or a check-run another workflow
#      posts into a push run's suite, neither passes nor blocks a merge (2026-11-19, REH-A's release run on main's head;
#      2026-11-21, photo-drift's posted check-run);
#   2. take the merge claim. Another session's claim means wait, polled, for at most 15 minutes, never race;
#   3. in the SAME command as the merge, re-read the base and merge only if it is still H (squash,
#      --match-head-commit = the approved head, no --admin);
#   4. afterwards: the squash's parent is H, and its tree equals merge-tree(H, PR head); the remote branch is KEPT, and read
#      back at the approved head (the owner's standing answer, 2026-12-21: merged branches are kept; nothing here deletes one);
#   5. release the claim, on every exit path.
# Any deviation stops with exit 1 and merges nothing further. "STOP: <base> moved to" means nothing merged.
#   BLIPSCOPE_SESSION=<name> bash scripts/merge-by-rule.sh <pr> <approved head, 12+ hex> <branch> [<base>, default main]
# MERGE_DRY=1 runs every read and check, waits on H's CI, prints what it would merge, and exits before the claim.
set -uo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"; G="git -C $ROOT"
# The first Python that actually runs: on Windows, `python3` can be the Store's stub, which fails every call (found by CL10).
claim_python() { local c; for c in python3 python; do command -v "$c" >/dev/null 2>&1 && "$c" -c 'import sys' >/dev/null 2>&1 && { echo "$c"; return 0; }; done; return 1; }
CLAIM_PY="$(claim_python)" || { echo "STOP: no working Python to read the merge claim with"; exit 1; }; CLAIM="$ROOT/scripts/session-claim.py"
PR="${1:-}"; WANT="${2:-}"; BR="${3:-}"; BASE="${4:-main}"
[ -n "$PR" ] && [ -n "$WANT" ] && [ -n "$BR" ] || { echo "usage: BLIPSCOPE_SESSION=<name> $0 <pr> <head> <branch> [<base>]" >&2; exit 2; }

TOOK=""
release_claim() { [ -n "$TOOK" ] && "$CLAIM_PY" "$CLAIM" release merge >/dev/null && echo "merge claim released"; TOOK=""; }
trap release_claim EXIT
take_claim() {
  local end=$(( $(date +%s) + ${MERGE_CLAIM_WAIT_S:-900} )) rc   # the selftest shortens the wait; nothing else sets it
  while :; do
    "$CLAIM_PY" "$CLAIM" take merge --covers "pr:$PR" --until +10m; rc=$?
    [ "$rc" -eq 0 ] && { TOOK=1; return 0; }
    [ "$rc" -eq 3 ] || { echo "STOP: the merge claim could not be taken (exit $rc)"; "$CLAIM_PY" "$CLAIM" show; return 1; }
    [ "$(date +%s)" -gt "$end" ] && { echo "STOP: another session held the merge claim for the whole wait"; "$CLAIM_PY" "$CLAIM" show; return 1; }
    sleep "${MERGE_CLAIM_POLL_S:-20}"
  done
}

# CL11's control only: take the claim and release it, without touching git or GitHub.
if [ -n "${MERGE_CLAIM_CHECK_ONLY:-}" ]; then
  take_claim || exit 1
  echo "merge claim: held for pr:$PR; MERGE_CLAIM_CHECK_ONLY, stopping here"
  exit 0
fi

$G fetch -q origin || exit 1
P="$($G rev-parse "origin/$BR")"; case "$P" in "$WANT"*) ;; *) echo "STOP: $BR is at ${P:0:12}, not the approved $WANT"; exit 1 ;; esac
# THE BASE, before any CI wait or claim (step 0 above): a plain branch name, present on origin, and the PR's own base.
case "$BASE" in ""|-*|*[!A-Za-z0-9._/-]*) echo "STOP: '$BASE' is not a branch name; nothing merged, no claim taken"; exit 1 ;; esac
[ -n "$($G ls-remote origin "refs/heads/$BASE")" ] || { echo "STOP: no branch $BASE on origin; nothing merged, no claim taken"; exit 1; }
PB="$(gh pr view "$PR" --repo Valar-Systems/valar-scopes --json baseRefName -q .baseRefName 2>&1)" || { echo "STOP: could not read #$PR's base ($PB); nothing merged, no claim taken"; exit 1; }
[ "$PB" = "$BASE" ] || { echo "STOP: #$PR's base is '$PB', not the stated '$BASE'; nothing merged, no claim taken"; exit 1; }
H="$($G ls-remote origin "refs/heads/$BASE" | cut -f1)"; echo "H ${H:0:12} ($BASE) at $(date -u +%H:%M:%SZ)"
OUT="$(bash "$ROOT/scripts/ci-wait.sh" "$H" 30 "$BASE")"; RC=$?; echo "$OUT" | head -4
[ "$RC" -eq 3 ] && { echo "STOP: H's CI did not finish"; exit 1; }
[ "$RC" -eq 4 ] && { echo "STOP: H's CI could not be read (ci-wait exit 4: a job of unknown shape)"; exit 1; }
[ "$RC" -eq 0 ] || { echo "STOP: H's CI has a failure (ci-wait exit $RC)"; exit 1; }
if [ -n "${MERGE_DRY:-}" ]; then echo "DRY: would take the merge claim and squash #$PR into $BASE at H ${H:0:12}; stopping here"; exit 0; fi
take_claim || exit 1
NOW="$($G ls-remote origin "refs/heads/$BASE" | cut -f1)"
if [ "$NOW" = "$H" ]; then echo "$(date -u +%H:%M:%SZ) $BASE still ${H:0:12}: merging"; gh pr merge "$PR" --repo Valar-Systems/valar-scopes --squash --match-head-commit "$P" 2>&1 | tail -2
else echo "STOP: $BASE moved to ${NOW:0:12} (read ${H:0:12}); nothing merged"; exit 1; fi
S="$(gh pr view "$PR" --repo Valar-Systems/valar-scopes --json state,mergeCommit -q 'select(.state=="MERGED") | .mergeCommit.oid')"
[ -n "$S" ] || { echo "STOP: #$PR is not merged"; exit 1; }
$G fetch -q origin
PARENT="$($G log -1 --format=%P "$S")"; WT="$($G merge-tree --write-tree "$H" "$P")"; GT="$($G rev-parse "$S^{tree}")"
echo "#$PR squash ${S:0:12}: parent ${PARENT:0:12} $([ "$PARENT" = "$H" ] && echo '== H' || echo '!= H'); tree ${GT:0:12} vs merge-tree ${WT:0:12}: $([ "$WT" = "$GT" ] && echo EQUAL || echo DIFFERENT)"
[ "$PARENT" = "$H" ] && [ "$WT" = "$GT" ] || { echo "STOP: the squash is not the approved merge"; exit 1; }
release_claim
# Step 4's last read. The merged branch stays on origin: this script has no delete path (owner, 2026-12-21, standing).
KEPT="$($G ls-remote origin "refs/heads/$BR" | cut -f1)"
[ "$KEPT" = "$P" ] || { echo "STOP: #$PR IS merged (squash ${S:0:12}), but origin's $BR reads '${KEPT:0:12}', not the approved ${P:0:12}: something other than this script moved or deleted it"; exit 1; }
echo "remote branch $BR kept at ${P:0:12}"

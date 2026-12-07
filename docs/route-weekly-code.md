# The weekly route refresh, code: registration, predictions first (DRAFT, 2026-11-13)

**Status: REGISTRATION, for review. No code is written yet.** This is condition 1 of the reviewer's acceptance of
`docs/route-weekly-refresh.md` (#702 at b7aa114d: conditions 1-8 and section 2.2's owner conditions): every piece is
registered with its red-first rows before it is written. It writes production on a schedule, so it gets full rigour:
red-first, CI, a staging rehearsal, then production.

**Nothing runs in CI until the owner has created the `routes-refresh` environment, at least `ROUTES_KV_TOKEN` and
`ROUTES_NTFY_TOPIC`, himself.** Until then SC2 reads `not set` and the job refuses to start. **This is on the
deadline's path:** condition 2's first attended run is a `workflow_dispatch` in this environment, so the environment and
the KV token must exist before about 11-24. Without the identity secrets the run goes ahead with the read-back NOT RUN
(RB1).

## 1. The pieces

| # | file | what |
|---|---|---|
| W1 | `proxy/scripts/routes-guards.ts` (new) | G1-G6 and the freeze rule as pure functions, with no I/O. Each takes counts and sets and returns `{ ok, reason }`. |
| W2 | `proxy/scripts/ingest-routes.ts` | a key-level mode inside the writer, so the value construction stays in one place (its own rule). New flags:<br>- `--key-level` with `--prev <tar>` (the snapshot the current meta was built from, proven against `meta:routes.shards` before anything is written);<br>- `--prev-also <tar> --prev-manifest <file>` (an older snapshot whose keys are delete candidates only; first run only);<br>- `--no-seal`;<br>- `--seal-only --receipt <file>`;<br>- `--readback off`;<br>- the overrides `--max-deletes`, `--allow-shard` and `--allow-removed`, refused when `GITHUB_EVENT_NAME=schedule`;<br>- `--out-written` and `--out-deleted` (local files for the verifier, never printed).<br>Meta gains `sourceCommit`, `sourceSha256`, `mode`, `deleted`, `pendingDeletes` and `readback`. |
| W3 | `proxy/scripts/verify-routes.ts` | `--expect-absent <file>` (every deleted key must be gone); `--check-values <file>` (every written key read back in bulk and compared byte for byte, using `kv bulk get` through the helper; this closes the hole where a changed value's dropped write leaves the old value present); `--receipt <out>` (written only on PASS). |
| W4 | `proxy/scripts/routes-freeze.sh` (new) | reads `ROUTES_FREEZE_UNTIL`: unset or past means run, future means skip with a stated line, malformed means FAIL. A malformed freeze never quietly runs and never quietly skips. |
| W5 | `.github/workflows/routes-refresh.yml` (new) | the job, in this order:<br>1. freeze;<br>2. resolve the new source's sha;<br>3. read meta's `sourceCommit` through the helper;<br>4. download both snapshots by sha;<br>5. `--key-level --no-seal`;<br>6. verify (absent + values + receipt);<br>7. at most one repair, then verify again;<br>8. `--seal-only`;<br>9. on failure or refusal, open or update a `route-refresh` issue, counts only.<br>Staging, then production through `needs:`. **The schedule ships disabled.** `workflow_dispatch` only, until the first attended run passes in both environments. |
| W6 | `scripts/reconcile-fleet.py` | prints the count of open `route-refresh` issues (`gh api`, a count only), with a warning when it is above 0. **It depends on 5c's fix (2026-11-13):** `read_healthz` sent no User-Agent, so Cloudflare answered 403 and #695's route-age block has printed "could not read /healthz" since it merged. #695's RC rows graded fixtures and could not see the live 403. Reconcile's route-age line counts as a reader of a failed run only once that fix is on main; W6 builds on it and does not touch it. |
| W7 | `proxy/scripts/routes-guards.selftest.mts` and `routes-freeze.selftest.sh` (new), run in `workers.yml` | the red-first rows below |
| W8 | `proxy/scripts/sabotage-routes-weekly.mjs` (new) | the plants below, each with its stated red set |
| W9 | `proxy/scripts/routes-notify.ts` (new) | the failure readers (condition 4, and the owner's ntfy yes):<br>- open, or comment on, ONE GitHub issue labelled `route-refresh`, through `GITHUB_TOKEN` (`issues: write`);<br>- POST the fixed ntfy template to `ROUTES_NTFY_TOPIC`, on failure only.<br>Both carry counts and the failure class only. The class is from a closed set: `refused-g1` ... `refused-g6`, `verify-fail`, `seal-refused`, `source-unreachable`, `secrets-not-set`, `frozen-malformed`. |
| W10 | `scripts/check_routes_workflow.py` (new), run in `device-ids.yml` beside the other tree guards | SC1, SC3 and SC5: the static checks over `.github/workflows/` |
| W11 | `proxy/scripts/routes-env-check.sh` (new) | SC2: the `routes-refresh` environment read from the GitHub API as booleans: main-only, plus which secret NAMES are set. The workflow's first step. It refuses to start unless main-only is true AND `ROUTES_KV_TOKEN` and `ROUTES_NTFY_TOPIC` are set. The three identity secrets are optional: without them the read-back is NOT RUN (RB1, condition 7) |
| W6b | `scripts/reconcile-fleet.py` | leaves out a `ci-test-device` read from the token file, as it leaves out `test-device` (the CI identity enrols like a device). The value is never printed |

**A scheduled time is not a start time (measured 2026-11-13).** `refresh-data.yml`'s cron says 06:17Z Monday. Its
last three scheduled runs started at 13:10Z (10-26), 16:03Z (11-02) and 16:28Z (11-09), between 7 and 10 hours late.
So the freeze check runs at the job's actual start, never against the cron time. Any reasoning of the form "05:47Z
misses the recording window" is void.

**Who sets the freeze, and how:** whoever schedules a recording, before it starts, with
`gh variable set ROUTES_FREEZE_UNTIL --body <ISO UTC>`. After it, they run `gh variable delete ROUTES_FREEZE_UNTIL`.
Repository admin is needed; the reviewer relays it for sessions.

## 2. Red-first rows (each is red against the tree before its code, green after, with a control)

| row | the case | red before | green after |
|---|---|---|---|
| GR1 (G1) | new rows at 98.9% of prev | no guard | refuses |
| GR1c | new rows at 99.1% of prev | (control) | passes |
| GR2 (G1) | a truncated source (half the shards) | no guard | refuses ALL, writes included |
| GR3 (G2) | 1 anchor missing from the new source | no guard | refuses deletes |
| GR3c | all 50 present, and all 50 present in prev (the anchor list's own control) | | passes |
| GR4 (G3) | a surviving shard loses 26% and 21 keys | no guard | refuses deletes |
| GR4c | 26% but 20 keys; or 25% and 100 keys | | passes |
| GR5 (G4) | 4 shards removed; or 3 removed holding 201 keys | no guard | refuses deletes |
| GR6 (G5) | 251 deletes, scheduled | no guard | refuses |
| GR6o | 827 deletes, `--max-deletes 1000`, attended | | passes |
| GR6s | 827 deletes, `--max-deletes 1000`, `GITHUB_EVENT_NAME=schedule` | | **refuses: no override on a schedule** |
| GR7 (G6) | a delete key `rt:AAL1:2`, or `rt:ZZ12345S`, or one absent from prev | no guard | refuses |
| GR8 (seal) | the verify forced to fail (one written key planted missing) | (today's tool seals in-run) | `meta:routes` byte-identical before and after; the control without the plant seals |
| GR9 (seal-only) | `--seal-only` with no receipt; with a receipt for another commit; with a receipt for another env | | refuses each |
| GR10 (values) | one written key's value planted wrong | presence-only verify passes | `--check-values` FAILs naming 1 key |
| GR10m (the value check's mismatch control, from #700's D2) | a known-correct key compared against a deliberately wrong expected value | | exactly 1 mismatch, shown before any result is believed |
| GR10a (the value check's absent control) | the made-up `rt:ZZQQQQQX` | | reads `null`, never an empty match |
| GR11 (absent) | one deleted key planted back | no absence check | `--expect-absent` FAILs naming 1 key |
| FZ1-FZ4 (freeze) | future, past, unset, malformed | no freeze | skip, run, run, FAIL |
| RB1 (readback off) | no test identity | the tool refuses (today it needs one) | the run proceeds and prints `readback: NOT RUN (the routes-refresh test identity is not set)`; meta records `readback: "not run"`. Never silent. Used only for an attended run before the owner has entered the identity |
| SC1 (no PR or fork trigger) | a copy of the workflow with `pull_request_target:` planted; and a second, otherwise clean workflow that names `environment: routes-refresh` | no check | each reads red, naming the file and the trigger. **Control:** the real workflow reads green |
| SC2 (main-only) | the API answer stubbed as: no environment; a policy of protected branches; names `["main","dev"]`; `ROUTES_KV_TOKEN` missing | no check | `not set`, `main-only: false`, `main-only: false`, `kv token: not set`. Each refuses the start. **Controls:** with all five set it prints `main-only: true`, `kv token: set`, `ntfy: set`, `read-back identity: set` and starts; with the three identity secrets absent it starts and prints `read-back identity: not set` (so RB1) |
| SC3 (no echo) | planted `run: echo ${{ secrets.ROUTES_KV_TOKEN }}`; planted `set -x`; planted `printenv` | no check | each reads red. **Control:** the real workflow reads green |
| SC4 (ntfy template) | every failure class rendered | no template | no 16-hex run and no coordinate in any of them. **Control:** each is non-empty and names its class. **Sabotage:** a class whose text includes a sample key reads red |
| SC5 (only ROUTES_* secrets) | planted `secrets.CLOUDFLARE_API_TOKEN` | no check | red. **Control:** the real workflow, green |
| RC5 (reconcile) | fixture: 2 open `route-refresh` issues | no line | `Route refresh: 2 open route-refresh issue(s)` and a warning; 0 issues prints the line with no warning |
| RC6 (reconcile) | fixture: a token file with `ci-test-device`, and that id in the KV fixture | the id is listed like a board | left out, as `test-device` is. **Control:** with the line absent, the id is listed (the exclusion is what removed it) |

### 2b. The owner's KV-token conditions (2026-11-13 18:25Z, relayed verbatim at 18:33:52Z)

> "Weekly route job, KV token: accepted, since KV can't be scoped tighter. Conditions: - 90-day expiry; remind me 7
> days before it ends; - every action in that workflow pinned by full commit sha; - the step holding the token
> installs only from the lockfile (npm ci); - the job refuses to write any key outside the route prefix. For the
> rotation, price a Worker endpoint whose own secret can write only route keys. Test identity: I'll add the
> "ci-test-device" line to my token file myself when I create the secrets."

| row | condition | the check, red-first, with a control |
|---|---|---|
| **TK1** | "remind me 7 days before it ends" | **Mechanised, not remembered:** every run asks Cloudflare's token-verify endpoint, authenticated by the token itself, for the token's `expires_on`, and prints the DATE only. At 7 days or fewer it opens or updates the `route-refresh` issue and sends ntfy: `ROUTES_KV_TOKEN expires in <N> days`. A token with NO `expires_on` breaks the 90-day condition and warns the same way. **Red-first, on a stubbed verify answer:** an expiry 5 days out warns; no expiry warns; **control:** 30 days out does not warn. A failed verify call is a run failure, never a silent pass |
| **PIN1** | "every action in that workflow pinned by full commit sha" | W10's static check: every `uses:` in `routes-refresh.yml` is `owner/repo@<40 hex>`, with an optional version comment. **Red-first:** a planted `actions/checkout@v4` reads red. **Control:** the real file, all pinned, reads green |
| **NPM1** | "the step holding the token installs only from the lockfile (npm ci)" | W10's static check, over every step whose `env:` names `ROUTES_KV_TOKEN` and every step after one in the same job: the only install allowed is `npm ci`. `npm install`, `npm i`, `yarn`, `pnpm`, `pip install`, and `npx` without `--no-install` are refused. **Red-first:** a planted `npm install` reads red, and so does a planted `npx some-pkg`. **Control:** green |
| **PFX1** | "the job refuses to write any key outside the route prefix" | the writer checks EVERY key of every bulk put and delete BEFORE the first call: `^rt:[A-Z0-9]{2,8}$`, the exact `meta:routes`, or the sentinel shape `^rt:ZZ[0-9A-F]{5}S$`. Anything else means exit non-zero and nothing written. **Red-first, through the fake KV:** a planted `meta:other` pair is refused, and the store file is byte-identical before and after (0 writes). **Control:** the same run without the plant writes |
| **FK1** (the reviewer, after 18:39:58Z) | the test-only `ROUTES_KV_CLI` can never stand in for real KV on the production path | the writer, and the verify once it gains the hook (W3), REFUSE `ROUTES_KV_CLI` when `GITHUB_ACTIONS` is set OR `--env production` is given: exit 2 BEFORE any KV call. **Red-first:** before the guard, `ROUTES_KV_CLI` with `--env production --dry-run` proceeds through the fake (red). After it, it is refused, exit 2, with the fake store byte-identical. **Controls:** `--env staging` through the fake still works; the same with `GITHUB_ACTIONS=true` is refused. **SC1 also asserts** that the workflow file never names `ROUTES_KV_CLI` (a plant reads red) |
| **PR1** | "price a Worker endpoint whose own secret can write only route keys" | **A note, not code,** for the rotation decision in about 90 days. Section 6 below |

**Sabotages (W8), each with exactly its stated red set:**
- G1 threshold set to 0: {GR1, GR2}.
- G6's shape regex loosened to `^rt:`: {GR7}.
- `--no-seal` writes meta anyway: {GR8}.
- `--seal-only` accepts any receipt: {GR9}.
- the value comparison always true: {GR10, GR10m}.
- the freeze ignored: {FZ1}.
- SC1's trigger list loosened to allow `pull_request_target`: {SC1}.
- SC3's scan limited to `env:` blocks: {SC3}.
- SC5's allowed-name list widened to `secrets.*`: {SC5}.
- the ntfy template given a free-text field: {SC4}.

### 2c. Amendments of 2026-11-14, each ruled by the reviewer before its code

**TK1's threshold is 14 days** (the reviewer, ~03:41Z, accepting the proposal that turned out to be TK1 itself). There
is one row, not two, because two guards on one rule drift apart. Weekly runs then warn once inside 14 days and again
inside 7, which covers the owner's "remind me 7 days before it ends". TK1's red-first rows, on a stubbed verify answer:

| row | stub | predicted |
|---|---|---|
| TK1a | `expires_on` 13 days out | warns: the issue is opened or updated, and ntfy sends `ROUTES_KV_TOKEN expires in 13 days` |
| TK1b | 15 days out | **(control)** no warning |
| TK1c | no `expires_on` | warns that the 90-day condition is broken |
| TK1d | the verify call fails | a run failure, never a silent pass |

**An unchanged source re-seals after a verify** (ruling (i)).
- **The case:** the new source's sha equals meta's `sourceCommit`. Nothing is written and nothing is deleted.
- **The verify:** values and absence against the last change, recomputed from that change's two snapshots. Meta gains
  `prevSourceCommit`, so they can be downloaded by sha.
- **On PASS:** `--seal-only` re-seals, so `builtAt` means "last verified current".
- **Rows:**
  - UN1: an unchanged source with every value correct re-seals, and `builtAt` moves;
  - UN2: the same with one value planted wrong does not seal, and meta stays byte-identical;
  - UN3: the same with one deleted key planted back does not seal.

**The source's own commit date on `/healthz`**, informational, with no alert (the reviewer's addition to ruling (i)).
- An upstream that stops changing must stay visible even though `builtAt` keeps moving.
- **How:** W5 resolves the source's sha through the GitHub commits API, which also gives the commit's date. The writer
  takes it as `--source-date <ISO>` and stores it in meta as `sourceCommittedAt`.
- **W13:** `routeshealth.ts` passes `sourceCommittedAt` through in the `routes` field, as a string, when meta has one,
  and omits it when meta has none. It never invents a value.
- **Rows:**
  - RH9: meta with `sourceCommittedAt` shows it byte-identical;
  - RH9c (the control): meta without it shows no such field;
  - RH9s: a non-ISO value in meta is omitted, not shown.
- **This is a proxy change.** It rides this PR and needs its own later deploy, not the 11-16 one, whose carried set was
  fixed at plan time (#714).
- Whether an old `sourceCommittedAt` should ALERT is the owner's call. No threshold is proposed until a week of real
  data exists.

**Seal last, by construction, in the key-level mode.**
- A key-level run that writes or deletes must be given `--no-seal`; without it, it is refused (exit 2) before any KV
  call.
- The only key-level path that writes `meta:routes` is `--seal-only --receipt <file>`.
- **Row KL1:** a key-level write without `--no-seal` is refused, with the fake store byte-identical.
- **Control:** the same with `--no-seal` writes the route keys and leaves `meta:routes` byte-identical (GR8's
  stage-2 half).

### 2d. W3, the verify, and the writer's replay (registered 2026-11-14 ~04:20Z, before their code)

**The verify (`verify-routes.ts`) gains:**
- **The fake-KV hook and FK1.** It reads `ROUTES_KV_CLI` like the writer, and refuses it under `GITHUB_ACTIONS` or
  `--env production` (exit 2, before any KV call).
- **`--check-values <the writer's --out-written file>`.**
  - Every written key is read back with `kv bulk get` through the helper, 100 keys a call, and compared byte for byte.
  - Two controls run first, from #700's D2:
    - GR10m: the first written key, compared against a deliberately wrong value, gives exactly 1 mismatch;
    - GR10a: the made-up `rt:ZZQQQQQX` reads null.
  - Counts are printed: checked, match, mismatched, absent. The keys go to a local file only.
- **`--expect-absent <the writer's --out-deleted file>`.** Every deleted key must read null. A present one is a
  failure, counted.
- **The two files' run facts must agree** with each other, with `--env`, and with `--file`'s own source commit. A
  mismatch refuses (exit 2).
- **`--receipt <path>`.** The path is removed at the START of the run, so a stale receipt never survives a later
  failure. The receipt is written only if ALL of these hold:
  - coverage PASS;
  - 0 manufactured self-loops;
  - both controls behaved;
  - 0 mismatched, 0 absent written keys and 0 present deleted keys;
  - the run's `deletesRefused` false;
  - and both `--check-values` and `--expect-absent` were given.
- **The receipt's shape** is the one `--seal-only` reads:
  `{v, result:"PASS", env, sourceCommit, sourceSha256, prevSourceCommit, prevMetaSha256, written, deleted, deletesRefused, readback, sentinel?, checkedAt}`.

**The writer's `--replay`, for an unchanged source (UN1-UN3).**
- `--key-level --replay --prev <the last change's prev> --file <the sealed source>` writes and deletes NOTHING.
- It proves three things:
  - `--file`'s shard hashes equal meta's;
  - meta's `sourceCommit` is `--file`'s commit;
  - meta's `prevSourceCommit` is `--prev`'s commit.
- Then it emits the last change's sets as `--out-written` and `--out-deleted`, so the verify checks them again, and a
  receipt lets `--seal-only` re-seal.
- The value construction stays in the writer.

**Rows:**

| row | the case | red before | green after |
|---|---|---|---|
| GR10 | one written key's value planted wrong in the store | presence-only verify passes | `--check-values` FAILs, 1 mismatched; no receipt |
| GR10m | the mismatch control | | exactly 1, shown before any result |
| GR10a | the absent control | | null, never an empty match |
| GR11 | one deleted key planted back | no absence check | `--expect-absent` FAILs, 1 present; no receipt |
| RCP1 | any failure, with a stale receipt already at `--receipt`'s path | the stale file survives | the path is gone after the run |
| RCP2 | the control: a clean run | | the receipt exists, and `--seal-only` with it seals (the end-to-end GR8 with W3) |
| FKV | `ROUTES_KV_CLI` with `--env production` on the verify | proceeds through the fake | exit 2, nothing read |
| UN1 | replay of an unchanged, correct source | `--replay` unknown | the verify PASSes, `--seal-only` re-seals, `builtAt` moves |
| UN2 | the same, one value planted wrong | | no receipt, meta byte-identical |
| UN3 | the same, one deleted key planted back | | no receipt, meta byte-identical |

### 2e. FK1, revised by the reviewer (2026-11-14 ~04:20Z, before W7's code)

**The ruling:** "Tie the refusal to the property that actually matters, a REAL CREDENTIAL in reach, not to 'running in
CI'." FK1 refuses `ROUTES_KV_CLI` when ANY of these holds:
- **the routes-refresh workflow:** `GITHUB_WORKFLOW` is `routes-refresh`, or `GITHUB_WORKFLOW_REF` names
  `.github/workflows/routes-refresh.yml`;
- **`--env production`;**
- **a real token variable in the environment, judged by NAME only and never by value:** `ROUTES_KV_TOKEN`,
  `CLOUDFLARE_API_TOKEN`, or `BLIPSCOPE_TOKEN_FILE` naming a file that exists.

In `workers.yml` none of these holds, so the fake-KV selftest runs there as a normal step. The rejected options:
- (a), unsetting a variable for the child process, is a path round the guard;
- (c), local-only, leaves a guard that never runs.

**One rule, one home:** `proxy/scripts/routes-fk1.ts` exports `fk1Refusal(env, target, exists)`. It returns the NAME of
the condition that holds, or null, and never a value. Both the writer and the verify call it before any KV call. Its
rows are in `routes-guards.selftest.mts`:

| row | environment | predicted |
|---|---|---|
| FK1a | a workers-like environment: none of the conditions, `--env staging` | allowed (null) |
| FK1b | `GITHUB_WORKFLOW=routes-refresh` | refused, naming the workflow |
| FK1b2 | `GITHUB_WORKFLOW_REF` ending in `/.github/workflows/routes-refresh.yml@refs/heads/main` | refused |
| FK1c | `--env production` | refused |
| FK1d | `ROUTES_KV_TOKEN` set | refused, naming `ROUTES_KV_TOKEN` |
| FK1e | `CLOUDFLARE_API_TOKEN` set | refused, naming `CLOUDFLARE_API_TOKEN` |
| FK1f | `BLIPSCOPE_TOKEN_FILE` naming a file that exists | refused |
| FK1g | **the control for FK1f:** `BLIPSCOPE_TOKEN_FILE` naming a file that does not exist | allowed |
| FK1h | a refusal's text contains none of the variables' VALUES (planted values, checked absent) | true |

**End to end,** the writer selftest's FKV row (the verify on `--env production`) stays, and a new row FKW runs the
writer with `CLOUDFLARE_API_TOKEN` set. Each refuses with exit 2 and the store byte-identical.

**Sabotage S-FK1:** the credential condition dropped. Red is exactly {FK1d, FK1e, FK1f}.

**The sabotage red sets, re-registered 2026-11-14 ~04:35Z, before either run, with the corrections stated:**
- **S-FK1**, all three credential conditions dropped (both variables and the file):
  - the guards selftest: red exactly **{FK1d, FK1e, FK1f, FK1h}**;
  - the writer selftest: red exactly **{FKW}**.
  - The set above left out FK1h. Its planted environment holds only credential conditions, so with them dropped its
    refusal is empty, and the row reads red.
- **S-VAL**, the shared value comparison `same()` made always true:
  - the GR10m control then sees 0 mismatches, and the verify refuses to judge (exit 2);
  - so every verify that checks values stops, and red is exactly **{GR10m, GR10a, RCP2, GR10, GR11, UN1, UN2, UN3}**;
  - FKV and RCP1 stay green.
  - W8's list said {GR10, GR10m}. It was written before the control gated the whole verify. And until this commit the
    control did not even share the comparison it guards, a defect found while writing this row and fixed in the same
    commit.

### 2f. W5, the workflow, and W10, its static checks (registered 2026-11-14 ~05:10Z, before their code)

**The shape: a thin workflow over ONE run script.** `proxy/scripts/routes-refresh-run.sh <staging|production>` is the
job's whole logic, so it can be graded end to end through the fake KV. The YAML stays small enough for W10 to read
every line of it.

**The run script, in order:**
1. **The environment check** (W11). A refusal is class `secrets-not-set`.
2. **The freeze** (W4). Exit 4 ends the run green with the stated line. A malformed freeze is `frozen-malformed`.
3. **The token check** (TK1). A warning sends `token-expiring` and the run continues; a failure stops it.
4. **The source:**
   - main's sha and commit date from `gh api repos/vradarserver/standing-data/commits/main`;
   - the tarball downloaded by that sha from codeload, with its sha256.
   - Either failing is `source-unreachable`.
5. **Meta, through the helper:**
   - **no `sourceCommit` (a meta (A) or the full mode wrote) REFUSES:** the first key-level run is the attended local
     one (section 4), never CI's;
   - the snapshot of meta's `sourceCommit` is downloaded by sha.
6. **The write:**
   - **a changed source** runs `--key-level --no-seal --prev <meta's sourceCommit> --file <new>`, with
     `--readback on|off` from W11's output;
   - **an unchanged source** runs `--replay --prev <meta's prevSourceCommit> --file <new>` (UN1-UN3);
   - a G1 refusal is `refused-g1`;
   - when the deletes are refused, the first failing guard names the class, `refused-g2` to `refused-g6`.
7. **The verify,** with `--check-values`, `--expect-absent` and `--receipt`.
8. **At most one repair.** On a verify FAIL, the same write runs once more (the writes are idempotent), then the
   verify again. A second FAIL is `verify-fail`.
9. **The seal:** `--seal-only --receipt <r> --source-date <the commit date>`. A refusal is `seal-refused`.
10. **On any class,** `routes-notify.ts` runs with it and the counts, and the job fails. With no class, the job is green.

**The workflow (`.github/workflows/routes-refresh.yml`):**
- **Triggers:**
  - `workflow_dispatch` only, with an input `target`, `staging` or `both`;
  - the `schedule:` block (Tuesday 05:47Z) ships COMMENTED OUT; S-ON un-comments it, in its own PR.
- **Two jobs:**
  - `staging`;
  - `production`, which `needs: staging` and runs only for `both` (and later for the schedule).
- **Each job:**
  - `environment: routes-refresh`, `concurrency: routes-refresh`, `permissions: contents: read, issues: write`;
  - checkout and setup-node pinned by full sha (PIN1), each sha read from the GitHub API at the time of writing,
    never typed;
  - `npm ci` in `proxy/`, then every tool through `npx --no-install tsx` (NPM1);
  - one step that maps `secrets.ROUTES_*` into its environment: `CLOUDFLARE_API_TOKEN` from `ROUTES_KV_TOKEN` for the
    helper, plus the ntfy topic and the identity, with `GH_TOKEN` from `github.token`. No other `secrets.` name appears
    (SC5).

**W10, `scripts/check_routes_workflow.py`, run in device-ids.yml.**
- **SC1:**
  - `routes-refresh.yml`'s triggers are only `workflow_dispatch` and `schedule`;
  - no other workflow names `environment: routes-refresh`;
  - no workflow names `ROUTES_KV_CLI`.
- **SC3:** in `routes-refresh.yml`, no `run:` text contains `secrets.`, `set -x` or `printenv`.
- **SC5:** every `secrets.<NAME>` in it is a `ROUTES_` name.
- **PIN1:** every `uses:` is `owner/repo@<40 hex>`, with an optional `# vN` comment.
- **NPM1, stricter than its row, which is simpler to check:** nowhere in `routes-refresh.yml` does `npm install`,
  `npm i `, `yarn`, `pnpm`, `pip install`, or an `npx` without `--no-install` appear.

**`--selftest`** plants one copy per row, each of which must read red, and the real file must read green (the
control). **`--sabotage <name>`** weakens one check, and the selftest's red set must change exactly as stated:
- SC1's trigger list loosened turns {SC1t} green;
- SC3's scan limited to `env:` blocks turns {SC3e} green;
- SC5's allowed names widened to `secrets.*` turns {SC5} green.

**The run script, end to end, through the fake KV** (`routes-run.selftest.sh`). Test hooks: `ROUTES_SOURCE_DIR` (local
tarballs by sha) and `ROUTES_RUN_GH` (canned API answers). FK1 refuses both under the same conditions as
`ROUTES_KV_CLI`:

| row | the case | predicted |
|---|---|---|
| RR1 | a changed source | write, verify, seal; meta's `sourceCommit` is the new one; no class |
| RR2 | the next run, with the same source | replay, verify, re-seal; `builtAt` moves |
| RR3 | one value planted wrong, and it stays wrong after the one repair (planted again between the write and the verify) | class `verify-fail`; meta byte-identical; the notify called with that class |
| RR4 | a meta with no `sourceCommit` | refused before any write ("the first run is attended") |
| RR5 | a future freeze | exit 0 with the stated line; nothing read from KV |

**CI for this push** (its own commit, CI-C5, before the push):
- the new workflow has no `pull_request` trigger, so it adds no check-run;
- W10 and W7 add STEPS to the one-job `device-ids` and `workers` workflows;
- so the predicted total is unchanged at 36.

### 2g. W8's re-run, the driver's baseline, and the stale-temp sweep (the reviewer's rulings, 2026-11-14 ~05:50Z)

**The first full driver run is RECORDED: 7 of 14 OFF.** It was the driver's instrument failure #1:
`execFileSync("npx")` cannot start without a shell on Windows (ENOENT), so six graders never ran, and their errors read
as red `[]`. S-GR8 is recorded OFF too, because its registration predated W3. An off reading is not re-graded.

**The driver, as ruled:**
- Graders run as `node node_modules/<pkg>/<bin>`, with no npx and no shell, on both OSes.
- **The BASELINE comes first:** every grader on the clean tree must read its full count before any plant: guards 50,
  writer 25, freeze 4, run 7, routes-health 11, and reconcile's RC5-RC6 group present with red none.
- A grader that reads no rows, or the wrong count, is **BLIND and STOPS the driver** (exit 2). It never yields `[]`.
- **The baseline's own sabotage:** `--sabotage-blind` points the guards grader at a binary that does not exist. The
  driver must stop at the baseline with `BLIND`, exit 2, with no plant applied.

**Every set re-derived against the W3 and TMP rows, row by row, before the re-run:**

| plant | its grader | what the plant reaches | the set |
|---|---|---|---|
| S-GR9 | writer | GR9b, c, e, f, g lose their refusal; RCP2 and UN1-UN3 hold VALID receipts, so they are unaffected | unchanged |
| **S-GR8** | writer | the plant writes meta "planted" on EVERY `--no-seal` run: GR8's own, and the W3 section's write. So RCP2's `--seal-only` meets an unparsable meta and refuses (RCP2 red), and UN1-UN3 have no sealed store to replay (red). KL1 and PFX1 refuse before any write; FKW is a dry run; RB1's line still prints | **{GR8, RCP2, UN1, UN2, UN3}** |
| S-FK1 | guards | FK1d, e, f and h. (FKW in the writer selftest would also go red, but the driver grades this plant with guards only) | unchanged |
| S-VAL | writer | as recorded: the control stops every value-checking verify | unchanged |
| S-RH9s | routes-health | RH9s only; RH9 and RH9c hold well-formed values | unchanged |
| S-TK1 | guards | TK1a only | unchanged |
| S-FZ | guards | FZ1 only. (FZC1 and RR5 would also go red in their own selftests, which do not grade this plant) | unchanged |
| S-FZC | freeze | FZC1 only. (RR5 would also go red in the run selftest, which does not grade this plant) | unchanged |
| S-SC4 | guards | SC4 only | unchanged |
| S-SC2 | guards | SC2b and SC2c | unchanged |
| S-RR3 | run | RR3 only | unchanged |
| S-TMP-W, S-TMP-V | writer | TMP1 only; the plants change no result, only what is left behind | unchanged |
| S-RC6 | reconcile | RC6 only | unchanged |

Only S-GR8 predated W3.

**The stale-temp sweep (accepted for #708).**
- **One home:** `proxy/scripts/routes-tmp.ts` exports `tmpDir()`, the exit cleanup, and `sweepStale(dir, prefixes,
  now)`. Both tools import it, replacing their two copies.
- At start, each tool removes ITS OWN prefix dirs older than 6 hours:
  - matched by prefix AND by content, as the 11-14 deletion was;
  - a count is printed, never a name;
  - another prefix and `Temp\claude` are never touched.
- **The 6-hour floor is what keeps a concurrent run's live dirs safe.** The code says so.
- **Rows, in the guards selftest, on a private dir:**

| row | planted | predicted |
|---|---|---|
| SW1 | a stale dir (mtime 7 h ago) holding a `standing-data-*` tree | removed |
| SW2 | a fresh dir (1 h ago), the same content | kept |
| SW3 | a stale dir holding a foreign file | kept, and counted as foreign |
| SW4 | a stale dir of ANOTHER prefix | untouched, and not counted |

- **Sabotage S-SW:** the age test off. Red exactly {SW2}.

**Amended 2026-11-14 ~06:05Z, before the re-run, because the sweep made the temp code one home:**
- `tmpDir()` and its exit cleanup moved from the two tools into `routes-tmp.ts`.
- So S-TMP-W and S-TMP-V become ONE plant, **S-TMP**, in `routes-tmp.ts`, graded by the writer selftest: {TMP1}.
- **S-SW** (`routes-tmp.ts`, the age test off) joins the driver, graded by guards: {SW2}.
- The guards baseline is **54**: 50, plus SW1-SW4.
- The driver therefore has 14 plants: the 12 others plus S-TMP and S-SW.

**S-SW's first run: RECORDED OFF, red {SW2, SW4} against {SW2}.** A registration defect: SW4 asserted two properties
in one row. With the age test off, the other prefix stayed untouched, but the count "removed 1 in all" did not hold.

**The fix, as ruled: ONE PROPERTY PER ROW** (2026-11-14 ~06:18Z, before the re-run).
- SW4 asserts only "the other prefix is untouched".
- **SW3 had the same defect** (it was "kept" AND "foreign = 1"), and now asserts only "kept".
- A new **SW5** asserts the sweep's counts: removed 1, kept 1, foreign 1.
- The guards selftest is 55 rows; the driver reads its declared set from the source.
- **S-SW is re-registered as {SW2, SW5}.**

**Every plant re-derived against SW5, row by row:**

| plant | does it reach the sweep's counts? | set |
|---|---|---|
| S-GR9, S-GR8, S-VAL, S-TMP | graded by the writer selftest, which has no SW rows. S-TMP changes `routes-tmp.ts`'s exit cleanup, never `sweepStale` | unchanged |
| S-FK1 | `routes-fk1.ts` only; `sweepStale` never calls it | unchanged |
| S-TK1 | `routes-token-check.ts` only | unchanged |
| S-FZ | `routes-guards.ts`'s freeze; `sweepStale` imports nothing from it | unchanged |
| S-SC4, S-SC2 | `routes-notify.ts` and `routes-env-check.ts` only | unchanged |
| S-FZC, S-RR3, S-RH9s, S-RC6 | graded by freeze, run, health and reconcile, none of which has SW rows | unchanged |
| **S-SW** | the age test off: the fresh dir is removed too, so SW2 goes red and the counts become removed 2, kept 0, so SW5 goes red. SW1, SW3 and SW4 stay green | **{SW2, SW5}** |

### 2h. The review's fixes: B1, B2, M1-M3 (the reviewer's CHANGES REQUESTED at `0439ebf4`; registered before the code)

| finding | the fix | rows, each red against `0439ebf4` first |
|---|---|---|
| **B1:** `--seal-only --dry-run` WRITES `meta:routes`. `keyLevelMain` returns into `sealOnlyMain` before any dry-run handling, and `sealOnlyMain` never reads `args.dryRun` | REFUSE the combination (exit 2, `(SOD)`), before any KV call. A dry run of a seal has nothing to print that the receipt does not already say | **SOD** (writer selftest): exit 2, `(SOD)` printed, fake store byte-identical |
| **B2:** a non-numeric override silently DISABLES its guard. `Number("1,000")` is NaN; G5's `deletes > NaN` is false; G4's `Math.max(3, NaN)` is NaN; the schedule refusal's `allowRemoved > 0` is false for NaN | parse `--max-deletes` and `--allow-removed` as `/^\d+$/` integers only, exit 2 otherwise (`(OVR)`). And G4 and G5 themselves refuse a non-finite or negative bound when called directly | **OV1-OV4** (writer selftest): `--max-deletes` given `1,000`, `5x`, `` (empty) and `-1` each refused, exit 2, `(OVR)`, store byte-identical. **OV5:** `--allow-removed 5x` refused the same way. **GN1, GN2** (guards selftest): `g5Cap(827, {maxDeletes: NaN})` and `g4Removed(…, NaN)` each refuse |
| **M1:** GR10 and GR11 grade on substrings, so `MISMATCH 1` also matches `MISMATCH 10` | compare the WHOLE line: `values: checked 70, match 69, MISMATCH 1, ABSENT 0` and `absence: checked 25, absent 24, PRESENT 1` | **M1c** (writer selftest): the line comparison GR10 and GR11 now use rejects `MISMATCH 10` where it wants `MISMATCH 1`. Against `0439ebf4` the substring test accepts it, so M1c is red there |
| **M2:** `actions/checkout` keeps `persist-credentials` at its default, so `npm ci`'s lifecycle scripts can read the job's token from `.git/config` | `persist-credentials: false` on both checkouts; and W10 gains **PIN2**: every `actions/checkout` step in `routes-refresh.yml` sets it | **PIN2** (W10 selftest): a planted checkout without it reads red; the real file green |
| **M3:** SIGINT and SIGTERM (a GitHub cancel or timeout) skip the temp `exit` handler | handlers in `routes-tmp.ts` that clean up, then exit 130 (SIGINT) or 143 (SIGTERM) | **SG1, SG2** (guards selftest): a child process makes a `tmpDir`, then receives the signal (`process.emit`, so the handler is exercised on Windows too, where an OS SIGTERM terminates without handlers); the dir is gone and the exit code is 130 / 143 |

**Outside the set:** a row that is green against `0439ebf4` (it cannot fail) is not a red-first and is reported, not
counted. A fix that turns any OTHER row red is a regression: stop and decide.

### 2i. (b) and (c) after W8's instrument failure #3 (the reviewer's ruling, 2026-11-14 07:28Z; registered before the code)

W8 itself waits for the owner's answer: no driver run of any kind. These are prepared, and graded by their own
selftests only.

| what | the change | rows, red-first |
|---|---|---|
| **(b) BL1, BL2** | `routes-writer.selftest.sh` and `routes-run.selftest.sh` call FK1's own check first (`routes-fk1.ts --check staging`, the rule's one home). Where it refuses, they exit 2 with `SELFTEST BLIND`, FK1's condition named (never a value), before any temp dir or row | in the guards selftest: each child selftest is started with `BLIPSCOPE_TOKEN_FILE` naming an EMPTY file in a private temp (never the real file), and `ROUTES_KV_TOKEN` and `CLOUDFLARE_API_TOKEN` removed. A row passes only on exit 2, 0 `PASS`/`FAIL` lines, the condition named, and the path NOT in the output. Written as literal `row("BL1"` and `row("BL2"`, so W8's declared-set regex sees them |
| **(c) S-TMP-G** | a W8 plant: S-TMP's exact anchor and replacement, graded by the guards selftest | registered only; it runs with W8, after the owner's answer |

**Red-first predictions (before the pre-check code exists):**
- **BL1 red:** the writer child prints all 32 rows, **22 of them red**, and exits 1. That is the same split as W8's run 2. So it also reproduces that run's cause outside the driver, through node's own `bash`, which bears on the shell alternative left open there.
- **BL2 red:** the run child prints its 7 rows and exits 1. Its red count is not predicted; only that rows are printed.
- **The rest:** the guards selftest's other 59 rows green.

**Green predictions (after the code):**
- **BL1, BL2:** each child exits 2, prints `SELFTEST BLIND` naming the `BLIPSCOPE_TOKEN_FILE` condition, prints 0 rows, and never prints the path.
- **Guards:** **61 of 61**.
- **The selftests themselves, with nothing set:** writer 32 of 32, run 7 of 7.

**Outside the set:** any other split, or any other row red. Stop and decide.

**The W8 re-run's predictions, RE-FROZEN here before any run.** This supersedes section 7's 07:27Z paragraph, which said
"the same under (b)" while assuming (b) added no guards rows. BL1 and BL2 are guards rows, so:
- **BASELINE:** guards **61**, writer 32, freeze 4, run 7, routes-health 11, reconcile 1; 0 red.
- **S-FK1 moves.** The plant drops both of FK1's credential conditions, so the child selftests no longer refuse. The guards red set becomes **{FK1d, FK1e, FK1f, FK1h, BL1, BL2}**; the writer's stays {FKW}.
- **S-TMP-G, the 15th plant:** red exactly **{SG1, SG2}**. BL1 and BL2 stay green under it, because the children exit before any `tmpDir`.
- **The other 13:** as at 06:19Z.
- **After:** each restore sha-equal, porcelain unchanged, 0 temp leftovers.
- **Outside the set:** stop and decide.

### 2j. D8, `--allow-removed` by name (ruled before the FIRST run, 2026-11-14 by 07:40Z; registered before the code)

**The change:**
- `--allow-removed <shard file>` is repeatable, like `--allow-shard`, and replaces the count.
- `g4Removed(prev, new, allow: Set<string>)` is ok when no more than 3 shards holding no more than 200 keys are removed, OR when EVERY removed shard is named.
- It REFUSES when a named shard is not among the removed ones: a stale or mistyped override is refused, never ignored. That is the same rule as `--force-shard`'s "matched nothing".
- The parser refuses (`OVR`, exit 2) any value outside the shard-name shape `^routes/schema-\d{2}/[A-Z0-9]/[A-Z0-9]+-[A-Za-z0-9]+\.csv$`. That shape fits **1,591 of 1,591** names in `24ce5424` (read 07:41Z: 1,526 `-all`, 65 with a one-character suffix), and rejects `5` and `5x`. So the old count form is refused loudly rather than read as a name.
- The scheduled-override refusal and the full mode's "key-level flag" refusal read `allowRemoved.length > 0`.

| row | the test | red against today's numeric G4 because |
|---|---|---|
| **G4n** (guards) | 4 removed (S01-S04), 3 named: refuses, and the reason says `1 removed shard(s) not named` | today refuses with "not a non-negative integer" (a Set is not an integer): the WRONG rule, so the reason check fails |
| **G4n-ok** (guards) | 4 removed, all 4 named: ok | today refuses (the same wrong rule) |
| **G4n-stale** (guards) | 4 removed, all named plus one shard that was NOT removed: refuses, and the reason says `named but not removed` | today's reason differs |
| **GR5a, GR5b, GR5c** | the same verdicts with an empty Set (4 removed refuses; 201 keys refuses; 3 holding 75 passes). **Amended before any run (07:42Z): each now also asserts WHICH rule decided.** GR5a and GR5b: the reason carries the bound clause `(bounds 3 and 200)`. GR5c: ok | **red against today's code, all three.** Their argument becomes a Set, which today's G4 refuses as "not a non-negative integer". GR5c's verdict fails, and GR5a/b's reason check fails. Without the reason check, GR5a and GR5b would have passed for the wrong reason, which is the GR1 lesson in section 7 |
| **OV5** (writer, re-registered) | `--allow-removed 5x` refused, exit 2, `(OVR)`, store byte-identical: now because it is not a shard name | green today, for the count reason: kept as a regression row, not counted red-first |
| **OV6** (writer) | `--allow-removed 5` (the OLD count form) refused the same way | today accepts it as a count |
| **GN2** | **RETIRED**: its hazard, NaN coerced into a numeric bound, cannot reach a set of names | |

**Red-first, predicted:**
- guards red exactly **{G4n, G4n-ok, G4n-stale, GR5a, GR5b, GR5c}**, with the other 57 green (61, minus GN2, minus GR5a-c);
- writer red exactly **{OV6}**, with the other 32 green.

**Counts after:** guards 61 - 1 (GN2) + 3 = **63**; writer 32 + 1 (OV6) = **33**. `typecheck:scripts` exit 0. **W8:** the
guards and writer declared sets change accordingly, before any W8 run. GN2 sat in no plant's red set, and no plant's
anchor is in the lines this touches, so the 15 plants' sets stand. That is re-checked against the driver's anchors
before the run.

**4a, re-registered for D8 (the predictions themselves unchanged):**
- **Step 0, new (D10):** `sha256sum -c` against the two pinned manifests. A mismatch is a STOP.
- **The overrides** become `--max-deletes 1000 --allow-shard routes/schema-01/R/RSC-all.csv` plus five `--allow-removed`, one per name:
  - `routes/schema-01/B/BES-all.csv`
  - `routes/schema-01/C/CLH-all.csv`
  - `routes/schema-01/K/KES-all.csv`
  - `routes/schema-01/R/RLA-all.csv`
  - `routes/schema-01/T/TEZ-all.csv`

  These are the dry runs' own G4 `shard(s):` line, identical in both environments.
- **New stop branch:** G4 refusing under the five names, whether a removed shard is unnamed or a name is not removed. Before any write.

### 2k. D2 and D5 (ruled before S-ON, 2026-11-14 by 07:40Z; registered 07:50Z, before the code)

| finding | the change | rows (writer selftest), red against today's code because |
|---|---|---|
| **D2:** PFX1 runs only after the dry-run return | PFX1's count over the planned writes and deletes moves ABOVE the dry-run return. It is printed in the plan line (`PFX1: <n> outside`), and a non-zero count refuses (exit 1, `(PFX1)`) in a dry run too. The live check before the first write stays, as the second layer that also covers the sentinel | **PFX1d:** the existing `pfx` fixture (the PFX1 row's out-of-shape source) with `--dry-run`: exit 1, `(PFX1)` printed, store byte-identical. Today the dry run returns exit 0 before PFX1 is ever counted |
| **D5:** `--force-shard` is ignored in key-level mode | `keyLevelMain` refuses `--force-shard` first, before the seal-only and replay dispatch, so all three key-level paths refuse it: exit 2, `(FS1)`. It is a full-mode repair; the key-level repair is the verify's | **FS1:** `--key-level --dry-run --force-shard <a shard>`: exit 2, `(FS1)`, store byte-identical. Today it runs, exit 0. **FS2:** `--seal-only` with a VALID receipt plus `--force-shard`: exit 2, `(FS1)`, meta byte-identical. Today it SEALS |

**Red-first, predicted:** writer red exactly **{PFX1d, FS1, FS2}**, the other 33 green. **After:** writer **36 of 36**,
`typecheck:scripts` exit 0. **W8:** the writer's declared set becomes 36. The S-GR9 plant's anchor (`if (why.length > 0)
refuse(1, \`REFUSING (GR9)`) is not in these lines, and FS2 refuses before GR9's receipt check, so S-GR9's set
{GR9b, GR9c, GR9e, GR9f, GR9g} stands. Re-checked with the anchor tool before any W8 run. **Outside the set:** stop.

### 2l. D4, the full mode refused for production writes (ruled before S-ON, 2026-11-14 by 07:40Z; registered 07:58Z, before the code)

**The change:** `main()` refuses the FULL mode under `--env production` without `--dry-run`: exit 2, `(FM1)`, before any
KV call. The check sits BEFORE FK1's, because a fake-KV run on production is refused by FK1 too, and a row must be able
to tell the two refusals apart. A production dry run of the full mode stays allowed: it reads only.

| row (writer selftest) | the test | red against today's code because |
|---|---|---|
| **FM1** | the full mode, `--env production`, no `--dry-run`, through the fake: exit 2, `(FM1)` printed, store byte-identical | today FK1 refuses first (exit 2, `(FK1)`): the right exit for the wrong rule, so the `(FM1)` check fails |
| **FM-ctl** | the full mode, `--env staging --dry-run`, through the fake: exit 0 (the refactor proof's path, still open) | green before and after: the control that FM1 is scoped to production writes |

**Residual, stated:** a full-mode WRITE on staging is still possible, and would break staging's chain the same way.
The next weekly staging job then refuses it loudly as `meta-not-key-level` (RR4). It stays open for staging repairs.
**Red-first, predicted:** writer red exactly **{FM1}**, the other 36 green (FM-ctl among them). **After:** writer **38 of
38**, `typecheck:scripts` exit 0. **W8:** the writer's declared set becomes 38. No plant's anchor is in `main()`'s new
lines, which the anchor tool re-checks. **Outside the set:** stop.

### 2m. D6, W10's four gaps (ruled before S-ON, 2026-11-14 by 07:40Z; registered 08:24Z, before the code)

| gap | the change in `scripts/check_routes_workflow.py` | plant (selftest), clean against today's code because |
|---|---|---|
| SC1 reads an empty trigger set for a quoted `"on":` and passes | the trigger parser accepts `on:`, `"on":` and `'on':`. **An empty trigger set FAILS CLOSED** (`SC1t`, "no trigger parsed") | **SC1q:** `"on":` plus `pull_request:`: today the set reads empty, so no SC1t. **SC1z:** the key spelled `true:` (YAML 1.1 reads `on` as true), so no trigger parses: today clean |
| SC5 misses `secrets['X']` and `toJSON(secrets)` | SC5 also matches `secrets['NAME']` / `secrets["NAME"]` (the name judged as before), and any `toJSON(secrets)` is a finding | **SC5b:** `${{ secrets['CLOUDFLARE_API_TOKEN'] }}`. **SC5j:** `${{ toJSON(secrets) }}`. Both clean today |
| NPM1 exempts any line containing `npm ci` | each command in a line (split on `&&`, `\|\|`, `;`, `\|`) is judged alone | **NPM1c:** `npm ci && npm install left-pad`: clean today |
| SC3 misses `bash -x` and `env` | SC3 also flags `bash -x` / `sh -x`, `set -o xtrace`, and `env` as a whole command | **SC3b:** `bash -x scripts/routes-refresh-run.sh staging`. **SC3n:** a run line `env`. Both clean today |

**The sabotage rows' sets grow, re-registered here:**
- S1 (the trigger check off) turns exactly {SC1t, SC1q, SC1z} green;
- S3 (the run-line scan off) exactly {SC3e, SC3x, SC3p, SC3b, SC3n};
- S5 (the secret-name check off) exactly {SC5, SC5b, SC5j}.

NPM1c has no sabotage row; NPM1 and NPM1x are its neighbours.

**Red-first, predicted:**
- the 7 new plant rows read clean, so they are red: {SC1q, SC1z, SC5b, SC5j, NPM1c, SC3b, SC3n};
- S1, S3 and S5 are OFF too, because every new plant is "turned green" by every sabotage when it was never red;
- CTL (the real workflows) green; the 11 earlier plant rows green.

**After:** `SELFTEST PASSED`, and `routes workflow: OK` on the real file, with S1, S3 and S5 turning exactly their new
sets. **Outside the set:** stop.

### 2n. D1, the write-ahead journal (ruled before S-ON, 2026-11-14 by 07:40Z; registered 08:36Z, before the code)

**The defect (4b, D1):** the diff is against the SEALED `--prev` only, so writes from a run that did not seal are
invisible to every later run. A wrong value can be sealed around, and an unsealed add is orphaned for good.

**The journal:** one key, `meta:routes-pending`, holding `{v: 1, since: <sha256 of the meta:routes it was written
against>, keys: [every rt: key an unsealed run has written or deleted, sorted]}`. PFX1 gains exactly this key.
1. **Read at the start of every key-level run, dry runs included.** A journal whose `since` is not the current meta's
   sha256 is STALE (a seal happened after it, and its clear failed): it is ignored, with a printed line.
2. **The diff takes it in:**
   - writes = the keys whose value differs from `--prev`, plus every pending key the new source holds (rewritten to
     the new value);
   - deletes = the proven keys the new source lacks, plus every pending key it lacks.
   - Pending keys count as the mirror's own for G6's provenance, and G5 counts every delete.
   - The plan line prints `pending: <n> key(s) from unsealed runs (rewrite <r>, delete <d>)`, `pending: none` or
     `pending: stale, ignored`.
3. **Write-ahead:** after PFX1 and BEFORE the first data write, the run puts the journal: the current journal's keys (if
   not stale) plus this run's write and delete keys, with `since` the current meta's sha256.
4. **The seal clears it:** `--seal-only` writes `meta:routes`, then deletes `meta:routes-pending`. A failed delete is a
   WARN line, not a refusal. The journal is then stale by construction (its `since` is the old meta), and the next run
   ignores it.
5. **Replay:** `--replay` with a current (not stale) journal REFUSES (exit 6, `(JN1)`), because a replay writes nothing
   and cannot clear what it holds. The run script then takes the key-level write for the same source: `--prev` is the
   sealed snapshot and `--file` the same source, so the writes are exactly the pending keys the source holds and the
   deletes the ones it lacks. Then it verifies and seals.

**Rows, red against today's code** (writer selftest unless named; fake KV only):

| row | the scenario and what it asserts |
|---|---|
| **J4** | run A (`--file new --no-seal`, not sealed) leaves `meta:routes-pending` with `since` = sha256(meta) and the 95 keys it touched (70 written, 25 deleted). Red today: there is no journal |
| **J5** | sealing run A's own verified write removes the journal (it existed before the seal, and is gone after). Red today |
| **J1** | after run A is left unsealed, run B with `--file prev` (the source reverts) rewrites A's 30 changed keys to prev's values. Today B's diff against prev is empty, so they keep A's values: red |
| **J2** | in the same B: A's 40 ADDED keys, absent from prev, are deleted. Today they are orphaned: red |
| **J3** | in the same B: A's 25 deleted keys, present in prev, are written back. Then B is verified and sealed: every `rt:` key equals prev's mirror byte for byte, nothing extra, and no journal. Red today |
| **J6** | a STALE journal (`since` all zeros) is ignored: the plan prints `pending: stale, ignored`, and the counts equal the no-journal case. Red today: the line is never printed |
| **JR1** | `--replay` with a current journal: exit 6, `(JN1)`, the store byte-identical. Red today: the replay proceeds |
| **RR6** (run selftest) | an unchanged source with a current journal: the script does NOT replay. It runs the key-level write, verifies and seals, then the journal is gone and the store equals the source's mirror. Red today |

**Red-first, predicted:**
- writer red exactly **{J1, J2, J3, J4, J5, J6, JR1}**, the other 38 green;
- run red exactly **{RR6}**, the other 7 green.

**After:** writer **45 of 45**, run **8 of 8**, `typecheck:scripts` exit 0.

**J7 (ruled IN by the reviewer, 2026-11-14, received by 08:45Z; registered before its code).** The hole predates the
journal: an OLD receipt sealed after a newer unsealed run writes a meta describing the old source over the newer values,
and GR9 cannot see it, because meta has not changed.
- **The journal identifies its writer.** It gains `source` (the writing run's `sourceCommit`) and `runId` (random,
  per run). This is needed, not cosmetic: a journal of `{since, keys}` alone cannot detect the hole, because run B
  over the same meta touches the same key set, so its journal is byte-identical to A's.
- **The receipt carries the journal it verified:**
  - the run's out-files gain `journalSha256` (the sha256 of the journal string the run wrote, or of the current journal
    a replay saw, or null with none);
  - the verify copies it into the receipt.
- **The seal refuses a mismatch:** `--seal-only` compares the receipt's `journalSha256` with the sha256 of the journal
  now stored, where absent and null are both "no journal". If they differ: exit 1, `(J7)`, "the journal changed since
  the verified run", meta byte-identical.
- **Row J7:** run A (`--file new`, unsealed) is verified, giving R_A; then run B (`--file prev`, unsealed); then
  `--seal-only --file new --receipt R_A` is refused, exit 1, `(J7)`, meta byte-identical. The control is every seal of
  a run's own receipt (J3, RCP2, UN1, RR1, RR2, RR6), which must still pass.
- **J5's receipt** is built by the synthetic `receipt` helper, so it gains `journalSha256` (the stored journal's sha)
  among its fields. That is a fixture change, not a row change.
- **Order:** D1's core first (green as frozen above). Then the J7 row is added and run red against that core: red
  exactly {J7}, every other row green. Then J7's code: writer **46 of 46**, run 8 of 8.
- **W8 plant S-J7:** the seal's journal comparison disabled. Red exactly {J7} under the writer grader.

**S-JN, RE-REGISTERED before any W8 run (2026-11-14 09:09Z).** The set above ("red exactly {J1-J6, JR1}" for "the
journal read as always empty") was wrong for any single plant. J4 is graded by the write-ahead put, J5 by the seal's
clear, J6 by the stale line, and JR1 by the replay's own read. None of those depends on the diff reading the journal. And a
reader forced to "absent" would also turn J7's own comparison against every journaled seal (RCP2, J3, J5, and the UN
rows behind RCP2's sealed store).
- **The plant, stated exactly:** in `keyLevelMain`, the diff ignores the journal (`pendingKeys` forced empty). This is
  the one property the journal exists for.
- **S-JN-W** (the writer grader): red exactly **{J1, J2, J3, J7}**. J7 goes red too, which a first draft of this line
  missed (corrected before any run). In J7's row, run B's own diff is empty, because its source is prev. With the
  journal ignored, B writes no journal, so A's journal survives, and the old receipt matches it and seals.
- **S-JN-R** (the run grader): red exactly **{RR6}**. The replay still refuses (JN1), but the key-level write then
  changes nothing, and the orphan survives the seal.

**Two earlier plants' sets grow with D1's and J7's rows, re-registered here before any W8 run (2026-11-14 09:10Z):**
- **S-GR8** (`--no-seal` writes meta anyway, as the string `planted`): every later read of that meta fails to parse.
  So the rows that run after a write and then read meta go red too:
  - J1, J2 and J3 (run B refuses);
  - J4 (the journal's `since` is the original meta's, not "planted"'s);
  - J5 (the seal refuses);
  - J7 (the seal refuses, but without `(J7)`);
  - JR1 (RCP2's sealed store is never made).
  - **Red exactly {GR8, RCP2, UN1, UN2, UN3, J1, J2, J3, J4, J5, J7, JR1}.** J6 is a dry run on a fresh store, so it
    stays green.
- **S-VAL** (`same()` always true): every verify's GR10m control refuses to judge. So the rows that need a verify PASS
  go red too: J3, J7, and JR1 (no sealed store). **Red exactly {GR10m, GR10a, RCP2, GR10, GR11, UN1, UN2, UN3, J3, J7,
  JR1}.** J5 seals a synthetic receipt, so it stays green.
- **Unchanged, checked row by row:**
  - S-GR9 (GR9's checks off): J7's own check still refuses its row;
  - S-TMP (the seal's clear also uses a `tmpDir`, so TMP1 alone);
  - S-RR3 (RR6's verify passes either way);
  - the guards, freeze, health and reconcile plants.
- **The W8 re-run's BASELINE becomes:** guards 63, writer **48** (46 here, plus 2o's SN1 and SN1-ctl, added minutes
  later), freeze 4, run **8**, routes-health 11, reconcile 1. None of the 18 plants' sets includes SN1 or SN1-ctl: the
  count line is printed by every verify, under every plant.

**Cost:** per run, +1 KV read (the journal); per writing run, +1 KV write (the journal put); per seal, +1 KV delete. On
the first attended run (4a): `pending: none` in both environments' dry runs, which joins 4a's predicted lines. Anything
else is a STOP before any write.

**W8:**
- the writer and run declared sets grow (+7, +1);
- every anchor is re-checked with the anchor tool;
- one plant is proposed, **S-JN** (the journal read as always empty): red exactly {J1, J2, J3, J4, J5, J6, JR1} plus
  {RR6} under the run grader. As two plants: S-JN-W graded by the writer, S-JN-R by the run.

**Outside the set:** stop.

### 2o. D3's waiver condition: each verify counts leftover sentinels (ruled 2026-11-14 by 07:40Z; registered 09:11Z, before the code)

D3 was WAIVED on one condition: "each verify LISTS any it finds, as a count". The verify already enumerates every `rt:`
key, and counts the ones the corpus does not expect as `extra`. It now also prints, on its own line, how many of those
are the writer's sentinel shape (`^rt:ZZ[0-9A-F]{5}S$`): `sentinels: <n> leftover rt:ZZ sentinel key(s)`. A count
only, never a key, and not a failure: a leftover sentinel is inert. The verify's verdict is unchanged.

| row (writer selftest) | the test | red today because |
|---|---|---|
| **SN1** | the written store with one planted leftover sentinel (`rt:ZZ0A1B2S`): the verify prints exactly `sentinels: 1 leftover rt:ZZ sentinel key(s)` (a whole-line compare) and still exits 0 | the line does not exist |
| **SN1-ctl** | the same store with none: exactly `sentinels: 0 leftover rt:ZZ sentinel key(s)` | the line does not exist |

**Red-first, predicted:** writer red exactly **{SN1, SN1-ctl}**, the other 46 green. **After:** writer **48 of 48**.
**W8:** the writer's declared set becomes 48. No plant anchor is in these lines.

### 2p. F1: S-VAL's corrected set, and the FAIL text it prints (the owner's ruling, 2026-11-14; registered 16:25:44Z, before any run)

**The owner's words** (relayed): *"W8: F1. Write the corrected expectation (13) down before the re-run, and keep the
original miss on the record as a miss."* The miss is recorded in section 7. The run below is ONE run, and any failure,
instrument or verdict, stops and goes to the owner, with no re-run.

**S-VAL's corrected set, 13 rows:** {GR10, GR10a, GR10m, GR11, J3, J7, JR1, RCP2, **SN1, SN1-ctl**, UN1, UN2, UN3}.
- **The rule (2n's own):** S-VAL (`same()` always true) makes every verify that checks values refuse to judge at GR10m
  (exit 2). So every row that needs such a verify to PASS, or to exit 0, goes red.
- **Every value-checking verify call in `routes-writer.selftest.sh`, row by row:**
  - RCP2, GR10m and GR10a (~190), GR10 (~199) and GR11 (~205): in the set.
  - **SN1 (~211) and SN1-ctl (~213):** each asserts `rc = 0` and the count line. The line prints at
    `verify-routes.ts` ~317, before the control at ~330-332, so the exit half is what goes red. These are the two that
    were missed.
  - UN1-UN3 (~231), J3 (~286) and J7 (~301): in the set. JR1 (RCP2's sealed store is never made): in the set.
  - FKV (~186) is a production verify that FK1 refuses before any value check, so it is not in the set.
- `same()` is called only at ~330 (the control) and ~344 (the values), both after the count line.
- **This derivation was made after the 15:55Z reading**, so that reading grades nothing (section 7). This run grades
  the set frozen here.
- **The driver carries it:** S-VAL's `want` in `sabotage-routes-weekly.mjs` becomes these 13. That is the same commit as
  `--show-fail`, and no other plant's `want`, anchor or replacement changes.

**`--show-fail <id,...>`, print-only, added to the driver before the run.**
- For the planted run, it prints the whole `FAIL <id>: ...` line of each named row, as the grader's selftest printed it.
- It changes no grader, row, plant, set or exit code.
- **Its control:** GR10m's FAIL text is fixed by the selftest (`bad GR10m "no control line"`), so it must print exactly
  `FAIL GR10m: no control line`. A `--show-fail` that cannot print a line whose text is known is not believed.
- `node --check` must parse the changed driver, and the anchor check must read 18 plants, each anchor exactly once,
  against it, before the run.

**The run:** `env -u BLIPSCOPE_TOKEN_FILE -u ROUTES_KV_TOKEN -u CLOUDFLARE_API_TOKEN node
scripts/sabotage-routes-weekly.mjs --only S-VAL --show-fail SN1,SN1-ctl,GR10m`, after the driver's full baseline.

**Predicted:**
- **BASELINE:** guards 63, writer 48, freeze 4, runs 8, health 11, reconcile 1; 0 red.
- **S-VAL: as registered**, red exactly the 13 above.
- **The printed lines, each a whole-line prediction:**
  - `FAIL SN1: exit 2; the count line 1 time(s)`;
  - `FAIL SN1-ctl: exit 2; the count line 1 time(s)`;
  - `FAIL GR10m: no control line` (the control).
- `SABOTAGE PASSED (1 plant(s), after a full baseline)`, exit 0.
- **After:** restored, sha equal; porcelain 0; 0 temp leftovers.

**The refutation branch, pre-registered:** any other text on SN1 or SN1-ctl, for example `the count line 0 time(s)` or an
exit other than 2, refutes the cause given in section 7. Any other red set, a BLIND, GR10m's line absent or different,
or any other outcome is a STOP that goes to the owner, with no re-run.

### 2q. The backup before any delete, its undo, and the re-review's N7, N2 and N3 (registered 2026-11-14 17:07:52Z, before the code)

**The owner's words** (relayed): *"Before deleting, save the 827 routes (keys and values) to a private file, so the run
can be undone."* The reviewer ruled the design (2026-11-14):
- the backup lives inside the writer;
- the undo carries meta and the journal's prior state;
- BK-SAME is added;
- it goes in this follow-up PR after #708 (merged as `620a215d`), with W8's anchor check re-run read-only against it;
- it must merge before 2026-11-18 16:00Z.

**Why inside the writer.** The list to back up is the writer's own `dels`, computed in `keyLevelMain` after the guards.
A separate tool would have to derive that list a second time, which is the second-path hazard this repo names.

**`--backup <file>`** (key-level, a writing run only). After PFX1 and the anchor, and BEFORE the write-ahead journal and
the first write, the writer:
1. **refuses `(BK0)`, exit 2, before any KV call,** when `<file>` lies inside any git work tree or already exists. It
   also refuses `--backup` combined with `--dry-run`, `--seal-only` or `--replay`, since none of those deletes;
2. reads the values of exactly `dels` (bulk get), plus the raw `meta:routes` and journal it has already read;
3. **refuses `(BK1)`, exit 1, nothing written,** unless it holds exactly `dels.length` keys, each with a non-empty value;
4. writes `{v: 1, env, runId, sentinel, meta, journal, keys}` through `routes-backup.ts`'s `writeBackup()`, with mode
   600 on POSIX. It reads the file back, and **refuses `(BK2)`, exit 1, nothing written,** unless the read-back equals
   what was written;
5. prints `backup: <n> key(s), meta and journal saved, sha256 <hex>`: a count and a hash, never a key.

**`--max-deletes` in a writing run without `--backup` is refused `(BK3)`, exit 2.** So the attended over-cap path cannot
skip the backup. A dry run with `--max-deletes` stays allowed (4a's step 2), and the scheduled run never passes it.

**`--restore <file>`** (key-level), the undo. It re-puts every key and value in the file, and re-puts `meta` as it was.
It restores the journal's prior state, deleting `meta:routes-pending` if the file recorded none. It deletes the run's
sentinel if it is present. PFX1 covers every key it touches, and it prints counts only.
- **Why meta and the journal, beyond the request as worded:** after a seal, re-putting only the 827 keys would leave
  `meta:routes` describing the post-run state. The next run's diff takes its deletes from the snapshots meta names, and
  those lack the 827. So the restored keys would never be in `ours`, never deleted again, and counted as `extra` for
  good.

**N7 (unknown flags).** parseArgs refuses any argument it does not know: exit 2, `(UF)`, naming the flag, before any KV
call.
- **Checked before this registration:** every flag in the two selftests, the run script and the workflow that the
  writer's parser does not know belongs to another tool. Those are the verify's `--check-values` and `--expect-absent`,
  wrangler's `--binding` and `--remote`, `--max-time`, `--jq`, `--no-install`, FK1's `--check`, and notify's `--class`
  and `--count`. No writer invocation carries one. So N7 is predicted to turn no existing row red.

**N2 (J7's two sides).** The receipt's `journalSha256` is taken from a `readPending()` after the put. The seal already
hashes a `readPending()`, so both sides hash bytes read by the same reader. Today the writer hashes the string it put
(~807, ~862), and the seal hashes `kv key get`'s raw stdout (~504, ~619).

**N3 (substrings).** J6's plan check and G4n's reason check become whole-line or whole-clause compares, each through
one shared comparator with a near-miss control, as M1c.

**Rows, red first.** The rows, a stub `routes-backup.ts` (exports that do nothing) and the fake KV's get-suffix mode are
added first. Then everything is run against `620a215d`'s code.

| row | selftest | the test | before the code |
|---|---|---|---|
| **BK-W** | writer | run A (`--file new --no-seal --backup <private>`): the file's `keys` are exactly the run's delete set (equal to `--out-deleted`'s), each value equal to the pre-run store's | red: `--backup` is ignored, so there is no file |
| **BK-M** | writer | the same file: `meta` equals the pre-run `meta:routes`, and `journal` records the pre-run journal (none) | red: no file |
| **BK-H** | writer | the printed `backup: ... sha256 <hex>` line's hash equals the file's sha256 (a whole-line compare) | red: no line |
| **BK0** | writer | `--backup` naming a path inside a git work tree: exit 2, `(BK0)`, store byte-identical, no file | red: ignored, the run proceeds |
| **BK0d** | writer | `--backup` with `--dry-run`: exit 2, `(BK0)` | red: ignored, exit 0 |
| **BK1** | writer | one planted empty value among the delete set: exit 1, `(BK1)`, store byte-identical | red: the run deletes it, exit 0 |
| **BK3** | writer | `--max-deletes 1000` in a writing run without `--backup`: exit 2, `(BK3)`, store byte-identical | red: it runs |
| **UNDO1** | writer | run A with `--backup`, verified and sealed; then `--key-level --restore <file>`: every key in the fake store, meta and journal included, byte-identical to the pre-run snapshot | red: `--restore` is ignored, and without `--file` the run refuses, so nothing is restored |
| **UNDO-ctl** | writer | the same without the restore: the store DIFFERS from the snapshot, so UNDO1's comparison can fail | green before and after |
| **BK-SAME** | writer | two fresh fake stores, the same run A on each, one with `--backup` and one without: the stores are byte-identical, with `meta:routes-pending` compared with its `runId` masked (random per run by J7's design), and the two runs' out-files hold equal sets | **green before (and NOT a red-first):** today `--backup` is ignored, so the two runs are trivially the same. Its value comes after the code: the backup cannot change what the run does |
| **BK-SAME-ctl** | writer | BK-SAME's comparator, given the store after a run and the pre-run snapshot, reports a difference, so BK-SAME can fail | green before and after |
| **UF1** | writer | `--no-seal --dryrun` (a dry run's typo on a writing command line): exit 2, `(UF)`, the flag named, store byte-identical | red: `--dryrun` is ignored, and the run WRITES |
| **UF2** | writer | `--no-seal --bakup <f>`: the same | red: ignored, and the run writes |
| **UF-ctl** | writer | `--dry-run`, correctly spelled, on the same fixture: exit 0 | green before and after |
| **J7w** | writer | with the fake's get-suffix mode (`ROUTES_FAKEKV_GET_SUFFIX`, a newline appended to every `kv key get`; the fake's only), a run, its verify and its own seal PASS | red: J7 refuses the run's own seal |
| **J7w-ctl** | writer | under the same mode, J7's old-receipt case still refuses | green before and after |
| **J6x** | writer | J6's comparator, given a plan line reading `delete 250`, rejects it | red: the substring test accepts it |
| **BK2** | guards | `writeBackup()` with an after-write hook that flips one byte: throws `(BK2)` | red: the stub does not read back |
| **G4nx** | guards | G4n's comparator, given `11 removed shard(s) not named`, rejects it | red: `includes` accepts it |
| **BK2s** (the reviewer's condition) | guards, static | `ingest-routes.ts` calls `writeBackup(` exactly once, with exactly two arguments (no hook). The hook is a function parameter only, which no flag or environment variable reaches | red: there is no call yet |

**Amended before any code** (the reviewer's acceptance and the fixtures, 2026-11-14):
- **UF1 and UF2 carry `--no-seal`.** Without it, KL1 refuses the typo'd command first (exit 2, the wrong rule), and the
  row would test KL1, not the parser.
- **UNDO1, UNDO-ctl, BK-SAME and BK-SAME-ctl compare the store key by key:** every key present on both sides, and every
  value byte-equal. The fake's JSON file follows insertion order, so a whole-file byte compare would fail on order alone.

**Amendment 2, before any code: the backup covers EVERY key the run touches, not only `dels`.** Found while writing
UNDO1's fixture (2026-11-14 ~17:25Z). It supersedes steps 2, 3 and 5 above, the `--restore` paragraph, BK-W and BK1.
- **The defect in the design as accepted:** the fixture's run A writes 70 keys (30 changed, 40 added) and deletes 25.
  A backup of `dels` alone restores the 25, but leaves the 30 changed keys at their NEW values and the 40 added keys in
  place. So UNDO1 would fail after the code, and "so the run can be undone" would be false for any run that writes.
- **For 4a the two designs agree** (writes 0, deletes 827), so the first run's prediction is unchanged in substance.
- **Step 2 becomes:** it reads the pre-run values of exactly `writes ∪ dels` (bulk get), recording `null` for a key
  absent before the run.
- **Step 3 (BK1) becomes:** it refuses, exit 1, nothing written, unless it holds an entry for every touched key, and
  every key to DELETE has a non-empty pre-run value. A delete of a key that holds no value means the plan and the store
  disagree. A key to WRITE may be `null` (it was added).
- **Step 5's line becomes:** `backup: <n> key(s) (<d> to delete, <w> to write), meta and journal saved, sha256 <hex>`.
- **`--restore` becomes:** it re-puts every non-null key at its recorded value, and deletes every key recorded as
  `null` (the run added it). Meta, the journal and the sentinel are as before.
- **BK-W becomes:** the file's `keys` are exactly the run's touched set (`--out-written`'s keys plus `--out-deleted`).
  Each holds its pre-run value, or `null` where the pre-run store lacked the key.
- **BK1 is unchanged in its fixture** (a planted empty value on a key to delete) and in its prediction.
- **The red-first sets and the counts are unchanged.**

**Amendment 3, before any code: a `null` is an OBSERVATION, never a default** (the reviewer, 2026-11-14, on amendment
2). The undo DELETES a key the backup records as `null`. So a `null` that came from a failed read would make the undo
delete a key that existed: the reassuring-direction failure.
- **A `null` only from a positive "not found":** the key present in the bulk get's answer with the value `null`. A read
  error, a requested key missing from the answer, or a short answer REFUSES: `(BK-R)`, exit 1, nothing written.
- **Cross-checked against the plan, which already knows each key's class:**
  - a key the plan calls CHANGED or DELETED must hold a non-null pre-run value;
  - a key the plan calls ADDED must be `null`.
  - **The exception, stated:** a key in a CURRENT journal (an unsealed run's) may legitimately be present or absent, so
    it is recorded as observed and not class-checked.
  - Any other disagreement means the store is not the proven snapshot: `(BK-X)`, exit 1, nothing written.
- **Rows (writer selftest), red against `620a215d` first:**
  - **BK-R:** with the fake's `ROUTES_FAKEKV_BULKGET_OMIT=1` (the fake's only; it drops the first requested key from
    each bulk-get answer), a run with `--backup`: exit 1, `(BK-R)`, store byte-identical. Red today: `--backup` is
    ignored, and the run writes.
  - **BK-X:** a fake store seeded so that one key the plan calls ADDED already holds a value, with `--backup`: exit 1,
    `(BK-X)`, store byte-identical. Red today: ignored, and the run overwrites it.
- **Red-first, re-registered:** writer red exactly **{BK-W, BK-M, BK-H, BK0, BK0d, BK1, BK3, BK-R, BK-X, UNDO1, UF1,
  UF2, J7w, J6x}**; guards red exactly {BK2, G4nx, BK2s}. **After the code:** writer **67 of 67**, guards 66 of 66.

**Red-first, predicted:**
- writer red exactly **{BK-W, BK-M, BK-H, BK0, BK0d, BK1, BK3, UNDO1, UF1, UF2, J7w, J6x}**; green: UNDO-ctl, BK-SAME,
  BK-SAME-ctl, UF-ctl, J7w-ctl and the 48 earlier rows;
- guards red exactly **{BK2, G4nx, BK2s}**, the other 63 green.

**After the code:** writer **65 of 65**, guards **66 of 66**, run 8 of 8, freeze 4 of 4; `typecheck:scripts` exit 0; 0
temp leftovers.

**W8 is not re-run** (the owner's "once"). Its anchor check is re-run read-only against this code: 18 plants, each
anchor exactly once. None of the changes touches a plant's anchor:
- S-J7's anchor is the seal's comparison (~621), which N2 leaves as it is;
- S-JN's is `pendingKeys` (~726);
- parseArgs holds no anchor.

**Outside the set:** any other red, a regression in an earlier row, or an anchor not exactly once is a stop.

### 2r. The review of #723 at `1f57d913`: nine fixes before merge (the reviewer, 2026-11-14; registered 18:22:53Z, before the code)

The review found nothing that lets the first production run delete before a verified backup. Because the PR feeds an
attended production run, these are fixed first, each red-first where it is code.

| # | the finding | the fix | rows (red against `1f57d913` unless stated) |
|---|---|---|---|
| 1 | W8's plant sets are STALE: the new rows move them, and W8 runs once (the owner) | re-derive every plant's set from the code, row by row, written down as **"derived, not run"**, after this section's code | none: the driver itself is not run |
| 2 | the restore re-puts the prior journal BEFORE the data deletes, so a failed delete chunk could leave added keys that no journal names | the journal step moves to just before meta: data puts, then data deletes, then the journal, then meta | **RO1** (guards, static): in `restoreMain`, the journal's own `kvChunks` call sits after the data delete and before the meta put. Red: the journal rides in the first put. **UNDO2** (writer): run A unsealed, then run B with `--backup` over A's journal, then the restore: the store equals the pre-B snapshot, A's journal included. Green today, so it is NOT red-first: it is the non-null-prior-journal fixture, and UNDO-ctl shows the comparator can fail |
| 3 | BK-X's "must be found" side is untested | rows, each proved by a plant | **BK-Xc** (a CHANGED key absent from the store) and **BK-Xd** (a DELETED key absent): exit 1, `(BK-X)`, store byte-identical. Green today (the code exists), so NOT red-first. **Plant P-BKX:** both "must be found" checks off; predicted red exactly {BK-Xc, BK-Xd} |
| 4 | the `--prev-also` exemption for an ADDED key was never registered, and the code's comment calls it "stated" | registered here: an ADDED key held only by `--prev-also` is recorded as observed, not class-checked. It is first-run-only, and 4a has 0 writes, so it cannot arise on 11-18. If the exemption were wrong, the backup would still record the value it observed, so the undo stays true. Rowless, with that reason. The comment is corrected. 4c's STOP list now reads "ANY BK refusal", with BK-X's safe-direction stop predicted | none (the reason above) |
| 5 | BK0: any non-zero git exit counts as "outside a work tree", including 128 for dubious ownership or an unreadable `.git` | only git's own "not a git repository" answer allows the path; any other failure REFUSES. The git call becomes an injectable function parameter (the CLI passes none) | **BK0g** (guards): an injected answer of exit 128 with "dubious ownership" is refused. **BK0e** (guards): an injected spawn error is refused. **BK0n** (guards): an injected exit 128 with "not a git repository" is allowed: the control. **BK0s** (guards, static): `ingest-routes.ts` calls `backupPathRefusal(` exactly once, with one argument. Red today: BK0g, BK0e (the injected answer is ignored, and the real git answers "not a repository" for the temp path). BK0n and BK0s are green today |
| 6 | a value-taking flag swallows the next flag: `--readback --dry-run` drops `--dry-run`, and with `--no-seal` that run WRITES | every value-taking flag refuses a missing value or one starting with `--`; `--readback` refuses anything but `on` or `off`. All `(VF)`, exit 2, before any KV call | **VF1** `--no-seal --readback --dry-run`; **VF2** `--readback maybe`; **VF3** `--file --no-seal`. Each: exit 2, `(VF)`, store byte-identical. Red today: the run proceeds |
| 7a | RS0 says "alone" but accepts `--max-deletes`, `--allow-*`, `--receipt` and more | parseArgs records every flag SEEN; `--restore` refuses any flag but `--key-level`, `--env` and `--restore` | **RS0b:** `--restore <f> --max-deletes 1000`: exit 2, `(RS0)`, store byte-identical. Red today |
| 7b | a stale backup, restored after later runs, would orphan keys | a STATE check (RS2). The restore proceeds only when (a) the current journal is a v1 journal whose `runId` is the backup's, or (b) there is no journal and the current meta is the one this run sealed: its `sourceCommit` is the backup's `source`, and its `prevSourceCommit` is the backup's `prevSource`. The backup gains `source` and `prevSource`, the run's own commits | **RS2:** run A backed up, verified and sealed; then run B (`--prev new --file prev --no-seal`, unsealed); then A's backup is restored: exit 2, `(RS2)`, store byte-identical from the post-B store. Red today. **UNDO3** (the (a) branch): run A with `--backup`, unsealed, then the restore: the store equals the pre-run snapshot. Green today, so NOT red-first. UNDO1 is the (b) branch |
| 8 | types | at backup time, a bulk-get value that is neither a string nor the answer's `null` refuses `(BK-R)`. RS1 refuses a backup whose values, journal, `runId`, `source` or `prevSource` are not the right types | **BK-T:** a key to delete holding a number in the fake store: exit 1, `(BK-R)`, store byte-identical. **RS1t:** a backup with one value a number: exit 2, `(RS1)`, store byte-identical. Both red today |
| 9 | tests | UNDO1 asserts the seal CHANGED meta before the restore: meta parses and names the new source (`"2"` x 40). G4nx compares the whole clause: G4n's reason must contain the exact clause `1 removed shard(s) not named` as one `; `-separated part | UNDO1 and G4nx strengthened, both green today and after |

**Also, outside the code:** 4b gains the Worker's TTL'd `rt:` puts as a before-S-ON item. 4c's STOP list now reads
"ANY BK refusal". Mode 600 is POSIX-only, as written; the file holds no secret (accepted).

**Red-first, predicted** (the rows added, the code at `1f57d913`):
- writer red exactly **{RS0b, RS1t, RS2, BK-T, VF1, VF2, VF3}**; green: UNDO1 (strengthened), UNDO2, UNDO3, BK-Xc,
  BK-Xd and the 70 earlier rows;
- guards red exactly **{BK0g, BK0e, RO1}**; green: BK0n, BK0s, G4nx (whole clause) and the 66 earlier rows.

**After the code:** writer **81 of 81**, guards **71 of 71**, run 8 of 8, freeze 4 of 4; `typecheck:scripts` exit 0.
- **Then ONE plant run, P-BKX:** both "must be found" checks off, red exactly {BK-Xc, BK-Xd}, restored sha-equal.
- **Then W8's sets, derived and not run** (item 1), and the anchor check read-only.

**Outside the set:** any other red, or a regression in an earlier row, is a stop.

**Where the writer rows are graded:** GR8, GR9, PFX1, RB1, KL1, and W3's GR10, GR10m, GR10a, GR11, RCP1, RCP2, FKV and UN1-UN3, run in a new
`proxy/scripts/routes-writer.selftest.sh`, through the fake KV only. W7 wires it into `workers.yml` beside
`routes-guards.selftest.mts`.

### 2s. W8 at main, in F1's form, and the backup's readiness (the owner's order 6, 2026-11-16; registered before any run)

**The owner's words** (relayed, 04:49Z): *"W8's F1 re-run and the 827-route backup, ready for the Nov 18 route run."* The
reviewer accepted two readings (05:01Z):
- **W8:** ONE full W8 run at main's code, in F1's form. Nothing has read W8 at the code Wednesday runs: the four plants
  whose sets #723 moved (S-GR8, S-VAL, S-JN-W, S-J7) are marked "DERIVED, NOT RUN" in the driver (2r item 1).
  `--only S-VAL` would read one of the four.
- **The backup:** READINESS, not a new backup. A backup is taken only inside the writing run, because BK0d refuses
  `--backup` with `--dry-run` by design, and a separate reader would be the second path #723 avoided.

**The checkout, made LF** (the owner, 2026-11-16 15:02Z, "eol: yes"):
- the commands: `git worktree add --no-checkout --detach <path> <main sha>`, then
  `git -C <path> -c core.autocrlf=false -c core.eol=lf reset --hard <main sha>`.
- **Why:** `.gitattributes` begins `* text=auto`, so a default checkout on Windows writes CRLF whatever `core.autocrlf`
  says. On 2026-11-16 that made S-FK1's anchor, which spans a newline, read 0 times. The blobs are LF.
- Then, before `npm ci`: 0 CRLF in `proxy/src` and `proxy/scripts`, with a planted control that reads 2.
- **The 11-18 run's checkout is made the same way, with the same assertion.** W8 vouches only for the bytes it read.

**Before the run, read-only:**
- the anchor check: 18 plants, each anchor exactly once;
- the declared counts, from the driver's own `declared()`: guards 71, writer 81, freeze 4, runs 8, health 11,
  reconcile 1;
- every plant's `want` is inside its grader's declared set, except S-RC6's. Reconcile declares the one row RC5-RC6 and
  reads a plant's red set from inside that row's text, by design;
- no other session's vitest or sabotage run is live, since the health grader runs vitest on this PC.

**The run:** `env -u BLIPSCOPE_TOKEN_FILE -u ROUTES_KV_TOKEN -u CLOUDFLARE_API_TOKEN node
scripts/sabotage-routes-weekly.mjs` from `proxy/`, all 18 plants, fake KV only, no network write. It starts after
2026-11-16's rehearsal end line, outside S2 and the rehearsal.

**Predicted:**
- **BASELINE:** guards 71, writer 81, freeze 4, runs 8, health 11, reconcile 1, every declared set read in full, 0 red.
- **Every plant "as registered", red exactly its driver `want`.** The four that 2r derived are read for the first time:
  - S-GR8: {GR8, RCP2, UN1, UN2, UN3, J1, J2, J3, J4, J5, J7, JR1, UNDO1, UNDO2, UNDO3, RS2, J7w, J7w-ctl};
  - S-VAL: {GR10m, GR10a, RCP2, GR10, GR11, UN1, UN2, UN3, J3, J7, JR1, SN1, SN1-ctl, UNDO1, RS2, J7w, J7w-ctl};
  - S-JN-W: {J1, J2, J3, J7, J7w-ctl, UNDO2};
  - S-J7: {J7, J7w-ctl}.
  The other 14 keep the sets they read on 2026-11-14 at 15:55Z (section 7), each checked unchanged by 2r.
- `SABOTAGE PASSED (18 plant(s), after a full baseline)`, exit 0, with empty stderr.
- **After:** every plant restored sha-equal; porcelain 0; the tree equal to HEAD; 0 `routes-`/`verify-` temp leftovers.

**The backup's readiness, recorded with the run:**
- **(a)** The planned path, `~/.config/blipscope/routes-backup-<env>-<UTC stamp>.json`, for staging and for production,
  is checked read-only through the writer's own `backupPathRefusal()` (BK0's rule, `routes-backup.ts`). Predicted: null,
  meaning allowed, for both.
  - Control 1: a path inside the W8 checkout is refused, "the path lies inside a git work tree".
  - Control 2: the folder itself is refused, "the backup file already exists".
- **(b)** The backup, undo and restore rows read green inside the BASELINE:
  - the writer's 24: BK-H, BK-M, BK-R, BK-SAME, BK-SAME-ctl, BK-T, BK-W, BK-X, BK-Xc, BK-Xd, BK0, BK0d, BK1, BK3, RS0,
    RS0b, RS1e, RS1t, RS1v, RS2, UNDO-ctl, UNDO1, UNDO2 and UNDO3;
  - the guards' 7: BK0e, BK0g, BK0n, BK0s, BK2, BK2s and RO1.

**Outside the set:** any OFF, a BLIND, an anchor not exactly once, a CRLF reading, or an instrument failure is a STOP.
Nothing is re-run; the reviewer decides whether it goes to the owner.

## 3. CI

Predicted in its own commit before the code push, from main's CI after its last workflow change. The new selftests are
steps inside `workers.yml`'s existing job, so the check-run total is expected unchanged. `routes-refresh.yml` has no
`pull_request` trigger, so it adds no check-run to a PR. Both are stated as predictions, with an outside-the-set row.

**CI-C1, the first code push (predicted 2026-11-13 ~18:40Z, before the push).** The push carries W1, the parse and
`readMeta` refactor, the fake KV, the anchors and W2 stage 1. It changes `proxy/scripts/**`, one comment in
`proxy/test/route-mirror.test.ts`, and `docs/`. It changes no workflow.

| row | predicted |
|---|---|
| **CI-C1** | **36 check-runs = 34 success + 2 skipped (promote, version) + 0 other,** across four `pull_request` workflows, all success: device-ids, firmware, no-traffic-captures, workers. The baseline: main's last workflow change is #698 (aa40aa43), whose head ran 36 = 34 + 2. There is none since, on main 287dc5ec. `typecheck:scripts`, which covers the new and changed scripts, passed locally |
| outside the set | any other total or split: stop and decide |

**CI-C1, read: AS PREDICTED.** The head 66b6af9f ran 36 = 34 success + 2 skipped, 0 other, finished and stable at
19:12:12Z. The workers checkout log: `HEAD is now at ac0d449 Merge 66b6af9f... into 287dc5ec...`.

**CI-C2, the FK1 push (predicted 2026-11-13 ~19:13Z, before the push):** **36 = 34 success + 2 skipped + 0 other,**
across the same four workflows. The push changes `proxy/scripts/ingest-routes.ts` and `docs/` only. Main is now
e9aa69a1 (#706, #707), and neither changed a workflow; the last workflow change is still #698. Outside the set: stop and
decide.

The new selftest (`routes-guards.selftest.mts`) is NOT yet a CI step. W7 wires it into `workers.yml` in a later
commit, with its own prediction.

**CI-C3, the stage-2 push (predicted 2026-11-14 ~04:05Z, before the push).**
- **The push carries:** the upper-bound ruling, section 2c, and W2 stage 2 (`ingest-routes.ts`, plus the new
  `routes-fixture.mts` and `routes-writer.selftest.sh`, neither yet a CI step).
- **The baseline:** main is `ce726004` (#713), read with `git ls-remote` at ~04:00Z. The last workflow change is #711
  (`26f486ab`): three steps added to device-ids' one job, and no new job. #703's head ran 36 = 34 + 2 against it.
- **Locally, before the push:** `typecheck:scripts` exit 0. `git merge-tree` against main is clean; main's
  `ingest-routes.ts` change (#703's comment) merges without conflict. #711's coordinate gate on a local merge into
  `ce726004` is in section 7.
- **Predicted: 36 check-runs = 34 success + 2 skipped (promote, version) + 0 other,** across the four
  `pull_request` workflows, all success: device-ids (now also running #711's gate over this PR's added lines),
  firmware, no-traffic-captures and workers.
- **Outside the set:** any other total or split. Stop and decide.

**CI-C4, the W3 push (predicted 2026-11-14 ~04:40Z, before the push).**
- **The push carries:** sections 2d and 2e, W3 (`verify-routes.ts`), the revised FK1 (`routes-fk1.ts`, used by both
  tools), the writer's `--replay`, and the extended selftests. `routes-writer.selftest.sh` is still not a CI step (W7).
- **The baseline:** main is `5fd4da8a` (#714), read with `git ls-remote` at 04:31:52Z. Since CI-C3, #715 and #714
  changed no workflow; the last workflow change is still #711.
- **Predicted: 36 check-runs = 34 success + 2 skipped (promote, version) + 0 other,** across the four
  `pull_request` workflows, all success.
- **Outside the set:** any other total or split. Stop and decide.

**CI-C4b, the push of W13, TK1, W4, W9 and W11 (predicted 2026-11-14 ~05:10Z, before the push).**
- **The push carries:** main `cb65380c` merged in; W13 (`proxy/src/routeshealth.ts` and its test); TK1, W4, W9 and W11
  under `proxy/scripts/`; sections 2f and 7. It changes no workflow: W5, W7 and W10 are the next push, CI-C5.
- **The baseline:** main is `cb65380c` (read with `git ls-remote` at ~05:09Z). No workflow changed since #711.
- **Predicted: 36 check-runs = 34 success + 2 skipped (promote, version) + 0 other,** across the four
  `pull_request` workflows, all success. The workers job now runs `routes-health.test.ts` with RH9-RH9s inside the
  suite; locally it reads 11 of 11.
- **Outside the set:** any other total or split. Stop and decide.

**CI-C5, the push of W5, W7, W10 and the run script (predicted 2026-11-14 ~05:25Z, before the push).**
- **This push CHANGES workflows,** which a `pull_request` run takes from the PR's own merge:
  - `routes-refresh.yml` is new, with no `pull_request` trigger, so it adds no check-run;
  - `workers.yml` gains four steps in its `test` job;
  - `device-ids.yml` gains two steps in its one job.
- **Predicted: 36 check-runs = 34 success + 2 skipped (promote, version) + 0 other.** The four `pull_request`
  workflows all succeed, and each new step passes on Linux, the first time any of them runs there.
- **Outside the set:** any other total or split, or a new step red. Stop and decide; a Linux-only failure is a finding,
  never a re-baseline.
- **Added before the push (2026-11-14 ~05:50Z):** the push also carries W6/W6b (`reconcile-fleet.py` and its selftest,
  which already runs in CI), the temp-dir fix with TMP1 and TMP1-ctl, and W8's driver (not a CI step). None changes a
  workflow, so the predicted total is unchanged. The writer and run selftests are now 25 and 7 rows.

**CI-C6, the push of section 2g, `routes-tmp.ts` and the sweep, SW1-SW5, and W8's driver (predicted 2026-11-14 ~06:30Z,
before the push).**
- **No workflow changes.** The guards selftest step now reads 55 rows, including SW1-SW5, which use `fs.utimesSync` on
  a private temp dir.
- **Predicted: 36 = 34 success + 2 skipped + 0 other.** The four `pull_request` workflows all succeed, and the sweep's
  rows pass on Linux.
- **Outside the set:** any other total or split, or a step red. Stop and decide.

**CI-C6, read: AS PREDICTED** at `76f7ae75`: 36 = 34 success + 2 skipped, finished at 06:56:14Z and identical at
06:57:45Z. It tested `Merge 76f7ae75... into 0c3341d3...`. SW1-SW5 pass on Linux. The device-ids log shows
`routes workflow: OK`, CTL clean, and S1, S3 and S5 each turning exactly their own plants green.

**CI-C7, the push of section 4a (docs only; predicted 2026-11-14 ~07:00Z, before the push):** 36 = 34 + 2. The PR's
diff still touches `proxy/**` and `docs/`, so the same four workflows run. Outside the set: stop and decide.

**CI-C7, read: AS PREDICTED** at `0439ebf4`: 36 = 34 success + 2 skipped, 0 other. The last check finished at
07:14:12Z, and the run was identical at 15:44:21Z and 15:45:23Z. It tested `Merge 0439ebf4... into 6f6dae93...` (the
`test (proxy)` checkout log). Recorded late (read 2026-11-14 15:44Z), before the next push.

**CI-C8, the push of 2h-2p and W8's results (predicted 2026-11-14 16:34:10Z, before the push).**
- **The push carries** everything since `0439ebf4`:
  - the review's fixes, 2h (B1, B2, M1-M3);
  - (b) and (c), 2i;
  - D8, D2 and D5, D4, D6, and D1 with J7 (2j-2n);
  - D3's count, 2o;
  - F1, 2p, and W8's driver changes;
  - the records of CI-C7 and of W8 (the 15:55Z MISS and F1's pass).
- **The workflows:** only `routes-refresh.yml` changes since CI-C7 (M2's `persist-credentials: false`), and it has no
  `pull_request` trigger, so it adds no check-run. `workers.yml` and `device-ids.yml` are as CI-C5 to CI-C7 ran them.
- **The baseline:** main is `1a29bead` (`git ls-remote` at 16:34:10Z). It has had no workflow commit since CI-C7's base
  `6f6dae93`. `git merge-tree` with main is clean.
- **Predicted: 36 check-runs = 34 success + 2 skipped (promote, version) + 0 other,** across the four `pull_request`
  workflows (device-ids, firmware, no-traffic-captures and workers), all success.
- **Each step new since CI-C7 passes on Linux,** the first time it runs there: the guards selftest at 63 (SG1 and SG2
  through `process.emit`), the writer at 48, the run at 8, and W10's D6 plants in device-ids.
- **Outside the set:** any other total or split, or a step red, is a stop. A Linux-only failure is a finding, never a
  re-baseline.

## 4. The staging rehearsal and the first runs

1. **A dry run of each environment**, attended. It prints counts only: `sourceCommit`, rows, writes, deletes by kind
   (surviving shards, removed shards), and which guards would refuse.
2. **The first run's predictions are registered from that dry run:** the exact write and delete counts. Deletes are
   expected near 830: 827, plus the 24ce5424 keys the new source dropped. The overrides are named and counted.
3. **Staging:** the run, verify PASS (presence, values, absence), seal. Its KV writes and deletes are read from
   analytics against the prediction before production is scheduled (condition 5).
   - **The analytics count is an UPPER BOUND only: a cost stop, never a completeness grade** (the reviewer's ruling,
     2026-11-14 ~02:17Z, on (A)'s P5).
     - A read ABOVE the predicted writes plus the stated retry and background allowance stops the run's next step.
     - A read BELOW the prediction grades nothing.
   - **Why:** in (A) the same count read 0.039% under the run's real writes on staging, and 0.052% under on
     production. D1 then showed that none of the missing writes had been stamped outside the window
     (`docs/route-refresh-2026-11.md`, P5 and D1). At that precision the meter cannot say whether a write landed.
   - **Completeness is graded by the run's own receipt and the verify** (condition 8: presence, values and absence),
     never by the meter.
4. **Production:** the same, attended.
5. **The final row, S-ON: turning the schedule on is its OWN step** (ruled 18:23:38Z). It is a one-line PR that
   un-comments the `schedule:` trigger. It is made only after the first attended run's verify PASS (presence, values
   and absence) in BOTH environments, and merged only with the reviewer's approval at its exact sha. It is the change
   that makes production writes happen weekly with no person present, so nothing else rides in it. It must land before
   about 11-24 01:30Z, or the alert fires.

**The owner's deadline** (in the owner's digest): the `routes-refresh` environment, `ROUTES_KV_TOKEN` and `ROUTES_NTFY_TOPIC`
must exist by about **11-22**, leaving margin before the 11-24 alert. Without them the first attended run cannot
happen, and the alert firing is correct.

### 4a. The attended LOCAL first run: predictions, frozen 2026-11-14 ~06:45Z from read-only dry runs through the real KV

**The dry runs** (the reviewer asked for them, 06:4xZ). `--key-level --dry-run` on each environment, through the
helper.
- `--file` and `--prev` are both `24ce5424`. Upstream main is still `24ce54242aca9291432ec67b7bab4d39f038913c`, committed
  2026-11-12T04:49:37Z, read with `gh api` at 06:40:50Z.
- `--prev-also` is `dff309eb`, with that environment's saved pre-(A) manifest.
- Each was run twice: without the overrides, and with `--max-deletes 1000 --allow-removed 5 --allow-shard
  routes/schema-01/R/RSC-all.csv`.

| reading | staging | production |
|---|---|---|
| prev proof | 1591/1591 shard hashes equal meta:routes | 1591/1591 |
| prev-also proof | 1575/1575 (pre-rule plain hash) | 1575/1575 (rule-hashed) |
| writes | **0** (added 0, value changed 0) | **0** |
| deletes | **827**: 715 from surviving shards, 112 from 5 removed shards | **827**: 715, 112 |
| unchanged | 628,956 (every key in the new source) | 628,956 |
| guards, no overrides | G1, G2, G6 ok; G3 (1 shard, RSC), G4 (5 removed), G5 (827 over 250) FAIL, so the deletes are refused | the same |
| guards, with the overrides | all six ok; "plan: write 0; delete 827" | the same |
| receipts | none: a dry run writes no out-file and no receipt | none |
| stderr | wrangler's config warnings only | the same |

**What the dry runs cost:** 4 KV READ operations, one `kv key get meta:routes` per dry run. That is from the code path;
analytics cannot isolate 4 reads among production's ~200k a day. Nothing was written, deleted or listed.

**The run, on each environment, staging first:**
1. **Re-read upstream main.** If it is not `24ce5424`, these predictions are void: STOP, and re-register from a fresh
   dry run.
2. **The dry run with the overrides,** which must print exactly the table above. Anything else: STOP.
3. **`--key-level --no-seal`** with the same overrides and `--readback on` (the test identity), with `--out-written` and
   `--out-deleted`. Predicted:
   - PFX1 passes, and the anchor reads absent;
   - bulk puts: 1 key, the sentinel, in 1 chunk;
   - bulk deletes: **827** in 1 chunk, then the sentinel's cleanup;
   - the sentinel's provenance is proved; canaries 3 or more of 5;
   - `sample: 0/0`, since there are no written keys;
   - `wrote 0 route keys (+1 sentinel); deleted 827`;
   - the out-files hold written 0 and deleted 827.
4. **The verify,** with `--check-values`, `--expect-absent` and `--receipt`. Predicted:
   - coverage PASS, 1591/1591 and 628956/628956;
   - **extra keys 0** (before (A)'s first run there were 827; any runtime negative rows since then are counted and
     reported, never a stop);
   - **GR10m does not print:** with 0 written keys there is no value to compare, so only the absent control GR10a runs,
     and it must read null;
   - `values: checked 0`; `absence: checked 827, absent 827, PRESENT 0`;
   - `receipt: written`.
5. **The seal:** `--seal-only --receipt <r> --source-date 2026-11-12T04:49:37Z`. Predicted: `meta sealed: rows=628956
   written=0 deleted=827 mode=key-level source 24ce54242aca readback=on`, with meta's `sourceCommit` and
   `prevSourceCommit` both `24ce5424...`, and `sourceCommittedAt` 2026-11-12T04:49:37Z.
6. **`/healthz`, twice, at least 11 minutes after the seal:**
   - `builtAt` is the seal time, rows 628956, ageDays 0, stale false;
   - `sourceCommittedAt` appears only if a deploy carrying W13 has happened by then (the 11-16 deploy carries main as it
     stands, which does not yet include #708).

**Predicted KV cost per environment:**
- writes 2 (the sentinel, meta);
- deletes 828 (827 and the sentinel);
- lists about 630 (the verify's enumeration);
- reads about 850 (meta, plus 9 bulk-get calls over the 827 deleted, plus the one control key).
- All of it inside the included amounts: about $0.

**Outside the set: STOP BEFORE ANY WRITE** (the reviewer's branch):
- a delete count above 827;
- any delete outside the route prefix (PFX1 or G6);
- any write count other than 0;
- a proof other than 1591/1591 and 1575/1575;
- any guard other than the six ok under the overrides;
- upstream no longer at `24ce5424`.
Each of these refuses at steps 1-3 before the first write, and the writer's PFX1 and G6 refuse again inside step 3 on
their own.

**A known limit, stated now:** the next weekly run on an unchanged source replays the LAST change, `24ce5424 ->
24ce5424`, which is empty. So the 827 deletes are verified once, at step 4, and never again by a replay. A later source
change re-derives deletes from its own snapshots.

### 4b. S-ON's entry conditions: the review's D1-D10 (the reviewer, 2026-11-14 ~07:09Z)

**The rule:** S-ON's PR is not opened until every row below is either FIXED, red-first, with its row named here, or
WAIVED by a ruling recorded here. Each was checked against the code before it was written down. Line numbers are at
`88ab4467` and are given with the function or text, so they survive a later edit.

| | the finding | verdict, from the code | consequence | the fix proposed (each red-first) |
|---|---|---|---|---|
| **D1** | writes from a run that did not seal are invisible to later runs | **CONFIRMED.** The diff is against the SEALED `--prev` only: `const writes = [...newVal].filter(...)` (`keyLevelMain`, ~699) compares with `prevVal`, and `const ours = new Set([...prevKeys, ...alsoKeys])` (~658) feeds the deletes (~666). The verify checks values only for the run's own written set (`bulkGet(Object.keys(written))`, verify-routes.ts ~335) and counts every other `rt:` key as `extra`, never a failure (~311) | (i) a run writes K=V1 and does not seal (deletes refused, a verify FAIL, a failed chunk, a cancel). The next source has K back at the sealed value V0, so K is not in the next diff, and the wrong V1 is verified around and SEALED. (ii) An unsealed run ADDS K, and the next source drops it. K is not in `ours`, so it is never deleted: an orphan for good, counted as `extra` | a **write-ahead journal**. Before its first write, a run records its written and deleted key sets under `meta:routes-pending` (PFX1 gains exactly that key). The next run unions every pending set into its diff base: each pending key is rewritten to the new source's value, or deleted if the new source lacks it. The seal clears the journal. Rejected: verifying every value each run, about 629k KV reads per environment per run, which the budget cannot carry. **Rows:** J1 (case i on the fake: K ends at V0 after the next run), J2 (case ii: K is deleted), J-ctl (a sealed run leaves no journal) |
| **D2** | PFX1 runs only after the dry-run return | **CONFIRMED.** `if (args.dryRun) {` returns at ~691; PFX1's count is at ~708 | a clean dry run cannot predict a PFX1 refusal. The refusal still comes before any write (fail-safe), and on the two pinned sources PFX1 counts 0 outside (section 7, "PFX1 on real data") | count PFX1 over the planned writes and deletes before the dry-run return, and print it in the plan line. **Row:** PFX1d (the fixture with one key out of shape: the dry run prints `PFX1: 1 outside` and exits 1) |
| **D3** | key-level leftover sentinels are never swept | **CONFIRMED.** The comment at ~741 says "swept next run", but `keyLevelMain` (606-786) lists no `rt:ZZ`. The only sweep is the full mode's, "SWEEP STALE SENTINELS FIRST" (~967). A leftover sentinel is not in `ours`, so no delete reaches it | harmless to devices (no corpus callsign begins with ZZ, ~958), but one key accumulates per failed cleanup, each counted as `extra` | the key-level run sweeps at start: list `rt:ZZ` (a non-device prefix), delete only keys matching `SENTINEL_KEY`, behind PFX1, counts only. The comment is corrected either way. **Rows:** SS1 (a stale sentinel planted in the fake is gone after a run), SS-ctl (a ZZ key that is not sentinel-shaped is left, and counted) |
| **D4** | the full mode is still a production write path | **CONFIRMED in part.** `main()` hands off to `keyLevelMain` only under `--key-level` or `--seal-only` (~788); otherwise the full mode runs with `--env production`. `pfxOk(` appears only in replay (~532), seal (~589) and key-level (~708), never in the full mode. Its meta, "rule 1: the meta key, LAST" (~1164), has no `sourceCommit` and no `mode`. **REFUTED in part:** the full mode deletes no route key (its only deletes are sentinels, ~983 and ~1200), so G5 and G6 have nothing to guard there | a full-mode production run writes without PFX1 and breaks the chain. The next weekly run then refuses as `meta-not-key-level` (routes-refresh-run.sh ~75, RR4): loud, not silent, but every weekly run is blocked until an attended key-level re-seal | refuse the full mode under `--env production` without `--dry-run` (exit 2). The repair path is the key-level verify and repair (RR3). **Rows:** FM1 (production write refused, the fake byte-identical), FM-ctl (a staging dry run still runs) |
| **D5** | `--force-shard` is silently ignored in key-level mode | **CONFIRMED.** It is parsed at ~178 (`"--force-shard") a.forceShards`) and read only in the full mode (~868); `forceShards` appears 0 times in `keyLevelMain`'s range | an attended run that believes it repaired a shard did nothing | refuse `--force-shard` with `--key-level`, `--seal-only` or `--replay` (exit 2), the mirror of K7. **Row:** FS1 |
| **D6** | `check_routes_workflow.py` is weaker than its claims | **CONFIRMED, all four.** SC1's `re.search(r"^on:` (~38) does not match a quoted `"on":`, so the trigger set reads empty and SC1 passes. SC5's `re.findall(r"secrets\.` (~86) misses `secrets['X']` and `toJSON(secrets)`. NPM1 exempts any line matching `npm ci` (~92), so `npm ci && npm install x` passes. SC3 (~83) looks only for `secrets.`, `set -x` and `printenv`, so it misses `bash -x` and a bare `env` | each is a way a later edit could undo an owner's condition while W10 reads OK | SC1 accepts the quoted forms and FAILS CLOSED on an empty trigger set. SC5 matches `secrets[` and `toJSON(secrets`. NPM1 judges each command in a line separately. SC3 adds `bash -x`, `sh -x`, `set -o xtrace` and `env` as a command. **Plants, one each:** SC1q, SC5b, SC5j, NPM1c, SC3b, SC3n |
| **D7** | `/healthz` reads only meta | **CONFIRMED.** `await env.ENRICH_KV.get(META_KEY)` (routeshealth.ts ~69) is the only KV read | a namespace that lost its rows while meta survived would read green, the "green about the subsystem that isn't failing" shape | `/healthz` also reads one pinned canary `rt:` key (an anchor from `routes-anchors.json`) and reports present or absent, with the shape checked and the value never printed. One KV read per call. **Rows:** RH10 (canary absent: routes not ok), RH10c (present: ok) |
| **D8** | `--allow-removed` is a count, not names | **CONFIRMED.** `countArg("--allow-removed"` (~189) parses a number. `g4Removed` (routes-guards.ts ~78) compares it with `removed.length` and never sees a name | `--allow-removed 5` admits ANY five removed shards, not the five a person looked at | repeatable `--allow-removed <shard file>`, like `--allow-shard`. G4 refuses when any removed shard is unnamed. Shard names are airline files, public. **Rows:** G4n (one removed shard unnamed: refused), G4n-ctl (all named: ok). **Note:** 4a's command passes `--allow-removed 5`. If D8 lands before the first run, 4a is re-registered with the five names, from the dry run's `shard(s):` line |
| **D9** | the verify's self-loop FAIL block prints `rt:` lines unmasked | **CONFIRMED.** `manufactured.slice(0, 15)` (verify-routes.ts ~298) prints up to 15 `rt:<callsign> = <o>-<d> [shard]` lines. In the workflow that is a public Actions log. The W3 block already writes its failing keys to a local file and prints only the count; this older block does not | callsigns and endpoints in a public log, against the counts-only rule | the same as W3: the count, plus a local file, never printed. **Row:** VS1 (a fixture self-loop: no `rt:` line in the output; the count line present, as the control) |
| **D10** | `--prev-also` rests on an unpinned local manifest | **CONFIRMED.** `JSON.parse(readFileSync(args.prevManifest` (~640) trusts whatever file is named: the shards are proven against it, but nothing proves the file | a wrong or edited manifest would "prove" a wrong `--prev-also`, so the first run's 827 deletes would rest on it | **pinned here** (sha256, each read twice): `meta-pre-staging.json` `1276a0c25ffc719b412e22f5ce3f6aa03164e4459dd1c40a220512602a6429fb` (86,924 B, 1,575 shards) and `meta-pre-production.json` `846627447b3541d7b963fac0b0ab159d6228fe32b87f7459aee8c636364cc750` (86,938 B, 1,575 shards), the files 4a's dry runs used. The first run's step 1 checks both with `sha256sum -c` before anything else, and stops on a mismatch. `--prev-also` is a first-run-only flag, so the pin covers its only use |

**Not every row must be FIXED before S-ON.** D3, D7 and D9 could be waived by ruling. D1, D2, D4, D5, D6 and D8 are each
a guard that answers a narrower question than it claims. The recommendation is to fix those six before S-ON, and D10 is
satisfied by the pin plus the step-1 check.

**RULED (the reviewer, 2026-11-14, received by 07:40Z), held locally until the owner answers on W8:**
- **FIX BEFORE S-ON:**
  - D1: the write-ahead journal under `meta:routes-pending`, which PFX1 gains;
  - D2;
  - D4, as corrected: no PFX1 in the full mode, and the chain break. The full mode is refused for `--env production`;
  - D5;
  - D6: all four gaps, each planted in its selftest;
  - D8.
- **D8 BEFORE THE FIRST RUN**, not only before S-ON. The first run is the one that lifts `--allow-removed`, so it names the five shards, and 4a is re-registered with the names.
- **WAIVED**, each with its reason:
  - **D3:** a leftover `rt:ZZ…S` sentinel is inert: it is a callsign no aircraft carries. But each verify LISTS any it finds, as a count, so an accumulation is visible rather than silent.
  - **D7:** `/healthz` reads meta, and alerting is the owner's, as this doc's line on `sourceCommittedAt` (section 2c, ~136) already says.
  - **D9:** the self-loop lines are public route data. They are masked anyway the next time that block is touched.
- **D10: PINNED**, read three times. The first run's step 1 runs `sha256sum -c`.

**Added before S-ON (the reviewer's re-review at `8d3492d4`; non-blocking for the first run):**
- **N1:** the journal read's 1 MiB `maxBuffer` (`readPending`) can wedge every run on a big journal. Raise it, as the
  verify does.
- **N4:** SC3 misses `secrets['X']` inside an echo, and `set -ex` / `set -eux`.
- **N5:** the replay-to-write conversion (`routes-refresh-run.sh`, `--prev` == `--file`) leaves later replays with empty
  sets. Their verify then skips GR10m and the value checks, silently. Make it say so, or do not seal prev == source.
- **N6:** journal keys are trusted too far: a journal naming a meta key passes PFX1, and only G6's shape test stops its
  delete. Check journal keys against `MIRROR_KEY` on read (JN2), and limit the data plan's PFX1 to mirror and sentinel
  keys.
- None of these can bite on 11-18. The first run writes the first journal (N1, N6), N5 needs a replay, and N4 the
  schedule.
- **The Worker's TTL'd `rt:<cs>` puts** (`enrich.ts` ~556, the runtime route cache) can make a later WRITING run meet a
  spurious BK-X on an ADDED key: the cache holds a key the snapshot lacks. The first run has 0 writes, so it cannot meet
  this (the reviewer's re-review of #723, 2026-11-14). Before S-ON, decide how a backed-up weekly run treats such a key.

### 4c. The first run, re-registered with the backup (section 2q)

4a stands, with one step added and one stop branch:
- **Step 3 gains `--backup ~/.config/blipscope/routes-backup-<env>-<UTC stamp>.json`.** That is beside the token file,
  outside every git tree. Predicted, before the journal and the first write: `backup: 827 key(s) (827 to delete, 0 to
  write), meta and journal saved, sha256 <hex>` (2q's amendment 2). The hash is recorded in the run's record at 12 hex.
- **STOP before any write: ANY BK refusal** (BK0, BK0d, BK1, BK2, BK3, BK-R, BK-X), or any count other than 827 to
  delete and 0 to write (re-registered by 2r). **Predicted, and in the safe direction:** if any of the 827 (deleted keys
  held only by `--prev-also`) is absent on production, BK-X refuses the first run before any write, because a DELETED
  key must be found.
- **After the run,** the file is checked once more against its recorded sha256 (`sha256sum`), and it stays where it is.
  The undo, if it is ever needed, is `--key-level --restore <file> --env <env>`, attended. It is a production write, so
  it needs the owner's word.
- **Cost per environment:** about 827 KV reads for the backup (9 bulk gets), on top of 4a's ~850. So about 1,680 per
  environment and about 3,350 for both: about $0. An undo, if ever run, writes 828 keys and deletes up to 2 per
  environment.

### 4d. The first run against merged main `7606224c`, and an EARLY read-only reading (registered 2026-11-14 19:22:53Z)

**The code** is main `7606224c` (#723's squash): `--backup`, `--restore` and every refusal of 2q and 2r. The run on
2026-11-18 16:00Z takes its checkout from main's sha at that moment. If main has moved, the list of commits touching
`proxy/scripts/` since `7606224c` is read first, and any change to the writer, the verify or the guards stops the run
until it is planned.

**The inputs: one private folder, outside every git tree** (`~/.config/blipscope/routes-first-run/`; git there says
"not a git repository"). They were copied from the session scratchpad on 2026-11-14, because the two pre-(A) manifests
cannot be re-made: (A)'s seal replaced the meta they record. Each was read twice:

| file | sha256 (12) | |
|---|---|---|
| `meta-pre-staging.json` | `1276a0c25ffc` | D10's pin |
| `meta-pre-production.json` | `846627447b35` | D10's pin |
| `sd-24ce5424.tar.gz` | `28ab57d0a9ba` | `--file` and `--prev` |
| `sd-dff309eb.tar.gz` | `620ff8f41820` | `--prev-also` |

**The run's order, per environment, staging first** (4a's steps, with 4c's backup):
0. `sha256sum` of the two manifests against D10's pins. A mismatch is a STOP.
1. Upstream main re-read with `gh api`. It must be `24ce54242aca`; otherwise these predictions are void: STOP and
   re-register.
2. The dry run with the overrides, which must read exactly as the early reading below.
3. The write: `--key-level --no-seal --readback on` with the overrides, `--out-written`, `--out-deleted` and
   `--backup ~/.config/blipscope/routes-backup-<env>-<UTC stamp>.json`. The test identity is set.
   - Predicted, before the journal and the first write: `backup: 827 key(s) (827 to delete, 0 to write), meta and
     journal saved, sha256 <hex>`.
   - Then `journal: 827 key(s) recorded in meta:routes-pending before the first write`, and 4a's lines (the sentinel,
     827 deletes, `wrote 0 route keys (+1 sentinel); deleted 827`).
4. The verify, then 5. the seal, then 6. `/healthz`, as 4a.
- **STOP before any write:** ANY BK refusal (BK0, BK0d, BK1, BK2, BK3, BK-R, BK-X); any UF, VF, OVR or FS1 refusal; or
  any count but 827 to delete and 0 to write. The backup file is then checked once more by `sha256sum` and kept.

**The EARLY reading** (approved under the owner's rule that a test starts once it is ready, 2026-11-14). It is
read-only, an EXTRA reading, and it does NOT replace step 2 on 11-18, which re-reads upstream and dry-runs immediately
before the run. Steps 0-2 now, per environment, through the real KV and the helper:
- **0:** both manifests equal their pins.
- **1:** upstream main is `24ce54242aca9291432ec67b7bab4d39f038913c`. A read at 19:22:07Z, made while locating the
  files and before this registration, already said so; it does not count, and step 1 is read again after this commit.
- **2a, the dry run WITHOUT the overrides** (`--key-level --dry-run --env <env> --file sd-24ce5424 --prev sd-24ce5424
  --prev-also sd-dff309eb --prev-manifest meta-pre-<env>.json`). Predicted, the same in both environments except the
  prev-also scheme:
  - `prev proof: 1591/1591`;
  - `prev-also proof: 1575/1575`, `pre-rule plain hash` on staging and `rule-hashed` on production;
  - `pending: none` (new since 4a: no journal exists yet);
  - writes 0 (added 0, value changed 0); deletes 827, which is 715 from surviving shards and 112 from removed shards;
  - G1, G2 and G6 ok;
  - G3 FAIL (1 shard, RSC);
  - G4 FAIL, with `shard(s):` naming exactly the five of 2j;
  - G5 FAIL (827 over 250);
  - `plan: write 0; delete NONE (refused), so the run would NOT seal`;
  - exit 0.
- **2b, the same WITH the overrides** (`--max-deletes 1000 --allow-shard routes/schema-01/R/RSC-all.csv` and the five
  `--allow-removed` names). Predicted: all six guards ok, and `plan: write 0; delete 827; seal: never in-run
  (--seal-only after a verify PASS); PFX1: 0 outside`, with exit 0.
- **KV reads:** one `meta:routes` get and one journal get per dry run, so 2 x 4 = **8** in all. That corrects 4a's "4",
  which predates D1's journal read.
- **Outside the set:** any other line, count or exit. Stop with nothing further run, and report.

### 4e. The run's T-0 checklist (frozen 2026-11-17, before the run on 2026-11-18 16:00Z)

Each row is read, in order, before 4d's step 0. A row that does not read as written is a STOP: nothing runs, and the
reviewer is told. 4d's steps and predictions are unchanged.

| # | the check | reads |
|---|---|---|
| T0.1 | **W8 passed at main** (section 2s, the owner's order 6). | |
| | the run itself | 2026-11-16 20:13:30-21:05:43Z at main `3741501b`; baseline 71/81/4/8/11/1 with 0 red; 18 of 18 plants as registered, including the four derived sets (S-GR8, S-VAL, S-JN-W, S-J7); stderr 0; readiness (a) 4/4 and (b) green |
| | the local record, kept in the session's scratchpad: the driver's log (2,314 bytes, sha256 `344a3de63855`), its meta (sha256 `2ee32dd58f1f`) and its stderr file (0 bytes) | both hashes re-read equal at T-0. Section 7 gets the full write-up in this run's record PR |
| T0.2 | **W8 still covers the writer.** The writer's inputs, from an esbuild bundle of `scripts/ingest-routes.ts` (11 inputs, 0 under `src/`) and `scripts/routes-backup.ts` (1 input), each compared between `3741501b` and the run's main | none changed. At plan time (main `0fc8c1d3`), the only commit touching `proxy/scripts/` since `7606224c` is #734, and its one file there (`sabotage-wx-opera-fallback.py`) is not an input. Any changed input: STOP until planned (4d's rule) |
| T0.3 | **the run checkout is LF.** `git worktree add --no-checkout --detach <path> <main sha>`, then `git -C <path> -c core.autocrlf=false -c core.eol=lf reset --hard <main sha>`, then a byte count of CRLF over `proxy/src` and `proxy/scripts` with a planted control (a file of two CRLF lines), then `npm ci` in `proxy/` | the control reads 2; both folders read 0; `npm ci` exits 0; porcelain 0 |
| T0.4 | **backup readiness (a)**, through the writer's own `backupPathRefusal()`, imported from the run checkout's `scripts/routes-backup.ts` | the two planned paths (`routes-backup-staging-<stamp>.json` and `routes-backup-production-<stamp>.json` beside the token file) are ALLOWED. Both controls are REFUSED: a path inside the run checkout, and the backup folder itself. 4 cases, 0 off. If the writer cannot be imported from the checkout, the reading is BLIND: STOP |
| T0.5 | **the inputs are present**, one boolean each, in `~/.config/blipscope/routes-first-run/`: the two manifests and the two tarballs of 4d's table. The folder is checked to be outside every git tree | 4 of 4 present; git there says "not a git repository". 4d's step 0 then compares the manifests' sha256 with D10's pins |
| T0.6 | **`--backup` is in step 3's command line** for each environment, and the target file does not exist yet (BK0 refuses an existing path) | present in both; absent before each write |

**Outside the set:** any other reading. That includes a hash that differs, a changed writer input, a CRLF count above 0
or a control not reading 2, a readiness case OFF, or an input absent. Each is a stop, with nothing run, and is reported.

### 4f. T0.0, read before T0.1: Wednesday's chain rule (the owner, 2026-11-17 05:47Z; appended below the frozen 4e)

**The owner's words, verbatim:** "Wednesday's chain rule: radar 10:00Z, logs ~14:00Z, route run 16:00Z; if one fails
or rolls back, the later ones wait for me."

The route run is LAST in the chain. So before T0.1, one more row:

| # | the check | reads |
|---|---|---|
| T0.0 | **neither earlier step failed or rolled back.** The radar deploy (10:00Z, `docs/wx-opera-fallback-deploy.md` section 6c), and then the logs slot (12:30-15:00Z, `docs/workers-logs-invocation-off.md`), each closed as predicted with no rollback. Read from each step's own report to the reviewer, not from memory | each closed as predicted with no rollback, or did not start (the reading below) |

- **Either step failed** (once it had started: a stop, or an outcome other than "as predicted") **or rolled back.** Then the route run
  **waits for the owner**: nothing runs, the reviewer is told, and T0.1 is not read.
- **A step that did not run at all because its own precondition held it** (the radar moved to Thursday for want of
  R0.1's word, or the logs slot not started; nothing deployed, nothing changed in production). **The reviewer's reading,
  2026-11-17, which the owner may override:** that is neither a failure nor a rollback, so the route run goes ahead on
  its own preconditions (4e). The owner is told at that moment.
- **A step that STARTED** (any deploy command run) and then did not complete as predicted counts as a FAILURE: the route
  run waits for the owner.
- 4e's rows and 4d's steps are unchanged.

### 4g. The commit the run uses, named; its D0 by procedure (2026-11-17, appended below 4f)

**The owner's words, 2026-11-17 18:53Z (relayed by the reviewer), verbatim, the parts that govern this run:** "rule: by
procedure Wed. [...] name each of Wednesday's three commits in the plans."

**The commit: EXPECT = `4a02123ca992031d60bd9592e3084c9ccf34041f`** (main, read 2026-11-17 19:46Z). It replaces 4d's
"the run [...] takes its checkout from main's sha at that moment": T0.3's LF checkout is made at EXPECT, and T0.2 compares
the writer's inputs between `3741501b` (W8) and EXPECT. 4d's steps and 4e's other rows are unchanged.

**At plan time** (read 2026-11-17 19:50:16Z), the commits since `3741501b` that touch `proxy/scripts/` or the lockfile
are two, neither a route tool file:
- `c7f73d10` (#744): `device-label.ts` and `device-label.selftest.mts`;
- `3815844f` (#734): `sabotage-wx-opera-fallback.py`.

The `routes-*` files, `ingest-routes.ts`, `verify-routes.ts`, `token-file.ts` and `kv-rest.ts` have 0 commits. T0.2's
bundle compare at T-0 is still the proof.

**D0, by procedure.** These are printed after T0.0 and before T0.1, and any mismatch is a STOP:

| D0 | prints | predicted |
|---|---|---|
| D0-H | `git rev-parse HEAD` in T0.3's checkout | EXPECT, in full |
| D0-A | `git ls-remote` for main = M; `git merge-base --is-ancestor EXPECT M` | exit 0 |
| D0-B | `git log --format='%h %s' EXPECT..M -- proxy/scripts/ proxy/package-lock.json` | empty. A commit listed here (a merge after this plan, in the run tool's folder) stops the run until it is planned |
| D0-D | `git status --porcelain -- proxy/` in T0.3's checkout, after `npm ci` | empty |

**Wednesday's three commits, named:**
- the radar step: `4a02123ca992031d60bd9592e3084c9ccf34041f` (`docs/wx-opera-fallback-deploy.md` 6d);
- the logs step: `4a02123ca992031d60bd9592e3084c9ccf34041f` (`docs/workers-logs-invocation-off.md` 7a);
- this run: `4a02123ca992031d60bd9592e3084c9ccf34041f`.

### 4h. Re-registration against upstream `b775753b`: the dry run's predictions (2026-11-18, appended below 4g, before any dry run)

**Why.** 4d's step 1 requires upstream main to be `24ce54242aca`, or "these predictions are void: STOP and
re-register". Upstream moved:
- **UPSTREAM PIN = `b775753b72807c8f1c8480e101eeb2edb727c55a`**, committed 2026-11-18T04:49:25Z, read with `gh api` at
  16:38:06Z. That is 3 commits after `24ce5424`.
- Wednesday's run did not take place (the chain rule, 4f). The owner moved it to **Friday 2026-11-20 10:00Z**.

This section registers the DRY RUN against the new source. **The run itself (4d's steps 3-6) is not re-registered
here**: it is no longer delete-only (see "What this changes" below), and it gets its own registration before Friday.

**The pin is re-read before every dry run below, and again on Friday.** If upstream has moved off the pin, these
predictions are void (4d step 1's rule): stop and re-register.

**The new input,** beside 4d's four in the same private folder (`~/.config/blipscope/routes-first-run/`, outside every
git tree):

| file | bytes | sha256 (12) | |
|---|---|---|---|
| `sd-b775753b.tar.gz` | 6,328,382 | `4b4add33e1e6` (read twice) | `--file`; fetched from codeload by the full pin. Its root folder is `standing-data-<pin>`, so the writer reads its commit from it |

4d's four inputs were re-read at 16:38Z: each equals its pin (`1276a0c25ffc`, `846627447b35`, `28ab57d0a9ba`,
`620ff8f41820`).

**How the predictions are computed: NOT with the writer.**
- An independent transcription of the writer's own rules reads the three tarballs:
  - the key is `rt:<CALLSIGN>`;
  - a row is skipped when it has no `AirportCodes`, holds `unknown`, or has fewer than 2 legs;
  - the value is the two endpoints, mapped from ICAO to IATA, with a rotation rendered as its outbound leg;
  - deletes are (the keys of `--prev` ∪ the keys of `--prev-also`) minus the keys of `--file`;
  - G1-G6 at their thresholds.
- **Its control: on 4a's inputs it reproduced every number the writer printed on 2026-11-14:** writes 0; deletes 827
  (715 from surviving shards, 112 from 5 removed shards); 628,956 unchanged; G3 naming RSC; G4 naming the five; G5 827
  over 250; G1, G2 and G6 ok.
- KV is assumed to be as 4d left it, and that assumption is what the two proofs and the pending line check:
  `meta:routes` built from `24ce5424`, and no journal (no first run has happened).

**Predicted, the same in both environments** (`--key-level --dry-run --env <env> --file sd-b775753b --prev
sd-24ce5424 --prev-also sd-dff309eb --prev-manifest meta-pre-<env>.json`, through the helper, from a checkout of
EXPECT; `git diff --name-only EXPECT main -- proxy/` is empty, so EXPECT's writer is main's):

| line | predicted |
|---|---|
| new source | 1,592 shards, 629,491 rows parsed, 0 skipped, 629,491 usable; 6,413 airport mappings, 0 malformed |
| prev proof | `1591/1591` |
| prev-also proof | `1575/1575`: `pre-rule plain hash` on staging, `rule-hashed` on production |
| sources | `new b775753b7280, prev 24ce54242aca, prev-also dff309eb01cf` |
| pending | `none` |
| **writes** | **2,562** (added 539, value changed 2,023) |
| **deletes** | **830** (718 from surviving shards, 112 from 5 removed shards) |
| guards, no overrides (2a) | G1 ok; G2 ok (50 of 50 anchors); G3 FAIL, `shard(s): routes/schema-01/R/RSC-all.csv`; G4 FAIL, the five of 2j (BES, CLH, KES, RLA, TEZ; 112 keys); **G5 FAIL, 830 over 250**; G6 ok. Then `plan: write 2562; delete NONE (refused), so the run would NOT seal`, `PFX1: 0 outside`, exit 0 |
| guards, 4d's overrides unchanged (2b) | all six ok. `plan: write 2562; delete 830`, `PFX1: 0 outside`, exit 0 |
| KV reads | 2 per dry run (meta and journal), so 8 in all |

**The deletion count, and how it is made.** **830, exactly, in both environments:**
- 4 keys that `24ce5424` holds and `b775753b` no longer does;
- plus 826 of the 827 keys only `dff309eb` holds. One of the 827 is back in `b775753b`, so it is rewritten, not deleted.

The range is that single value. The computation reproduced the writer's own count exactly on known inputs, so a
different number means the predictor and the writer disagree, or KV is not what 4d says. Either is a stop, never a
rounding.

**Outside the set (X):** any of the following stops the dry runs with nothing further run.
- any other deletion or write count, proof, `pending` line, guard verdict or shard name;
- a non-zero exit;
- upstream off the pin when a dry run starts.

The writer's numbers are reported beside these, and nothing is re-run and no override changed until the reviewer rules.
**And none of the above, if the output is in a shape not foreseen here, means the instrument is unreliable at this
step: stop and decide.**

**What this changes for Friday, stated now and NOT planned here:**
- The run becomes 2,562 writes and 830 deletes, not 0 and 827.
- So 4a's and 4c's write-side predictions are void: the backup count, the journal size, `wrote 0`, the verify's
  `values: checked 0` and the seal line.
- 4d's overrides still cover the guards (830 is within `--max-deletes 1000`, and G3 and G4 name the same shards).
- Friday's run needs its own registration of steps 3-6, from these dry runs, before 10:00Z.

### 4i. Friday's run, steps 3-6, predicted from 4h's dry runs (2026-11-18, appended below 4h; nothing runs before Friday's go)

**4h's dry runs read as predicted** (2026-11-18 16:59-17:00Z, from EXPECT's checkout).
- On both environments the writer printed `key-level writes: 2562 (added 539, value changed 2023); deletes: 830 (718
  from surviving shards, 112 from 5 removed shard(s))`.
- Without the overrides the deletes were refused. With 4d's overrides the plan was `write 2562; delete 830`.
- PFX1 read 0. The proofs read 1591/1591 and 1575/1575, and pending read none.

This section predicts the rest of the run from those readings. 4a's and 4c's write-side lines (`wrote 0`, 827, the
backup and journal counts, `values: checked 0`, the seal line) are replaced here. Everything else in 4a-4g stands. That
includes the T-0 rows, D0 by procedure, EXPECT `4a02123c`, the backup path rules, and the chain rule (4f).

**Before step 2, on Friday:**
- **Upstream is re-read first. It must be 4h's pin, `b775753b72807c8f1c8480e101eeb2edb727c55a`.** If it has moved,
  4h and this section are void: stop before step 2 and re-register.
- **T0.0, the chain rule, with the new dates:** the route run waits for the owner if Thursday's logs step failed or
  rolled back. A step that started and did not complete as predicted counts as a failure (4f), and that includes its
  #736 half being recorded NOT PROVEN (`docs/workers-logs-invocation-off.md` 7b rule 4).

**Step 2, the gate before any write:** the dry run with the overrides must read exactly as 4h's 2b, in that
environment, immediately before step 3. Step 3 re-derives the same diff, so a step 2 that matches 4h is what proves step
3's counts before anything is written.

**Step 3, the write**, as in 4d:
- the command is `--key-level --no-seal --readback on` with the overrides, `--out-written`, `--out-deleted` and
  `--backup`, with the test identity set.

Predicted, in order:

| line | predicted |
|---|---|
| PFX1 | passes (prints nothing) |
| anchor | `anchor: ZZ<id>A is absent through the live path (as required)` |
| **backup** | `backup: 3392 key(s) (830 to delete, 2562 to write), meta and journal saved, sha256 <hex>`. 3,392 = 2,562 + 830; the sets are disjoint, because a deleted key is absent from the new source |
| BK-X / BK1 | pass. A CHANGED key (2,023) and a DELETED key (830) must be found; an ADDED key (539) must be not found, except the 1 key `--prev-also` holds (2r item 4) |
| **journal** | `bulk put 1 (1/1) ...`, then `journal: 3392 key(s) recorded in meta:routes-pending before the first write` |
| puts | `bulk put 2563 (2563/2563) ...` (2,562 plus the sentinel, 1 chunk of at most 10,000) |
| deletes | `bulk delete 830 (830/830) ...` (1 chunk) |
| **wrote** | `wrote 2562 route keys (+1 sentinel); deleted 830` |
| sentinel | `sentinel: ZZ<id>S on attempt <n> after <s>s (PROVENANCE PROVED)`, within 8 attempts |
| canaries | `canaries: <n>/5`, n of 3 or more |
| cleanup | `cleanup: rt:ZZ<id>S deleted` |
| sample | `sample: 12/12 written keys read back byte-identical` (stride 213 over 2,562) |
| last | `not sealed: meta:routes is untouched. Seal with --seal-only --receipt <the verify's receipt>.` |
| out-files | written 2,562 keys; deleted 830 |

**Step 4, the verify**, with `--check-values`, `--expect-absent` and `--receipt`:

| line | predicted |
|---|---|
| expected | `expected: 1592 shards, 629491 distinct keys` (from an independent transcription of the verifier's own count; 24ce5424 reads 1591 and 628,956, as 4a's coverage did) |
| actual | `actual: 629491 keys present under rt:`, plus any runtime extras (information) |
| coverage | `shards complete: 1592/1592`, `keys present: 629491/629491`, `RESULT: PASS -- every expected key present, in every shard` |
| self-loops | `values: 0 manufactured self-loops (38 genuine circular routes, which are real)`. The same transcription reads 38 on 24ce5424 and 38 on b775753b. **Graded:** 0 manufactured. The 38 is information |
| extra keys | `extra keys under rt: not in the corpus: 0`. Information, never a stop (4a's rule) |
| sentinels | `sentinels: 0 leftover rt:ZZ sentinel key(s)`. Information (D3) |
| **GR10m** | **prints now**, because there are written keys: `CONTROL (GR10m): ... 1 mismatch (must be exactly 1)` |
| GR10a | `CONTROL (GR10a): the made-up key reads null (must be null)` |
| **values** | `values: checked 2562, match 2562, MISMATCH 0, ABSENT 0` |
| **absence** | `absence: checked 830, absent 830, PRESENT 0` |
| receipt | `receipt: written`, holding written 2562 and deleted 830 |

**Step 5, the seal:** `--seal-only --receipt <r> --source-date 2026-11-18T04:49:25Z` (the pin's commit time). Predicted:
`meta sealed: rows=629491 written=2562 deleted=830 mode=key-level source b775753b7280 readback=on`, then
`journal: meta:routes-pending cleared`. Meta's `sourceCommit` is the pin, `prevSourceCommit` is `24ce5424...`, and
`sourceCommittedAt` is `2026-11-18T04:49:25Z`.

**Step 6, `/healthz`, twice, at least 11 minutes after the seal** (the health read caches meta for 10 minutes):
- `builtAt` is the seal time; rows 629491; ageDays 0; stale false; maxAgeDays 10.
- **`sourceCommittedAt: "2026-11-18T04:49:25Z"` appears.** This changes 4a: the code serving both environments
  (`fcc33692`, built on `074863fc`, and `4a02123c` if Thursday's step lands) reports it whenever meta carries it.

**Order and time:**
- Staging runs steps 3-6 first. Production starts only after staging's step 6 reads as predicted.
- Each environment takes about 25 minutes: the verify enumerates the namespace, and step 6 waits 11 minutes.

**KV cost per environment, about:**
- writes 2,566: the journal, 2,563 puts and meta;
- deletes 831-832: 830, the sentinel, and the journal's clear;
- reads about 6,800: the backup's 3,394, the verify's 3,394, the sample, meta and the journal;
- lists about 630.
- All of it is inside the included amounts: about $0.

**Outside the set (X), by where it happens:**
- **Before any write (steps 1-2, or a refusal inside step 3 before the journal):**
  - upstream off the pin;
  - step 2 not reading as 4h's 2b;
  - any BK refusal (a runtime row already under an ADDED key, for one, is BK-X);
  - PFX1, JN2, or an unreachable or answering anchor.
  - Each refuses on its own or is a stop. Nothing has been written. Report.
- **After the first write (step 3's remaining lines, step 4 or step 5):**
  - meta is untouched until step 5, so the store reads as unsealed and the journal names every key the run touched.
  - Do not verify or seal past an off line. Stop, report, and keep the backup, checked against its sha256.
  - **The owner decides** between leaving the run unsealed for a re-run, and the undo (`--key-level --restore <file>
    --env <env>`, attended, a production write). Nothing is undone by reflex.
- **Step 6 off** (rows, stale, sourceCommittedAt absent): report. The seal stands unless the owner says otherwise.
- **None of the above,** if a line appears in a shape not foreseen here: the instrument is unreliable at this step.
  Stop and decide.

**The run checkout (the reviewer's rule, 2026-11-18, the same as Thursday's logs step).** A disk read at prep decides
T0.3's checkout, and the choice and its reading are written in the run's record:
- **29.8 GiB or more free:** a fresh LF checkout at EXPECT, as T0.3 says.
- **Otherwise:** reuse the session's existing checkout at EXPECT, the one 4h's dry runs ran in. Its HEAD must equal
  EXPECT, its status must be empty including untracked files, T0.3's CRLF control must be re-run (control 2,
  `proxy/src` and `proxy/scripts` 0), and `proxy/node_modules` must be present. The same commit gives the same evidence.

### 4j. The upstream check re-registered as an ancestry gate (the reviewer's ruling, 2026-11-19 22:08Z; appended below 4i, before the gate's code)

**Why.** 4i's first rule before step 2 is "Upstream is re-read first. It must be 4h's pin". An early read-only reading
(2026-11-19 22:07:10Z, an extra reading that does not replace Friday's) found it is not:
- upstream main is `8c2510f4a8a5c77692408ecc88663854294e32f8`, committed 2026-11-19T04:49:35Z;
- its parent is the pin. The compare `pin...main` reads `ahead`, ahead_by 1, behind_by 0, 25 files.

So 4h and 4i were void as registered. Upstream's commits seen so far land at about 04:49Z (2026-11-12 04:49:37Z,
11-18 04:49:25Z, 11-19 04:49:35Z). A pin taken any earlier day can be off again by 10:00Z, so re-pinning only moves the
problem. Nothing ran on the route step between the reading and this section.

**The ruling (the reviewer, 2026-11-19, the parts that govern this run, verbatim):** "OPTION (1), done properly as the
RE-REGISTRATION 4i asks for, not as an edit [...] the pin stays b775753b [...] Upstream re-read at T0 is a GATE ON
ANCESTRY: PASS only if the compare reads status "ahead" or "identical" with behind_by 0. ahead_by and the commit list
are printed as INFORMATION. "behind", "diverged", a missing pin or an unreadable compare is a STOP."

**What stays, unchanged:**
- **The pin: `b775753b72807c8f1c8480e101eeb2edb727c55a`.** The input is `sd-b775753b.tar.gz` (sha256 `4b4add33e1e6`),
  and the seal's `--source-date` is `2026-11-18T04:49:25Z`.
- **Every count in 4h and 4i.** They rest on the pinned tarball and on KV, not on upstream's head. Step 2's dry run
  re-proves them before any write, in each environment.
- EXPECT `4a02123c`, the T-0 rows (4e), D0 by procedure (4g), the chain rule (4f, with 4i's dates), the checkout rule,
  4i's steps 3-6 and their outside-the-set rules.

**What changes: only the upstream check.** 4i's "It must be 4h's pin [...] If it has moved, 4h and this section are
void" is replaced by the gate below. It runs **before each environment's step 2**, twice in all. A STOP at either is a
stop before any write in that environment and in everything after it.

**The gate, G-UP** (a session tool, `route_upstream_gate.py`; its sha256 is recorded with the rows below):
- **Input:** one read of `gh api repos/vradarserver/standing-data/compare/<pin>...main`, cut down by `--jq` to `status`,
  `ahead_by`, `behind_by`, the base and merge-base shas, and each listed commit's sha and committer date. Also gh's exit
  status. The compare's file patches can hold standing-data rows, so they are never saved or printed.
- **PASS (exit 0) only if ALL hold:**
  - gh exited 0, and the extract parses with every field present;
  - the base sha AND the merge-base sha both equal the pin, in full;
  - `status` is `ahead` or `identical`;
  - `behind_by` is 0.
- On PASS it prints `ahead_by <n>` and each commit after the pin (sha12 and date) as **information**.
- **STOP (exit 1) otherwise**, naming the condition that failed. That covers `behind`, `diverged`, a missing pin (the
  compare does not resolve and gh exits non-zero), an unreadable or partial extract, a base or merge-base that is not
  the pin, and any shape not foreseen here.

**Stated plainly: production's routes lag upstream** by the commits after the pin, until the next weekly run. Both
environments' `/healthz` will read `sourceCommittedAt: "2026-11-18T04:49:25Z"` (the pin's time), not upstream's
newest. At this reading the lag is 1 commit (25 files), within a weekly refresh. The owner is told as information
(the reviewer).

**Red first: predicted here, before the gate's code exists.** Each row prints its whole output and the gate's exit code.

| row | input | predicted |
|---|---|---|
| G1 | synthetic `behind`: ahead_by 0, behind_by 1, base = the pin, merge-base another sha | STOP, exit 1 |
| G2 | synthetic `diverged`: ahead_by 1, behind_by 1, base = the pin, merge-base another sha | STOP, exit 1 |
| G3 | synthetic `identical`: ahead_by 0, behind_by 0, base = merge-base = the pin, no commits | PASS, exit 0, `ahead_by 0` |
| G4 | synthetic `ahead`, behind_by 0, base = the pin, but merge-base another sha | STOP, exit 1 (merge-base is not the pin) |
| G5 | unreadable: gh exit 1 and an empty extract | STOP, exit 1 |
| G6 | real, a MISSING pin: the live compare from a made-up 40-hex base | STOP, exit 1 (gh exits non-zero) |
| G7 | real, today's compare from the pin, read when the row runs | PASS, exit 0; information `ahead_by 1` and `8c2510f4a8a5 2026-11-19T04:49:35Z` |

- **G7's one foreseen variant:** if upstream commits again before G7 runs, the reading is PASS with ahead_by 2 or more
  and `8c2510f4a8a5` first in the list. That is still as predicted, and the count is reported.
- **Outside the set:** any other verdict, exit code or shape on any row. Stop and report. 4j is not used on Friday
  until the rows read as predicted.

#### 4j's red-first rows, as read (2026-11-19 22:29:14-22:29:17Z; appended below the frozen 4j)

**The tools:** the gate `route_upstream_gate.py` (sha256 `e271c7ceb361`), the read script `route_upstream_read.sh`
(`d1f029741e2a`) and the row driver `r4j_rows.sh` (`33f969bbebe3`). The driver read the pin from 4j as committed at
`ab3fa9b25efa`, never typed.

**The driver's first run went BLIND (22:27Z) before any row.** `MSYS_NO_PATHCONV=1` stopped the `/c/...` path given to
native `git -C` from being converted (exit 128), so the doc did not read. Nothing ran: no gate call, no synthetic
input, no live read. The reviewer recorded it as an instrument failure and approved one fix, `git -C "$(cygpath -m
"$W")"` on that line (the driver's sha256 was `ae36042e1e29` before it), and one run. The gate and the read script
were not changed.

| row | read | |
|---|---|---|
| G1 | `G-UP STOP: status is 'behind' (ahead_by 0, behind_by 1)`, exit 1 | as predicted |
| G2 | `G-UP STOP: status is 'diverged' (ahead_by 1, behind_by 1)`, exit 1 | as predicted |
| G3 | `G-UP PASS: status identical, behind_by 0, base = merge-base = the pin b775753b7280`; `ahead_by 0`; exit 0 | as predicted |
| G4 | `G-UP STOP: the merge-base is not the pin`, exit 1 | as predicted |
| G5 | `G-UP STOP: the compare did not resolve (gh exit 1)`, exit 1 | as predicted |
| G6 | live, a made-up base: gh exit 1 (`Not Found (HTTP 404)`); `G-UP STOP: the compare did not resolve (gh exit 1)`, exit 1 | as predicted |
| G7 | live, from the pin: gh exit 0; `G-UP PASS: status ahead, behind_by 0, base = merge-base = the pin b775753b7280`; information `ahead_by 1` and `8c2510f4a8a5 2026-11-19T04:49:35Z`; exit 0 | as predicted |

**ALL SEVEN AS PREDICTED.** At this reading the routes would lag upstream by 1 commit.

**One observation, which no row predicted.** On G6's 404, gh still wrote the response's error body (125 bytes, a "Not
Found" message) to stdout, through `--jq`. So a failed compare does not leave the extract empty. The gate stopped on
gh's exit status, which it checks first. Reading the gate's code, the same body would also be stopped by the field
checks: it has no `ahead_by`, and its fields are not the foreseen set.

**On Friday,** G-UP runs through the read script before each environment's step 2, using the gate and the read script
at the shas above.

## 6. PR1: a route-write Worker endpoint against the KV token, priced (a note for the rotation decision, about 90 days)

**The alternative.** The workflow holds no KV token. It POSTs batches of `[key, value]` and `delete` lists to a
route-write endpoint on a Worker. The Worker holds its own secret, accepts only the route key set (PFX1's shapes,
checked server-side) and writes through its existing `ENRICH_KV` binding. The GitHub secret then authorizes route
writes on one endpoint and nothing else.

| | the KV token (as built) | a Worker endpoint |
|---|---|---|
| **what the GitHub secret can reach** | every KV namespace on the account, read and write | route keys on one namespace per environment, through one endpoint |
| **KV writes and deletes** | the same count either way: about 10,000-14,000 writes a week per environment | the same: the writes are KV writes inside the Worker, priced identically |
| **extra Worker requests** | none | about 15 a run per environment: one per batch of about 1,000 keys (a Worker invocation's KV-operation limit). That is about 130 a month, negligible against 10 M included |
| **extra CPU** | none | parse and validate about 14,000 keys a run: well under one second of CPU a run, negligible against the account's CPU line, which is already over its allowance (about $0.18 a month at today's rate) |
| **account-wide cost difference** | | **about $0 a month** |
| **what it removes** | | the account-wide KV reach of a secret held by CI, which is the owner's stated concern |
| **what it adds** | | a NEW authenticated write path into production KV. It needs its own guards: the secret compared in constant time, the key-shape check server-side (PFX1 again, not trusted from the client), a per-run batch cap, a rate limit, its own audit log line, and a deploy of the proxy (the deploy claim). It is also a second implementation of PFX1, so it carries the "two guards on one rule drift" risk this repo has met before |

**Recommendation for the rotation decision:** the endpoint, if the owner's priority is the KV token's reach. Its cost
is engineering and a guarded write path, not money. That decision is the owner's, at rotation.

## 7. Results, local (2026-11-13)

| row | read | verdict |
|---|---|---|
| W1 red-first | `routes-guards.selftest.mts` against a permissive stub (every guard ok, freeze always run): red exactly {GR1, GR2, GR3, GR3p, GR4, GR5a, GR5b, GR6, GR6s, GR7a, GR7b, GR7c, FZ1, FZ4}; green {GR1c, GR3c, GR4c1, GR4c2, GR4o, GR5c, GR6o, GR6c, GR7c0, FZ2, FZ3} | **as predicted** |
| W1 | the module: 25 of 25 pass. The first draft's GR1 and GR1c used toy counts under the absolute band; GR1c failed and GR1 passed for the wrong reason. They now use counts at 628,956 and assert WHICH rule refused | **as predicted after that fix**, recorded |
| refactor | the full mode's dry run (staging and production, against 24ce5424 and dff309eb) through the fake KV loaded with the saved pre-refresh manifests: 4 of 4 byte-identical before and after `parseSource`, again after `readMeta`, and again after W2. The fake reproduces the real reads (1591/1591, 634/1591 with 568,226, 0/1575) | **as predicted** |
| K1 | staging, `--key-level --dry-run`, `--prev` 24ce5424, `--prev-also` dff309eb with the 08-25 manifest:<br>- proofs 1591/1591 (rule) and 1575/1575 (plain);<br>- writes 0; deletes 827 (715 surviving, 112 from 5 removed shards);<br>- G1, G2, G6 ok; G3, G4, G5 refuse;<br>- plan: delete NONE, so no seal | **as predicted** |
| K2 | the same with `--max-deletes 1000 --allow-removed 5 --allow-shard <G3's one shard>`: all six guards ok; plan "delete 827" | **as predicted** |
| K3-K7 | an override under a schedule exits 5. An unproven `--prev` is refused (957/1596). A mismatched `--prev-also` is refused (NEITHER scheme whole). No `--dry-run` exits 2. A key-level flag in the full mode exits 2 | **as predicted** |
| FK1 | red-first: before the guard, `ROUTES_KV_CLI` with `--env production --dry-run` proceeded through the fake, exit 0 (red). After it: refused with exit 2 and the fake store byte-identical (no call). Key-level `--env production`: exit 2. `GITHUB_ACTIONS=true` with `--env staging`: exit 2. **Control:** `--env staging` through the fake, outside CI: runs (`diff: 1591/1591 ...`). As a consequence, the refactor proof's two production dry runs through the fake are now refused by design; later identity checks use staging | **as predicted** |
| W2 stage 2, the fixture | `routes-fixture.mts` builds synthetic snapshots: 41 shards of 10,000 plus the 50 anchors (prev 410,050 rows, new 410,065; 70 writes, 25 deletes). Its prev manifest uses the writer's own `RULE_REV`, imported. Through stage 1's dry run (the control that the fixture passes the real guards): prev proof 42/42, writes 70 (added 40, changed 30), deletes 25 from surviving shards, G1-G6 all ok | **as predicted** |
| W2 stage 2, red-first | `routes-writer.selftest.sh` against stage 1 (2026-11-14 03:50Z): **12 of 12 red** {KL1, GR8, RB1, PFX1, GR9a, GR9b, GR9c, GR9e, GR9f, GR9g, GR9d, SD1}, with the store byte-identical wherever a row checks it. **Found by the run:** GR8's "a deleted key is gone" half could not fail, because the base store never held those keys. The store is now seeded with the changed and deleted keys at their old values, and re-run red, GR8 names "a deleted key still present" | **as predicted** (all red) |
| W2 stage 2, green | after the code: **12 of 12 PASS**. `typecheck:scripts` exit 0. The full mode's staging dry runs (24ce5424, dff309eb) are byte-identical to their baselines. Production through the fake is refused by FK1, by design. K1's key-level dry run is byte-identical to the committed HEAD's on the same input; the older `k1.out` predates the `shard(s):` lines | **as predicted** |
| W2 stage 2, sabotages | each plant asserted its anchor exactly once and that the file changed, and was restored from a byte copy with sha256 equal:<br>- **S-GR9**, `--seal-only` accepts any receipt: red exactly {GR9b, GR9c, GR9e, GR9f, GR9g}. GR9a still refuses, because it has no receipt at all;<br>- **S-GR8**, `--no-seal` writes meta anyway: red exactly {GR8}.<br>The first S-GR8 attempt did NOT plant: its anchor occurred twice, so the assertion refused. Its unsabotaged "0 red" was not read as a result, and the harness now stops when a plant fails | **as predicted** |
| PFX1 on real data | both pinned sources counted (BOM-aware; the first count read 0 usable, a broken probe, caught because the control demands the writer's own totals): 24ce5424 628,956 usable, dff309eb 619,103, and **0** callsigns outside `^[A-Z0-9]{2,8}$` in either. So PFX1 cannot refuse a real run | **0 outside** |
| W3 + FK1 + replay, red-first | (2026-11-14 04:18-04:19Z) the writer selftest, extended to 22 rows, in an environment with an invalid token and an empty home, so no call could reach real KV: the 12 earlier rows green, and the 10 new rows red exactly as predicted {FKV, GR10m, GR10a, RCP2, GR10, RCP1, GR11, UN1, UN2, UN3}. UN1-UN3 were red through their dependency on RCP2's sealed store, not through their own missing code. The guards selftest: W1's 25 green, and FK1a-h's 9 red (module missing) | **as predicted** |
| W3 + FK1 + replay, green | `typecheck:scripts` exit 0. The guards selftest: **34 of 34**. The writer selftest: **23 of 23** (the 12, FKW, and the 10 W3 rows), run with no token variable present (each checked by name, absent) | **as predicted** |
| a defect found before the sabotage | GR10m's control compared with its own expression, not the comparison the value check uses, so it could not catch a broken comparison. Both now go through one `same()`. Re-checked green, 23 of 23, before any sabotage | **fixed before the run** |
| W3 sabotages | each plant asserted its anchor exactly once, stopped the harness if it did not apply, and was restored from a byte copy with sha256 equal:<br>- **S-FK1**, the credential conditions dropped: the guards selftest red exactly {FK1d, FK1e, FK1f, FK1h}, the writer selftest red exactly {FKW};<br>- **S-VAL**, `same()` always true: red exactly {GR10m, GR10a, RCP2, GR10, GR11, UN1, UN2, UN3}, with FKV and RCP1 green | **as re-registered** (3fa96148) |
| main merged in | `cb65380c` merged into this branch (merge, not rebase) before W13 touched `routeshealth.ts`, which #703 had changed on main. Clean. After it, the guards selftest still 34/34, the writer selftest 23/23 and `typecheck:scripts` exit 0 | **clean** |
| W13, red-first | `routes-health.test.ts` alone (TIME_WAIT 53-230, no other vitest running): red exactly {RH9}; RH1-RH8, RH9c and RH9s green (the field is absent today, so the control and the omission row pass trivially) | **as predicted** |
| W13, green | `routeshealth.ts` passes `sourceCommittedAt` through only in the writer's one form (`YYYY-MM-DDTHH:MM:SSZ`, the same as SD1's), and omits anything else. **11 of 11**. The Worker's `tsc --noEmit` exit 0 | **as predicted** |
| W13, sabotage | **S-RH9s** (registered in the run's own message before it ran): the form check loosened to "any string". Red exactly {RH9s}. Restored from a byte copy, sha256 equal | **as predicted** |
| TK1, the endpoint | read from Cloudflare's docs before the code, not from memory: `GET https://api.cloudflare.com/client/v4/user/tokens/verify` with `Authorization: Bearer`, which answers `{success, result: {id, status, not_before?, expires_on?}}`. An account-owned token verifies at `/accounts/<id>/tokens/verify`. Which kind the owner creates is the owner's choice, so `routes-token-check.ts` asks the user endpoint and then the account one | **documented** |
| TK1, red-first | the guards selftest gains TK1a-d, plus **TK1e, added here before the code: a token that is not active is a failure.** Against the tree before `routes-token-check.ts`: the 34 earlier rows green and the 5 TK1 rows red (module missing) | **as predicted** |
| TK1, green | **39 of 39**: TK1a 13 days warns, `ROUTES_KV_TOKEN expires in 13 days (2026-12-03)`; TK1b 15 days is ok; TK1c no expiry warns; TK1d a failed call fails; TK1e an inactive token fails. `typecheck:scripts` exit 0. With no `ROUTES_KV_TOKEN`, the script prints `ROUTES_KV_TOKEN is not set` and exits 1. Exit codes: 0 ok, 3 warn (W9 maps it to the issue and ntfy), 1 fail | **as predicted** |
| TK1, sabotage | **S-TK1** (registered in the run's own message before it ran): the 14-day threshold replaced with "already expired". Red exactly {TK1a}. Restored from a byte copy, sha256 equal | **as predicted** |
| W4, red-first | `routes-freeze.selftest.sh`, FZC1-FZC4 (the exit code and the stated line the workflow sees): 4 of 4 red, because `routes-freeze.sh` did not exist (exit 127) | **as predicted** |
| W4, green | `routes-freeze.sh`, a thin wrapper over `routes-freeze.ts`, which applies `G.freeze` (the one home, FZ1-FZ4) at the job's ACTUAL start. FZC1 2099 skips, exit 4, `freeze: SKIP -- frozen until ...`; FZC2 2000 runs, exit 0; FZC3 unset runs, exit 0; FZC4 malformed fails, exit 1. **4 of 4**. `typecheck:scripts` exit 0 | **as predicted** |
| W4, sabotages | each registered in the run's own message before it ran, and restored from a byte copy with sha256 equal:<br>- W8's **freeze ignored**, planted in `G.freeze` itself: the guards selftest red exactly {FZ1}, and the freeze selftest red exactly {FZC1}, because the wrapper inherits the rule;<br>- **S-FZC**, the wrapper mapping "skip" to exit 0: red exactly {FZC1} | **as predicted** |
| W9, red-first | the guards selftest gains SC4set (the closed set, 12 classes: the registered 11 plus `token-expiring`, TK1's warning), SC4 (no 16-hex run, no coordinate, no `rt:` key in any class), SC4c (the control: every class non-empty and naming itself) and SC4x (a class outside the set throws). Before `routes-notify.ts`: red {SC4set, SC4c, SC4x}. SC4 itself read 12/12 "clean" on empty strings, which is exactly why SC4c exists | **as predicted** |
| W9, green | **43 of 43**. A dry run renders `Route refresh, production: verify-fail` with its fixed sentence and `Counts: mismatched 1.` The run link goes only into the GitHub issue, never into ntfy. The topic is never printed: ntfy reports only `HTTP <status>`. The issue path ensures the `route-refresh` label exists, then comments on the open issue or opens one. Both live paths are first exercised on the attended run | **as predicted** |
| W9, sabotage | W8's **free-text field**, a sample key planted in one class's fixed text (registered in the run's own message before it ran): red exactly {SC4}. Restored from a byte copy, sha256 equal | **as predicted** |
| W11, red-first | the guards selftest gains SC2a-e and two controls, SC2ok (all five set) and SC2rb (the identity absent, so RB1). Before `routes-env-check.ts`: all 7 red, the 43 earlier rows green | **as predicted** |
| W11, green | **50 of 50**:<br>- no environment, a protected-branches policy, names [main, dev], a missing KV token and a missing ntfy topic each refuse the start;<br>- all five set starts, printing `main-only: true`, `kv token: set`, `ntfy: set`, `read-back identity: set`;<br>- without the identity it starts with `read-back identity: not set`, and `readback=off` goes to `$GITHUB_OUTPUT`.<br>Secrets are seen only as booleans. **"Main-only" means a custom branch policy whose only entry is the branch `main`.** The registered `routes-env-check.sh` is the `.ts` itself, called from the workflow with `npx --no-install tsx`, so there is no wrapper to drift from it | **as predicted** |
| W11, sabotage | **S-SC2** (registered in the run's own message before it ran): "main-only" loosened to "any policy". Red exactly {SC2b, SC2c}. Restored from a byte copy, sha256 equal | **as predicted** |
| W9, two classes added for W5 | `meta-not-key-level` (RR4: the first run is attended) and `run-failed` (any failure no other class names, such as a PFX1 refusal, which is never expected on real data). SC4set now expects 14. **Red-first, and an instrument failure found in it:** the first red run CRASHED at SC4, because the loop threw on the first unknown class, so SC4, SC4c, SC4x and every SC2 row never ran. A crash is an instrument failure, never a red, so the loop now reads an unrenderable class as an empty notice. **Proved:** with the two classes removed again, the run reads red exactly {SC4set, SC4c} with all 50 rows run. Restored: **50 of 50** | **fixed and proved** |
| W5's run script, the FK1 check | `routes-fk1.ts --check <env>` refuses the run script's test hooks by the SAME rule: staging with no credential exit 0; `CLOUDFLARE_API_TOKEN` set exit 2; production exit 2. **Found while writing it:** a heredoc ate one backslash of a regex (`/\/g` became `/\/g`), a syntax error in a module three tools import. It was rewritten with the Edit tool and checked by bytes (`chr(92)`: one fixed form, no broken form), and the guards selftest re-ran green | **as predicted, after the fix** |
| W5's run script, red-first | `routes-run.selftest.sh`, RR1-RR5, with `routes-refresh-run.sh` moved aside: 5 of 5 red (exit 127). Restored by bytes | **as predicted** |
| W5's run script, green | **5 of 5**, through the fake KV, with no token variable present:<br>- RR1 writes, verifies and seals the new source, so meta's `sourceCommit` is new, `prevSourceCommit` is prev, and `sourceCommittedAt` is the commit date;<br>- RR2 replays the unchanged source and re-seals, so `builtAt` moves;<br>- RR3, a value planted wrong after every write, takes its one repair and ends `verify-fail` with meta byte-identical, and the dry-run notice reads `Route refresh, staging: verify-fail`;<br>- RR4, a meta with no `sourceCommit`, is refused as `meta-not-key-level` with the store byte-identical;<br>- RR5, a future freeze, ends green with the stated line, with KV pointed at a script that does not exist, so no KV was read | **as predicted** |
| W5's run script, sabotage | **S-RR3** (registered in the run's own message before it ran): the second verify's failure swallowed. Red exactly {RR3}. A second layer held: with no receipt written, `--seal-only` refused, so meta stayed unchanged and the class read `seal-refused`, not `verify-fail`. Restored from a byte copy, sha256 equal | **as predicted** |
| W5, the workflow | `.github/workflows/routes-refresh.yml`: `workflow_dispatch` only (`target`: staging or both), with the schedule commented out for S-ON. Two jobs, `staging` then `production` (`needs: staging`, only for `both`). Each has `environment: routes-refresh`, `concurrency: routes-refresh`, `permissions: contents: read, issues: write`; checkout `11d5960a326750d5838078e36cf38b85af677262` and setup-node `49933ea5288caeca8642d1e84afbd3f7d6820020`, both v4, each read from `gh api repos/<action>/commits/v4` and never typed; `npm ci`; then one step mapping only `secrets.ROUTES_*` (and `github.token`, `vars.ROUTES_FREEZE_UNTIL`) into `routes-refresh-run.sh`. `routes-freeze.sh` now calls `npx --no-install tsx`, so nothing inside the token job can download | **built** |
| W10, the static check | `scripts/check_routes_workflow.py`, stdlib only, line-based. **No separate red-first run before its code: its plants ARE its red side, and its first run found two defects of mine.** First, the trigger parser's `on:\s*` crossed the newline and read the block's first line as an inline trigger (a false SC1t on the real file); it is now `[ \t]*`. Second, **S3 as registered ("the scan limited to env: blocks") cannot work**, because env blocks legitimately map `${{ secrets.ROUTES_* }}`, so that scan flags everything. Re-registered before its next run: "the scan sees no run: line", turning exactly {SC3e, SC3x, SC3p} green. Then: the real workflows read clean; each of the 10 plants (SC1t, SC1e, SC1k, SC3e, SC3x, SC3p, SC5, PIN1, NPM1, NPM1x) reads its own row red; S1 turns exactly {SC1t} green, S3 exactly {SC3e, SC3x, SC3p}, S5 exactly {SC5}. `SELFTEST PASSED` | **as re-registered** |
| W7, the CI wiring | `workers.yml`'s `test` job (proxy leg only; no job-level env, so FK1 allows the fake) gains four steps: `routes-guards.selftest.mts` (50 rows), `routes-freeze.selftest.sh` (4), `routes-writer.selftest.sh` (23), `routes-run.selftest.sh` (5). `device-ids.yml` gains `check_routes_workflow.py` and its `--selftest`. Steps only, no job. The proxy test job took 5.3 minutes on CI-C4 against its 20-minute limit; these add about 3-4 minutes, measured on Windows | **built** |
| W6 + W6b, red-first | `reconcile-fleet.selftest.py` gains RC5a (2 open: the line with `<== OPEN` and a warning), RC5b (0: the line, no warning), RC5c (unreadable: "could not count", and a warning, never a silent 0), RC6 (`ci-test-device` left out like `test-device`) and RC6-ctl (without the line, only `test-device` is left out). The planted ids are allowlisted fakes. Against the source before the code: red exactly {RC5a, RC5b, RC5c, RC6}; RC6-ctl and every earlier group green | **as predicted** |
| W6 + W6b, green | RC5-RC6 green. **An existing guard caught a defect in the new code:** U1 (#665) requires `encoding="utf-8", errors="strict"` on every text-mode `subprocess` call in the file, and the new issue count had neither; U1-ctl was off for the same reason, its plant now counting 2. Fixed; the whole selftest PASSED. The live count read once, a count only: 0 open `route-refresh` issues | **as predicted, after the fix** |
| W6b, sabotage | **S-RC6** (registered in the run's own message before it ran): `ci-test-device` dropped from the accepted keys. Red exactly {RC6}. Restored from a byte copy, sha256 equal | **as predicted** |
| **the temp-dir leak (the reviewer, 2026-11-14 ~05:2xZ)** | **found by the reviewer, not by any check of mine:** the writer and the verify created temp dirs (`mkdtempSync` under the system temp: `routes-`, `routes-new-`, `routes-prev-`, `routes-also-`, `routes-kl-`, `routes-seal-`, `routes-meta-`, `routes-rp-new-`, `routes-rp-prev-`, `verify-`) and never removed them. Each holds an extracted snapshot of ~13 MB, and the selftests and sabotages made dozens per run: 371 dirs, 4.72 GB, on a disk S2 needs at 30 GB or more. The W8 driver was in progress and was stopped by pid. **Its kill left the S-GR9 plant in `ingest-routes.ts`, restored from HEAD's blob** (`hash-object` equal to the blob, diff empty). The 371 were deleted by exact prefix AND by content (each held only a `standing-data-*` tree or the tools' own JSON; 0 name-matching dirs failed that). Free: 33.93 GB before, 38.89 GB after. `Temp\claude` and every other prefix were untouched | **fixed below** |
| the fix | every temp dir goes through one `tmpDir(prefix)` (10 call sites, exact replacement, 0 `mkdtempSync(join(tmpdir(), ...` left), and a `process.on("exit")` handler removes them all. **Not try/finally:** every refusal here is `process.exit()`, which skips `finally`; an exit handler runs on it and on the uncaught-error path. Only a `kill -9` skips it. `typecheck:scripts` exit 0 | **built** |
| TMP1, the check that runs | both fake-KV selftests point their children's temp at a private dir (`TMPDIR`, and `TEMP`/`TMP` in Windows form) and end with **TMP1** (0 `routes-`/`verify-` dirs left there) and **TMP1-ctl** (a child's `os.tmpdir()` IS the private dir, so TMP1 cannot pass because the children wrote elsewhere). Green: the writer selftest 25 of 25, the run selftest 7 of 7; the system temp held 0 of these prefixes before and 0 after | **as predicted** |
| TMP1, the plant | the reviewer's "skip the cleanup once", in both tools (registered in the run's own message before it ran): the writer selftest red exactly {TMP1}, with 32 dirs left; the run selftest red exactly {TMP1}, with 19 left, all in the private temp that the selftests' traps remove. Restored from byte copies, sha256 equal. W8 gains S-TMP-W and S-TMP-V | **as predicted** |
| W8, instrument failures #1 and #2 | **#1** (the first full run): `execFileSync("npx")` is ENOENT on Windows without a shell, so six graders never started and read as red `[]`. Recorded: 7 of 14 OFF, not re-graded. **#2** (the re-run's baseline, which STOPPED as designed, with no plant applied): the vitest parser wanted `RH` right after the mark, but vitest prints `✓ <file> > <describe> > RH1: ...`, and two rows read `RH8 (control):`. A probe showed vitest starts (exit 0, 11 marked lines), excluding "cannot start". **The fix, as ruled:** graders run as `node node_modules/<bin>`; the id is taken after the last `> ` up to a word boundary; and the baseline compares the SET of ids each grader reads with the set its source DECLARES (literal row names; G6's three tuple-named rows included), not only the count. Every declared set read equal (guards 54, writer 25, freeze 4, run 7, health 11). `--sabotage-blind` re-proved under the set compare: 0 of 54 declared, STOP, exit 2 | **as ruled** |
| W8, the full re-run | driver `26b21391`, 2026-11-14 06:19-06:27Z. **BASELINE first:** every grader read exactly its declared set (guards 55, writer 25, freeze 4, run 7, routes-health 11, reconcile 1), 0 red. Then **14 of 14 as registered:** S-GR9, S-GR8 (as re-registered), S-FK1, S-VAL, S-RH9s, S-TK1, S-FZ, S-FZC, S-SC4, S-SC2, S-RR3, S-TMP, S-SW (as re-registered, {SW2, SW5}) and S-RC6, each restored from a byte copy with sha256 equal. Free 38.35 GB before, 38.24 after; 0 temp leftovers. `SABOTAGE PASSED (14 plant(s), after a full baseline)` | **as registered** |
| 2h, red-first | the 2h rows added, against `0439ebf4`'s code (2026-11-14 ~07:1xZ): the guards selftest red exactly {GN1, GN2, SG1, SG2}, its 55 earlier rows green; the writer selftest red exactly {SOD, OV1, OV2, OV3, OV4, OV5, M1c}, its 25 earlier rows green; W10's CTL red with 2 PIN2 findings, one per checkout | **as predicted** |
| 2h, green | after the fixes: the guards selftest **59 of 59**, the writer **32 of 32**, the run 7 of 7, the freeze 4 of 4, each with no token variable present. `typecheck:scripts` exit 0. W10: `routes workflow: OK (SC1, SC3, SC5, PIN1, PIN2, NPM1)`; its selftest PASSED, the PIN2 plant reading `['PIN2']`, CTL clean, and S1, S3 and S5 as before | **as predicted** |
| W8 after 2h, run 1 | predicted before it ran: the guards BASELINE is BLIND, because SG1 and SG2 are named in a `[["SG1", "SIGINT", 130], ...]` tuple loop that the declared-set regex cannot see. Read: `BLIND -- read 59 of 57 declared ids (0 missing, 2 not declared), 0 red`; no plant applied, porcelain unchanged. The declared union gains `\["(SG\d)", "SIG` (the same move as G6's tuples). A second start, sent while that edit had been refused, read the same and is not a separate result | **as predicted** |
| W8 after 2h, run 2: **an instrument failure, no verdict** | the guards baseline read 59 of 59. Then the writer BASELINE read `BLIND -- read 32 of 32 declared ids (0 missing, 0 not declared), 22 red` and STOPPED, with no plant applied and porcelain unchanged.<br>**Cause:** the invocation EXPORTED `BLIPSCOPE_TOKEN_FILE`, and the file it names exists. So FK1 refused the fake KV (exit 2, `(FK1)`) in every writer row that runs a tool. Every earlier W8 run (05:26, 05:37, 06:02, 06:07 and 06:19Z) was started with `env -u BLIPSCOPE_TOKEN_FILE`; this one was not. FK1 did its job; the run's setup did not.<br>**Alternative: the 2h code broke 22 writer rows under the driver.** Excluded. The same selftest on the same tree (only the driver's regex has changed since) read 32 of 32 minutes earlier with the variable unset. And the only comparator change (M1) reaches 3 rows at most (GR10, GR11, M1c), not 22.<br>**Alternative: the driver's `bash` resolved to another shell.** Not excluded by any read; the re-run below decides it | **OFF**: stopped and reported, no re-run before the ruling |

| W8, the ruling on runs 1 and 2 | (the reviewer, 07:28-07:31Z) run 1 is NOT an instrument failure: its BLIND was frozen 63 ms before node started, by the same command, and read verbatim. The 07:21:40Z start is an OPERATOR SLIP, not a driver finding: it was launched against a tree not verified after a refused Edit. Run 2 is **instrument failure #3**, so W8 goes to the owner, with the recommendation (b) plus (c) and then one re-run against section 2i's frozen set. Until the answer: no W8 run of any kind | **ruled** |
| (b), red-first | the guards selftest with BL1 and BL2 added, before the pre-check code (07:34Z):<br>- red exactly {BL1, BL2}; the other 59 green;<br>- **BL1:** the writer child printed 32 rows, **22 red**, and exited 1. That is W8 run 2's split exactly, reproduced outside the driver through node's own `bash`, so the run-2 cause is reproduced, not only inferred;<br>- **BL2:** the run child printed 7 rows (5 red) and exited 1 | **as predicted** |
| (b), green | the pre-check added to both selftests: guards **61 of 61**. BL1 and BL2 each read exit 2, 0 rows printed, the condition named, the path not printed. With nothing set, writer **32 of 32** and run **7 of 7**. `typecheck:scripts` exit 0; 0 leftovers in the system temp | **as predicted** |
| (c), prepared | S-TMP-G added to the driver (now 15 plants), and S-FK1's guards set updated to {FK1d, FK1e, FK1f, FK1h, BL1, BL2}, both as frozen in section 2i. `node --check` parses. The guards' declared set, computed from source with the driver's own regexes, is 61, BL1 and BL2 included. **The driver itself has NOT been run** | **prepared, not run** |

| D8, red-first | section 2j's rows, before the code (07:43-07:44Z): guards red exactly {GR5a, GR5b, GR5c, G4n, G4n-ok, G4n-stale}, 57 green; writer red exactly {OV6}, 32 green | **as predicted** (after the pre-run amendment of GR5a-c) |
| D8, green | `g4Removed` takes a Set of names, refuses a named-but-not-removed shard, and refuses an over-bound removal with any shard unnamed; `--allow-removed` parses shard names only (OVR otherwise). Guards **63 of 63**, each G4 row naming its rule; writer **33 of 33**; run 7 of 7; `typecheck:scripts` exit 0; 0 temp leftovers. The two `args.allowRemoved > 0` reads (the scheduled-override refusal, and the full mode's key-level-flag refusal) became `.length > 0`. On an array, `> 0` is always false, which would have silently disabled the schedule refusal. **No selftest row grades that refusal** (K3 was a one-time check), so a row is proposed: SCH1, a scheduled run with `--allow-removed <a name>` exits 5, store byte-identical | **as predicted**; SCH1 proposed |
| W8, read-only anchor check | `w8_anchor_check.mjs` (scratchpad tool: reads the driver's PLANTS, runs nothing): 15 plants, every anchor exactly once; S-FK1's set carries BL1 and BL2. Declared sets from source: guards 63 (GN2 gone), writer 33 (OV6 in) | **ready for the owner's answer** |

| D2 + D5, red-first | section 2k's rows, before the code (07:50-07:51Z): writer red exactly {PFX1d, FS1, FS2}, 33 green. PFX1d's dry run exited 0; FS1 ran, exit 0; FS2 SEALED, store changed | **as predicted** |
| D2 + D5, green | PFX1 counted before the dry-run return, ending the plan line with `PFX1: <n> outside` and refusing a non-zero count (exit 1). `--force-shard` refused first in `keyLevelMain` (exit 2, `(FS1)`). Writer **36 of 36** (PFX1 still green: the earlier check now refuses first, with the same tag); run 7 of 7; `typecheck:scripts` exit 0; the anchor tool reads 15 plants, each anchor once; 0 temp leftovers | **as predicted** |

| D4, red-first | section 2l's rows, before the code (07:58-07:59Z): writer red exactly {FM1}: exit 2, but from FK1, with `(FM1)` absent. FM-ctl and the other 36 green | **as predicted** |
| D4, green | the full mode refuses `--env production` without `--dry-run` (exit 2, `(FM1)`), checked before FK1. Writer **38 of 38**, FM1 and FM-ctl both green; run 7 of 7; `typecheck:scripts` exit 0; the anchor tool reads 15 plants, each anchor once | **as predicted** |

| D6, red-first | section 2m's plants, before the code (08:25Z): red exactly the 7 new plants {SC1q, SC1z, SC5b, SC5j, NPM1c, SC3b, SC3n}, each reading clean; S1, S3 and S5 OFF (every new plant "turned green" by every sabotage); CTL and the 11 earlier plants green | **as predicted** |
| D6, green | the quoted `on` key read; an empty trigger set fails closed; `secrets['X']` and `toJSON(secrets)` flagged; each command in a line judged alone; `bash -x`/`sh -x`/`set -o xtrace` and a bare `env` flagged. `SELFTEST PASSED`, 22 rows. S1 turns exactly {SC1q, SC1t, SC1z}; S3 exactly {SC3b, SC3e, SC3n, SC3p, SC3x}; S5 exactly {SC5, SC5b, SC5j}. The real workflow: `routes workflow: OK` | **as predicted** |

| D1, red-first | section 2n's rows, before the code (08:38-08:41Z): writer red exactly {J1, J2, J3, J4, J5, J6, JR1}, 38 green; run red exactly {RR6}, 7 green. J3's verify already FAILED today, on the 25 missing deleted keys (coverage). But the 30 wrong values and 40 orphans are invisible to it, which is the defect | **as predicted** |
| D1, green (the core) | the journal read at the start of every key-level run (stale ignored, with its line); writes and deletes take in a current journal's keys; the write-ahead put before the first data write; the seal's clear; the replay's JN1 (exit 6); the run script turning JN1 into the key-level write for the same source. Writer **45 of 45**, run **8 of 8**, `typecheck:scripts` exit 0 | **as predicted** |
| J7, red-first | against D1's core: writer red exactly {J7}. The old receipt SEALED over run B's values (exit 0, meta changed). 45 green | **as predicted** |
| J7, green | the journal names its writer (`source`, `runId`); the run files and the receipt carry `journalSha256`; `--seal-only` refuses a mismatch, `(J7)`. Writer **46 of 46**, run **8 of 8**, `typecheck:scripts` exit 0. Every own-receipt seal (RCP2, J3, J5, UN1, RR1, RR2, RR6) still passes | **as predicted** |
| D3's count, red-first | section 2o's rows, before the code (09:12-09:14Z): writer red exactly {SN1, SN1-ctl} (no count line), 46 green | **as predicted** |
| D3's count, green | the verify prints `sentinels: <n> leftover rt:ZZ sentinel key(s)` beside `extra`. A count only, never a key, never a failure. Writer **48 of 48** (SN1 reads 1 with the planted leftover, SN1-ctl reads 0); run 8 of 8; `typecheck:scripts` exit 0 | **as predicted** |

**Proposed after run 2 (awaiting the reviewer's ruling; nothing re-run):**

- **(a) The re-run, set up as every earlier run was:** `env -u BLIPSCOPE_TOKEN_FILE node scripts/sabotage-routes-weekly.mjs`.
- **(b) Recommended: the check goes where the information is.** The two fake-KV selftests (writer, run) refuse to START
  when FK1's credential conditions already hold in their own environment: `BLIPSCOPE_TOKEN_FILE` names an existing
  file, or `ROUTES_KV_TOKEN` or `CLOUDFLARE_API_TOKEN` is set. They exit 2 with one line naming the variable, never its
  value, and print no row. The driver then reads them BLIND with 0 ids, which is the truth. Today the same mistake
  reads as 22 red rows whose reasons ("exit 2, store changed: no") point nowhere near the cause. **BL1, BL2, red-first:**
  each selftest started with `BLIPSCOPE_TOKEN_FILE` naming an empty file in its own temp (never the real file): today
  it prints rows; after (b) it exits 2 with the line and no row. The control: with the variable unset, the full counts.
- **(c) Optional: S-TMP-G.** S-TMP's anchor is the cleanup loop, which M3's signal handlers now share, so SG1 and SG2
  go red under it too. But S-TMP is graded by the writer only, and the writer has no SG rows. S-TMP-G is the same plant
  graded by the guards selftest: **red exactly {SG1, SG2}**.

**SUPERSEDED before any run by section 2i's re-frozen set**, because (b)'s BL1 and BL2 are guards rows, which this paragraph did not foresee.
**The re-run's predictions (frozen 2026-11-14 07:27Z, read from `date -u`; the same under (b), since the variable is unset):**
- **BASELINE:** guards 59, writer 32, freeze 4, run 7, routes-health 11, reconcile 1; 0 red.
- **Plants:** 14 of 14 as registered, with the same sets as at 06:19Z. None of the 2h rows sits in a plant's path:
  - SOD and OV1-OV5 refuse before any KV call;
  - M1c runs no tool;
  - GN1 and GN2 are pure;
  - S-TMP is graded by the writer only, so its {TMP1} stands.
- **After:** each restore sha-equal, porcelain unchanged, 0 temp leftovers.
- **Under (c):** S-TMP-G red exactly {SG1, SG2}.
- **Outside the set:** stop and decide.

**W8, the owner's one re-run (2026-11-14 15:29:07-15:55:07Z, driver at `6f7ccb89`): OFF, 17 of 18 as registered.
Stopped; nothing re-run; with the owner.**

**A MISS, AND IT STAYS ONE** (the owner, 2026-11-14: *"keep the original miss on the record as a miss"*). The
registered S-VAL set was 11 rows. The set read was 13. The 2 extra rows are SN1 and SN1-ctl, and none was missing. The
cause is the registration's, given below. F1's run (section 2p) grades its own frozen set. It does not overwrite this
reading or re-grade it.
- **Before the run:** every anchor exactly once (18 plants). Each plant was read in its final-code context. The declared
  sets computed from source were guards 63, writer 48, freeze 4, runs 8, health 11 and reconcile 1, with every plant id
  declared. `BLIPSCOPE_TOKEN_FILE`, `ROUTES_KV_TOKEN` and `CLOUDFLARE_API_TOKEN` were all absent.
- **BASELINE:** every grader read its full declared set, 0 red.
- **As registered:** S-GR9, S-GR8, S-FK1 (BL1 and BL2 included), S-RH9s, S-TK1, S-FZ, S-FZC, S-SC4, S-SC2, S-RR3, S-TMP,
  S-TMP-G, S-SW, S-RC6, S-JN-W, S-JN-R and S-J7.
- **S-VAL, OFF:** red {GR10, GR10a, GR10m, GR11, J3, J7, JR1, RCP2, **SN1, SN1-ctl**, UN1, UN2, UN3}. That is the
  registered set plus exactly two rows, with none missing.
- **After:** the driver exited 1 (OFF, not BLIND), with empty stderr; porcelain 0, the tree equal to HEAD, and 0 temp
  leftovers.
- **The cause, from the code (a registration defect, 2o):**
  - SN1 and SN1-ctl run the verify with `${V[@]}`, which carries `--check-values`. Each asserts both `rc = 0` and the
    count line.
  - The count line prints at `verify-routes.ts` ~317, before the GR10m control (~330-332). Under S-VAL that control
    exits 2.
  - 2o's line "the count line is printed by every verify, under every plant" is true of the line, and it ignored the
    exit-0 half of the same row. That is one row with two properties, in the registration's reasoning.
- **Alternatives:**
  - the count path: excluded, since it is a regex over the listing, never `same()`;
  - a transient: excluded, since both rows were green in the baseline and under the other five writer-graded plants;
  - the driver: excluded, since it read 48 of 48 ids under the plant.
  - SN1's own FAIL text was not captured: the driver records ids only.
- **Proposed** (with the owner; nothing runs before his word): F1, the 13-row set frozen first, then one `--only S-VAL`
  run after the full baseline, capturing SN1's and SN1-ctl's FAIL text (predicted `exit 2; the count line 1 time(s)`).
  F2, splitting the two rows, would re-run all of W8.

**W8, F1's one run (section 2p; 2026-11-14 16:26:54-16:32:54Z, driver at `3629409d`): AS REGISTERED.**
- **BASELINE:** guards 63, writer 48, freeze 4, runs 8, health 11, reconcile 1, every declared set read in full, 0 red.
- **S-VAL:** red exactly the 13 registered in 2p.
- **The printed lines, each read as a whole-line compare, exactly once:**
  - `FAIL SN1: exit 2; the count line 1 time(s)`;
  - `FAIL SN1-ctl: exit 2; the count line 1 time(s)`;
  - the control, `FAIL GR10m: no control line`.
  So the cause given above is now SEEN, not only derived: the count line printed, and the exit was 2.
- `SABOTAGE PASSED (1 plant(s), after a full baseline)`, exit 0, with empty stderr.
- **After:** restored, sha equal; porcelain 0; the tree equal to HEAD; 0 routes-/verify- temp leftovers.
- **With the 15:55Z run's other 17 plants as registered,** every one of the 18 plants has now read its registered set
  once. The 15:55Z S-VAL reading stays a MISS, as above.

**2q, red-first (2026-11-14 17:14:55-17:19:52Z, against `620a215d`'s code, with only the rows, a stub `routes-backup.ts`
and the fake's two modes added): AS PREDICTED (amendment 3's set).**
- **guards:** 66 rows, red exactly {G4nx, BK2, BK2s}, each for its registered reason:
  - G4nx: the comparator accepts `11 removed`;
  - BK2: the stub does not read back;
  - BK2s: 0 calls.
- **writer:** 67 rows, red exactly {J6x, BK-W, BK-M, BK-H, BK0, BK0d, BK1, BK-R, BK-X, BK3, UNDO1, UF1, UF2, J7w}.
  - UF1 and UF2: the typo'd runs WROTE (store changed).
  - J7w: verify 0, then seal 1 with `(J7)`. That is N2's hazard reproduced: one byte more on a `kv key get` refuses a
    run's own seal.
  - **UNDO1's red is NOT its property** (the reviewer): it came from the key-level refusal of a missing `--file` (exit
    2), not from a missing undo. The proof that its comparator can fail is UNDO-ctl. After the code, UNDO1 also asserts
    that the run wrote 70 and deleted 25 before the restore.
- Empty stderr; no backup file left inside the repo.

**2q, green (17:23:26-17:29:19Z): AS PREDICTED.**
- guards **66 of 66**, writer **67 of 67**, run 8 of 8, freeze 4 of 4;
- `typecheck:scripts` exit 0; 0 routes-/verify- temp leftovers; empty stderr everywhere;
- W8's anchor check, read-only: 18 plants, each anchor exactly once. W8 is not re-run (the owner's "once").
- **The code:**
  - `routes-backup.ts`: BK0's path check (refused inside a git work tree, over an existing file, or when git cannot
    answer), and `writeBackup` with mode 600, `wx` and a read-back (BK2). The hook is a parameter only (BK2s).
  - `routes-kvread.ts`: the one `kv bulk get` reader, now shared by the verify and the backup.
  - In the writer: `--backup` (BK0, BK0d, BK-R, BK-X, BK1, then the file and the line, before the journal and the
    first write), BK3, `--restore` (meta last), N7 (UF) and N2 (the journal hash read back through `readPending`).
- **Refusals with no row, stated:** RS0 (`--restore` with any other mode flag), RS1 (not a v1 backup for this
  environment), and JN2 after the journal put (the journal does not read back as current). Each is defensive and
  refuses before any further write.

**CI-B1, this follow-up PR's first push (predicted 2026-11-14 17:30:17Z, before the push).**
- **The push carries** section 2q with its amendments, `routes-backup.ts`, `routes-kvread.ts`, and the writer,
  verify, fake-KV and selftest changes. It changes no workflow.
- **The baseline:** main is `620a215d` (#708; `git ls-remote` at 17:30:17Z), with no workflow commit since. #708's CI-C8 ran
  the same four `pull_request` workflows at 36 = 34 + 2, and this PR touches the same paths (`proxy/**`, `docs/`).
- **Predicted: 36 check-runs = 34 success + 2 skipped (promote, version) + 0 other.** On Linux, the guards selftest
  reads 66 rows, the writer 67, the run 8 and the freeze 4, with 0 FAIL lines. BK0's git check runs inside the CI
  checkout, which is a work tree, as it is locally.
- **Outside the set:** any other total or split, or a step red, is a stop. A Linux-only failure is a finding, never a
  re-baseline.

**2q, RS0 and RS1 get rows (the reviewer's condition, before CI-B1's push; registered 17:31:32Z, after the code).** They guard
the undo, a production write on the owner's word. RS1 refuses the attended undo's likeliest mistake: a backup from
another environment.
- **RS0** (writer): `--key-level --env staging --restore <file> --dry-run`: exit 2, `(RS0)`, store byte-identical.
- **RS1e** (writer): BK-W's backup with its `env` set to `production`, offered to `--env staging`: exit 2, `(RS1)`,
  store byte-identical.
  - **Why not the reverse,** a staging file offered to `--env production` as the reviewer put it: FK1 refuses the fake
    KV on production first, so that row would test FK1, not RS1.
  - RS1's rule is `b.env !== env`, which has no direction. So this fixture grades the same comparison.
- **RS1v** (writer): the same backup with `v` set to 2: exit 2, `(RS1)`, store byte-identical.
- **Predicted on the current code:** writer **70 of 70**, the three green.
- **Can each fail? One plant run, on the file, restored from a byte copy with its sha256 checked:**
  - RS0's condition and RS1's condition are both disabled (`false &&`), in one run of the writer selftest;
  - predicted red exactly **{RS0, RS1e, RS1v}**, the other 67 green;
  - restored sha-equal, with porcelain unchanged after.
- **Outside the set:** stop.
- **Amended before any run:** RS0, RS1e and RS1v start from the POST-run store (BK-W's run, saved). The pre-run store
  holds exactly the backup's values, so a wrongful restore there would rewrite identical values, and the store-identity
  check could not fail. From the post-run store, a restore that ran would change the store.
- **The plants, exactly:**
  - RS0's whole `if (args.dryRun || ... || args.noSeal) {` becomes `if (false) {`;
  - RS1's `if (!b || b.v !== 1 || ... || b.keys === null) {` becomes `if (!b) {`, so an unparsable file still refuses
    and only the version, environment and shape checks are removed.

**RS0 and RS1, read (2026-11-14 17:32:41-17:41:27Z, at `2888a9e7`): AS PREDICTED, both runs.**
- **Green:** writer **70 of 70**, 0 red.
- **Planted** (both guards disabled, one run): red exactly {RS0, RS1e, RS1v}, with the other 67 green and empty stderr.
- `ingest-routes.ts` was restored from its byte copy sha-equal; porcelain 0; the tree equal to HEAD; 0 temp leftovers.
- So each undo guard has now been seen to refuse, and each row has been seen to go red without its guard.

**2r, red-first (2026-11-14 18:25:03-18:30:55Z, at `d3ce8ac1`, with the code unchanged from `1f57d913`): the red SETS
exactly as predicted.**
- **guards:** 71 rows, red exactly {BK0g, BK0e, RO1}.
  - BK0g and BK0e read "ALLOWED": the injected answer was ignored, and the real git said not-a-repository.
  - RO1: the journal's own call was not found (-1).
- **writer:** 81 rows, red exactly {RS0b, RS1t, RS2, BK-T, VF1, VF2, VF3}. RS0b, RS1t, RS2 and BK-T each read "exit 0,
  store changed: yes", as registered.
- **VF1-VF3's registered MECHANISM was wrong** ("the run proceeds"). As read:
  - VF3 is refused by KL1 (`--file --no-seal` swallows `--no-seal`), exit 2;
  - VF1 and VF2 end at `liveReader`'s refusal for a missing test identity, exit 1. The swallowed token leaves
    `--readback` "on", and the selftest sets no identity.
  - The store is unchanged in all three. They are red for the right property (no `(VF)` refusal), not by the stated
    mechanism. The same treatment as UNDO1's (the reviewer, 2026-11-14), with no re-run.
- **The stated limit:** the write itself, with an identity, is not demonstrated; the parser refusal that prevents it
  is. So VF1-VF3 pass only on `(VF)` itself (exit 2 and its message, at parse time), with neither `(KL1)` nor the
  missing-identity refusal in their output (the reviewer's condition).

**2r, green (18:34:09-18:47:36Z, at `6e3f372f`): AS PREDICTED.**
- guards **71 of 71**, writer **81 of 81** (VF1-VF3 each on `(VF)` itself, with no `(KL1)` or missing-identity line),
  run 8 of 8, freeze 4 of 4;
- `typecheck:scripts` exit 0; empty stderr; 0 routes-/verify- temp leftovers.
- **P-BKX** (both "must be found" checks off, one run): red exactly {BK-Xc, BK-Xd}. Restored from its byte copy
  sha-equal; the tree equal to HEAD.

**W8's plant sets, re-derived from the code (2r item 1): DERIVED, NOT RUN.** W8 runs once (the owner). These are
written into the driver's `want` arrays with that label, so its record is not silently stale. Every writer-graded
plant was checked against every row added since its last derivation (2o, 2q and 2r).

| plant | its derived set | why the new rows move it |
|---|---|---|
| **S-GR8** | GR8, RCP2, UN1-UN3, J1-J5, J7, JR1, **UNDO1, UNDO2, UNDO3, RS2, J7w, J7w-ctl** | the planted meta `planted` fails every later parse: the seal refuses (UNDO1's meta is not sealed; J7w; J7w-ctl ends without `(J7)`), run B refuses before its backup (UNDO2 has no file to restore), and the restore's state check exits 1 through `readMeta` (UNDO3, and RS2 without `(RS2)`) |
| **S-VAL** | GR10m, GR10a, RCP2, GR10, GR11, UN1-UN3, J3, J7, JR1, SN1, SN1-ctl, **UNDO1, RS2, J7w, J7w-ctl** | the verify refuses, so there is no receipt and no seal: UNDO1's meta is not sealed; J7w; J7w-ctl has no receipt. RS2: run B's proof fails, journal A is current, so the restore passes branch (a) and proceeds |
| **S-JN-W** | J1, J2, J3, J7, **J7w-ctl, UNDO2** | J7w-ctl is J7's case. UNDO2: with the journal ignored, run B treats A's deleted keys as DELETED, finds them absent, and BK-X refuses, so there is no backup |
| **S-J7** | J7, **J7w-ctl** | the old receipt seals |

**Unchanged, each checked:**
- S-GR9: every new seal holds a valid receipt, and J7w-ctl's GR9 passes before J7;
- S-TMP: {TMP1}, which counts the restore's `routes-rs-` dirs too;
- S-JN-R and S-RR3: the run selftest gains no row;
- every guards plant: the new guards rows make their own temp dirs, and none touches FK1;
- freeze, health and reconcile.
W8's baseline would read guards 71, writer 81, freeze 4, runs 8, health 11 and reconcile 1. The anchor check
(read-only, at this driver) reads 18 plants, each anchor exactly once.

**CI-B2, the push of 2r (predicted 18:48:27Z, before the push):** 36 = 34 success + 2 skipped (promote, version) + 0 other. The
four workflows are unchanged and no workflow file changes. On Linux: guards 71, writer 81, run 8, freeze 4, with 0 FAIL
lines. Outside the set: stop.

**4d's early reading, read (2026-11-14 19:23:11-19:24:10Z, at `70db1f28` = main `7606224c` plus the record): AS
PREDICTED, both environments.**
- **0:** the manifests are `1276a0c25ffc` and `846627447b35`, D10's pins.
- **1:** upstream main is `24ce54242aca9291432ec67b7bab4d39f038913c` (`gh api`, 19:23:12Z).
- **2a, without the overrides** (staging, then production):
  - `prev proof: 1591/1591`;
  - `prev-also proof: 1575/1575`, `pre-rule plain hash` on staging and `rule-hashed` on production;
  - `pending: none`;
  - writes 0 (added 0, value changed 0); deletes 827 (715 from surviving shards, 112 from 5 removed shards);
  - G1, G2 (50 of 50 anchors) and G6 ok;
  - G3 FAIL, naming `routes/schema-01/R/RSC-all.csv`;
  - G4 FAIL, naming exactly the five of 2j;
  - G5 FAIL (827 over the cap of 250);
  - `plan: write 0; delete NONE (refused), so the run would NOT seal; ...; PFX1: 0 outside`;
  - exit 0, empty stderr.
- **2b, with the overrides:** all six ok (G4 "all 5 named", G5 "cap 1000"), and `plan: write 0; delete 827; seal:
  never in-run (--seal-only after a verify PASS); PFX1: 0 outside`. Exit 0, empty stderr.
- **Printed, not graded** (not a registered line): new and prev each parse 628,956 usable rows, and prev-also 619,103.
  With writes 0, all 628,956 are unchanged.
- **KV reads:** 8 by the code path (a `meta:routes` get and a journal get per dry run). Analytics cannot isolate 8
  among production's background reads.
- This is an EXTRA reading: step 2 on 11-18 still re-reads upstream and dry-runs immediately before the run.

## 8. The attended repair of a sealed mirror (F1; appended 2026-12-01, nothing above is edited)

**Why it exists.** A key missing from a SEALED mirror had no way back. The weekly run's one repair re-runs the same
write, which covers only the diff against the sealed snapshot plus the journal. `--force-shard` is refused in key-level
mode (D5), and the full mode is refused for production (D4). So a hole would make every later weekly run end
`verify-fail`.

There are two known ways to make such a hole:
- a bulk put that dropped a key after the verify;
- the Worker's runtime route cache putting a TTL'd value over a mirror key, which then expires 24 h later.

The second is what the verify's `ttl:` line (O3(a)) catches before a seal, by failing on a TTL'd corpus key.

**The runbook, when a weekly run ends `verify-fail` and the failing keys are not this run's writes:**
1. **The list.** `npx tsx scripts/verify-routes.ts --env <env> --file <the SEALED snapshot> --out-missing <file>`.
   - It prints `missing: M key(s), ttl: T key(s), listed in <file> (not printed)`.
   - The file names the keys; the screen never does.
2. **The owner's word,** with M and T stated. Each repair is a production write.
3. **The repair.** `npx tsx scripts/ingest-routes.ts --key-level --repair-missing <file> --env <env> --file <the SEALED
   snapshot> --backup <file outside every git tree>`.
   - Add `--max-repairs <exactly M+T>` only above 1,000 keys.
   - It prints `repair-missing: re-put N key(s) (missing M, ttl T) from the sealed snapshot <12hex>; read back N/N
     byte-identical`.
4. **The verify again,** presence only: `--file` with the sealed snapshot. It must PASS. There is no seal step, because
   `meta:routes` is unchanged.

**What it refuses**, each leaving the store byte-identical:
- any other flag;
- `--max-repairs` anywhere else;
- running inside GitHub Actions;
- no backup;
- a list that is malformed, for another environment, made against another `meta:routes`, or more than 60 minutes old;
- a key that is not a mirror route key or not in the corpus;
- a listed missing key that is present, or a listed TTL'd key that is absent;
- `--file` not the sealed snapshot;
- more than 1,000 keys without `--max-repairs` equal to the count;
- a current journal (an unsealed run's writes since the seal: seal or converge that first).

**The undo:** `--key-level --restore <the backup> --env <env>`, on the owner's word. RS2 accepts a repair's backup
when there is no journal (a repair writes none, and leaves meta byte-identical). A STALE journal present at restore time
makes RS2 refuse. That happens only if a seal's journal clear failed.

**Rows:** `scripts/routes-repair.selftest.sh` (26 rows, through the fake KV), run in `workers.yml`. **Plants:** W8's
S-RMp and S-RMx. S-RM itself (a removed key, proved restored) lives in RM9, with its removal proved applied first.

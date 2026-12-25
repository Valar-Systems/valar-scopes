# Fixtures

## `game-config.json` / `game_config_fixture.h`

**Generated. Do not edit either file by hand — regenerate.**

They are a snapshot of the Missileer game server's published config, plus a
table of deviation figures produced by **that server's own formatter**. The
device's host suite ([`../host/test_game_format.cpp`](../host/test_game_format.cpp))
grades `src/game/GameFormat.cpp` against them.

### Why the strings are not typed

Blipscope must render a sortie's deviation as the same string the leaderboard
renders — `0.4`, not `+0.34 s`. That is a contract between two repositories, and
this project's standing rule is that a check takes its input from the *other*
side of the contract. A table somebody transcribed from reading the server would
agree with itself forever, and would go stale the first time the server moved.

So `emit-device-fixture.ts` fetches the deployed `/config` over the wire and
calls `formatSortieDeviation` for every row. Nothing in the table is anyone's
reading of anything.

It also **asserts coherence before it emits**: the fetched config and the server
checkout producing the strings must agree, or it refuses to write. A fixture
assembled from two disagreeing sources is worse than no fixture — every test
against it passes, against a state that never existed.

### Regenerating

```sh
cd ../valar-eam-feed
npx tsx scripts/emit-device-fixture.ts \
  --out    ../Blipscope/test/fixtures/game-config.json \
  --header ../Blipscope/test/fixtures/game_config_fixture.h
```

Then run `bash test/host/run.sh`. If the suite now fails, the server changed
something the device renders and that is the finding — not a fixture to force
green.

### The two halves, and why they are separate

| | what it does | where |
|---|---|---|
| **snapshot test** | *does the device still implement what we recorded?* | `test/host/run.sh`, offline, every commit |
| **drift alarm** | *is what we recorded still true?* | `device-fixture-drift.yml` in valar-eam-feed, scheduled |

The network check is deliberately **not** in the host suite. A suite that
sometimes fails for a reason nobody in the room controls becomes a retry, then a
skip, then nothing — and the end state is invisible, because a skipped test and
a passing test read the same at a glance.

### What is deliberately absent

The `.json` carries the scoring outputs (`buckets`, `shack`, `miss_m`) as an
archive. **The generated `.h` does not**, and must not: rail 3 — the device does
not invent scoring, and it does not carry the curve's answers either. The header
holds constants and expected strings, nothing the firmware could start
computing.

### Provenance

Every regeneration stamps `source_url`, `fetched_at`, `config_epoch`, and
`server_commit`. The deployed `/status` now carries a `commit` field, so
`server_commit` names the commit that served the config. Until 2026-10-25 it
was **NULL**, with its reason recorded, because `/status` had no such field. If
it ever reads NULL again, that is still the honest value: not a blank, and not a
guess.

The 2026-10-25 regeneration, from version 1 to version 2, changed only the
`config` block: weights became integer `ppm`, and `autoDecodeS` and
`maxClockSyncAgeS` were added. Not one expected string changed, so
`test_game_format.cpp`'s results were identical before and after
(`docs/game-config-fixture-v2.md`). At the time, nothing read the `config`
block.

**Now [`../host/test_game_config.cpp`](../host/test_game_config.cpp) does.** It
feeds the `config` block through the device's own parser, `ParseGameConfig`
(`src/eam/GameConfig.h`). Every field must equal the JSON, and the live values
are also named, so if a regeneration moves one, that shows up in a diff.

## `game-config-v1.config.json`

**Frozen. Not generated, and never regenerated.** It holds the version-1
`config` block, copied from git history: the fixture as it was before the
2026-10-25 regeneration. Its `provenance.copied_from` names the commit and path.
- Its weights are float `weight`s with no `ppm`, the shape `ParseGameConfig`
  must **refuse**.
- `test_game_config.cpp` asserts that refusal, and first checks that the file
  really is that shape. Without that control, an empty file would also be
  refused, and the row would pass having tested nothing.
- The drift job never compares it with anything: it is history, not a snapshot
  of the server.

## `derivation_fixture.h`

**Generated. Do not edit by hand — regenerate.**

This fixture holds the server's own output for the class and T derivation. It
comes from valar-eam-feed's `src/game/derive.ts` (spec:
`docs/game-derivation.md`), which is the function POST /votes re-derives with.
The server refuses any vote whose class or T disagrees (`derivation_mismatch`).
[`../host/test_derive.cpp`](../host/test_derive.cpp) grades
`src/game/Derive.cpp` against it, with whole-value equality on every field.

Its cases were chosen at the edges where a port can disagree:

- a class draw exactly on a cumulative boundary, which falls into the next bucket;
- T at minS and at maxS−1;
- the minute ceiling, both on a boundary and 0.5 s / 59.5 s past one;
- a non-ASCII msg_id.

The server's test suite asserts that coverage by property.

The parameters are the server checkout's defaults, and they're emitted into
the header beside the cases. On the device they come from `/config` at runtime.

### Regenerating

```sh
cd ../valar-eam-feed
npx tsx scripts/emit-derivation-fixture.ts   --out    test/fixtures/derivation.json   --header ../valar-scopes/test/fixtures/derivation_fixture.h
# drift check (exit 1 on drift):
npx tsx scripts/emit-derivation-fixture.ts --check   --out    test/fixtures/derivation.json   --header ../valar-scopes/test/fixtures/derivation_fixture.h
```

## `ota_roots/`

**Captured. Public certificates only — never a key.** Two TLS chains as their
servers sent them on 2026-12-20, one PEM file per certificate:

| file | certificate |
|---|---|
| `cdn-leaf.pem` | release-assets.githubusercontent.com's leaf (where the update binary is served) |
| `cdn-yr2.pem` | Let's Encrypt YR2, issued by ISRG Root YR |
| `cdn-yr-by-x1.pem` | ISRG Root YR, cross-signed by ISRG Root X1 |
| `github-leaf.pem` | github.com's leaf (which redirects to the CDN) |
| `github-e36.pem` | Sectigo DV E36, issued by Sectigo Root E46 |
| `github-e46-by-usertrust.pem` | Sectigo Root E46, cross-signed by USERTrust ECC |

`attime.txt` holds the capture day, 2026-12-20T00:00:00Z, as epoch seconds.
[`../host/check_ota_roots.py`](../host/check_ota_roots.py) verifies the chains
against the store in `include/OtaCerts.h` with `openssl verify -attime`, so the
rows mean the same thing long after these leaves expire, and no network is
used. The check pins each file's DER SHA-256 (O3) and requires `attime` to lie
inside every certificate's validity window (O4).

### Re-capturing

Capture the chains again (`openssl s_client -showcerts`), save each
certificate as its own file, set `attime.txt` to a day inside every window,
and change O3's pins in the same commit. If a K row now fails, the CDN's chain
changed, and that is the finding: decide what the store needs before you
touch the pins.

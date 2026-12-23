"""Is a SHIPPING leg red NOW? The firmware workflow's ship-alert decision, read from the run's own jobs
(docs/ship-alert-latest.md).

    python3 scripts/ship-alert.py --matrix '<needs.skus.outputs.matrix>' --run <owner/repo> <run id>   ask GitHub
    python3 scripts/ship-alert.py --matrix '<needs.skus.outputs.matrix>' --jobs <jobs file>            read a saved answer
    python3 scripts/ship-alert.py --selftest

  --built '<needs.skus.outputs.build_matrix>' --event <github.event_name>: on a PULL REQUEST only, a shipping row the PR
  did not build (G2: the build-cost cut) prints NOT BUILT and is neither red nor blind. On any other event --built is
  ignored: push and release build every row, so a shipping leg missing there stays "no job found" (exit 2), never NOT BUILT.

A shipping leg is a build-matrix row with a slug. Its job is named exactly "build (<env>, <slug>)", which is GitHub's
default name for a matrix job: the job id, then the row's values in order. --jobs is the jobs API's list for this run,
as JSON lines (gh api --jq '.jobs[]') or one {"jobs": [...]} object. Per leg, the execution with the highest
run_attempt decides, so the answer is the same whether the API was asked for filter=latest or filter=all.

WHY NOT MARKERS. The marker artifacts this replaced belonged to the RUN, not the attempt, so a transient failure's
marker outlived the re-run that turned its leg green, and kept main red (2026-11-12, run 43266574187). Naming the
marker after the attempt goes false-green instead: re-run ship-alert alone over a leg that is still red, and the new
attempt has no marker. Only the leg's own latest conclusion says what is true now.

--run ASKS AGAIN while a shipping leg has no result yet. GitHub can answer "no conclusion" for a build that has just ended: on
2026-12-10 (run 48599034138) it did so some 10 s after the build passed, and this job went red over nothing. It asks every 10 s
for at most WAIT_S, and only while "no result yet" is all that is wrong. A leg that failed, was skipped or has no job is answered at
once, and a leg still without a result at WAIT_S is refused as before: waiting never turns a build that did not finish into a pass.

Exit 0: every shipping leg's latest conclusion is success.
Exit 1: one or more shipping legs failed (one line each).
Exit 2: INSTRUMENT. A shipping row with no job, two executions of one leg in one attempt, a conclusion that is
        neither success nor a failure, no shipping row at all, or unreadable input. Never green: a decision this job
        cannot see is reported as one it cannot make.
"""
import json
import subprocess
import sys
import time

RED = ("failure", "timed_out")
WAIT_S = 60      # how long "no result yet" is asked about again
EVERY_S = 10


def decide(matrix, jobs, built=None):
    """(exit code, lines). matrix: {"include": [{"env", "slug"?}, ...]}; jobs: [{"name", "run_attempt", "conclusion"}].
    built: None, or the set of envs a PULL REQUEST built (see --built); the FULL matrix still decides SA8."""
    rows = [r for r in matrix.get("include", []) if r.get("slug")]
    if not rows:
        return 2, ["INSTRUMENT: the matrix has no shipping row, so there is nothing this job can vouch for"]
    lines, red, blind = [], [], []
    if built is not None:
        lines = ["NOT BUILT on this pull request: build (%s, %s)" % (r["env"], r["slug"]) for r in rows if r["env"] not in built]
        rows = [r for r in rows if r["env"] in built]
        if not rows:
            return 0, lines + ["green: this pull request built no shipping leg, so there is nothing to vouch for"]
    for r in rows:
        name = "build (%s, %s)" % (r["env"], r["slug"])
        mine = [j for j in jobs if j.get("name") == name]          # exact: a prefix would catch build-only rows
        if not mine:
            blind.append("%s: no job found" % name)
            continue
        top = max(int(j.get("run_attempt") or 1) for j in mine)
        latest = [j for j in mine if int(j.get("run_attempt") or 1) == top]
        if len(latest) != 1:
            blind.append("%s: %d executions in attempt %d" % (name, len(latest), top))
            continue
        c = latest[0].get("conclusion")
        lines.append("%s: %s (attempt %d)" % (name, c, top))
        if c == "success":
            continue
        if c in RED:
            red.append(name)
        else:
            blind.append("%s: conclusion %r is neither success nor a failure" % (name, c))
    if blind:
        return 2, lines + ["INSTRUMENT: " + b for b in blind]
    if red:
        return 1, lines + ["RED: %d shipping leg(s): %s" % (len(red), ", ".join(red))]
    return 0, lines + ["green: %d shipping leg(s) read, all success" % len(rows)]


def only_waiting(matrix, jobs, built=None):
    """True when the one thing between this answer and a decision is time: some shipping leg's latest execution has no
    conclusion yet, and every other shipping leg's is success."""
    rows = [r for r in matrix.get("include", []) if r.get("slug") and (built is None or r["env"] in built)]
    pending = 0
    for r in rows:
        mine = [j for j in jobs if j.get("name") == "build (%s, %s)" % (r["env"], r["slug"])]
        top = max([int(j.get("run_attempt") or 1) for j in mine] or [0])
        latest = [j.get("conclusion") for j in mine if int(j.get("run_attempt") or 1) == top]
        if latest == [None]:
            pending += 1
        elif latest != ["success"]:
            return False
    return pending > 0


def watch(matrix, ask, clock=time.monotonic, sleep=time.sleep, built=None):
    """decide() on ask()'s answer, asked again while only_waiting(), for at most WAIT_S from the first answer."""
    said, start = [], clock()
    while True:
        jobs = ask()
        code, lines = decide(matrix, jobs, built)
        waited = clock() - start
        if not only_waiting(matrix, jobs, built) or waited >= WAIT_S:
            return code, said + lines
        said.append("no result yet for a shipping leg after %d s: asking again" % waited)
        sleep(min(EVERY_S, WAIT_S - waited))


def ask_github(repo, run_id):
    r = subprocess.run(["gh", "api", "--paginate", "repos/%s/actions/runs/%s/jobs?filter=latest&per_page=100" % (repo, run_id),
                        "--jq", ".jobs[] | {name, run_attempt, conclusion}"], capture_output=True, text=True)
    if r.returncode != 0:
        raise OSError("gh api exit %d: %s" % (r.returncode, r.stderr.strip()[:300]))
    return parse_jobs(r.stdout)


def load_jobs(path):
    return parse_jobs(open(path, encoding="utf-8").read())


def parse_jobs(text):
    text = text.strip()
    try:
        whole = json.loads(text)
        if isinstance(whole, list):
            return whole
        return whole["jobs"] if "jobs" in whole else [whole]    # one {"jobs": [...]}, or a single job line
    except ValueError:
        return [json.loads(line) for line in text.splitlines() if line.strip()]


def selftest():
    M = {"include": [{"env": "blipscope-s3-128", "slug": "s3-128"}, {"env": "blipscope-s3-128-wxlook"},
                     {"env": "blipscope-pro-s3-21"}]}
    SHIP, WX, PRO = "build (blipscope-s3-128, s3-128)", "build (blipscope-s3-128-wxlook)", "build (blipscope-pro-s3-21)"
    j = lambda name, attempt, c: {"name": name, "run_attempt": attempt, "conclusion": c}
    cases = [
        ("SA1 transient, re-run", M, [j(SHIP, 1, "failure"), j(SHIP, 2, "success"), j("ship-alert", 2, None)], 0),
        ("SA2 persists", M, [j(SHIP, 1, "failure"), j(SHIP, 2, "failure")], 1),
        ("SA3 ship-alert alone re-run over a red leg", M, [j(SHIP, 1, "failure"), j("ship-alert", 2, None)], 1),
        ("SA4 a build-only leg red", M, [j(SHIP, 1, "success"), j(PRO, 1, "failure")], 0),
        ("SA5 a shipping row with no job", M, [j(PRO, 1, "success")], 2),
        ("SA6 a slug-less row sharing the shipping env's prefix, red", M, [j(SHIP, 1, "success"), j(WX, 1, "failure")], 0),
        ("SA7 two executions of one leg in one attempt", M, [j(SHIP, 1, "failure"), j(SHIP, 1, "success")], 2),
        ("SA8 no shipping row in the matrix", {"include": [{"env": "blipscope-pro-s3-21"}]}, [j(PRO, 1, "success")], 2),
        ("SA9 a skipped shipping leg", M, [j(SHIP, 1, "skipped")], 2),
    ]
    off = 0
    for label, m, jobs, want in cases:
        got, _ = decide(m, jobs)
        ok = got == want
        off += not ok
        print("%s: %s -- exit %d (want %d)" % (label, "as predicted" if ok else "OFF-PREDICTION", got, want))
    # G2's --built (registration D3, E6), through main()'s own argument handling: event, built list, jobs -> exit.
    BUILT_NONE = {"include": [{"env": "blipscope-pro-s3-21"}]}
    BUILT_ALL = M
    builts = [
        ("SA-B1 PR, shipping row not built", "pull_request", BUILT_NONE, [j(PRO, 1, "success")], 0),
        ("SA-B2 push, shipping row missing from the build list and the jobs", "push", BUILT_NONE, [j(PRO, 1, "success")], 2),
        ("SA-B3 PR, shipping row built and failed", "pull_request", BUILT_ALL, [j(SHIP, 1, "failure")], 1),
        ("SA-B4 release, shipping row missing from the build list and the jobs", "release", BUILT_NONE, [j(PRO, 1, "success")], 2),
    ]
    for label, ev, b, jobs, want in builts:
        got, _ = decide(M, jobs, built_for(ev, b))
        ok = got == want
        off += not ok
        print("%s: %s -- exit %d (want %d)" % (label, "as predicted" if ok else "OFF-PREDICTION", got, want))
    # --run's waiting (fe, 2026-12-10), on a pretend clock. A case is what the leg reads from each second on.
    M2 = {"include": [{"env": "blipscope-s3-128", "slug": "s3-128"}, {"env": "blipscope-p4-40", "slug": "p4-40"}]}
    P4 = "build (blipscope-p4-40, p4-40)"
    waits = [                                                                        # want: exit, questions asked, seconds
        ("SW1 no result, then passed at 15 s", M, {SHIP: [(0, None), (15, "success")]}, (0, 3, 20)),
        ("SW2 no result until 61 s, then passed: refused at 60 s", M, {SHIP: [(0, None), (61, "success")]}, (2, 7, 60)),
        ("SW3 failed: refused at once", M, {SHIP: [(0, "failure")]}, (1, 1, 0)),
        ("SW4 no result, then failed at 15 s", M, {SHIP: [(0, None), (15, "failure")]}, (1, 3, 20)),
        ("SW5 one leg failed, the other has no result: refused at once", M2, {SHIP: [(0, None)], P4: [(0, "failure")]}, (2, 1, 0)),
        ("SW6 passed: no waiting", M, {SHIP: [(0, "success")]}, (0, 1, 0)),
        ("SW7 no job at all: refused at once", M, {}, (2, 1, 0)),
        ("SW8 skipped: refused at once", M, {SHIP: [(0, "skipped")]}, (2, 1, 0)),
    ]
    for label, m, legs, want in waits:
        now, asked = [0], [0]

        def ask():
            asked[0] += 1
            if asked[0] > 100:
                raise RuntimeError("still asking after 100 questions")
            return [j(name, 1, [c for at, c in steps if at <= now[0]][-1]) for name, steps in legs.items()]

        def sleep(s):
            now[0] += s

        try:
            code, _ = watch(m, ask, clock=lambda: now[0], sleep=sleep)
        except RuntimeError as e:
            code = str(e)
        got = (code, asked[0], now[0])
        ok = got == want
        off += not ok
        print("%s: %s -- exit %s, asked %d, %d s (want %s, %d, %d)" % ((label, "as predicted" if ok else "OFF-PREDICTION") + got + want))
    print("SELFTEST PASSED" if not off else "SELFTEST: %d case(s) off" % off)
    return 1 if off else 0


def built_for(event, build_matrix):
    """The --built set, or None: honoured on a pull request only."""
    if event != "pull_request" or build_matrix is None:
        return None
    return {r["env"] for r in build_matrix.get("include", [])}


def main(argv):
    if argv[1:] == ["--selftest"]:
        return selftest()
    try:
        matrix = json.loads(argv[argv.index("--matrix") + 1])
        bm = json.loads(argv[argv.index("--built") + 1]) if "--built" in argv else None
        ev = argv[argv.index("--event") + 1] if "--event" in argv else ""
        built = built_for(ev, bm)
        if "--run" in argv:
            repo, run_id = argv[argv.index("--run") + 1:argv.index("--run") + 3]
            code, lines = watch(matrix, lambda: ask_github(repo, run_id), built=built)
        else:
            code, lines = decide(matrix, load_jobs(argv[argv.index("--jobs") + 1]), built)
    except (ValueError, IndexError, OSError, KeyError) as e:
        print("INSTRUMENT: unreadable input: %s" % e)
        return 2
    for line in lines:
        print(line)
    return code


if __name__ == "__main__":
    sys.exit(main(sys.argv))

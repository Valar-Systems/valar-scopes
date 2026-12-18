"""The two slow tests' durations from CI's own logs: every workers run (and attempt) for the given commits.
Usage: python -I ci_durations.py <sha> [<sha> ...]   (gh must be logged in)

Each label reads one of:
  <ms>                      the duration vitest printed for that test;
  "no duration line (<= 300 ms if the job passed)"
                            the test exists in that commit and printed no duration: vitest prints one only over 300 ms;
  "FAILED, no duration line"  a FAIL line names the test but no duration was printed (the cause is not claimed);
  "not in this commit"      the test's source string is absent from its file at that commit (the old WS2 title from
                            a2e8f4929cfa on; the four r= parts before it). Without this check, absence read as "fast".
A source file or a job log that cannot be read stops the tool or marks the row UNREADABLE; neither is guessed."""
import json
import re
import subprocess
import sys

REPO = "Valar-Systems/valar-scopes"
CROP, OPERA = "proxy/test/wx-crop.test.ts", "proxy/test/wx-opera.test.ts"
WS2_EACH = "r=%i: 50 / 50 crops through the worker are byte-identical to the flat reference"
# label -> (the file, the strings that prove the test exists there, the title as the log prints it). WS2's 200 crops
# became four tests, one per range, on 2026-12-17 (#924, docs/wx-test-timeouts.md); the old title stays for older runs.
TESTS = {"K4' sabotage": (OPERA, ("SABOTAGE: tilesY for tilesX fails cell for cell",),
                          "SABOTAGE: tilesY for tilesX fails cell for cell"),
         "WS2 200 crops": (CROP, ("200 / 200 crops through the worker are byte-identical to the flat reference",),
                           "200 / 200 crops through the worker are byte-identical to the flat reference"),
         **{f"WS2 r={r}": (CROP, (WS2_EACH, "const RANGES = [25, 80, 160, 300];"), WS2_EACH.replace("%i", str(r)))
            for r in (25, 80, 160, 300)}}
NO_LINE = "no duration line (<= 300 ms if the job passed)"
ANSI = re.compile(r"\x1b\[[0-9;]*m")


def gh(*args):
    return subprocess.run(["gh", *args], capture_output=True, text=True, encoding="utf-8", errors="replace")


def source(path, sha, cache={}):
    """The file at the run's head commit ("" when the commit has no such file). A pull-request run tests a merge with
    its base, which differs from the head here only if the base changed these two files."""
    if (path, sha) not in cache:
        p = gh("api", "-H", "Accept: application/vnd.github.raw", f"repos/{REPO}/contents/{path}?ref={sha}")
        if p.returncode == 0:
            cache[(path, sha)] = p.stdout
        elif "HTTP 404" in p.stderr:
            cache[(path, sha)] = ""
        else:
            sys.exit(f"STOP: cannot read {path} at {sha[:12]} (gh exit {p.returncode}): {p.stderr.strip()[:200]}")
    return cache[(path, sha)]


for sha in sys.argv[1:]:
    runs = json.loads(gh("api", f"repos/{REPO}/actions/runs?head_sha={sha}&per_page=50").stdout)["workflow_runs"]
    for run in runs:
        if run["name"] != "workers":
            continue
        for att in range(1, run["run_attempt"] + 1):
            jobs = json.loads(gh("api", f"repos/{REPO}/actions/runs/{run['id']}/attempts/{att}/jobs").stdout)["jobs"]
            for j in jobs:
                if j["name"] != "test (proxy)":
                    continue
                row = {"sha": sha[:12], "event": run["event"], "run": run["id"], "attempt": att, "job": j["conclusion"]}
                p = gh("api", f"repos/{REPO}/actions/jobs/{j['id']}/logs")
                if p.returncode != 0 or not p.stdout.strip():
                    row["log"] = f"UNREADABLE (gh exit {p.returncode})"
                    print(json.dumps(row))
                    continue
                log = ANSI.sub("", p.stdout)
                for label, (path, markers, name) in TESTS.items():
                    src = source(path, run["head_sha"])
                    if not all(mk in src for mk in markers):
                        row[label] = "not in this commit"
                        continue
                    m = re.search(re.escape(name) + r"\s+(\d+)ms\s*$", log, re.M)
                    failed = re.search(r"FAIL .*" + re.escape(name), log)
                    row[label] = int(m.group(1)) if m else ("FAILED, no duration line" if failed else NO_LINE)
                print(json.dumps(row))

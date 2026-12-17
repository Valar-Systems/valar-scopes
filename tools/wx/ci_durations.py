"""The two slow tests' durations from CI's own logs: every workers run (and attempt) for the given commits.
Usage: python -I ci_durations.py <sha> [<sha> ...]   (gh must be logged in)"""
import json
import re
import subprocess
import sys

REPO = "Valar-Systems/valar-scopes"
# WS2's 200 crops became four tests, one per range, on 2026-12-17 (docs/wx-test-timeouts.md); the old title stays so
# older runs still read.
TESTS = {"K4' sabotage": "SABOTAGE: tilesY for tilesX fails cell for cell",
         "WS2 200 crops": "200 / 200 crops through the worker are byte-identical to the flat reference",
         **{f"WS2 r={r}": f"r={r}: 50 / 50 crops through the worker are byte-identical to the flat reference"
            for r in (25, 80, 160, 300)}}
# vitest prints a duration line only for a test over 300 ms, so in a passed job a missing line means a fast test.
NO_LINE = "no duration line (<= 300 ms if the job passed)"
ANSI = re.compile(r"\x1b\[[0-9;]*m")


def gh(*args):
    return subprocess.run(["gh", *args], capture_output=True, text=True, encoding="utf-8", errors="replace").stdout


for sha in sys.argv[1:]:
    runs = json.loads(gh("api", f"repos/{REPO}/actions/runs?head_sha={sha}&per_page=50"))["workflow_runs"]
    for run in runs:
        if run["name"] != "workers":
            continue
        for att in range(1, run["run_attempt"] + 1):
            jobs = json.loads(gh("api", f"repos/{REPO}/actions/runs/{run['id']}/attempts/{att}/jobs"))["jobs"]
            for j in jobs:
                if j["name"] != "test (proxy)":
                    continue
                log = ANSI.sub("", gh("api", f"repos/{REPO}/actions/jobs/{j['id']}/logs"))
                row = {"sha": sha[:12], "event": run["event"], "run": run["id"], "attempt": att, "job": j["conclusion"]}
                for label, name in TESTS.items():
                    m = re.search(re.escape(name) + r"\s+(\d+)ms\s*$", log, re.M)
                    timed = re.search(r"FAIL .*" + re.escape(name), log)
                    row[label] = int(m.group(1)) if m else ("TIMED OUT (>5000)" if timed else NO_LINE)
                print(json.dumps(row))

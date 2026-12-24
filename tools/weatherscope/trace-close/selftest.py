"""The trace-close test's classifier, proven able to reach every verdict in A7.2 before it grades a real run.

Builds one synthetic run per outcome (watch.csv + events.csv), runs `run.ps1 -AnalyseOnly` on each, and compares the
VERDICT line's outcome with the one the case was built for. Run: python -I tools/weatherscope/trace-close/selftest.py

The board run is retired (REG-REPO-TOOLS-GUARD), so a 7th check, "refusal", runs run.ps1 WITHOUT -AnalyseOnly and wants
exit 6 and no out dir. It runs only a script that no longer holds the board run (no board-port call, no Port
function); anything else is never started without -AnalyseOnly, and reads FAIL.
  --sabotage  S-TC1: a copy of run.ps1 with the refusal removed, in its own temp dir. Exactly [refusal] must fail, and the
              real run.ps1 must be unchanged."""
import hashlib
import os
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime, timedelta, timezone

HERE = os.path.dirname(os.path.abspath(__file__))
T0 = datetime(2026, 10, 22, 4, 0, 0, tzinfo=timezone.utc)
iso = lambda t: t.strftime("%Y-%m-%dT%H:%M:%S.") + f"{t.microsecond // 1000:03d}Z"


def build(dirpath, drops, extra_events, d_connects):
    """drops: list of (start_s, n_polls); polls every 2 s over 26 minutes. extra_events: (t_s, event, detail)."""
    down = set()
    for start, n in drops:
        down.update(range(start, start + 2 * n, 2))
    with open(os.path.join(dirpath, "watch.csv"), "w") as f:
        f.write("utc,ok\n")
        for s in range(0, 26 * 60, 2):
            f.write(f"{iso(T0 + timedelta(seconds=s))},{0 if s in down else 1}\n")
    ev = [(0, "address", "x"), (5, "precondition", "GET / #1 = 200"), (35, "precondition", "GET / #2 = 200")]
    for w in range(3):
        ev += [(40 + 180 * w, "C-start", f"window {w + 1}"), (40 + 180 * (w + 1), "C-end", f"window {w + 1}")]
    for t in range(3):
        b = 580 + 190 * t
        ev += [(b, "T-trace-open", f"trial {t + 1} port=COM6"), (b + 62, "T-trace-closed", f"trial {t + 1}"),
               (b + 182, "T-end", f"trial {t + 1}")]
    ev += [(1160, "D", f"connects={d_connects} rc={0 if d_connects else 2}"), (1280, "D-end", "")]
    ev += extra_events
    ev.sort(key=lambda e: e[0])
    with open(os.path.join(dirpath, "events.csv"), "w") as f:
        f.write("utc,event,detail\n")
        for s, e, d in ev:
            f.write(f"{iso(T0 + timedelta(seconds=s))},{e},{d}\n")


CASES = [
    ("(ii)", [], [], False),
    # trial 2: open 770, closed 832, end 952 -- the drop starts 8 s after the close and lasts past the window end
    ("(i)", [(840, 60)], [(953, "discriminator", "T2 connects=True rc=0"), (956, "recovery", "T2 read-mac rc=0"),
                          (965, "recovered", "T2 up=True")], False),
    ("(iii)", [(300, 10)], [], False),
    ("(iv)", [(650, 30)], [(763, "discriminator", "T1 connects=False rc=2"), (766, "recovery", "T1 read-mac rc=0"),
                           (780, "recovered", "T1 up=True")], False),
    ("(v)", [], [], True),                                        # D connects: the discriminator is not what it claims
    ("(v)", [(600, 10)], [], False),                              # a drop while a trace is open
]

REFUSAL = "trace-close board run is retired"
# R3, the refusal S-TC1 removes. It must occur exactly once in run.ps1.
R3 = ('if (-not $AnalyseOnly) { Write-Output "REFUSED: the trace-close board run is retired (it ran the platform esptool '
      'unguarded); only -AnalyseOnly runs. Nothing opened"; exit 6 }\n')
# What only the retired board run held (old l.15 and l.29-30). A script holding either is never run without
# -AnalyseOnly.
BOARD_RUN = (b"board-port.py", b"function Port")


def checks(script):
    """The six verdict cases and the refusal, against `script`. Prints one line each; returns the failing names."""
    failing = []
    for want, drops, extra, d_conn in CASES:
        tmp = tempfile.mkdtemp(prefix="tc-selftest-")
        try:
            build(tmp, drops, extra, d_conn)
            r = subprocess.run(["pwsh", "-NoProfile", "-File", script, "-OutDir", tmp, "-AnalyseOnly"],
                               capture_output=True, text=True)
            line = next((l for l in r.stdout.splitlines() if l.startswith("VERDICT")), f"(no verdict) {r.stderr.strip()[:200]}")
            got = line.split(": ", 1)[1][:5].strip() if ": " in line else "?"
            good = got.startswith(want)
            if not good:
                failing.append(f"verdict {want}")
            print(f"  {'ok  ' if good else 'FAIL'} built for {want:6s} -> {line}")
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
    held = [m.decode() for m in BOARD_RUN if m in open(script, "rb").read()]
    if held:
        failing.append("refusal")
        print(f"  FAIL refusal: the script still holds the board run ({', '.join(held)}): NOT run without -AnalyseOnly")
        return failing
    tmp = tempfile.mkdtemp(prefix="tc-selftest-")
    try:
        out = os.path.join(tmp, "out")
        r = subprocess.run(["pwsh", "-NoProfile", "-File", script, "-OutDir", out], capture_output=True, text=True)
        made = os.path.exists(out)
        good = r.returncode == 6 and REFUSAL in r.stdout and not made
        if not good:
            failing.append("refusal")
        print(f"  {'ok  ' if good else 'FAIL'} refusal: without -AnalyseOnly -> exit {r.returncode}, "
              f"refusal line {'seen' if REFUSAL in r.stdout else 'MISSING'}, out dir {'made' if made else 'absent'}")
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    return failing


def sabotage():
    real = os.path.join(HERE, "run.ps1")
    before = hashlib.sha256(open(real, "rb").read()).hexdigest()
    src = open(real, "rb").read().decode("utf-8").replace("\r\n", "\n")
    n = src.count(R3)
    if n != 1:
        print(f"S-TC1: the anchor occurs {n} times -- the plant cannot apply: the instrument")
        return 2
    planted = src.replace(R3, "# SABOTAGE S-TC1: the refusal removed\n")
    if planted == src:
        print("S-TC1: the copy is identical -- the plant did not apply: the instrument")
        return 2
    td = tempfile.mkdtemp(prefix="tc-sab-")
    try:
        p = os.path.join(td, "run.ps1")
        open(p, "wb").write(planted.encode("utf-8"))
        failing = checks(p)
    finally:
        shutil.rmtree(td, ignore_errors=True)
    good = failing == ["refusal"]
    print(f"S-TC1: failing {failing or '-'} (want ['refusal']) -> {'AS PREDICTED' if good else 'OFF-PREDICTION'}")
    after = hashlib.sha256(open(real, "rb").read()).hexdigest()
    print(f"the real run.ps1 unchanged: {before == after} (run.ps1 {after[:12]})")
    return 0 if good and before == after else 1


if __name__ == "__main__":
    if sys.argv[1:] == ["--sabotage"]:
        sys.exit(sabotage())
    failing = checks(os.path.join(HERE, "run.ps1"))
    print("selftest " + ("PASSED" if not failing else "FAILED"))
    sys.exit(0 if not failing else 1)

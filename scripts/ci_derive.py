#!/usr/bin/env python3
"""G2's PROOF FOR NARROWING: which files of this repository does a build row actually READ?

Run by .github/workflows/ci-derive.yml (pull requests on a g2-derive* branch only). Each row's NORMAL `pio run` -- no
build flag added: the factory image's keylessness rests on no workflow setting one -- runs under strace, then
`pio run -t compiledb`, then (outside strace) the row's own compile commands re-run with -M. This file turns one
row's trace into its input list and checks it, turns its -M output into its COMPILER set, and sums every row.

  python3 scripts/ci_derive.py --row ENV --trace FILE --compiledb FILE --root DIR --out FILE   one row -> inputs JSON
  python3 scripts/ci_derive.py --deps --row ENV --compiledb FILE --root DIR --out FILE         one row -> compiler set
  python3 scripts/ci_derive.py --host --trace FILE --root DIR --out FILE                       test/host/run.sh -> JSON
  python3 scripts/ci_derive.py --summarize DIR                                                 every JSON in DIR
  python3 scripts/ci_derive.py --selftest

TWO SETS, TWO JOBS (fe's ruling c, 2026-12-20 21:51:52Z):
  - the OPENED set (strace) is the proof for DIRECTORIES: it sees every process, scripts included;
  - the COMPILER set (-M) decides BOARD_FILES only. g2-derive-1 showed why: a dependency scanner that does not
    evaluate #if opened every variant header in every row, so "opened" cannot separate a header a row compiles from
    one a scanner read past.

WHAT COUNTS AS AN INPUT in the opened set:
  - a repository file a process opened successfully (-y prints the resolved path of the returned fd);
  - a repository file a process EXECUTED;
  - a repository DIRECTORY whose listing was opened (O_DIRECTORY): a script that globs a directory changes its
    output when a file is added there;
  - a FAILED open (or exec) of a repository path (a probe): creating that file would change the build.
  A RELATIVE path is resolved against the process's working directory, which this file tracks from the trace:
  chdir/fchdir change it, and clone/fork/vfork hand it to the child (shared when the clone carries CLONE_FS). An
  openat with a directory fd resolves against that fd's path. A relative path whose base cannot be known is
  UNPLACEABLE: counted, sampled, never dropped and never guessed into a directory.
  strace splits a syscall that another process interrupted into `<unfinished ...>` and `<... resumed>`; the two
  halves are joined per pid. (g2-derive-1's parser matched neither half, so a split open was lost entirely.)

CONTROLS, before any count is believed (a row that fails one is UNTRUSTWORTHY, exit 3, not a pass):
  C-D1  every translation unit in the row's compile_commands.json under the repository is in its opened set;
  C-D2  platformio.ini and the row's FIRST translation unit under the repository (both read from the row's own
        compile_commands.json, never a typed list) are in its opened set;
  C-M1  (compiler set) every compile command re-run with -M exits 0 and its dependency file names its own source.
"""
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

LINE = re.compile(r'^(?:\[pid\s+)?(?P<pid>\d+)\]?\s+(?P<rest>.*)$')
UNFINISHED = re.compile(r'^(?P<head>.*?)\s*<unfinished \.\.\.>\s*$')
RESUMED = re.compile(r'^<\.\.\. (?P<call>\w+) resumed>(?P<tail>.*)$')
CALL = re.compile(r'^(?P<call>\w+)\((?P<args>.*)\)\s+=\s+(?P<ret>-?\d+)(?:<(?P<fd>[^>]*)>)?')
QUOTED = re.compile(r'"((?:[^"\\]|\\.)*)"')
DIRFD = re.compile(r'^\s*(?:AT_FDCWD|-?\d+<(?P<path>[^>]*)>)\s*,')
OPENS = ("openat", "open")
FORKS = ("clone", "clone3", "fork", "vfork")
DIRS = ("proxy", "dashboard", "relay", "tools", "docs", "hardware", "bench-logs")
SAMPLES = 50


def rel(path, root):
    path = os.path.normpath(path).replace("\\", "/")
    root = os.path.normpath(root).replace("\\", "/").rstrip("/")
    if path == root:
        return "."
    if path.startswith(root + "/"):
        r = path[len(root) + 1:]
        return None if r.startswith(".pio/") or r == ".pio" or r.startswith(".git/") else r
    return None


def events(lines):
    """Joined syscall events [(pid, call, args, ret, fd)] in trace order, plus the count of orphan resumes."""
    out, pending, orphans = [], {}, 0
    for ln in lines:
        m = LINE.match(ln.strip())
        if not m:
            continue
        pid, rest = int(m.group("pid")), m.group("rest")
        u = UNFINISHED.match(rest)
        if u:
            pending[pid] = u.group("head")
            continue
        r = RESUMED.match(rest)
        if r:
            if pid not in pending:
                orphans += 1
                continue
            rest = pending.pop(pid) + r.group("tail")
        c = CALL.match(rest)
        if c:
            out.append((pid, c.group("call"), c.group("args"), int(c.group("ret")), c.group("fd")))
    return out, orphans


def parse(lines, root):
    """{opened, dirs, probed, executed, unplaceable, samples, openers, orphans} from strace -f -y output lines.

    The first pid in the trace is the traced command, started in `root`."""
    ev, orphans = events(lines)
    out = {"opened": set(), "dirs": set(), "probed": set(), "executed": set(), "unplaceable": 0,
           "samples": [], "openers": {}, "orphans": orphans}
    # Pass 1: every child's parent, and whether it shares the parent's working directory (CLONE_FS).
    parent = {}
    for pid, call, args, ret, _ in ev:
        if call in FORKS and ret > 0 and ret not in parent:
            parent[ret] = (pid, call in ("clone", "clone3") and "CLONE_FS" in args)
    cells, cell_of, exe_of = [root], {}, {}
    if ev:
        cell_of[ev[0][0]] = 0

    def assign(pid, depth=0):
        if pid in cell_of:
            return True
        if pid not in parent or depth > 10000:
            return False
        par, share = parent[pid]
        if not assign(par, depth + 1):
            return False
        if share:
            cell_of[pid] = cell_of[par]
        else:
            cells.append(cells[cell_of[par]])
            cell_of[pid] = len(cells) - 1
        if par in exe_of:
            exe_of[pid] = exe_of[par]
        return True

    def cwd(pid):
        return cells[cell_of[pid]] if assign(pid) else None

    def set_cwd(pid, path):
        if assign(pid):
            cells[cell_of[pid]] = path
        else:
            cells.append(path)
            cell_of[pid] = len(cells) - 1

    def place(pid, arg, args):
        if arg.startswith("/"):
            return arg
        d = DIRFD.match(args)
        base = d.group("path") if d and d.group("path") else cwd(pid)
        return os.path.join(base, arg) if base else None

    def unplaceable(arg):
        out["unplaceable"] += 1
        if len(out["samples"]) < SAMPLES:
            out["samples"].append(arg)

    for pid, call, args, ret, fd in ev:
        assign(pid)
        if call in FORKS:
            if ret > 0:
                assign(ret)
            continue
        if call == "chdir":
            q = QUOTED.findall(args)
            if ret == 0 and q:
                p = place(pid, q[0], "")
                if p is not None:
                    set_cwd(pid, os.path.normpath(p))
            continue
        if call == "fchdir":
            if ret == 0 and "<" in args:
                set_cwd(pid, args[args.index("<") + 1:args.rindex(">")])
            continue
        q = QUOTED.findall(args)
        if not q or not q[0]:
            continue
        arg = q[0]
        if call == "execve":
            p = place(pid, arg, "")
            if p is None:
                unplaceable(arg)
                continue
            r = rel(p, root)
            if ret == 0:
                exe_of[pid] = os.path.basename(p)
                if r:
                    out["executed"].add(r)
            elif r:
                out["probed"].add(r)
            continue
        if call not in OPENS:
            continue
        if ret >= 0:
            target = fd if fd else place(pid, arg, args)
            if target is None:
                unplaceable(arg)
                continue
            r = rel(target, root)
            if r is None:
                continue
            (out["dirs"] if "O_DIRECTORY" in args else out["opened"]).add(r)
            out["openers"].setdefault(r, set()).add(exe_of.get(pid, "?"))
        else:
            p = place(pid, arg, args)
            if p is None:
                unplaceable(arg)
                continue
            r = rel(p, root)
            if r:
                out["probed"].add(r)
    return out


def repo_tus(compiledb, root):
    """The row's translation units under the repository, in compile_commands.json order."""
    tus = []
    for e in compiledb:
        f = e.get("file", "")
        f = f if os.path.isabs(f) else os.path.join(e.get("directory", root), f)
        r = rel(f, root)
        if r and r not in tus:
            tus.append(r)
    return tus


def controls(found, compiledb, root):
    problems = []
    tus = repo_tus(compiledb, root)
    if not tus:
        problems.append("C-D1: compile_commands.json names no translation unit under the repository")
    missing = sorted(set(tus) - found["opened"])
    if missing:
        problems.append("C-D1: %d translation unit(s) not in the opened set, e.g. %s" % (len(missing), missing[:3]))
    for c in ["platformio.ini"] + tus[:1]:
        if c not in found["opened"] and c not in found["executed"]:
            problems.append("C-D2: %s not opened" % c)
    return problems


def per_dir(found):
    counts = {}
    for d in DIRS:
        pre = d + "/"
        counts[d] = {
            "opened": sum(1 for p in found["opened"] | found["executed"] if p.startswith(pre)),
            "listed": sum(1 for p in found["dirs"] if p == d or p.startswith(pre)),
            "probed": sum(1 for p in found["probed"] if p.startswith(pre)),
        }
    return counts


def one(args, host=False):
    with open(args["trace"], encoding="utf-8", errors="replace") as fh:
        found = parse(fh, args["root"])
    if host:
        problems = ["C-D2: %s not opened" % c for c in ("platformio.ini",) if c not in found["opened"]]
    else:
        with open(args["compiledb"], encoding="utf-8") as fh:
            problems = controls(found, json.load(fh), args["root"])
    doc = {"row": args.get("row", "host-tests"), "kind": "trace", "untrustworthy": problems,
           "per_dir": per_dir(found), "unplaceable": found["unplaceable"], "unplaceable_samples": found["samples"],
           "orphan_resumes": found["orphans"],
           "opened": sorted(found["opened"]), "executed": sorted(found["executed"]),
           "dirs": sorted(found["dirs"]), "probed": sorted(found["probed"]),
           "openers": {k: sorted(v) for k, v in sorted(found["openers"].items())}}
    with open(args["out"], "w", encoding="utf-8") as fh:
        json.dump(doc, fh, indent=1)
    print("%s: opened %d, executed %d, listed dirs %d, probed %d, unplaceable %d, orphan resumes %d"
          % (doc["row"], len(found["opened"]), len(found["executed"]), len(found["dirs"]), len(found["probed"]),
             found["unplaceable"], found["orphans"]))
    for d, c in doc["per_dir"].items():
        print("  %-11s opened %d, listed %d, probed %d" % (d, c["opened"], c["listed"], c["probed"]))
    for p in problems:
        print("  UNTRUSTWORTHY " + p)
    return 3 if problems else 0


# ---- the compiler set -------------------------------------------------------------------------------------------

DROP_ALONE = {"-c", "-M", "-MM", "-MD", "-MMD", "-MP", "-MG"}
DROP_WITH_VALUE = {"-o", "-MF", "-MT", "-MQ"}


def dep_argv(argv, depfile):
    """The compile command, preprocessor-only: no -o, no -c, no earlier dependency flags; -M -MF depfile added."""
    out, skip = [], False
    for a in argv:
        if skip:
            skip = False
            continue
        if a in DROP_WITH_VALUE:
            skip = True
            continue
        if a in DROP_ALONE or (a.startswith("-o") and len(a) > 2) or (a.startswith("-MF") and len(a) > 3):
            continue
        out.append(a)
    return out + ["-M", "-MF", depfile]


def depfile_paths(text):
    """Every prerequisite in a make-format dependency file (continuations joined, escaped spaces kept)."""
    text = text.replace("\\\r\n", " ").replace("\\\n", " ")
    paths = []
    for line in text.splitlines():
        m = re.search(r"(?<!\\):(?:\s|$)", line)
        if not m:
            continue
        for tok in re.split(r"(?<!\\)\s+", line[m.end():].strip()):
            if tok:
                paths.append(tok.replace("\\ ", " "))
    return paths


def find_compiler(name):
    if os.path.isabs(name) and os.path.exists(name):
        return name
    w = shutil.which(name)
    if w:
        return w
    pk = os.path.expanduser("~/.platformio/packages")
    if os.path.isdir(pk):
        for d in sorted(os.listdir(pk)):
            c = os.path.join(pk, d, "bin", name)
            if os.path.exists(c):
                return c
    return None


def deps(args):
    root = args["root"]
    with open(args["compiledb"], encoding="utf-8") as fh:
        cdb = json.load(fh)
    tmp = tempfile.mkdtemp(prefix="cid-deps-")
    jobs = []
    for i, e in enumerate(cdb):
        src = e.get("file", "")
        if src.endswith(".s"):          # pure assembler: never preprocessed, so it has no includes
            continue
        argv = e["arguments"] if "arguments" in e else shlex.split(e["command"])
        jobs.append((i, e, argv))

    def run(job):
        i, e, argv = job
        d = e.get("directory", root)
        src = e.get("file", "")
        srcabs = os.path.normpath(src if os.path.isabs(src) else os.path.join(d, src))
        cc = find_compiler(argv[0])
        if cc is None:
            return srcabs, None, "compiler not found: %s" % argv[0]
        df = os.path.join(tmp, "%d.d" % i)
        p = subprocess.run([cc] + dep_argv(argv[1:], df), cwd=d, capture_output=True, text=True, timeout=600)
        if p.returncode != 0 or not os.path.exists(df):
            return srcabs, None, "exit %d: %s" % (p.returncode, (p.stderr.strip().splitlines() or [""])[0][:200])
        with open(df, encoding="utf-8", errors="replace") as fh:
            got = [os.path.normpath(x if os.path.isabs(x) else os.path.join(d, x)) for x in depfile_paths(fh.read())]
        if srcabs not in got:
            return srcabs, None, "dependency file does not name its own source"
        return srcabs, got, None

    with ThreadPoolExecutor(max_workers=os.cpu_count() or 2) as pool:
        results = list(pool.map(run, jobs))
    headers, failed = set(), []
    for srcabs, got, err in results:
        if err:
            failed.append("%s: %s" % (rel(srcabs, root) or srcabs, err))
            continue
        for g in got:
            r = rel(g, root)
            if r:
                headers.add(r)
    problems = []
    if not jobs:
        problems.append("C-M1: compile_commands.json has no command to re-run")
    if failed:
        problems.append("C-M1: %d of %d command(s) failed under -M, e.g. %s" % (len(failed), len(jobs), failed[:3]))
    doc = {"row": args["row"], "kind": "deps", "untrustworthy": problems, "commands": len(jobs),
           "skipped_asm": len(cdb) - len(jobs), "compiled": sorted(headers)}
    with open(args["out"], "w", encoding="utf-8") as fh:
        json.dump(doc, fh, indent=1)
    print("%s: -M over %d command(s) (%d .s skipped), %d repository file(s) in the compiler set"
          % (args["row"], len(jobs), len(cdb) - len(jobs), len(headers)))
    for p in problems:
        print("  UNTRUSTWORTHY " + p)
    return 3 if problems else 0


# ---- every row --------------------------------------------------------------------------------------------------

def summarize(folder):
    docs = []
    for fn in sorted(os.listdir(folder)):
        if fn.endswith(".json"):
            with open(os.path.join(folder, fn), encoding="utf-8") as fh:
                docs.append(json.load(fh))
    traces = [d for d in docs if d.get("kind", "trace") == "trace"]
    rows = [d for d in traces if d["row"] != "host-tests"]
    host = [d for d in traces if d["row"] == "host-tests"]
    dep = {d["row"]: d for d in docs if d.get("kind") == "deps"}
    bad = sorted({d["row"] for d in docs if d["untrustworthy"]} | {r["row"] for r in rows if r["row"] not in dep})
    print("rows %d, host-tests %d, compiler sets %d, untrustworthy %d %s" % (len(rows), len(host), len(dep), len(bad), bad))
    for d in DIRS:
        r = sum(x["per_dir"][d]["opened"] + x["per_dir"][d]["listed"] + x["per_dir"][d]["probed"] for x in rows)
        h = sum(x["per_dir"][d]["opened"] + x["per_dir"][d]["listed"] + x["per_dir"][d]["probed"] for x in host)
        print("  %-11s ROWS %d   host-tests %d" % (d, r, h))
    print("  unplaceable relative opens: rows %d, host-tests %d"
          % (sum(x["unplaceable"] for x in rows), sum(x["unplaceable"] for x in host)))
    print("  orphan resumes: %d" % sum(x.get("orphan_resumes", 0) for x in traces))
    try:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import ci_changes
        for f, m in sorted(ci_changes.BOARD_FILES.items()):
            who = sorted(x["row"] for x in rows if f in x["opened"])
            comp = sorted(r for r, x in dep.items() if f in x["compiled"])
            openers = sorted({e for x in rows for e in x.get("openers", {}).get(f, [])})
            print("  map-opened   %-36s %-14s %d row(s): %s" % (f, m, len(who), " ".join(who) or "none"))
            print("  map-compiled %-36s %-14s %d row(s): %s" % (f, m, len(comp), " ".join(comp) or "none"))
            print("  map-openers  %-36s %s" % (f, " ".join(openers) or "none"))
    except ImportError as e:
        print("  map: cannot import ci_changes (%s)" % e)
    return 3 if bad else 0


def _selftest():
    root = "/w/repo"
    trace = [
        '101 execve("/usr/bin/pio", ["pio", "run"], 0x7ffd /* 9 vars */) = 0',
        '101 openat(AT_FDCWD, "/w/repo/include/Layout.h", O_RDONLY|O_NOCTTY) = 3</w/repo/include/Layout.h>',
        '101 openat(AT_FDCWD, "src/main.cpp", O_RDONLY) = 4</w/repo/src/main.cpp>',
        '101 openat(AT_FDCWD, "/w/repo/platformio.ini", O_RDONLY|O_CLOEXEC) = 5</w/repo/platformio.ini>',
        '101 clone(child_stack=NULL, flags=CLONE_CHILD_CLEARTID|SIGCHLD, child_tidptr=0x7f) = 102',
        '[pid 102] openat(AT_FDCWD, "/w/repo/scripts/patch_async_buff.py", O_RDONLY) = 6</w/repo/scripts/patch_async_buff.py>',
        '102 openat(AT_FDCWD, "/w/repo/tools", O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_DIRECTORY) = 7</w/repo/tools>',
        '102 openat(AT_FDCWD, "/w/repo/docs/x.md", O_RDONLY) = -1 ENOENT (No such file or directory)',
        # a relative failed open in the root's cwd: placed, a probe under include/
        '101 openat(AT_FDCWD, "include/nothere.h", O_RDONLY) = -1 ENOENT (No such file or directory)',
        # 103 is forked, then chdirs into docs/, then probes relatively: placed under docs/
        '101 vfork( <unfinished ...>',
        '103 chdir("docs") = 0',
        '103 openat(AT_FDCWD, "y.md", O_RDONLY) = -1 ENOENT (No such file or directory)',
        '101 <... vfork resumed>) = 103',
        # a thread (CLONE_FS) of 101 chdirs; the parent's cwd moves with it
        '101 clone3({flags=CLONE_VM|CLONE_FS|CLONE_FILES|CLONE_SIGHAND|CLONE_THREAD, exit_signal=0}, 88) = 104',
        '104 chdir("/w/repo/relay") = 0',
        '101 openat(AT_FDCWD, "gone.sh", O_RDONLY) = -1 ENOENT (No such file or directory)',
        # an execve into the repo, and the exe that opened a header after it
        '105 execve("/w/repo/relay/run.sh", ["run.sh"], 0x7ffd /* 9 vars */) = 0',
        # an openat split across two lines, resolved against a directory fd
        '102 openat(7</w/repo/tools>, "t.py", O_RDONLY <unfinished ...>',
        '106 openat(AT_FDCWD, "/w/repo/.pio/build/x.o", O_RDONLY) = 8</w/repo/.pio/build/x.o>',
        '102 <... openat resumed>) = 9</w/repo/tools/t.py>',
        # a FAILED open relative to a directory fd: placed against the fd's path, not the cwd
        '102 openat(7</w/repo/tools>, "u.py", O_RDONLY) = -1 ENOENT (No such file or directory)',
        '106 openat(AT_FDCWD, "/usr/include/stdio.h", O_RDONLY) = 9</usr/include/stdio.h>',
        # 106 has no known parent: its relative failed open is UNPLACEABLE
        '106 openat(AT_FDCWD, "rel/missing.h", O_RDONLY) = -1 ENOENT (No such file or directory)',
        '107 <... read resumed>"", 4) = 0',
    ]
    f = parse(trace, root)
    cdb = [{"directory": root, "file": "src/main.cpp"}]
    cdb_bad = cdb + [{"directory": root, "file": "src/never.cpp"}]
    cdb_harness = [{"directory": root, "file": "src/main.cpp"}]          # a row that never opens Layout.h
    harness = parse([t for t in trace if "Layout.h" not in t], root)
    d = per_dir(f)
    dep_text = "x.o: src/main.cpp include/a\\ b.h \\\n /w/repo/include/variants/s3_21.h\n"
    cases = [
        ("D1 opened set", sorted(f["opened"]),
         ["include/Layout.h", "platformio.ini", "scripts/patch_async_buff.py", "src/main.cpp", "tools/t.py"]),
        ("D2 a directory listing is counted", sorted(f["dirs"]), ["tools"]),
        ("D3 failed opens placed by cwd, chdir, a CLONE_FS thread, a vfork child and a directory fd", sorted(f["probed"]),
         ["docs/x.md", "docs/y.md", "include/nothere.h", "relay/gone.sh", "tools/u.py"]),
        ("D4 a relative open with no known base is unplaceable, sampled", (f["unplaceable"], f["samples"]),
         (1, ["rel/missing.h"])),
        ("D5 an executed repo file", sorted(f["executed"]), ["relay/run.sh"]),
        ("D6 .pio and system paths are not inputs", any(p.startswith(".pio") for p in f["opened"]), False),
        ("D7 per-directory counts", (d["tools"]["listed"], d["docs"]["probed"], d["relay"]["opened"], d["proxy"]["opened"]),
         (1, 2, 1, 0)),
        ("D8 controls hold", controls(f, cdb, root), []),
        ("D9 a TU missing from the trace is UNTRUSTWORTHY", len(controls(f, cdb_bad, root)), 1),
        ("D10 platformio.ini missing is UNTRUSTWORTHY",
         len(controls(parse([t for t in trace if "platformio.ini" not in t], root), cdb, root)), 1),
        ("D11 C-D2 is derived: a row that opens no Layout.h passes", controls(harness, cdb_harness, root), []),
        ("D12 a split syscall is joined; an orphan resume is counted", ("tools/t.py" in f["opened"], f["orphans"]),
         (True, 1)),
        ("D13 openers name the process, inherited across a clone",
         (f["openers"].get("include/Layout.h"), f["openers"].get("scripts/patch_async_buff.py")), ({"pio"}, {"pio"})),
        ("M1 -M argv drops -o X and -c, adds -M -MF",
         dep_argv(["-o", "a.o", "-c", "-DX=1", "-Iinclude", "-MMD", "-MF", "old.d", "src/m.cpp"], "n.d"),
         ["-DX=1", "-Iinclude", "src/m.cpp", "-M", "-MF", "n.d"]),
        ("M2 depfile: continuation and escaped space", depfile_paths(dep_text),
         ["src/main.cpp", "include/a b.h", "/w/repo/include/variants/s3_21.h"]),
    ]
    off = 0
    for label, got, want in cases:
        ok = got == want
        off += not ok
        print("  %s %s: got %r" % ("as predicted" if ok else "OFF-PREDICTION", label, got))
    print("ci_derive selftest: %d of %d as predicted" % (len(cases) - off, len(cases)))
    return 1 if off else 0


def main(argv):
    if "--selftest" in argv:
        return _selftest()
    if "--summarize" in argv:
        return summarize(argv[argv.index("--summarize") + 1])
    a = {k: argv[argv.index("--" + k) + 1] for k in ("trace", "root", "out", "row", "compiledb") if "--" + k in argv}
    if "--deps" in argv:
        return deps(a)
    return one(a, host="--host" in argv)


if __name__ == "__main__":
    sys.exit(main(sys.argv))

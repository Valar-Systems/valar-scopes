#!/usr/bin/env python3
"""G2's PROOF FOR NARROWING: which files of this repository does a build row actually READ?

Run by .github/workflows/ci-derive.yml (pull requests on a g2-derive* branch only). Each row's NORMAL `pio run` -- no
build flag added: the factory image's keylessness rests on no workflow setting one -- runs under
`strace -f -y -e trace=openat,execve`, then `pio run -t compiledb`. This file turns one row's trace into its input
list and checks it, and then sums every row's list per directory.

  python3 scripts/ci_derive.py --row ENV --trace FILE --compiledb FILE --root DIR --out FILE   one row -> inputs JSON
  python3 scripts/ci_derive.py --host --trace FILE --root DIR --out FILE                       test/host/run.sh -> JSON
  python3 scripts/ci_derive.py --summarize DIR                                                 every JSON in DIR
  python3 scripts/ci_derive.py --selftest

WHAT COUNTS AS AN INPUT of a row:
  - a repository file a process opened successfully (-y prints the resolved path of the returned fd);
  - a repository file a process EXECUTED;
  - a repository DIRECTORY whose listing was opened (O_DIRECTORY): a script that globs a directory changes its
    output when a file is added there;
  - a FAILED open of an absolute repository path (a probe): creating that file would change the build.
  A failed open of a RELATIVE path cannot be placed without tracking each process's cwd; those are COUNTED and
  printed as unresolved, never dropped and never guessed into a directory.

CONTROLS, before any count is believed (a row that fails one is UNTRUSTWORTHY, exit 3, not a pass):
  C-D1  every translation unit in the row's compile_commands.json under the repository is in its opened set;
  C-D2  platformio.ini, include/Layout.h and scripts/patch_async_buff.py are in its opened set.
"""
import json
import os
import re
import sys

OPEN = re.compile(r'^(?:\[pid\s+)?(?P<pid>\d+)\]?\s+(?P<call>openat|execve)\((?P<args>.*)\)\s+=\s+(?P<ret>-?\d+)(?P<fd><[^>]*>)?')
QUOTED = re.compile(r'"((?:[^"\\]|\\.)*)"')
CONTROLS = ("platformio.ini", "include/Layout.h", "scripts/patch_async_buff.py")
DIRS = ("proxy", "dashboard", "relay", "tools", "docs", "hardware", "bench-logs")


def rel(path, root):
    path = os.path.normpath(path).replace("\\", "/")
    root = os.path.normpath(root).replace("\\", "/").rstrip("/")
    if path == root:
        return "."
    if path.startswith(root + "/"):
        r = path[len(root) + 1:]
        return None if r.startswith(".pio/") or r == ".pio" or r.startswith(".git/") else r
    return None


def parse(lines, root):
    """{opened, dirs, probed, executed, unresolved} from strace -f -y output lines."""
    out = {"opened": set(), "dirs": set(), "probed": set(), "executed": set(), "unresolved": 0}
    for ln in lines:
        m = OPEN.match(ln.strip())
        if not m:
            continue
        q = QUOTED.findall(m.group("args"))
        if not q:
            continue
        arg = q[0]
        ok = int(m.group("ret")) >= 0
        if m.group("call") == "execve":
            if ok:
                r = rel(arg if arg.startswith("/") else os.path.join(root, arg), root)
                if r:
                    out["executed"].add(r)
            continue
        if ok:
            fd = m.group("fd")
            target = fd[1:-1] if fd else (arg if arg.startswith("/") else None)
            if target is None:
                out["unresolved"] += 1
                continue
            r = rel(target, root)
            if r is None:
                continue
            (out["dirs"] if "O_DIRECTORY" in m.group("args") else out["opened"]).add(r)
        else:
            if arg.startswith("/"):
                r = rel(arg, root)
                if r:
                    out["probed"].add(r)
            else:
                out["unresolved"] += 1
    return out


def controls(found, compiledb, root):
    problems = []
    if compiledb is not None:
        tus = set()
        for e in compiledb:
            f = e.get("file", "")
            f = f if os.path.isabs(f) else os.path.join(e.get("directory", root), f)
            r = rel(f, root)
            if r:
                tus.add(r)
        if not tus:
            problems.append("C-D1: compile_commands.json names no translation unit under the repository")
        missing = sorted(tus - found["opened"])
        if missing:
            problems.append("C-D1: %d translation unit(s) not in the opened set, e.g. %s" % (len(missing), missing[:3]))
    for c in CONTROLS:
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
    cdb = None
    if not host:
        with open(args["compiledb"], encoding="utf-8") as fh:
            cdb = json.load(fh)
    problems = controls(found, cdb, args["root"]) if not host else [
        "C-D2: %s not opened" % c for c in ("platformio.ini",) if c not in found["opened"]]
    doc = {"row": args.get("row", "host-tests"), "untrustworthy": problems,
           "per_dir": per_dir(found), "unresolved": found["unresolved"],
           "opened": sorted(found["opened"]), "executed": sorted(found["executed"]),
           "dirs": sorted(found["dirs"]), "probed": sorted(found["probed"])}
    with open(args["out"], "w", encoding="utf-8") as fh:
        json.dump(doc, fh, indent=1)
    print("%s: opened %d, executed %d, listed dirs %d, probed %d, unresolved %d"
          % (doc["row"], len(found["opened"]), len(found["executed"]), len(found["dirs"]), len(found["probed"]), found["unresolved"]))
    for d, c in doc["per_dir"].items():
        print("  %-11s opened %d, listed %d, probed %d" % (d, c["opened"], c["listed"], c["probed"]))
    for p in problems:
        print("  UNTRUSTWORTHY " + p)
    return 3 if problems else 0


def summarize(folder):
    docs = []
    for fn in sorted(os.listdir(folder)):
        if fn.endswith(".json"):
            with open(os.path.join(folder, fn), encoding="utf-8") as fh:
                docs.append(json.load(fh))
    rows = [d for d in docs if d["row"] != "host-tests"]
    host = [d for d in docs if d["row"] == "host-tests"]
    bad = [d["row"] for d in docs if d["untrustworthy"]]
    print("rows %d, host-tests %d, untrustworthy %d %s" % (len(rows), len(host), len(bad), bad))
    for d in DIRS:
        r = sum(x["per_dir"][d]["opened"] + x["per_dir"][d]["listed"] + x["per_dir"][d]["probed"] for x in rows)
        h = sum(x["per_dir"][d]["opened"] + x["per_dir"][d]["listed"] + x["per_dir"][d]["probed"] for x in host)
        print("  %-11s ROWS %d   host-tests %d" % (d, r, h))
    unresolved = sum(x["unresolved"] for x in docs)
    print("  unresolved relative opens across all: %d" % unresolved)
    # The board-file map's proof: which rows opened each mapped file.
    try:
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import ci_changes
        for f, m in sorted(ci_changes.BOARD_FILES.items()):
            who = sorted(x["row"] for x in rows if f in x["opened"])
            print("  map %-36s %-14s opened by %d row(s): %s" % (f, m, len(who), " ".join(who) or "none"))
    except ImportError as e:
        print("  map: cannot import ci_changes (%s)" % e)
    return 3 if bad else 0


def _selftest():
    root = "/w/repo"
    trace = [
        '101 openat(AT_FDCWD, "/w/repo/include/Layout.h", O_RDONLY|O_NOCTTY) = 3</w/repo/include/Layout.h>',
        '101 openat(AT_FDCWD, "src/main.cpp", O_RDONLY) = 4</w/repo/src/main.cpp>',
        '[pid 102] openat(AT_FDCWD, "/w/repo/platformio.ini", O_RDONLY|O_CLOEXEC) = 5</w/repo/platformio.ini>',
        '102 openat(AT_FDCWD, "/w/repo/scripts/patch_async_buff.py", O_RDONLY) = 6</w/repo/scripts/patch_async_buff.py>',
        '103 openat(AT_FDCWD, "/w/repo/tools", O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_DIRECTORY) = 7</w/repo/tools>',
        '103 openat(AT_FDCWD, "/w/repo/docs/x.md", O_RDONLY) = -1 ENOENT (No such file or directory)',
        '103 openat(AT_FDCWD, "rel/missing.h", O_RDONLY) = -1 ENOENT (No such file or directory)',
        '104 execve("/w/repo/relay/run.sh", ["run.sh"], 0x7ffd /* 9 vars */) = 0',
        '105 openat(AT_FDCWD, "/w/repo/.pio/build/x.o", O_RDONLY) = 8</w/repo/.pio/build/x.o>',
        '106 openat(AT_FDCWD, "/usr/include/stdio.h", O_RDONLY) = 9</usr/include/stdio.h>',
    ]
    f = parse(trace, root)
    cdb = [{"directory": root, "file": "src/main.cpp"}]
    cdb_bad = cdb + [{"directory": root, "file": "src/never.cpp"}]
    d = per_dir(f)
    cases = [
        ("D1 opened set", sorted(f["opened"]), ["include/Layout.h", "platformio.ini", "scripts/patch_async_buff.py", "src/main.cpp"]),
        ("D2 a directory listing is counted", sorted(f["dirs"]), ["tools"]),
        ("D3 an absolute failed open is a probe", sorted(f["probed"]), ["docs/x.md"]),
        ("D4 a relative failed open is unresolved, not dropped", f["unresolved"], 1),
        ("D5 an executed repo file", sorted(f["executed"]), ["relay/run.sh"]),
        ("D6 .pio and system paths are not inputs", any(p.startswith(".pio") for p in f["opened"]), False),
        ("D7 per-directory counts", (d["tools"]["listed"], d["docs"]["probed"], d["relay"]["opened"], d["proxy"]["opened"]), (1, 1, 1, 0)),
        ("D8 controls hold", controls(f, cdb, root), []),
        ("D9 a TU missing from the trace is UNTRUSTWORTHY", len(controls(f, cdb_bad, root)), 1),
        ("D10 a control file missing is UNTRUSTWORTHY",
         len(controls(parse([t for t in trace if "Layout.h" not in t], root), cdb, root)), 1),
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
    return one(a, host="--host" in argv)


if __name__ == "__main__":
    sys.exit(main(sys.argv))

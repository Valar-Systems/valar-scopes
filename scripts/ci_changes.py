#!/usr/bin/env python3
"""Which build rows does this pull request have to build? (G2: the build-cost cut on pull requests.)

Called by the skus job, after "Emit the build matrix", with the FULL matrix. It writes two more outputs:
build_matrix (the rows to build) and build_rows (how many), plus class (docs / boards / shared / full).

THE RULES, in the order they are applied:
  0. Any event other than pull_request gets the FULL matrix, decided before a single file is read.
     Push to main and release always build every row; a misclassified PR is still built in full by the
     merge's push run.
  1. A path that changes every image is ALWAYS SHARED: the workflow, skus.yml, scripts/skus.py, this file,
     platformio.ini, any root partitions*.csv, and every extra_scripts entry platformio.ini names
     (read from `pio project config`, not typed).
  2. A path in BOARD_FILES builds the rows whose resolved build_flags carry that board's
     BLIPSCOPE_VARIANT_* macro, plus every row that carries no variant macro at all (a row this file
     cannot place is built, never skipped) -- UNLESS the pull request adds or removes an include line in
     that header (E14a). PlatformIO's LDF follows include lines without evaluating #if, so a new include
     can pull a library into EVERY row's build; such a header is built by every row. An include line is
     read from the header's own zero-context diff, the way the scanners read it: a hash as its first
     non-blank character, then include, include_next or import. A line commented out with // is not one.
  3. A path under a directory in NO_INPUT_DIRS builds nothing. The derivation (.github/workflows/ci-derive.yml)
     proved each listed directory is read by no build row, and that it would see one that was; that proof holds
     at one commit, so scripts/check_ci_classes.py rule (h) fails any pull request in which a build input
     references a path inside one of them.
  4. ANYTHING ELSE -- including any path nobody has registered -- builds every row.
The verdict is the UNION of the paths' rows. Changed paths come from the merge-base diff of the WHOLE pull
request with --no-renames, so a move lists both its old and its new path and the old one is classified too.

No env name is typed here: rows come from skus.py's matrix and their macros from `pio project config`
(the one ini parser), so check_photo_mode.mjs's rule 5 and the "one parser" rule both hold.

  python3 scripts/ci_changes.py --event E --base SHA --head SHA --matrix JSON [--config FILE] [--out FILE]
  python3 scripts/ci_changes.py --selftest     # the S-table on fixtures; needs no PlatformIO
  python3 scripts/ci_changes.py --sabotage     # each planted defect turns exactly its own S rows red
  python3 scripts/ci_changes.py --cases-real --matrix JSON [--config FILE]   # the S-table on the real tree
"""
import json
import os
import re
import subprocess
import sys

ALWAYS_SHARED = (
    ".github/workflows/firmware.yml",
    "skus.yml",
    "scripts/skus.py",
    "scripts/ci_changes.py",
    "platformio.ini",
)
PARTITIONS = re.compile(r"^partitions[^/]*\.csv$")

# FILES, each with the BLIPSCOPE_VARIANT_* macro that selects it. The derivation's COMPILER set decided this
# list (g2-derive-2, ci-derive run 50699790817): each header below is compiled by exactly the rows carrying its
# macro (p4_40.h 3 rows, s3_175_amoled.h 1, s3_21.h 1, s3_146.h none). Every row's build still OPENS all four
# (SCons scans them as text), which is why rule 2 refuses to narrow a header whose include lines change.
# The three src/board/*.cpp files are NOT here: each is a translation unit compiled by 13 rows, its board
# guard inside the file, so a change to one is a change to every row that compiles it (rule 4).
BOARD_FILES = {
    "include/variants/s3_21.h": "S3_21",
    "include/variants/s3_175_amoled.h": "S3_175_AMOLED",
    "include/variants/p4_40.h": "P4_40",
    "include/variants/s3_146.h": "S3_146",
}

# E14a: an include line as the scanners read it. Used on the + and - lines of a header's zero-context diff.
INCLUDE_LINE = re.compile(r"^[ \t]*#[ \t]*(?:include_next|include|import)\b")

# Directories proven to be read by no build row (G2 registration, D6). ci-derive run 50699790817 (g2-derive-2):
# each of these 0 opened, listed or probed in all 15 rows. ci-derive run 50714355827 (P-flip, one real input planted
# in each): each went to opened 1 and listed 1 in all 15 rows, so the derivation sees a directory that IS read.
# The proof is a snapshot; scripts/check_ci_classes.py rule (h) keeps it true by failing any pull request in which
# a build input references a path inside one of these. A typed entry here without that proof is a defect, and
# (h)'s selftest fails until a plant exercises every entry.
NO_INPUT_DIRS = ("proxy", "dashboard", "relay", "tools", "docs", "hardware", "bench-logs")

VARIANT = re.compile(r"-DBLIPSCOPE_VARIANT_([A-Z0-9_]+)\b")


class Refused(Exception):
    pass


def resolve(config, rows):
    """config: `pio project config --json-output`. Returns ({env: set(macros)}, set(extra script paths))."""
    sections = {name: dict(kv) for name, kv in config}
    macros, scripts = {}, set()
    for r in rows:
        sec = sections.get("env:" + r["env"])
        if sec is None:
            raise Refused("row %s has no [env:%s] in pio project config" % (r["env"], r["env"]))
        flags = sec.get("build_flags") or []
        if isinstance(flags, str):
            flags = [flags]
        found = set()
        for f in flags:
            found.update(VARIANT.findall(f))
        macros[r["env"]] = found
        es = sec.get("extra_scripts") or []
        if isinstance(es, str):
            es = [es]
        for s in es:
            s = s.strip()
            for pre in ("pre:", "post:"):
                if s.startswith(pre):
                    s = s[len(pre):]
            if s:
                scripts.add(s.replace("\\", "/"))
    return macros, scripts


def include_lines_changed(diff_text):
    """E14a: does this zero-context diff of ONE header add or remove an include line? Only lines inside a hunk
    (after an @@ line) are content; the ---/+++ file headers above the first hunk are never read as one."""
    hunk = False
    for ln in diff_text.splitlines():
        if ln.startswith("diff --git"):
            hunk = False
        elif ln.startswith("@@"):
            hunk = True
        elif hunk and ln[:1] in ("+", "-") and INCLUDE_LINE.match(ln[1:]):
            return True
    return False


def classify(event, paths, rows, macros, scripts, no_input_dirs=NO_INPUT_DIRS, include_changed=frozenset()):
    """Returns (class, rows to build, report lines). include_changed: the BOARD_FILES paths whose own diff adds or
    removes an include line (E14a); each of those is built by every row."""
    if event != "pull_request":
        return "full", list(rows), ["event %s: every row, no file read" % event]
    every = [r["env"] for r in rows]
    if not paths:
        raise Refused("a pull request with no changed path: the diff could not be read")
    want, lines = set(), []
    for p in paths:
        if p in ALWAYS_SHARED or PARTITIONS.match(p) or p in scripts:
            got, rule = set(every), "always shared"
        elif p in BOARD_FILES:
            m = BOARD_FILES[p]
            if p in include_changed:
                got, rule = set(every), "board %s, include changed" % m
            else:
                got = {e for e in every if m in macros[e] or not macros[e]}
                rule = "board %s" % m
        elif any(p.startswith(d.rstrip("/") + "/") for d in no_input_dirs):
            got, rule = set(), "proven no-input directory"
        else:
            got, rule = set(every), "unregistered: every row"
        want |= got
        lines.append("  %-50s %-26s %d row(s)" % (p, rule, len(got)))
    built = [r for r in rows if r["env"] in want]
    cls = "docs" if not built else ("shared" if len(built) == len(rows) else "boards")
    return cls, built, lines


def changed_paths(base, head):
    out = subprocess.run(["git", "diff", "--name-only", "--no-renames", "-z", "%s...%s" % (base, head)],
                         capture_output=True)
    if out.returncode != 0:
        raise Refused("git diff %s...%s failed: %s" % (base, head, out.stderr.decode(errors="replace").strip()))
    return [p for p in out.stdout.decode("utf-8").split("\0") if p]


def include_changed_paths(base, head, paths):
    """E14a on the real tree: each changed BOARD_FILES header's own merge-base diff, zero context, no renames."""
    found = set()
    for p in paths:
        if p not in BOARD_FILES:
            continue
        out = subprocess.run(["git", "diff", "--no-renames", "-U0", "%s...%s" % (base, head), "--", p],
                             capture_output=True)
        if out.returncode != 0:
            raise Refused("git diff of %s failed: %s" % (p, out.stderr.decode(errors="replace").strip()))
        if include_lines_changed(out.stdout.decode("utf-8", errors="replace")):
            found.add(p)
    return found


def pio_config(path=None):
    if path:
        with open(path, encoding="utf-8-sig") as fh:
            return json.load(fh)
    out = subprocess.run(["pio", "project", "config", "--json-output"], capture_output=True)
    if out.returncode != 0:
        raise Refused("pio project config failed: %s" % out.stderr.decode(errors="replace").strip())
    return json.loads(out.stdout.decode("utf-8"))


# ---- the S-table (G2 registration, section 3), on fixtures -----------------------------------------
FIX_ROWS = [
    {"env": "a-s3-128", "slug": "s3-128"},
    {"env": "b-s3-128"},
    {"env": "c-s3-21"},
    {"env": "d-s3-175"},
    {"env": "e-p4-40"},
]
FIX_CONFIG = [
    ["env:a-s3-128", [["build_flags", ["-std=gnu++17", "-DBLIPSCOPE_VARIANT_S3_128"]],
                      ["extra_scripts", ["pre:scripts/patch_async_buff.py", "post:scripts/fix_boot_app0_offset.py"]]]],
    ["env:b-s3-128", [["build_flags", ["-DBLIPSCOPE_VARIANT_S3_128"]], ["extra_scripts", ["pre:scripts/patch_async_buff.py"]]]],
    ["env:c-s3-21", [["build_flags", ["-DBLIPSCOPE_VARIANT_S3_21"]], ["extra_scripts", ["pre:scripts/patch_async_buff.py"]]]],
    ["env:d-s3-175", [["build_flags", ["-DBLIPSCOPE_VARIANT_S3_175_AMOLED"]], ["extra_scripts", ["pre:scripts/patch_async_buff.py"]]]],
    ["env:e-p4-40", [["build_flags", ["-DBLIPSCOPE_VARIANT_P4_40"]],
                     ["extra_scripts", ["pre:scripts/patch_async_buff.py", "pre:scripts/patch_lgfx_dsi_clk.py"]]]],
]
ALL5 = ["a-s3-128", "b-s3-128", "c-s3-21", "d-s3-175", "e-p4-40"]

# (id, event, paths, proven dirs, expected class, expected envs) -- each compared WHOLE.
CASES = [
    ("S1", "pull_request", ["docs/x.md"], (), "shared", ALL5),
    ("S2", "pull_request", ["include/Layout.h"], (), "shared", ALL5),
    ("S3", "pull_request", ["newdir/x.txt"], (), "shared", ALL5),
    ("S4", "pull_request", ["include/variants/s3_175_amoled.h"], (), "boards", ["d-s3-175"]),
    ("S5", "pull_request", ["include/variants/s3_146.h"], (), "docs", []),
    ("S6", "push", ["docs/x.md"], (), "full", ALL5),
    ("S7", "release", ["docs/x.md"], (), "full", ALL5),
    ("S8", "pull_request", ["include/Layout.h", "include/variants/s3_175_amoled.h"], (), "shared", ALL5),
    ("S9", "pull_request", ["RENAME", "src/x.cpp", "docs/x.md"], ("docs",), "shared", ALL5),
    ("S10", "pull_request", [".github/workflows/firmware.yml"], (".github",), "shared", ALL5),
    ("S11", "pull_request", ["docs/x.md"], ("docs",), "docs", []),
    # beyond the registered table: an extra_scripts entry read from the config, and a p4-only script
    ("S12", "pull_request", ["scripts/patch_lgfx_dsi_clk.py"], (), "shared", ALL5),
    # E14a (G1 registration E17): a board header narrows only if its own diff changes no include line.
    ("S13", "pull_request", ["include/variants/s3_175_amoled.h"], (), "shared", ALL5),
    ("S14", "pull_request", ["include/variants/s3_175_amoled.h"], (), "shared", ALL5),
    ("S15", "pull_request", ["include/variants/s3_175_amoled.h"], (), "shared", ALL5),
    ("S16", "pull_request", ["include/variants/s3_175_amoled.h"], (), "boards", ["d-s3-175"]),
    ("S17", "pull_request", ["include/variants/s3_175_amoled.h"], (), "boards", ["d-s3-175"]),
    # The real list (rule 3): one path in each of the seven builds nothing; a name that only STARTS with one is not inside it.
    ("S18", "pull_request", ["proxy/src/x.ts", "dashboard/x.js", "relay/x.sh", "tools/x.py", "docs/x.md", "hardware/x.3mf",
                             "bench-logs/x.log"], NO_INPUT_DIRS, "docs", []),
    ("S19", "pull_request", ["proxyx/a.ts"], NO_INPUT_DIRS, "shared", ALL5),
]


def _fix_diff(path, body):
    """A zero-context diff of one file, shaped as git prints it: file headers, then one hunk."""
    return ("diff --git a/%s b/%s\nindex 1111111..2222222 100644\n--- a/%s\n+++ b/%s\n@@ -2,0 +3 @@\n%s\n"
            % (path, path, path, path, body))


# The fixture diff of each E14a case. A case with no entry changed no include line (S4, S5: a comment).
_AM = "include/variants/s3_175_amoled.h"
FIX_DIFFS = {
    "S13": {_AM: _fix_diff(_AM, "+#include <string.h>")},
    "S14": {_AM: _fix_diff(_AM, '-#include "Layout.h"')},
    "S15": {_AM: _fix_diff(_AM, "+#  include <string.h>")},
    "S16": {_AM: _fix_diff(_AM, "+// a comment only")},
    "S17": {_AM: _fix_diff(_AM, "+// #include <string.h>")},
}


def fixture_includes(cid, paths):
    diffs = FIX_DIFFS.get(cid, {})
    return frozenset(p for p in paths if p in BOARD_FILES and include_lines_changed(diffs.get(p, "")))


def rename_view(paths):
    """A rename is listed as both paths (--no-renames). S9's fixture marks one with a leading "RENAME"."""
    if paths and paths[0] == "RENAME":
        return paths[1:]
    return paths


def run_cases(rows, config, cases, show=True):
    macros, scripts = resolve(config, rows)
    failed = []
    for cid, ev, paths, dirs, want_cls, want_envs in cases:
        pv = rename_view(paths)
        cls, built, _ = classify(ev, pv, rows, macros, scripts, dirs, fixture_includes(cid, pv))
        got = (cls, [r["env"] for r in built])
        ok = got == (want_cls, want_envs)
        if not ok:
            failed.append(cid)
        if show:
            print("  %s %-4s %-13s %-55s -> %s %s" % ("PASS" if ok else "FAIL", cid, ev, ",".join(paths)[:55], got[0], len(got[1])))
    return failed


def _selftest():
    failed = run_cases(FIX_ROWS, FIX_CONFIG, CASES)
    # The refusals: a row the config cannot place, and a PR whose diff is empty, must REFUSE, never guess.
    refusals = 0
    try:
        resolve(FIX_CONFIG, FIX_ROWS + [{"env": "z-unknown"}])
    except Refused:
        refusals += 1
    else:
        failed.append("R1")
    try:
        m, s = resolve(FIX_CONFIG, FIX_ROWS)
        classify("pull_request", [], FIX_ROWS, m, s)
    except Refused:
        refusals += 1
    else:
        failed.append("R2")
    total = len(CASES) + 2
    print("ci_changes selftest: %d of %d as predicted%s" % (total - len(failed), total,
          "" if not failed else "; FAILED: " + " ".join(failed)))
    return 1 if failed else 0


# ---- sabotage: each plant must turn EXACTLY its own rows red ----------------------------------------
PLANTS = [
    ("X1", 'if event != "pull_request":\n        return "full"', 'if False:\n        return "full"', ["S6", "S7"]),
    ("X2", 'got, rule = set(every), "unregistered: every row"', 'got, rule = set(), "unregistered: every row"', ["S1", "S2", "S3", "S8", "S9", "S19"]),
    ("X3", "        want |= got\n", "        want = got\n", ["S8", "S9"]),
    ("X4", '    if paths and paths[0] == "RENAME":\n        return paths[1:]',
           '    if paths and paths[0] == "RENAME":\n        return paths[2:]', ["S9"]),
    ("X5", "if p in ALWAYS_SHARED or PARTITIONS.match(p) or p in scripts:",
           "if PARTITIONS.match(p) or p in scripts:", ["S10"]),
    # E14a (G1 registration E17): the parser, its blanks, the wiring, and over-matching.
    ("X6", "and INCLUDE_LINE.match(ln[1:]):", "and False:", ["S13", "S14", "S15"]),
    ("X7", r"#[ \t]*(?:include", r"#(?:include", ["S15"]),
    ("X8", "            if p in include_changed:\n", "            if False:\n", ["S13", "S14", "S15"]),
    ("X9", r'r"^[ \t]*#', r'r".*#', ["S17"]),
    # Rule 3 (G2 registration, G2-h-pred): its "/" boundary, and the rule itself.
    ("X10", 'p.startswith(d.rstrip("/") + "/")', 'p.startswith(d.rstrip("/"))', ["S19"]),
    ("X11", 'got, rule = set(), "proven no-input directory"', 'got, rule = set(every), "proven no-input directory"', ["S11", "S18"]),
]


def _sabotage():
    here = os.path.abspath(__file__)
    with open(here, encoding="utf-8") as fh:
        src = fh.read()
    # Plants go into the CODE above this section only: the PLANTS table below repeats each anchor as text,
    # and a plant that landed there would change nothing and read as a pass.
    cut = src.index("# ---- sabotage: each plant")
    code, rest = src[:cut], src[cut:]
    bad = 0
    for pid, needle, repl, want in PLANTS:
        n = code.count(needle)
        if n != 1:
            print("  %s PLANT DID NOT APPLY (anchor found %d times)" % (pid, n))
            bad += 1
            continue
        planted = code.replace(needle, repl) + rest
        assert planted != src
        ns = {"__name__": "ci_changes_planted", "__file__": here}
        exec(compile(planted, here + ":" + pid, "exec"), ns)
        got = ns["run_cases"](ns["FIX_ROWS"], ns["FIX_CONFIG"], ns["CASES"], show=False)
        ok = sorted(got) == sorted(want)
        print("  %s %s: red %s, predicted %s" % ("AS PREDICTED" if ok else "NOT AS PREDICTED", pid,
                                                ",".join(got) or "none", ",".join(want)))
        if not ok:
            bad += 1
    control = run_cases(FIX_ROWS, FIX_CONFIG, CASES, show=False)
    print("  CONTROL unplanted: red %s" % (",".join(control) or "none"))
    if control:
        bad += 1
    print("ci_changes sabotage: %d of %d plants as predicted, control %s"
          % (len(PLANTS) - (bad - (1 if control else 0)), len(PLANTS), "clean" if not control else "RED"))
    return 1 if bad else 0


def main(argv):
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("--selftest", action="store_true")
    ap.add_argument("--sabotage", action="store_true")
    ap.add_argument("--cases-real", action="store_true")
    ap.add_argument("--macro-of", help="print the variant macro(s) of one env: the PlatformIO cache's key part")
    ap.add_argument("--event")
    ap.add_argument("--base")
    ap.add_argument("--head")
    ap.add_argument("--matrix")
    ap.add_argument("--config")
    ap.add_argument("--out")
    a = ap.parse_args(argv[1:])
    if a.selftest:
        return _selftest()
    if a.sabotage:
        return _sabotage()
    if a.macro_of:
        # The cache key's family: rows of one board share one toolchain set. NONE is printed, not invented, for a row
        # with no variant macro; a key is a name, so an honest NONE costs a cache miss and nothing else.
        try:
            m, _ = resolve(pio_config(a.config), [{"env": a.macro_of}])
        except Refused as e:
            print("ci_changes REFUSED: %s" % e, file=sys.stderr)
            return 1
        print("+".join(sorted(m[a.macro_of])) or "NONE")
        return 0
    try:
        matrix = json.loads(a.matrix)
        rows = matrix["include"]
        if not rows:
            raise Refused("the full matrix is empty")
        if a.cases_real:
            config = pio_config(a.config)
            macros, _ = resolve(config, rows)
            for r in rows:
                print("  row %-32s macros %s" % (r["env"], ",".join(sorted(macros[r["env"]])) or "NONE"))
            for cid, ev, paths, dirs, _, _ in CASES:
                macros, scripts = resolve(config, rows)
                pv = rename_view(paths)
                cls, built, _l = classify(ev, pv, rows, macros, scripts, dirs, fixture_includes(cid, pv))
                print("  %-4s %-13s %-55s -> %s %d of %d" % (cid, ev, ",".join(paths)[:55], cls, len(built), len(rows)))
            return 0
        if a.event != "pull_request":
            cls, built, lines = classify(a.event, [], rows, {}, set())
        else:
            config = pio_config(a.config)
            macros, scripts = resolve(config, rows)
            paths = changed_paths(a.base, a.head)
            cls, built, lines = classify(a.event, paths, rows, macros, scripts,
                                         include_changed=include_changed_paths(a.base, a.head, paths))
    except (Refused, ValueError, KeyError) as e:
        print("ci_changes REFUSED: %s" % e, file=sys.stderr)
        return 1
    for ln in lines:
        print(ln)
    print("class %s: %d of %d row(s): %s" % (cls, len(built), len(rows), " ".join(r["env"] for r in built) or "none"))
    if a.out:
        with open(a.out, "a", encoding="utf-8") as fh:
            fh.write("build_matrix=%s\n" % json.dumps({"include": built}, separators=(",", ":")))
            fh.write("build_rows=%d\n" % len(built))
            fh.write("class=%s\n" % cls)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

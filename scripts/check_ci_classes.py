#!/usr/bin/env python3
"""G2's wiring, and the factory image's keylessness, as checks that run (G2 registration D7).

    python3 scripts/check_ci_classes.py              exit 0 pass, 1 a rule is broken, 2 rig
    python3 scripts/check_ci_classes.py --selftest   each planted copy must fail with exactly its own rule; the real tree passes

Reads every .github/workflows/*.yml as TEXT, like check_runners.py and check_workflow_concurrency.py. It reads the
build job's wiring, never the matrix (skus.py is the only parser of that). The rules:

  (a) build takes its matrix from needs.skus.outputs.build_matrix, and its job-level `if:` is the build_rows test;
  (b) the classifier (scripts/ci_changes.py) is called with --event "${{ github.event_name }}";
  (c) in firmware.yml (the workflow a release runs), every actions/cache step is the split restore/save form and
      carries `github.event_name != 'release'` in its `if:` (a save step may carry `github.event_name == 'push'`
      instead) -- a release neither reads nor writes the cache; the plain actions/cache form is refused outright,
      because its post-step saves with no `if:` of its own;
  (d) strace and compiledb appear in the CODE of no workflow but ci-derive.yml;
  (e) ci-derive.yml triggers on pull_request only, and its first job is gated on a g2-derive branch;
  (f) THE FACTORY IMAGE'S KEYLESSNESS (firmware.yml's "no workflow here names CLOUD_FEED_KEY or
      PLATFORMIO_BUILD_FLAGS"): no workflow names either on any line that is not a whole-line comment. A trailing
      comment after YAML on the same line is refused too; that errs safe.
  (g) E15: in firmware.yml every actions/cache/save step requires `github.event_name == 'push'` AND
      `github.ref == 'refs/heads/main'` in its `if:` (a pull request's cache serves only re-runs of that PR, so a
      PR restores main's keys and never saves), and every actions/cache step in host-tests-leg carries
      `matrix.os == 'ubuntu-24.04'` (the ubuntu-26.04 leg neither restores nor saves: main stays under the cap).
"""
import glob
import os
import re
import shutil
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEY_WORDS = ("CLOUD_FEED_KEY", "PLATFORMIO_BUILD_FLAGS")
COMMENT = re.compile(r"(^|\s)#.*$")


def code(line):
    return COMMENT.sub("", line)


def job(text, name):
    m = re.search(r"^  %s:\n(.*?)(?=^  [A-Za-z][A-Za-z0-9_-]*:\s*\n|\Z)" % re.escape(name), text, re.M | re.S)
    return m.group(1) if m else None


def steps_of(block):
    return re.split(r"^      - ", block, flags=re.M)[1:]


def check(wf_dir):
    """[(rule, message)]; [] = pass. Raises OSError for a rig fault."""
    files = sorted(glob.glob(os.path.join(wf_dir, "*.yml")) + glob.glob(os.path.join(wf_dir, "*.yaml")))
    if not files:
        raise OSError("no workflow file under %s" % wf_dir)
    texts = {os.path.basename(f): open(f, encoding="utf-8").read() for f in files}
    bad = []
    fw = texts.get("firmware.yml")
    if fw is None:
        raise OSError("no firmware.yml under %s" % wf_dir)

    # (a)
    b = job(fw, "build")
    if b is None:
        bad.append(("a", "no build job"))
    else:
        if not re.search(r"^      matrix: \$\{\{ fromJSON\(needs\.skus\.outputs\.build_matrix\) \}\}\s*$", b, re.M):
            bad.append(("a", "build's matrix is not fromJSON(needs.skus.outputs.build_matrix)"))
        ifs = re.findall(r"^    if:\s*(.*)$", b, re.M)
        if ifs != ["needs.skus.outputs.build_rows != '0'"]:
            bad.append(("a", "build's job-level if: is %r, not exactly the build_rows test" % (ifs,)))
    # (b)
    s = job(fw, "skus")
    calls = [ln for ln in (s or "").splitlines() if "scripts/ci_changes.py --event" in code(ln)]
    if len(calls) != 1 or '--event "${{ github.event_name }}"' not in calls[0]:
        bad.append(("b", "the skus job does not call scripts/ci_changes.py exactly once with --event \"${{ github.event_name }}\""))
    # (c) firmware.yml only: it is the workflow a release runs. web-renderer.yml's plain actions/cache (push to main
    # and pull requests only, its own key) is outside this rule, as the registration scoped it.
    for name, t in (("firmware.yml", fw),):
        for blk in re.split(r"^\s*- ", t, flags=re.M)[1:]:
            m = re.search(r"uses:\s*actions/cache(/restore|/save)?@", blk)
            if not m:
                continue
            if m.group(1) is None:
                bad.append(("c", "%s: the plain actions/cache form (its post-step saves on every event)" % name))
                continue
            cond = re.search(r"^\s*if:\s*(.*)$", blk, re.M)
            c = cond.group(1) if cond else ""
            if "github.event_name != 'release'" not in c and not (m.group(1) == "/save" and "github.event_name == 'push'" in c):
                bad.append(("c", "%s: an actions/cache%s step without `github.event_name != 'release'` in its if:" % (name, m.group(1))))
    # (d)
    for name, t in texts.items():
        if name == "ci-derive.yml":
            continue
        for i, ln in enumerate(t.splitlines(), 1):
            c = code(ln)
            for w in ("strace", "compiledb"):
                if re.search(r"\b%s\b" % w, c):
                    bad.append(("d", "%s:%d names %s" % (name, i, w)))
    # (e)
    d = texts.get("ci-derive.yml")
    if d is None:
        bad.append(("e", "no ci-derive.yml"))
    else:
        m = re.search(r"^on:\s*\n((?:[ \t]+.*\n|[ \t]*\n)+)", d, re.M)
        trig = re.findall(r"^  ([A-Za-z_]+):", m.group(1), re.M) if m else None
        if trig != ["pull_request"]:
            bad.append(("e", "ci-derive.yml triggers on %r, not pull_request only" % (trig,)))
        first = re.search(r"^jobs:\s*\n  [A-Za-z0-9_-]+:\s*\n((?:    .*\n|\s*\n)+?)(?=^  \S|\Z)", d, re.M)
        if not first or "if: startsWith(github.head_ref, 'g2-derive')" not in first.group(1):
            bad.append(("e", "ci-derive.yml's first job is not gated on a g2-derive branch"))
    # (f)
    for name, t in texts.items():
        for i, ln in enumerate(t.splitlines(), 1):
            if ln.lstrip().startswith("#"):
                continue
            for w in KEY_WORDS:
                if w in ln:
                    bad.append(("f", "%s:%d names %s outside a whole-line comment" % (name, i, w)))
    # (g)
    for blk in re.split(r"^\s*- ", fw, flags=re.M)[1:]:
        if not re.search(r"uses:\s*actions/cache/save@", blk):
            continue
        cond = re.search(r"^\s*if:\s*(.*)$", blk, re.M)
        c = cond.group(1) if cond else ""
        if "github.event_name == 'push'" not in c or "github.ref == 'refs/heads/main'" not in c:
            bad.append(("g", "firmware.yml: an actions/cache/save step whose if: does not require a push to refs/heads/main"))
    h = job(fw, "host-tests-leg")
    if h is None:
        bad.append(("g", "no host-tests-leg job"))
    else:
        for st in steps_of(h):
            m = re.search(r"uses:\s*actions/cache(/restore|/save)?@", st)
            if not m:
                continue
            cond = re.search(r"^\s*if:\s*(.*)$", st, re.M)
            if not cond or "matrix.os == 'ubuntu-24.04'" not in cond.group(1):
                bad.append(("g", "host-tests-leg: an actions/cache%s step without matrix.os == 'ubuntu-24.04' in its if:" % (m.group(1) or "")))
    return bad


def run(wf_dir, quiet=False):
    try:
        bad = check(wf_dir)
    except OSError as e:
        print("CI-CLASSES: RIG: %s" % e)
        return 2, []
    if not quiet:
        for r, msg in bad:
            print("  FAIL (%s) %s" % (r, msg))
        print("CI-CLASSES: %d problem(s)" % len(bad))
    return (1 if bad else 0), bad


# Each plant: (id, file, anchor, replacement, the one rule it must break). Applied to a copy of the real workflows.
PLANTS = [
    ("P-a1", "firmware.yml", "      matrix: ${{ fromJSON(needs.skus.outputs.build_matrix) }}",
     "      matrix: ${{ fromJSON(needs.skus.outputs.matrix) }}", "a"),
    ("P-b1", "firmware.yml", '--event "${{ github.event_name }}" --base', '--event "pull_request" --base', "b"),
    ("P-static-1 cache if: removed", "firmware.yml",
     "        name: Restore the PlatformIO packages (never on a release)\n        if: github.event_name != 'release'\n        uses: actions/cache/restore@v4\n        with:\n          path: ~/.platformio\n          key: pio-ubuntu-24.04",
     "        name: Restore the PlatformIO packages (never on a release)\n        uses: actions/cache/restore@v4\n        with:\n          path: ~/.platformio\n          key: pio-ubuntu-24.04", "c"),
    ("P-static-2 ci-derive on push", "ci-derive.yml", "on:\n  pull_request:\n", "on:\n  pull_request:\n  push:\n", "e"),
    ("P-static-3 strace in firmware.yml", "firmware.yml", "        run: pio run -e ${{ matrix.env }}\n",
     "        run: strace -f pio run -e ${{ matrix.env }}\n", "d"),
    ("P-key-1 env: PLATFORMIO_BUILD_FLAGS", "firmware.yml", "      - name: Build ${{ matrix.env }}\n",
     "      - name: Build ${{ matrix.env }}\n        env:\n          PLATFORMIO_BUILD_FLAGS: -DX=1\n", "f"),
    ("P-key-2 run: PLATFORMIO_BUILD_FLAGS=", "firmware.yml", "        run: pio run -e ${{ matrix.env }}\n",
     "        run: PLATFORMIO_BUILD_FLAGS=-DX=1 pio run -e ${{ matrix.env }}\n", "f"),
    ("P-key-3 -DCLOUD_FEED_KEY in a run line", "firmware.yml", "        run: pio run -e ${{ matrix.env }}\n",
     "        run: pio run -e ${{ matrix.env }} --project-option=\"build_flags=-DCLOUD_FEED_KEY=x\"\n", "f"),
    ("P-key-4 the name in a trailing comment", "firmware.yml", "        run: pio run -e ${{ matrix.env }}\n",
     "        run: pio run -e ${{ matrix.env }}   # PLATFORMIO_BUILD_FLAGS unset here\n", "f"),
    ("P15-1 a save without the ref", "firmware.yml",
     "        if: github.event_name == 'push' && github.ref == 'refs/heads/main' && steps.piocache.outputs.cache-hit != 'true'\n"
     "        uses: actions/cache/save@v4\n        with:\n          path: ~/.platformio\n          key: pio-ubuntu-24.04",
     "        if: github.event_name == 'push' && steps.piocache.outputs.cache-hit != 'true'\n"
     "        uses: actions/cache/save@v4\n        with:\n          path: ~/.platformio\n          key: pio-ubuntu-24.04", "g"),
    ("P15-2 the 26.04 leg restores", "firmware.yml",
     "        if: github.event_name != 'release' && matrix.os == 'ubuntu-24.04'\n        uses: actions/cache/restore@v4",
     "        if: github.event_name != 'release'\n        uses: actions/cache/restore@v4", "g"),
    ("P15-3 a save back to D5 as built (pull requests save)", "firmware.yml",
     "        if: github.event_name == 'push' && github.ref == 'refs/heads/main' && steps.piocache.outputs.cache-hit != 'true'\n"
     "        uses: actions/cache/save@v4\n        with:\n          path: ~/.platformio\n          key: pio-ubuntu-24.04",
     "        if: github.event_name != 'release' && steps.piocache.outputs.cache-hit != 'true'\n"
     "        uses: actions/cache/save@v4\n        with:\n          path: ~/.platformio\n          key: pio-ubuntu-24.04", "g"),
]


def selftest():
    wf = os.path.join(ROOT, ".github", "workflows")
    real, bad = run(wf, quiet=True)
    print("  %s CONTROL the real tree: exit %d (want 0)%s" % ("ok  " if real == 0 else "FAIL", real,
          "" if not bad else " " + "; ".join("(%s) %s" % x for x in bad)))
    off = int(real != 0)
    for pid, fname, anchor, repl, rule in PLANTS:
        with tempfile.TemporaryDirectory() as td:
            copy = os.path.join(td, "workflows")
            shutil.copytree(wf, copy)
            p = os.path.join(copy, fname)
            t = open(p, encoding="utf-8").read()
            n = t.count(anchor)
            if n != 1:
                print("  FAIL %s PLANT DID NOT APPLY (anchor found %d times)" % (pid, n))
                off += 1
                continue
            open(p, "w", encoding="utf-8").write(t.replace(anchor, repl))
            code_, got = run(copy, quiet=True)
            rules = sorted({r for r, _ in got})
            ok = code_ == 1 and rules == [rule]
            off += not ok
            print("  %s %s: exit %d, rules broken %s (want exactly [%s])" % ("ok  " if ok else "FAIL", pid, code_, rules, rule))
    print("CI-CLASSES SELFTEST: %d of %d as predicted" % (len(PLANTS) + 1 - off, len(PLANTS) + 1))
    return 1 if off else 0


def main(argv):
    if "--selftest" in argv:
        return selftest()
    return run(os.path.join(ROOT, ".github", "workflows"))[0]


if __name__ == "__main__":
    sys.exit(main(sys.argv))

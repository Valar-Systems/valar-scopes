#!/usr/bin/env python3
"""G2's wiring, the factory image's keylessness, and the no-input directories, as checks that run (G2 registration D7).

    python3 scripts/check_ci_classes.py              exit 0 pass, 1 a rule is broken, 2 rig
    python3 scripts/check_ci_classes.py --selftest   each planted copy must fail with exactly its own rule; the real tree passes

Reads every .github/workflows/*.yml as TEXT, like check_runners.py and check_workflow_concurrency.py. It reads the
build job's wiring, never the matrix (skus.py is the only parser of that). Rule (h) also reads the build's inputs as
text. The rules:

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
  (h) NO BUILD INPUT REFERENCES A PATH INSIDE NO_INPUT_DIRS (scripts/ci_changes.py's list, imported, never retyped).
      A pull request touching only those directories builds no row; the derivation proved them unread at ONE commit,
      and this keeps that true at every later one. Read: the C-family files under src/, include/ and lib/ (include,
      include_next, import and embed lines, __has_include, .incbin); platformio.ini with its comment lines and
      inline " ;" comments dropped, every path-shaped token of every value (-I/-L/-T/-include flags, extra_scripts,
      lib_extra_dirs, lib_deps file:// and symlink://, build_src_filter, board_build.*); and the extra scripts it
      names with their local closure (a scripts/X.py imported, or named by a literal), each string literal that IS
      a path, i.e. has no whitespace. A token fails if it resolves into one of the directories from its file's own
      directory or from the root, with ${VAR}, $VAR and {expr} prefixes and leading ../ dropped (errs safe). It also
      fails if platformio.ini sets src_dir, include_dir, lib_dir, boards_dir or extra_configs, or if boards/ or a
      lib/**/library.json, library.properties or module.json exists: the scan reads none of those, so the change
      that adds one extends it. NOT READ: a path inside a Python string that has whitespace; the includes of a C
      file compiled from outside src/, include/ and lib/ through build_src_filter (the filter's own token is read).
"""
import glob
import importlib.util
import io
import os
import posixpath
import re
import shutil
import sys
import tempfile
import tokenize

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


# ---- (h): the build's inputs, read as text ------------------------------------------------------------
C_EXT = (".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx", ".inc", ".ino", ".ipp", ".tpp", ".S", ".s")
C_INCLUDE = re.compile(r'^[ \t]*#[ \t]*(?:include_next|include|import|embed)[ \t]*[<"]([^>"]+)[>"]')
C_HAS_INCLUDE = re.compile(r'__has_include(?:_next)?\s*\(\s*[<"]([^>"]+)[>"]')
C_INCBIN = re.compile(r'\.incbin\s+\\?"([^"\\]+)')
PATH_TOKEN = re.compile(r"[A-Za-z0-9_.\-/${}~@]+")
VAR_PREFIX = re.compile(r"^(?:\$\{[^}]*\}|\$[A-Za-z_][A-Za-z0-9_]*|\{[^}]*\})")
FLAG_PREFIX = re.compile(r"^(?:-I|-L|-T|-B|-iquote|-isystem|-idirafter|-include|-imacros)")
DIR_OPTION = re.compile(r"^[ \t]*(src_dir|include_dir|lib_dir|boards_dir|extra_configs)[ \t]*=", re.M)
UNREAD_FILES = ("library.json", "library.properties", "module.json")


def no_input_dirs(root):
    """NO_INPUT_DIRS from <root>/scripts/ci_changes.py, the one list. Any failure to read it is a rig fault."""
    path = os.path.join(root, "scripts", "ci_changes.py")
    try:
        spec = importlib.util.spec_from_file_location("ci_changes_for_h", path)
        mod = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(mod)
        dirs = tuple(mod.NO_INPUT_DIRS)
    except Exception as e:  # noqa: BLE001 -- a list that cannot be read is a rig fault, whatever the cause
        raise OSError("cannot read NO_INPUT_DIRS from %s: %s" % (path, e))
    return tuple(d.strip("/") for d in dirs)


def lands(token, here, dirs):
    """The path inside one of dirs that this token resolves to, or None. Tried from the file's own directory
    (here, root-relative) and from the root; ${VAR}/$VAR/{expr} prefixes and leading ../ are dropped."""
    t = FLAG_PREFIX.sub("", token.strip().strip("'\""))
    t = VAR_PREFIX.sub("", t)
    if not t:
        return None
    cands = [posixpath.normpath(t)]
    if here and not t.startswith("/"):
        cands.append(posixpath.normpath(posixpath.join(here, t)))
    for c in cands:
        c = c.lstrip("/")
        while c.startswith("../"):
            c = c[3:]
        if c.split("/", 1)[0] in dirs:
            return c
    return None


def _text(root, rel, overrides):
    if overrides and rel in overrides:
        return overrides[rel]
    with open(os.path.join(root, rel), encoding="utf-8", errors="replace") as fh:
        return fh.read()


def _files_under(root, top):
    base = os.path.join(root, top)
    for dp, dn, fn in os.walk(base):
        dn.sort()
        for f in sorted(fn):
            yield os.path.relpath(os.path.join(dp, f), root).replace("\\", "/")


def _py_literals(text):
    """(line, literal) for each string literal, and each f-string's literal part, with no whitespace in it."""
    out = []
    fmid = getattr(tokenize, "FSTRING_MIDDLE", None)
    for tk in tokenize.generate_tokens(io.StringIO(text).readline):
        if tk.type == tokenize.STRING:
            m = re.match(r'^[A-Za-z]*("""|\'\'\'|"|\')(.*)\1$', tk.string, re.S)
            lit = m.group(2) if m else tk.string
        elif fmid is not None and tk.type == fmid:
            lit = tk.string
        else:
            continue
        if lit and not re.search(r"\s", lit):
            out.append((tk.start[0], lit))
    return out


def check_inputs(root, overrides=None):
    """Rule (h). [(rule, message)]; [] = pass. overrides: {root-relative path: text} read instead of the file."""
    dirs = no_input_dirs(root)
    bad = []
    if not dirs:
        return bad

    def hit(where, token, got):
        bad.append(("h", "%s %r reaches %s, inside NO_INPUT_DIRS" % (where, token, got)))

    # The scan's premise: the default directories, and nothing it does not read.
    ini = _text(root, "platformio.ini", overrides)
    for m in DIR_OPTION.finditer(ini):
        bad.append(("h", "platformio.ini sets %s: the input scan assumes PlatformIO's default directories" % m.group(1)))
    if os.path.isdir(os.path.join(root, "boards")):
        bad.append(("h", "boards/ exists: the input scan does not read it"))
    for rel in _files_under(root, "lib"):
        if posixpath.basename(rel) in UNREAD_FILES:
            bad.append(("h", "%s exists: the input scan does not read it" % rel))
    # C family: src/, include/, lib/.
    for top in ("src", "include", "lib"):
        for rel in _files_under(root, top):
            if not rel.endswith(C_EXT):
                continue
            here = posixpath.dirname(rel)
            for i, ln in enumerate(_text(root, rel, overrides).splitlines(), 1):
                found = []
                m = C_INCLUDE.match(ln)
                if m:
                    found.append(m.group(1))
                found += C_HAS_INCLUDE.findall(ln) + C_INCBIN.findall(ln)
                for p in found:
                    got = lands(p, here, dirs)
                    if got:
                        hit("%s:%d" % (rel, i), p, got)
    # platformio.ini: every path-shaped token of every value; the extra_scripts entries are kept for the closure.
    scripts, in_es = [], False
    for i, ln in enumerate(ini.splitlines(), 1):
        s = ln.strip()
        if not s or s[0] in ";#[":
            if s[:1] == "[":
                in_es = False
            continue
        body = re.sub(r"\s;.*$", "", ln)
        m = re.match(r"^([A-Za-z0-9_.]+)[ \t]*=(.*)$", body)
        if m:
            in_es, vals = m.group(1) == "extra_scripts", m.group(2)
        elif body[:1] in (" ", "\t"):
            vals = body
        else:
            in_es, vals = False, body
        if in_es:
            for t in vals.split():
                t = re.sub(r"^(?:pre|post):", "", t)
                if t.endswith(".py"):
                    scripts.append(posixpath.normpath(t))
        for t in PATH_TOKEN.findall(vals):
            got = lands(t, "", dirs)
            if got:
                hit("platformio.ini:%d" % i, t, got)
    # The extra scripts and their local closure.
    local = {f for f in os.listdir(os.path.join(root, "scripts")) if f.endswith(".py")}
    todo, seen = sorted(set(scripts)), set()
    while todo:
        rel = todo.pop()
        if rel in seen or not os.path.isfile(os.path.join(root, rel)):
            continue
        seen.add(rel)
        text = _text(root, rel, overrides)
        try:
            lits = _py_literals(text)
        except (tokenize.TokenError, SyntaxError) as e:
            bad.append(("h", "%s cannot be tokenized (%s): its paths cannot be read" % (rel, e)))
            continue
        for ln_no, lit in lits:
            for t in PATH_TOKEN.findall(lit):
                got = lands(t, posixpath.dirname(rel), dirs)
                if got:
                    hit("%s:%d" % (rel, ln_no), t, got)
                if posixpath.basename(t) in local:
                    todo.append("scripts/" + posixpath.basename(t))
        for m in re.finditer(r"^[ \t]*(?:import|from)[ \t]+([A-Za-z0-9_]+)", text, re.M):
            if m.group(1) + ".py" in local:
                todo.append("scripts/" + m.group(1) + ".py")
    return bad


def check(wf_dir, root=ROOT, overrides=None):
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
    # (h)
    bad += check_inputs(root, overrides)
    return bad


def run(wf_dir, quiet=False, root=ROOT, overrides=None):
    try:
        bad = check(wf_dir, root, overrides)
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

# (h)'s plants: (id, the NO_INPUT_DIRS entry it exercises or None, file, anchor, replacement, the rules it must break).
# Applied IN MEMORY to the real file (the workflows are the real ones). [] = a negative: it must leave every rule
# passing. Every entry of NO_INPUT_DIRS must be exercised by a plant, or the selftest fails.
H_PLANTS = [
    ("H1 #include \"tools/x.h\" in src/main.cpp", "tools", "src/main.cpp",
     "#include <Arduino.h>\n", "#include <Arduino.h>\n#include \"tools/x.h\"\n", ["h"]),
    ("H2 #include \"../../proxy/x.h\" in Variant.h (P-flip's shape)", "proxy", "include/variants/Variant.h",
     "#pragma once\n", "#pragma once\n#include \"../../proxy/x.h\"\n", ["h"]),
    ("H3 -Idocs/x in build_flags", "docs", "platformio.ini",
     "build_unflags = -std=gnu++11\nbuild_flags =\n    -std=gnu++17\n",
     "build_unflags = -std=gnu++11\nbuild_flags =\n    -std=gnu++17\n    -Idocs/x\n", ["h"]),
    ("H4 pre:hardware/x.py in extra_scripts", "hardware", "platformio.ini",
     "    pre:scripts/patch_lgfx_dsi_clk.py\n", "    pre:scripts/patch_lgfx_dsi_clk.py\n    pre:hardware/x.py\n", ["h"]),
    ("H5 lib_extra_dirs = relay/libs", "relay", "platformio.ini",
     "build_unflags = -std=gnu++11\n", "build_unflags = -std=gnu++11\nlib_extra_dirs = relay/libs\n", ["h"]),
    ("H6 -include ${PROJECT_SRC_DIR}/../dashboard/x.h (a variable, then ../)", "dashboard", "platformio.ini",
     "build_unflags = -std=gnu++11\nbuild_flags =\n    -std=gnu++17\n",
     "build_unflags = -std=gnu++11\nbuild_flags =\n    -std=gnu++17\n    -include ${PROJECT_SRC_DIR}/../dashboard/x.h\n", ["h"]),
    ("H7 a \"bench-logs\" literal in prebuild_patch.py (the closure: no ini names it)", "bench-logs", "scripts/prebuild_patch.py",
     'os.path.join(env.subst("$PROJECT_LIBDEPS_DIR"), pioenv,', 'os.path.join(env.subst("$PROJECT_DIR"), "bench-logs",', ["h"]),
    ("H8 src_dir = source (the scan's premise)", None, "platformio.ini",
     "[platformio]\n", "[platformio]\nsrc_dir = source\n", ["h"]),
    ("N1 // #include \"tools/x.h\" (commented out)", None, "src/main.cpp",
     "#include <Arduino.h>\n", "#include <Arduino.h>\n// #include \"tools/x.h\"\n", []),
    ("N2 #include \"web/tools/x.h\" (a component inside another directory)", None, "src/main.cpp",
     "#include <Arduino.h>\n", "#include <Arduino.h>\n#include \"web/tools/x.h\"\n", []),
    ("N3 #include \"proxyx/x.h\" (a name that only starts with one)", None, "src/main.cpp",
     "#include <Arduino.h>\n", "#include <Arduino.h>\n#include \"proxyx/x.h\"\n", []),
    ("N4 a platformio.ini comment line naming docs/x.md", None, "platformio.ini",
     "[platformio]\n", "[platformio]\n; see docs/x.md\n", []),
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
    for pid, _d, rel, anchor, repl, want in H_PLANTS:
        t = _text(ROOT, rel, None)
        n = t.count(anchor)
        if n != 1:
            print("  FAIL %s PLANT DID NOT APPLY (anchor found %d times)" % (pid, n))
            off += 1
            continue
        planted = t.replace(anchor, repl)
        assert planted != t
        code_, got = run(wf, quiet=True, overrides={rel: planted})
        rules = sorted({r for r, _ in got})
        ok = rules == want and code_ == (1 if want else 0)
        off += not ok
        print("  %s %s: exit %d, rules broken %s (want exactly %s)" % ("ok  " if ok else "FAIL", pid, code_, rules, want))
    dirs = set(no_input_dirs(ROOT))
    planted_dirs = {d for _p, d, _r, _a, _x, _w in H_PLANTS if d}
    ok = planted_dirs == dirs
    off += not ok
    print("  %s COVERAGE every NO_INPUT_DIRS entry has a plant: %s%s" % ("ok  " if ok else "FAIL", ", ".join(sorted(dirs)),
          "" if ok else " (no plant: %s; a plant for no entry: %s)" % (sorted(dirs - planted_dirs), sorted(planted_dirs - dirs))))
    total = 1 + len(PLANTS) + len(H_PLANTS) + 1
    print("CI-CLASSES SELFTEST: %d of %d as predicted" % (total - off, total))
    return 1 if off else 0


def main(argv):
    if "--selftest" in argv:
        return selftest()
    return run(os.path.join(ROOT, ".github", "workflows"))[0]


if __name__ == "__main__":
    sys.exit(main(sys.argv))

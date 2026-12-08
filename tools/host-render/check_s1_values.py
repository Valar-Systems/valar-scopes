"""B1 of the sharp layer's 1.28 proof: at S == 1 every converted call site is TODAY's call, value for value.

The layer writes each scaled number as ui::Px(n) / ui::Pxf(n), and each converted draw as a BandCanvas helper whose
S == 1 branch is exactly the call it replaced (include/BandCanvas.h). So the head's source, rewritten to its S == 1
meaning, must equal the base's source line for line:

    ui::Px(n) / ui::Pxf(n) -> n      (an expression that is not one token keeps its parentheses: (a + b))
    ui::S                  -> 1
    .setTextRole( -> .setTextSize(   .strokeLine( -> .drawLine(   .strokeCircle( -> .drawCircle(
    .strokeRect(  -> .drawRect(      .dot(        -> .fillCircle(

Comments are dropped and whitespace is collapsed on both sides, so a reworded comment or a re-aligned argument list is
not a difference. Every line that still differs must be named in the exceptions file with a written reason, and every
entry there must be used (a stale entry fails), the same rule as scripts/check_wifi.py's allowlist.

The table of today's values is therefore not typed by hand: it is the BASE's own source, read with git show. That is
the "taken from today's source" of REG-SHARP-LAYER B1.

    python -I tools/host-render/check_s1_values.py <base-ref> <head-ref>          exit 0 PASS, 1 FAIL, 2 rig
    python -I tools/host-render/check_s1_values.py <base-ref> <head-ref> --plant  the control: moves one Px(9) to
                                                                                 Px(10) in the head and exits 0 only
                                                                                 if that is reported
    python -I tools/host-render/check_s1_values.py --selftest                     synthetic cases, no git

Run from the repository's root. What it does NOT prove: that each BandCanvas helper's S == 1 branch is the old call
(that is read in review, and B2's image comparison is the proof), and anything outside FILES.
"""
import difflib, os, re, subprocess, sys

FILES = ["src/AircraftManager.cpp", "include/DrawHelpers.h", "include/LabelCache.h", "include/AirportBoxes.h"]
HERE = os.path.dirname(os.path.abspath(__file__))
EXCEPTIONS = os.path.join(HERE, "s1-exceptions.txt")
PLANT_FILE, PLANT_FROM, PLANT_TO = "src/AircraftManager.cpp", "ui::Px(9)", "ui::Px(10)"

ATOM = re.compile(r"^(?:[A-Za-z_][A-Za-z_0-9]*(?:::[A-Za-z_][A-Za-z_0-9]*)*|\d+(?:\.\d*)?f?)$")
METHODS = [(".setTextRole(", ".setTextSize("), (".strokeLine(", ".drawLine("), (".strokeCircle(", ".drawCircle("),
           (".strokeRect(", ".drawRect("), (".dot(", ".fillCircle(")]


def strip_comments(text):
    """Remove // and /* */ comments, leaving string and char literals alone. Newlines are kept."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c in "\"'":
            q, j = c, i + 1
            while j < n and text[j] != q:
                j += 2 if text[j] == chr(92) else 1
            out.append(text[i:j + 1]); i = j + 1
        elif text.startswith("//", i):
            j = text.find(chr(10), i)
            i = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            seg = text[i:(n if j < 0 else j + 2)]
            out.append(chr(10) * seg.count(chr(10))); i = n if j < 0 else j + 2
        else:
            out.append(c); i += 1
    return "".join(out)


def unwrap(line, name):
    """Replace every name( X ) with X (or (X) when X is not one token). Returns the line and how many it replaced."""
    count = 0
    while True:
        k = line.find(name + "(")
        if k < 0:
            return line, count
        depth, j = 0, k + len(name)
        while j < len(line):
            if line[j] == "(":
                depth += 1
            elif line[j] == ")":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        if depth != 0:
            raise ValueError("unbalanced %s( in: %s" % (name, line.strip()))
        inner = line[k + len(name) + 1:j].strip()
        line = line[:k] + (inner if ATOM.match(inner) else "(" + inner + ")") + line[j + 1:]
        count += 1


def rewrite(line, tally):
    for name in ("ui::Pxf", "ui::Px"):
        line, c = unwrap(line, name)
        tally[name] = tally.get(name, 0) + c
    line, c = re.subn(r"\bui::S\b(?![A-Za-z_0-9])", "1", line)
    tally["ui::S"] = tally.get("ui::S", 0) + c
    for a, b in METHODS:
        c = line.count(a)
        if c:
            line = line.replace(a, b)
            tally[a] = tally.get(a, 0) + c
    return line


def norm_lines(text, head):
    """The comparable lines of a file: comments dropped, whitespace collapsed, blanks removed. For the head, also the
    S == 1 rewrite, and how many lines it changed by each rule."""
    tally, lines, rewritten = {}, [], 0
    for raw in strip_comments(text).split(chr(10)):
        plain = " ".join(raw.split())
        if not plain:
            continue
        if head:
            r = " ".join(rewrite(plain, tally).split())
            rewritten += r != plain
            plain = r
        lines.append(plain)
    return lines, tally, rewritten


def read_exceptions(path):
    entries = []
    with open(path, encoding="utf-8") as fh:
        for n, raw in enumerate(fh, 1):
            raw = raw.rstrip(chr(10))
            if not raw.strip() or raw.startswith("#"):
                continue
            parts = raw.split(chr(9))
            if len(parts) != 4 or parts[1] not in "+-" or not parts[3].strip():
                raise ValueError("exceptions line %d: want path<TAB>+|-<TAB>line<TAB>reason" % n)
            entries.append({"path": parts[0], "side": parts[1], "line": parts[2], "reason": parts[3], "used": 0})
    return entries


def judge(path, base_text, head_text, entries):
    b, _, _ = norm_lines(base_text, head=False)
    h, tally, rewritten = norm_lines(head_text, head=True)
    sm = difflib.SequenceMatcher(None, b, h, autojunk=False)
    loose = []
    for op, i1, i2, j1, j2 in sm.get_opcodes():
        if op == "equal":
            continue
        loose += [("-", x) for x in b[i1:i2]] + [("+", x) for x in h[j1:j2]]
    unexplained = []
    for side, text in loose:
        hit = next((e for e in entries if e["path"] == path and e["side"] == side and e["line"] == text
                    and e["used"] == 0), None)
        if hit is None:
            unexplained.append((side, text))
        else:
            hit["used"] = 1
    return {"base": len(b), "head": len(h), "rewritten": rewritten, "tally": tally, "loose": len(loose),
            "unexplained": unexplained}


def git_show(ref, path):
    env = dict(os.environ, GIT_NO_LAZY_FETCH="1")
    p = subprocess.run(["git", "show", "%s:%s" % (ref, path)], capture_output=True, env=env)
    if p.returncode != 0:
        return None
    return p.stdout.decode("utf-8")


def run(base, head, plant=False):
    try:
        entries = read_exceptions(EXCEPTIONS)
    except (OSError, ValueError) as e:
        print("RIG: exceptions file: %s" % e)
        return 2
    fail = 0
    for path in FILES:
        bt, ht = git_show(base, path), git_show(head, path)
        if bt is None or ht is None:
            print("RIG: git show failed for %s at %s" % (path, base if bt is None else head))
            return 2
        if plant and path == PLANT_FILE:
            k = ht.find(PLANT_FROM)
            if k < 0:
                print("RIG: the plant's needle %s is not in %s" % (PLANT_FROM, path))
                return 2
            planted = ht[:k] + PLANT_TO + ht[k + len(PLANT_FROM):]
            assert planted != ht
            ht = planted
            print("plant: the first %s in %s is now %s" % (PLANT_FROM, path, PLANT_TO))
        v = judge(path, bt, ht, entries)
        rules = ", ".join("%s %d" % (k, c) for k, c in sorted(v["tally"].items()) if c)
        print("%s: base %d lines, head %d; rewritten %d (%s); differing %d, unexplained %d"
              % (path, v["base"], v["head"], v["rewritten"], rules or "none", v["loose"], len(v["unexplained"])))
        for side, text in v["unexplained"]:
            print("  FAIL %s %s" % (side, text))
        fail += len(v["unexplained"])
    stale = [e for e in entries if not e["used"]]
    for e in stale:
        print("  FAIL stale exception (matches nothing now): %s %s %s" % (e["path"], e["side"], e["line"]))
    fail += len(stale)
    print("exceptions: %d listed, %d used" % (len(entries), sum(e["used"] for e in entries)))
    if plant:
        caught = fail > 0
        print("PLANT %s" % ("CAUGHT: the moved pixel is reported" if caught else "MISSED: the control did not fire"))
        return 0 if caught else 1
    print("S1-VALUES %s" % ("PASS" if not fail else "FAIL: %d line(s)" % fail))
    return 0 if not fail else 1


def selftest():
    base = chr(10).join([
        "void f(Canvas& backbuffer) {",
        "    backbuffer.setTextSize(1); // a comment",
        "    backbuffer.drawCircle(x, y, 7, HL);",
        "    backbuffer.drawLine(x,     y - 9, x + 9, y,     col);",
        "    const int r = 4 + static_cast<int>(phase * 16.0f);",
        "    backbuffer.fillCircle(x, y, 3, c);",
        "    tft.setTextSize(1);",
        "    const char* s = \"// not a comment\";",
        "}"])
    head = chr(10).join([
        "void f(Canvas& backbuffer) {",
        "    backbuffer.setTextRole(1); /* reworded */",
        "    backbuffer.strokeCircle(x, y, ui::Px(7), HL);",
        "    backbuffer.strokeLine(x,  y - ui::Px(9), x + ui::Px(9), y,  col);",
        "    const int r = ui::Px(4 + static_cast<int>(phase * 16.0f));",
        "    backbuffer.dot(x, y, ui::Px(3), c);",
        "    tft.setTextSize(ui::S);",
        "    const char* s = \"// not a comment\";",
        "}"])
    paren = "+\tconst int r = (4 + static_cast<int>(phase * 16.0f));"
    paren_base = "-\tconst int r = 4 + static_cast<int>(phase * 16.0f);"
    cases = []

    def case(name, h, extra, want_unexplained, want_stale=0):
        entries = [{"path": "t", "side": s[0], "line": s[2:], "reason": "r", "used": 0} for s in extra]
        v = judge("t", base, h, entries)
        stale = sum(1 for e in entries if not e["used"])
        ok = len(v["unexplained"]) == want_unexplained and stale == want_stale
        cases.append(ok)
        print("  %s %s: unexplained %d (want %d), stale %d (want %d)"
              % ("ok " if ok else "BAD", name, len(v["unexplained"]), want_unexplained, stale, want_stale))

    case("clean head, the non-token Px listed", head, [paren, paren_base], 0)
    case("CONTROL: one Px moved by 1 px", head.replace("ui::Px(9)", "ui::Px(10)", 1), [paren, paren_base], 2)
    case("CONTROL: the non-token Px not listed", head, [], 2)
    case("CONTROL: a stale exception", head, [paren, paren_base, "+\tnothing like this"], 0, want_stale=1)
    case("CONTROL: a dot radius moved", head.replace("ui::Px(3)", "ui::Px(4)"), [paren, paren_base], 2)
    try:
        unwrap("a ui::Px(3", "ui::Px"); cases.append(False); print("  BAD unbalanced Px( not refused")
    except ValueError:
        cases.append(True); print("  ok  unbalanced Px( refused")
    bad = cases.count(False)
    print("S1-VALUES SELFTEST %s" % ("PASSED" if not bad else "FAILED: %d case(s)" % bad))
    return 0 if not bad else 1


if __name__ == "__main__":
    a = sys.argv[1:]
    if a == ["--selftest"]:
        sys.exit(selftest())
    if len(a) in (2, 3) and (len(a) == 2 or a[2] == "--plant"):
        sys.exit(run(a[0], a[1], plant=len(a) == 3))
    print(__doc__)
    sys.exit(2)

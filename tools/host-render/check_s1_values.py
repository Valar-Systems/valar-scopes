"""B1 of the sharp layer's 1.28 proof: at SHARP_SCALE 1 the compiler is handed TODAY's source, token for token.

The layer writes each scaled number as UI_PX(n) / UI_PXF(n), each converted draw as a method macro, and every other
change as an `#if SHARP_SCALE > 1` block whose #else is the old line (include/UiScale.h). This checker does what the
preprocessor does at SHARP_SCALE 1, and nothing else:

    UI_PX(n) / UI_PXF(n) -> n, with NO added parentheses (the macro adds none)
    .UI_TEXT( -> .setTextSize(   .UI_LINE( -> .drawLine(   .UI_CIRCLE( -> .drawCircle(
    .UI_RECT( -> .drawRect(      .UI_DOT(  -> .fillCircle(
    #if SHARP_SCALE > 1 ... #else ... #endif -> the #else lines; with no #else, nothing

and then the head must equal the base's source line for line. There is deliberately no rule for ui::S or ui::Px: at
SHARP_SCALE 1 they do not exist (UiScale.h compiles them only above 1), so one left in the head is a difference here and a
compile error in the build.

Comments are dropped and whitespace is collapsed on both sides, so a reworded comment or a re-aligned argument list is
not a difference. Every line that still differs must be named in the exceptions file with a written reason, and every
entry there must be used (a stale entry fails), the same rule as scripts/check_wifi.py's allowlist.

The table of today's values is therefore not typed by hand: it is the BASE's own source, read with git show. That is
the "taken from today's source" of REG-SHARP-LAYER B1.

    python -I tools/host-render/check_s1_values.py <base-ref> <head-ref>          exit 0 PASS, 1 FAIL, 2 rig
    python -I tools/host-render/check_s1_values.py <base-ref> <head-ref> --plant  the control: moves one UI_PX(9) to
                                                                                 UI_PX(10) in the head and exits 0
                                                                                 only if that is reported
    python -I tools/host-render/check_s1_values.py --selftest                     synthetic cases, no git

Run from the repository's root. What it does NOT prove: anything outside FILES, and that the build defines SHARP_SCALE
as this file assumes (UiScale.h's static_assert does that). B2's image comparison is the proof; this is the
construction check.
"""
import difflib, os, re, subprocess, sys

FILES = ["src/AircraftManager.cpp", "include/DrawHelpers.h", "include/LabelCache.h", "include/AirportBoxes.h",
         "include/BandCanvas.h"]
HERE = os.path.dirname(os.path.abspath(__file__))
EXCEPTIONS = os.path.join(HERE, "s1-exceptions.txt")
PLANT_FILE, PLANT_FROM, PLANT_TO = "src/AircraftManager.cpp", "UI_PX(9)", "UI_PX(10)"

MACROS = ("UI_PXF", "UI_PX")   # UI_PXF first: "UI_PX(" is not a prefix of "UI_PXF(", but keep the order explicit
METHODS = [(".UI_TEXT(", ".setTextSize("), (".UI_LINE(", ".drawLine("), (".UI_CIRCLE(", ".drawCircle("),
           (".UI_RECT(", ".drawRect("), (".UI_DOT(", ".fillCircle(")]
IF_UI = "#if SHARP_SCALE > 1"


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
    """Replace every name( X ) with X, exactly as the SHARP_SCALE 1 macro does. Returns the line and the count."""
    count = 0
    pat = re.compile(r"(?<![A-Za-z_0-9])" + re.escape(name) + r"\(")
    while True:
        m = pat.search(line)
        if not m:
            return line, count
        k = m.start()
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
        line = line[:k] + line[k + len(name) + 1:j] + line[j + 1:]
        count += 1


def rewrite(line, tally):
    for name in MACROS:
        line, c = unwrap(line, name)
        tally[name] = tally.get(name, 0) + c
    for a, b in METHODS:
        c = line.count(a)
        if c:
            line = line.replace(a, b)
            tally[a] = tally.get(a, 0) + c
    return line


def select_s1(lines, tally):
    """Keep what the preprocessor keeps at SHARP_SCALE 1 from `#if SHARP_SCALE > 1` blocks: the #else lines. Other
    directives are ordinary lines (compared with the base). Any other test of SHARP_SCALE is refused."""
    out, stack = [], []   # stack entries: [kind, keeping] -- kind "ui" or "other"
    for plain in lines:
        d = plain.startswith("#")
        if d and "SHARP_SCALE" in plain and plain != IF_UI:
            raise ValueError("a directive tests SHARP_SCALE in a way this checker does not model: %s" % plain)
        skipping = any(k == "ui" and not keep for k, keep in stack)
        if d and plain == IF_UI:
            stack.append(["ui", False]); tally[IF_UI] = tally.get(IF_UI, 0) + 1
            continue
        if d and re.match(r"#\s*if(n?def)?\b", plain):
            stack.append(["other", True])
        elif d and re.match(r"#\s*(else|elif)\b", plain) and stack and stack[-1][0] == "ui":
            if plain.split()[0] != "#else":
                raise ValueError("#elif in a SHARP_SCALE block: %s" % plain)
            stack[-1][1] = True
            continue
        elif d and re.match(r"#\s*endif\b", plain):
            if not stack:
                raise ValueError("#endif with no #if")
            kind = stack.pop()[0]
            if kind == "ui":
                continue
        if not skipping:
            out.append(plain)
    if stack:
        raise ValueError("an #if is not closed")
    return out


def norm_lines(text, head):
    """The comparable lines of a file: comments dropped, whitespace collapsed, blanks removed. For the head, also the
    SHARP_SCALE 1 selection and rewrite, and how many lines the rewrite changed."""
    tally, lines, rewritten = {}, [], 0
    plain_lines = [" ".join(raw.split()) for raw in strip_comments(text).split(chr(10))]
    plain_lines = [p for p in plain_lines if p]
    if head:
        plain_lines = select_s1(plain_lines, tally)
    for plain in plain_lines:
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
        try:
            v = judge(path, bt, ht, entries)
        except ValueError as e:
            print("RIG: %s: %s" % (path, e))
            return 2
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
        "    int Chord(int a, int b) const { return ChordWidthPx(a, b); }",
        "    const int t = x - (a + b);",
        "#ifdef KEEP",
        "    const char* s = \"// not a comment\";",
        "#endif",
        "}"])
    head = chr(10).join([
        "void f(Canvas& backbuffer) {",
        "    backbuffer.UI_TEXT(1); /* reworded */",
        "    backbuffer.UI_CIRCLE(x, y, UI_PX(7), HL);",
        "    backbuffer.UI_LINE(x,  y - UI_PX(9), x + UI_PX(9), y,  col);",
        "    const int r = UI_PX(4 + static_cast<int>(phase * 16.0f));",
        "    backbuffer.UI_DOT(x, y, UI_PX(3), c);",
        "    tft.setTextSize(UI_PX(1));",
        "#if SHARP_SCALE > 1",
        "    int Chord(int a, int b) const { return ChordWidthPx(a, b, SCREEN_SIZE, UI_PX(INSET)); }",
        "    int Scale() const { return ui::S; }",
        "#ifdef NESTED",
        "    nested();",
        "#endif",
        "#else",
        "    int Chord(int a, int b) const { return ChordWidthPx(a, b); }",
        "#endif",
        "    const int t = x - (a + b);",
        "#ifdef KEEP",
        "    const char* s = \"// not a comment\";",
        "#endif",
        "}"])
    cases = []

    def case(name, h, extra, want_unexplained, want_stale=0):
        entries = [{"path": "t", "side": s[0], "line": s[2:], "reason": "r", "used": 0} for s in extra]
        v = judge("t", base, h, entries)
        stale = sum(1 for e in entries if not e["used"])
        ok = len(v["unexplained"]) == want_unexplained and stale == want_stale
        cases.append(ok)
        print("  %s %s: unexplained %d (want %d), stale %d (want %d)"
              % ("ok " if ok else "BAD", name, len(v["unexplained"]), want_unexplained, stale, want_stale))

    def refused(name, h):
        try:
            judge("t", base, h, [])
            cases.append(False); print("  BAD %s: not refused" % name)
        except ValueError:
            cases.append(True); print("  ok  %s: refused" % name)

    case("clean head: macros, a SHARP_SCALE block, a nested #ifdef inside it", head, [], 0)
    case("CONTROL: one UI_PX moved by 1 px", head.replace("UI_PX(9)", "UI_PX(10)", 1), [], 2)
    case("CONTROL: a dot radius moved", head.replace("UI_PX(3)", "UI_PX(4)"), [], 2)
    case("CONTROL: the #else line differs from the base", head.replace("return ChordWidthPx(a, b); }",
                                                                       "return ChordWidthPx(a, b, 1); }"), [], 2)
    case("CONTROL: a sum in UI_PX loses its brackets", head.replace("x - (a + b);", "x - UI_PX(a + b);"), [], 2)
    case("CONTROL: a ui::S outside any block", head.replace("tft.setTextSize(UI_PX(1));", "tft.setTextSize(ui::S);"),
         [], 2)
    case("CONTROL: a SHARP_SCALE block with no #else drops the base line",
         head.replace("#else" + chr(10) + "    int Chord(int a, int b) const { return ChordWidthPx(a, b); }" + chr(10),
                      ""), [], 1)
    case("CONTROL: a stale exception", head, ["+\tnothing like this"], 0, want_stale=1)
    try:
        unwrap("a UI_PX(3", "UI_PX"); cases.append(False); print("  BAD unbalanced UI_PX( not refused")
    except ValueError:
        cases.append(True); print("  ok  unbalanced UI_PX( refused")
    refused("#if SHARP_SCALE == 1", head.replace(IF_UI, "#if SHARP_SCALE == 1"))
    refused("an unclosed SHARP_SCALE block", head.replace(chr(10) + "#endif" + chr(10) + "    const int t", chr(10) + "    const int t"))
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

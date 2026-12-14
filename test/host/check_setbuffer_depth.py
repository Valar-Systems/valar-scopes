"""Every LovyanGFX setBuffer below 16 bits goes through markershape::AttachScratch (include/MarkerShape.h).

    python -I check_setbuffer_depth.py <repo-root>     exit 0 ok, 1 a call bypasses it, 2 the rig (blind)

Why (REG_REAL_LGFX.txt, the K stop of 2026-12-13): LovyanGFX 1.2.21's setBuffer(buf, w, h, bpp) sets only the colour
converter's depth, and a sprite's panel starts at 16 bits. At any other depth the library writes two bytes a pixel into the
caller's buffer, which scrambles the picture and runs past its end. 16 is the panel's own depth and is safe as it is.
AttachScratch sets the depth first, and this check requires:
  S1 every setBuffer call in src/ and include/ passes 16 as its depth, or is the one inside AttachScratch;
  S2 AttachScratch's body is deleteSprite, setColorDepth(8), setBuffer, in that order;
  S3 the kept markers' scratch is attached through it, once: markershape::AttachScratch(markerScratch, markerScratchPx).
Before it believes a clean scan it proves it can see: at least 4 calls found (main.cpp's two, wxSprite, the helper's), and
its own classifier flags a planted 8-bit call. It prints counts and repo-relative places only.
"""
import os
import re
import sys

CALL = re.compile(r"\bsetBuffer\s*\(")
HELPER_HEAD = "void AttachScratch(Sprite& s, uint8_t* px)\n{\n"
HELPER_BODY = ("    s.deleteSprite();\n", "    s.setColorDepth(8);\n", "    s.setBuffer(px, kSide, kSide, 8);\n")
SITE = "markershape::AttachScratch(markerScratch, markerScratchPx);"


def strip_comments(text):
    """`text` with every // and /* */ comment blanked to spaces (newlines kept), so offsets and line numbers still hold.
    String and character literals are left alone, so a quoted '//' is not taken for a comment."""
    out, i, n = list(text), 0, len(text)
    while i < n:
        c = text[i]
        if c in "\"'":
            q, i = c, i + 1
            while i < n and text[i] != q:
                i += 2 if text[i] == "\\" else 1
            i += 1
        elif text.startswith("//", i):
            while i < n and text[i] != "\n":
                out[i] = " "
                i += 1
        elif text.startswith("/*", i):
            e = text.find("*/", i + 2)
            e = n if e < 0 else e + 2
            for j in range(i, e):
                if text[j] != "\n":
                    out[j] = " "
            i = e
        else:
            i += 1
    return "".join(out)


def args_of(text, at):
    """The argument list of the call whose '(' ends the match at `at`, split at top-level commas, or None."""
    depth, i, cur, out = 1, at, "", []
    while i < len(text):
        c = text[i]
        if c == "(":
            depth += 1
        elif c == ")":
            depth -= 1
            if depth == 0:
                out.append(cur.strip())
                return out
        if c == "," and depth == 1:
            out.append(cur.strip())
            cur = ""
        else:
            cur += c
        i += 1
    return None


def classify(text, path, helper_span):
    """[(line, verdict)] for every setBuffer call in `text`: 'ok16', 'helper', or 'BYPASS <depth>'."""
    out = []
    for m in CALL.finditer(text):
        line = text.count("\n", 0, m.start()) + 1
        a = args_of(text, m.end())
        if a is None:
            out.append((line, "BYPASS unparsed"))
            continue
        depth = a[3] if len(a) >= 4 else "(none)"
        if depth == "16":
            out.append((line, "ok16"))
        elif helper_span and helper_span[0] <= m.start() < helper_span[1]:
            out.append((line, "helper"))
        else:
            out.append((line, "BYPASS " + depth))
    return out


def main():
    if len(sys.argv) != 2:
        print("usage: check_setbuffer_depth.py <repo-root>")
        return 2
    root = sys.argv[1]
    # CONTROL: the classifier must flag a planted 8-bit call and pass a 16-bit one.
    probe = classify(strip_comments("a.setBuffer(p, 32, 32, 8);  // c.setBuffer(r, 1, 1, 8)\n/* d.setBuffer(s, 1, 1, 8); */\n"
                                    "b.setBuffer(q, 240, 240, 16);\n"), "probe", None)
    if [v for _, v in probe] != ["BYPASS 8", "ok16"]:
        print("RIG: the classifier did not flag a planted 8-bit call (%r)" % probe)
        return 2
    calls, bad = 0, []
    helper_ok = site_count = None
    for top in ("src", "include"):
        for d, _, files in os.walk(os.path.join(root, top)):
            for f in sorted(files):
                if not f.endswith((".cpp", ".h", ".hpp", ".inc", ".c")):
                    continue
                p = os.path.join(d, f)
                rel = os.path.relpath(p, root).replace(os.sep, "/")
                with open(p, encoding="utf-8", errors="replace", newline="") as fh:
                    text = strip_comments(fh.read().replace("\r\n", "\n"))
                span = None
                if rel == "include/MarkerShape.h":
                    if text.count(HELPER_HEAD) != 1:
                        print("FAIL  S2  AttachScratch's head is not in include/MarkerShape.h exactly once")
                        return 1
                    s = text.index(HELPER_HEAD) + len(HELPER_HEAD)
                    e = text.index("\n}\n", s)
                    span = (s, e)
                    body = text[s:e + 1]
                    helper_ok = body == "".join(HELPER_BODY)
                if rel == "src/AircraftManager.cpp":
                    site_count = text.count(SITE)
                for line, v in classify(text, rel, span):
                    calls += 1
                    if v.startswith("BYPASS"):
                        bad.append("%s:%d %s" % (rel, line, v))
    if calls < 4 or helper_ok is None or site_count is None:
        print("RIG: blind -- %d setBuffer calls found (want at least 4), helper %s, call site file %s"
              % (calls, "found" if helper_ok is not None else "NOT found", "found" if site_count is not None else "NOT found"))
        return 2
    rows = [
        (not bad, "S1", "%d setBuffer calls; %d below 16 bits outside AttachScratch%s" % (calls, len(bad), (": " + "; ".join(bad)) if bad else "")),
        (helper_ok, "S2", "AttachScratch's body is deleteSprite, setColorDepth(8), setBuffer" if helper_ok else
         "AttachScratch's body is NOT deleteSprite, setColorDepth(8), setBuffer in that order"),
        (site_count == 1, "S3", "the kept scratch is attached through AttachScratch %d time(s) (want 1)" % site_count),
    ]
    for ok, rid, what in rows:
        print("  %s  %s  %s" % ("ok  " if ok else "FAIL", rid, what))
    failed = [r for r in rows if not r[0]]
    print("SETBUFFER DEPTH: " + ("RED" if failed else "ALL OK"))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

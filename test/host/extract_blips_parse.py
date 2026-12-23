#!/usr/bin/env python3
"""Cut the cloud feed's real parser and the real parse gate out of the firmware, so test_blips_truncated.cpp grades
THOSE and not copies (a cut-off blips body; map-client's truncated-body answer, ANSWER.md 61d2225f0e7b).

CloudFeed.cpp can't be built on the host (its header builder reaches OtaUpdater.h, LGFX and the HTTP client), and
HttpRequestManager.cpp is the HTTP client. What a cut-off body meets is smaller: ParseBlips with the unit constants
above it, and GetJsonImpl's few lines that turn the parser's answer into `success`. This cuts them out word for word
into one .inc with two parts:

  BLIPS_PARSE  src/CloudFeed.cpp: the anonymous namespace (the units, the sentinels, ClockSynced) and ParseBlips
  BLIPS_GATE   src/HttpRequestManager.cpp: `if (err) { ... } else { result.success = true; }`

Every piece must be found exactly once. Renamed, moved or split, it is BLIND and exits 2: a test that can't find its
subject must not pass. If one of these moves to another file, change PIECES below.

    python -I test/host/extract_blips_parse.py <repo root> <out.inc>
Exit 0 written; 2 BLIND.
"""
import os
import sys

FEED, HTTP = "src/CloudFeed.cpp", "src/HttpRequestManager.cpp"

# (part, file, how the first line starts, the line that ends it)
PIECES = [
    ("BLIPS_PARSE", FEED, "namespace {", "} // namespace"),
    ("BLIPS_PARSE", FEED, "bool ParseBlips(", "}"),
    ("BLIPS_GATE", HTTP, "        if (err) {", "        }"),
]


def blind(why):
    print("BLIND: " + why)
    sys.exit(2)


def cut(lines, name, start, end):
    at = [i for i, l in enumerate(lines) if l.startswith(start)]
    if len(at) != 1:
        blind("%s: %d lines start with %r, want 1" % (name, len(at), start))
    i = at[0]
    for j in range(i + 1, len(lines)):
        if lines[j] == end:
            return lines[i:j + 1]
    blind("%s: no line %r after %r" % (name, end, start))


def main(argv):
    if len(argv) != 3:
        blind("usage: extract_blips_parse.py <repo root> <out.inc>")
    root, out = argv[1], argv[2]

    files = {}
    for name in (FEED, HTTP):
        try:
            files[name] = open(os.path.join(root, name), encoding="utf-8").read().replace("\r\n", "\n").split("\n")
        except OSError as e:
            blind("cannot read %s (%s)" % (name, e.strerror))

    parts = {}
    for part, name, start, end in PIECES:
        parts.setdefault(part, []).extend(cut(files[name], name, start, end) + [""])
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("// Written by test/host/extract_blips_parse.py from the firmware. Never edit, never commit.\n")
        for part in ("BLIPS_PARSE", "BLIPS_GATE"):
            f.write("#ifdef %s\n%s\n#undef %s\n#endif\n" % (part, "\n".join(parts[part]), part))
    print("  cut %d pieces, %d lines, from %d files" % (len(PIECES), sum(map(len, parts.values())), len(files)))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

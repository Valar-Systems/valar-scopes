#!/usr/bin/env python3
"""Cut HttpRequestManager::Post and the reply readers beside it out of src/HttpRequestManager.cpp, word for word, so
test_post_reply.cpp grades those and not copies. Each piece must be found exactly once, or this is BLIND (exit 2).

    python -I test/host/extract_post_reply.py <repo root> <out.inc>      exit 0 written; 2 BLIND
"""
import os
import sys

HTTP = "src/HttpRequestManager.cpp"
# (how the first line starts, the line that ends it)
PIECES = [
    ("namespace {", "} // namespace"),
    ("String HttpRequestManager::ReadBodyYielding(", "}"),
    ("HttpResult HttpRequestManager::Post(", "}"),
]


def cut(lines, start, end):
    at = [i for i, l in enumerate(lines) if l.startswith(start)]
    if len(at) != 1 or end not in lines[at[0]:]:
        print(f"BLIND: {HTTP}: {len(at)} lines start with {start!r}, want 1 with its end after it")
        sys.exit(2)
    return lines[at[0]:lines.index(end, at[0]) + 1]


def main(argv):
    if len(argv) != 3:
        print("BLIND: usage: extract_post_reply.py <repo root> <out.inc>")
        return 2
    lines = open(os.path.join(argv[1], HTTP), encoding="utf-8").read().replace("\r\n", "\n").split("\n")
    out = ["// Written by test/host/extract_post_reply.py from the firmware. Never edit, never commit."]
    for start, end in PIECES:
        out += cut(lines, start, end) + [""]
    open(argv[2], "w", encoding="utf-8", newline="\n").write("\n".join(out))
    print(f"  cut {len(PIECES)} pieces, {len(out)} lines")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

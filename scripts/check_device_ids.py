#!/usr/bin/env python3
"""Refuse a real device id in the tracked tree.

THE CI HALF OF .githooks/pre-commit, AND IT SCANS THE TREE AT HEAD -- NOT
HISTORY. That is deliberate and is the difference between a control and a
permanently-red check nobody looks at:

  * two commits pushed on 2026-08-31 carry a real id and were DELIBERATELY left
    alone rather than rewritten, because rewriting public history that other
    clones and review links point at costs more than the exposure does;
  * a history-wide grep would therefore fail forever, and a control that can
    never pass is a control that gets disabled.

So: the hook gives fast local feedback on what you are about to add, and this
gives the guarantee about what the tree currently says. Neither replaces the
other -- core.hooksPath is opt-in per clone, so the hook is a convenience for
whoever enables it and cannot be a guarantee about anything.

A device id is not a credential (the key is HMAC(DEVICE_KEY_SECRET, id) and the
secret does the work). The cost of one in the tree is that it becomes a record
somebody acts on later -- an example annotation carrying a real id cost an hour
of genuine alarm mid-incident on 2026-08-31 -- plus a privacy surface once the
ids belong to customers rather than to a bench.
"""
import hashlib
import os
import re
import subprocess
import sys

# The efuse-derived device-id shape. Word boundaries mean a 40-char git SHA
# cannot match: there is no boundary inside a longer hex run.
ID = re.compile(rb"(?<![0-9a-zA-Z_])[0-9a-f]{16}(?![0-9a-zA-Z_])")

ALLOWLIST = "scripts/device-id-allowlist.txt"


def allowed(path=ALLOWLIST) -> set:
    """The allowlist is a FILE, read by this and by .githooks/pre-commit.

    They had separate inline lists for about four minutes on 2026-08-31, and the
    hook promptly refused a commit this check considered clean. Two guards on one
    rule is two rules, and the second one is always the stale one.
    """
    out = set()
    with open(path, "rb") as fh:
        for line in fh:
            tok = line.split(b"#")[0].strip().lower()
            if tok:
                out.add(tok)
    return out

# Binary and vendored paths carry hex that is not a device id and is not ours.
# A PDF's text is read for this shape by scripts/check_binary_strings.py.
SKIP_PREFIX = ("node_modules/", ".pio/", "dist/", "bench-logs/")
SKIP_SUFFIX = (".png", ".jpg", ".jpeg", ".gif", ".ico", ".bin", ".elf", ".zip",
               ".woff", ".woff2", ".ttf", ".pdf", ".lock",
               # CAD: STEP coordinates like 0.02189784694318916 are 16 digits after
               # a word boundary and match the id shape. Not ids, not ours to edit.
               ".step", ".stp", ".stl", ".3mf", ".f3d")
# Relocatable objects and ar archives (docs/image-compare.md section 9) are binary, but they are NOT skipped: their
# printable runs are read, so an id compiled into a string in one is caught. check_wifi.py excuses them to
# check_binary_strings.py, which reads LAN, BSSID and network-name patterns and not this one.
STRINGS_SUFFIX = (".o", ".a")
PRINTABLE = re.compile(rb"[\x20-\x7e]{6,}")
# Vendored files skipped ONLY while their HEAD blob hashes to their pin (#439 review: a path-only exemption let an id
# appended to the pinned table through). The list is a FILE shared with .githooks/pre-commit, like the allowlist.
# DEVICE_ID_PINFILE overrides it, as a seam for the guard's own probes.
PINNED = os.environ.get("DEVICE_ID_PINFILE", "scripts/device-id-pinned-files.txt")


def pinned() -> dict:
    out = {}
    try:
        fh = open(PINNED, "rb")
    except FileNotFoundError:
        return out   # no list: no exemptions -- stricter, never blinder
    with fh:
        for line in fh:
            f = line.split(b"#")[0].split()
            if len(f) == 2:
                out[f[0].decode()] = f[1].decode().lower()
    return out


def pinned_skip(path: str, blob: bytes, pins: dict) -> bool:
    return path in pins and hashlib.sha256(blob).hexdigest() == pins[path]


def tracked_files():
    out = subprocess.run(["git", "ls-files", "-z"], capture_output=True, check=True)
    return [p for p in out.stdout.split(b"\0") if p]


def main() -> int:
    allow = allowed()
    pins = pinned()
    bad = []
    for raw in tracked_files():
        path = raw.decode("utf-8", "replace")
        if path.startswith(SKIP_PREFIX) or path.endswith(SKIP_SUFFIX):
            continue
        blob = subprocess.run(["git", "show", f"HEAD:{path}"],
                              capture_output=True)
        if blob.returncode != 0:
            continue
        if pinned_skip(path, blob.stdout, pins):
            continue  # a pinned vendored file, byte-identical to its pin
        body = blob.stdout
        if b"\0" in body[:8000]:
            if not path.endswith(STRINGS_SUFFIX):
                continue  # binary
            body = b"\n".join(PRINTABLE.findall(body))  # an object or archive: its printable strings, read
        hits = {m for m in ID.findall(body) if m not in allow}
        for h in sorted(hits):
            bad.append((path, h.decode()))

    if not bad:
        print(f"OK: {len(tracked_files())} tracked files, no real device id at HEAD")
        return 0

    print("FAIL: a real-looking device id is in the tree at HEAD\n")
    for path, h in bad:
        print(f"  {path}: {h}")
    print("""
Use an obviously-fake id and label it:

    # EXAMPLE -- not a real device
    0000000000000000

Allowed ids live in scripts/device-id-allowlist.txt.
The enrolment registry (enr:dev:*) is the source of truth for real ids; a
document is not, and cannot be kept current.""")
    return 1


if __name__ == "__main__":
    sys.exit(main())

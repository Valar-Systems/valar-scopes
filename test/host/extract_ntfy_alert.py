#!/usr/bin/env python3
"""Cut the radar's real phone-alert code out of the firmware, so test_ntfy_alert.cpp grades THAT and not a copy.

AircraftManager.cpp can't be built on the host, but the path a phone alert takes is five member functions, one free
function and four types. This cuts them out word for word into one .inc with three parts (NTFY_TYPES, NTFY_DECLS,
NTFY_BODIES), and the test compiles them against a recording network and a recording serial port.

Every piece must be found exactly once. Renamed, moved or split, it is BLIND and exits 2: a test that can't find its
subject must not pass. If one of these functions moves to another file, change PIECES below.

It also lists every ntfy.sh address in the code of src/ and include/ (comments left out) and compares the WHOLE list
with ADDRESSES. A second place that posts to ntfy.sh is a second path round the empty-address check, which is the
fault this test exists for.

    python -I test/host/extract_ntfy_alert.py <repo root> <out.inc>
Exit 0 written; 1 the address list differs; 2 BLIND.
"""
import os
import re
import sys

CPP, HDR, HTTP = "src/AircraftManager.cpp", "src/AircraftManager.h", "src/HttpRequestManager.h"

# (part, file, how the first line starts, the line that ends it; None = a one-line piece)
PIECES = [
    ("NTFY_TYPES", HTTP, "struct HttpResult {", "};"),
    ("NTFY_TYPES", CPP, "enum class EnrichKind ", None),
    ("NTFY_TYPES", CPP, "struct EnrichRequest {", "};"),
    ("NTFY_TYPES", CPP, "struct EnrichResult {", "};"),
    ("NTFY_DECLS", HDR, "    bool SendFollowAlert(", None),
    ("NTFY_DECLS", HDR, "    bool QueueNtfyPost(", None),
    ("NTFY_DECLS", HDR, "    bool SendFlyoverNotification(", None),
    ("NTFY_DECLS", HDR, "    bool SendOverheadNotification(", None),
    ("NTFY_DECLS", HDR, "    bool SendEmergencyNotification(", None),
    ("NTFY_BODIES", CPP, "EnrichResult* postNtfy(", "}"),
    ("NTFY_BODIES", CPP, "bool AircraftManager::QueueNtfyPost(", "}"),
    ("NTFY_BODIES", CPP, "bool AircraftManager::SendFlyoverNotification(", "}"),
    ("NTFY_BODIES", CPP, "bool AircraftManager::SendOverheadNotification(", "}"),
    ("NTFY_BODIES", CPP, "bool AircraftManager::SendEmergencyNotification(", "}"),
    ("NTFY_BODIES", CPP, "bool AircraftManager::SendFollowAlert(", "}"),
]

# file -> how many ntfy.sh addresses its code holds. NtfyAlerter.h is the other editions' sender: it drops an alert at
# Send() when the address is empty.
ADDRESSES = {"include/NtfyAlerter.h": 1, CPP: 1}

TOKEN = re.compile(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"', re.S)


def code_only(text):
    """The text with its comments blanked. Strings stay, so the // in "https://..." isn't read as a comment."""
    return TOKEN.sub(lambda m: m.group(0) if m.group(0).startswith('"') else " ", text)


def blind(why):
    print("BLIND: " + why)
    sys.exit(2)


def cut(lines, name, start, end):
    at = [i for i, l in enumerate(lines) if l.startswith(start)]
    if len(at) != 1:
        blind("%s: %d lines start with %r, want 1" % (name, len(at), start))
    i = at[0]
    if end is None:
        if not re.search(r";\s*(//.*)?$", lines[i]):
            blind("%s: the line at %r isn't whole: %r" % (name, start, lines[i]))
        return lines[i:i + 1]
    for j in range(i + 1, len(lines)):
        if lines[j] == end:
            return lines[i:j + 1]
    blind("%s: no line %r after %r" % (name, end, start))


def main(argv):
    if len(argv) != 3:
        blind("usage: extract_ntfy_alert.py <repo root> <out.inc>")
    root, out = argv[1], argv[2]

    files = {}
    for name in (CPP, HDR, HTTP):
        try:
            files[name] = open(os.path.join(root, name), encoding="utf-8").read().replace("\r\n", "\n").split("\n")
        except OSError as e:
            blind("cannot read %s (%s)" % (name, e.strerror))

    parts = {}
    for part, name, start, end in PIECES:
        parts.setdefault(part, []).extend(cut(files[name], name, start, end) + [""])
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("// Written by test/host/extract_ntfy_alert.py from the firmware. Never edit, never commit.\n")
        for part in ("NTFY_TYPES", "NTFY_DECLS", "NTFY_BODIES"):
            f.write("#ifdef %s\n%s\n#undef %s\n#endif\n" % (part, "\n".join(parts[part]), part))
    print("  cut %d pieces, %d lines, from %d files" % (len(PIECES), sum(map(len, parts.values())), len(files)))

    found, read = {}, 0
    for top in ("src", "include"):
        for folder, _, names in os.walk(os.path.join(root, top)):
            for n in names:
                if not n.endswith((".cpp", ".h", ".inc", ".c", ".hpp")):
                    continue
                path = os.path.join(folder, n)
                read += 1
                hits = len(re.findall(r"https?://ntfy\.sh", code_only(open(path, encoding="utf-8", errors="replace").read())))
                if hits:
                    found[os.path.relpath(path, root).replace(os.sep, "/")] = hits
    if found != ADDRESSES:
        print("FAIL  the ntfy.sh addresses in the code of %d files are %s, want %s" % (read, sorted(found.items()), sorted(ADDRESSES.items())))
        print("      A new one is a path round QueueNtfyPost's empty-address check. Send through it, or add the")
        print("      file to ADDRESSES with its own check.")
        return 1
    print("  ok   %d files read: ntfy.sh is addressed in exactly the known places, %s" % (read, sorted(found.items())))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))

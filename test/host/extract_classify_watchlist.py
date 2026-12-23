#!/usr/bin/env python3
"""Lift the watchlist's real matching rule out of the firmware, so test_prefix_match.cpp grades the highlight matcher
against THAT and not against a transcription of it (HIGHLIGHT_FINAL a3: one rule, two copies in v21, held together by
this test until v22 shares it).

AircraftManager.cpp can't be built on the host, but ClassifyWatchlist is one member function that reads five things:
the watchlist vector, the tracked aircraft's callsign, ICAO, registration and type. This cuts its definition out word
for word into one .inc; the test compiles it against a stub holding exactly those.

It must be found exactly once. Renamed, moved or split, it is BLIND and exits 2: a test that can't find its subject must
not pass.

    python -I test/host/extract_classify_watchlist.py <repo root> <out.inc>
Exit 0 written; 2 BLIND.
"""
import os
import sys

SOURCE = "src/AircraftManager.cpp"
START = "AircraftManager::WatchClass AircraftManager::ClassifyWatchlist(const TrackedAircraft& tracked) const"
END = "}"


def blind(why):
    print("BLIND: " + why)
    sys.exit(2)


def main(argv):
    if len(argv) != 3:
        blind("usage: extract_classify_watchlist.py <repo root> <out.inc>")
    root, out = argv[1], argv[2]
    try:
        lines = open(os.path.join(root, SOURCE), encoding="utf-8").read().replace("\r\n", "\n").split("\n")
    except OSError as e:
        blind("cannot read %s (%s)" % (SOURCE, e.strerror))
    at = [i for i, l in enumerate(lines) if l == START]
    if len(at) != 1:
        blind("%s: %d lines are %r, want 1" % (SOURCE, len(at), START))
    i = at[0]
    for j in range(i + 1, len(lines)):
        if lines[j] == END:
            with open(out, "w", encoding="utf-8", newline="\n") as f:
                f.write("// Written by test/host/extract_classify_watchlist.py from the firmware. Never edit, never commit.\n")
                f.write("\n".join(lines[i:j + 1]) + "\n")
            print("  lifted ClassifyWatchlist, %d lines, from %s" % (j + 1 - i, SOURCE))
            return 0
    blind("%s: no line %r after the definition" % (SOURCE, END))


if __name__ == "__main__":
    sys.exit(main(sys.argv))

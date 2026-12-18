#!/usr/bin/env python3
"""A cut-off blips body is never merged: the ORDER is wired (map-client's truncated-body answer, ANSWER.md
61d2225f0e7b). test_blips_truncated.cpp proves every prefix of a body is refused by the parser and the real gate, and
that ParseBlips is never reached; this proves AircraftManager asks in that order, read from the source by brace
matching (comments stripped).

  T1  RunFetchTask calls CloudFeed::ParseBlips( exactly once, inside the block of `else if (req->cloud) {` that follows
      the block of `else if (result.statusCode < 200 || result.statusCode >= 300) {`, which follows the block of
      `if (!result.success) {` -- one chain, with nothing but whitespace and #if/#endif lines between its arms. So a
      failed GET (a cut body's parse error) takes the first arm and a non-2xx the second; ParseBlips only the third.
  T2  ConsumeFetchResult touches res->aircraft, and calls trackedAircraft.emplace(, only inside a block opened by
      `if (res->ok) {`. res->ok is set true only by ParseBlips's arm, so a refused body merges nothing.

CONTROLS: RunFetchTask's body holds ParseBlips and ConsumeFetchResult's holds trackedAircraft.emplace, so an extractor
that reads nothing cannot pass by finding nothing.

    python -I test/host/check_truncated_body_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import re
import sys

SUCCESS = "if (!result.success) {"
NON_2XX = "else if (result.statusCode < 200 || result.statusCode >= 300) {"
CLOUD = "else if (req->cloud) {"
PARSE = "CloudFeed::ParseBlips("
OK_BLOCK = "if (res->ok) {"


def body(src, name):
    m = re.search(r"\n[A-Za-z_][\w:<>,\s\*&]*\bAircraftManager::" + re.escape(name) + r"\s*\([^)]*\)\s*(const\s*)?\{",
                  src)
    if not m:
        return None
    end = close(src, m.end() - 1)
    return src[m.end() - 1:end + 1] if end >= 0 else None


def close(s, i):
    """The index of the brace that closes the one at s[i], or -1."""
    depth = 0
    for j in range(i, len(s)):
        if s[j] == "{":
            depth += 1
        elif s[j] == "}":
            depth -= 1
            if depth == 0:
                return j
    return -1


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def next_arm(s, after, arm):
    """Where `arm` starts if it is the next thing after index `after`, skipping whitespace and preprocessor lines; else
    -1."""
    rest = s[after:]
    while True:
        stripped = rest.lstrip()
        if stripped.startswith("#"):
            nl = stripped.find("\n")
            if nl < 0:
                return -1
            rest = stripped[nl + 1:]
            continue
        if not stripped.startswith(arm):
            return -1
        return len(s) - len(stripped)


def t1(run):
    if run.count(PARSE) != 1 or run.count(SUCCESS) != 1:
        return False
    a = run.find(SUCCESS)
    a_end = close(run, a + len(SUCCESS) - 1)
    b = next_arm(run, a_end + 1, NON_2XX) if a_end >= 0 else -1
    b_end = close(run, b + len(NON_2XX) - 1) if b >= 0 else -1
    c = next_arm(run, b_end + 1, CLOUD) if b_end >= 0 else -1
    c_end = close(run, c + len(CLOUD) - 1) if c >= 0 else -1
    p = run.find(PARSE)
    return c_end >= 0 and c < p < c_end


def t2(merge):
    spans = []
    for m in re.finditer(re.escape(OK_BLOCK), merge):
        end = close(merge, m.end() - 1)
        if end >= 0:
            spans.append((m.end() - 1, end))
    uses = [m.start() for m in re.finditer(r"res->aircraft|trackedAircraft\.emplace\(", merge)]
    return bool(uses) and all(any(lo < u < hi for lo, hi in spans) for u in uses)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    try:
        src = open(f"{sys.argv[1]}/src/AircraftManager.cpp", encoding="utf-8").read().replace("\r\n", "\n")
    except OSError as e:
        print(f"RIG: cannot read src/AircraftManager.cpp ({type(e).__name__})")
        return 2
    run = body(src, "RunFetchTask")
    merge = body(src, "ConsumeFetchResult")
    if run is None or "ParseBlips" not in strip_comments(run):
        print("RIG: CONTROL blind: RunFetchTask's body was not found, or holds no ParseBlips")
        return 2
    if merge is None or "trackedAircraft.emplace" not in strip_comments(merge):
        print("RIG: CONTROL blind: ConsumeFetchResult's body was not found, or holds no trackedAircraft.emplace")
        return 2
    print("CONTROLS: RunFetchTask holds ParseBlips, ConsumeFetchResult holds trackedAircraft.emplace: True")
    run, merge = strip_comments(run), strip_comments(merge)
    w1, w2 = t1(run), t2(merge)
    for name, ok in (("T1 ParseBlips is reached only in the cloud arm after the success and 2xx arms", w1),
                     ("T2 the merge reads res->aircraft and emplaces only under res->ok", w2)):
        print(f"{name}: {ok}")
    return 0 if (w1 and w2) else 1


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""T-A1 (HIGHLIGHT_FINAL a5): the highlight list never reaches an alert. No tone, no ntfy, no MQTT.

The alert paths live inside AircraftManager, which no host test links, so this reads the source. It does not start from
a list of functions somebody chose. It starts from the three SINKS -- QueueNtfyPost (the only way ntfy leaves),
PlayTone, and mqtt.Publish -- and walks UP the call graph of src/AircraftManager.cpp to every function that reaches one,
as far as Update. Then:

  SET      the derived set must equal FROZEN. A new path to an alert cannot arrive unscanned: it fails here until
           someone reads it and adds it to FROZEN, which is a reviewed change to this file.
  SYM      no highlight symbol (FORBIDDEN) in any function of the set, nor anywhere in src/MqttPublisher.cpp.
  FLY      ProcessAlerts' flyoverEnabled is still computed from the watchlist and military alone (FLYOVER, word for word).
  CONTROL  the walker found the real alert code: ProcessAlerts and PublishMqttEvents are in the set and both still name
           MatchesWatchlist. If not, this is BLIND (exit 2) and grades nothing else -- a walker that found nothing would
           otherwise report "no highlight symbol" about nothing.

NOT CLAIMED: an indirect carrier (a shared flag set by highlight code and read by alert code) -- the design has none and
must not add one; inline bodies in AircraftManager.h and other files (none calls a sink today); calls through pointers or
std::function.

How it reads C++: comments are blanked everywhere; for the call graph string and character literals are blanked too (a
string that says "Update()" is not a call), for SYM they are kept (the NVS keys are strings). A node is every
`AircraftManager::Name(` definition, its body found by brace matching; overloads merge under one name. A call is
`Name(` not after `.`, `->` or `::` -- another object's Update is not ours -- or after `this->` / `AircraftManager::`.

    python -I scripts/check_highlight_quiet.py [<repo root>]
Exit 0 quiet; 1 a finding; 2 BLIND (the control failed, or a file could not be read or lexed).
"""
import os
import re
import sys

MANAGER = "src/AircraftManager.cpp"
PUBLISHER = "src/MqttPublisher.cpp"

FROZEN = frozenset({
    "ConsumeFetchResult", "HandleFollowTransition", "ProcessAlerts", "PublishMqttDiscovery", "PublishMqttEvents",
    "PublishMqttState", "SendEmergencyNotification", "SendFlyoverNotification", "SendFollowAlert",
    "SendOverheadNotification", "Update", "UpdateFollowTrack", "UpdateVisualAlerts",
})
SINK_CALLS = ("QueueNtfyPost", "PlayTone")
MQTT_SINK = re.compile(r"\bmqtt\s*(?:\.|->)\s*Publish\s*\(")
FORBIDDEN = re.compile(r"MatchesHighlight|hl-|\bhl[A-Z]\w*|\bprefixmatch\b|\bPrefixMatch\b")
FLYOVER = "const bool flyoverEnabled = !watchlist.empty() || alertMilitary;"
FLY_INIT = re.compile(r"\bflyoverEnabled\s*=(?!=)")
CONTROL_FUNCS = ("ProcessAlerts", "PublishMqttEvents")

DEF = re.compile(r"^(?:[A-Za-z_][\w:<>,*& ]*\s)?AircraftManager::(\w+)\s*\(", re.M)
CALL = re.compile(r"(?:(?<![\w.:>])|(?<=this->)|(?<=AircraftManager::))(\w+)\s*\(")


class Blind(Exception):
    pass


def lex(text):
    """(code, code_with_strings): comments blanked in both, string/char literals also blanked in the first. Newlines
    and lengths kept, so offsets line up with the source."""
    n = len(text)
    code, keep = list(text), list(text)
    i = 0

    def blank(lst, a, b):
        for k in range(a, b):
            if lst[k] != "\n":
                lst[k] = " "

    while i < n:
        c = text[i]
        if text.startswith("//", i):
            j = text.find("\n", i)
            j = n if j < 0 else j
            blank(code, i, j)
            blank(keep, i, j)
            i = j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            if j < 0:
                raise Blind("an unterminated /* comment")
            blank(code, i, j + 2)
            blank(keep, i, j + 2)
            i = j + 2
        elif c == '"' and i > 0 and text[i - 1] == "R" and (i < 2 or not (text[i - 2].isalnum() or text[i - 2] == "_")
                                                           or text[i - 3:i - 1] == "u8" or text[i - 2] in "uUL"):
            m = re.match(r'"([^ ()\\\t\n]{0,16})\(', text[i:])
            if not m:
                raise Blind(f"a raw string at offset {i} with no delimiter")
            end = text.find(")" + m.group(1) + '"', i)
            if end < 0:
                raise Blind("an unterminated raw string")
            j = end + len(m.group(1)) + 2
            blank(code, i + 1, j - 1)
            i = j
        elif c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                if text[j] == "\\":
                    j += 1
                elif text[j] == "\n":
                    raise Blind(f"an unterminated {c} literal on line {text.count(chr(10), 0, i) + 1}")
                j += 1
            blank(code, i + 1, j)
            i = j + 1
        else:
            i += 1
    return "".join(code), "".join(keep)


def match_brace(code, open_at):
    depth = 0
    for k in range(open_at, len(code)):
        if code[k] == "{":
            depth += 1
        elif code[k] == "}":
            depth -= 1
            if depth == 0:
                return k
    raise Blind(f"an unbalanced brace from offset {open_at}")


def functions(code):
    """{name: [(start, end) of each body]} for every AircraftManager:: definition."""
    out, after = {}, 0
    for m in DEF.finditer(code):
        if m.start() < after:
            continue   # inside a body already taken
        depth, k = 1, m.end()
        while k < len(code) and depth:
            depth += {"(": 1, ")": -1}.get(code[k], 0)
            k += 1
        semi, brace = code.find(";", k), code.find("{", k)
        if brace < 0 or (0 <= semi < brace):
            continue   # a declaration, not a definition
        end = match_brace(code, brace)
        out.setdefault(m.group(1), []).append((brace, end + 1))
        after = end + 1
    return out


def calls(code, spans):
    return {m.group(1) for a, b in spans for m in CALL.finditer(code, a, b)}


def check(root):
    try:
        raw = open(os.path.join(root, MANAGER), encoding="utf-8").read().replace("\r\n", "\n")
        pub = open(os.path.join(root, PUBLISHER), encoding="utf-8").read().replace("\r\n", "\n")
    except OSError as e:
        raise Blind(f"cannot read {e.filename}")
    code, keep = lex(raw)
    _, pub_keep = lex(pub)
    funcs = functions(code)
    if not funcs:
        raise Blind(f"no AircraftManager:: definition found in {MANAGER}")
    called = {name: calls(code, spans) for name, spans in funcs.items()}
    derived = {name for name, spans in funcs.items()
               if called[name] & set(SINK_CALLS) or any(MQTT_SINK.search(code, a, b) for a, b in spans)}
    grew = True
    while grew:
        grew = False
        for name in funcs:
            if name not in derived and called[name] & derived:
                derived.add(name)
                grew = True

    print(f"check_highlight_quiet: {len(funcs)} functions in {MANAGER}; the derived alert set ({len(derived)}): "
          + ", ".join(sorted(derived)))
    blind = []
    for f in CONTROL_FUNCS:
        if f not in derived:
            blind.append(f"{f}: not in the derived set")
        elif not any("MatchesWatchlist" in code[a:b] for a, b in funcs[f]):
            blind.append(f"{f}: no longer names MatchesWatchlist")
    if blind:
        for b in blind:
            print(f"  BLIND CONTROL {b}")
        print("HIGHLIGHT QUIET: BLIND -- the walker did not find the real alert code; nothing else is graded")
        return 2

    findings = []
    for name in sorted(derived - FROZEN):
        findings.append(f"SET +{name}: reaches an alert sink and is not in FROZEN (read it, then add it)")
    for name in sorted(FROZEN - derived):
        findings.append(f"SET -{name}: in FROZEN but no longer reaches an alert sink")
    for name in sorted(derived):
        hits = sorted({m.group(0) for a, b in funcs[name] for m in FORBIDDEN.finditer(keep, a, b)})
        if hits:
            findings.append(f"SYM {name}: {', '.join(hits)}")
    hits = sorted({m.group(0) for m in FORBIDDEN.finditer(pub_keep)})
    if hits:
        findings.append(f"SYM MqttPublisher.cpp: {', '.join(hits)}")
    inits = [m.start() for a, b in funcs["ProcessAlerts"] for m in FLY_INIT.finditer(code, a, b)]
    if len(inits) != 1:
        findings.append(f"FLY ProcessAlerts: {len(inits)} flyoverEnabled initialisations, want 1")
    else:
        start = code.rfind("\n", 0, inits[0]) + 1
        stmt = " ".join(code[start:code.find(";", inits[0]) + 1].split())
        if stmt != FLYOVER:
            findings.append("FLY ProcessAlerts: flyoverEnabled is no longer the watchlist and military alone")
    for f in findings:
        print(f"  FAIL {f}")
    print("HIGHLIGHT QUIET: " + ("ok -- no highlight symbol on any alert path; the set and the flyover test as frozen"
                                 if not findings else f"{len(findings)} finding(s)"))
    return 1 if findings else 0


def main(argv):
    root = argv[1] if len(argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    try:
        return check(root)
    except Blind as e:
        print(f"  BLIND {e}")
        print("HIGHLIGHT QUIET: BLIND")
        return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))

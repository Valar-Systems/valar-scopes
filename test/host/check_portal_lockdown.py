"""The setup-network lockdown's WIRING, read off the real files (REG_SETUP_MENU, v21; include/PortalLockdown.h).

test_portal_lockdown.cpp proves which paths are refused. It cannot see whether the firmware hands that decision to the
web server the right way. That is six properties of include/WiFiManagerHelpers.h, checked here as text:

  L1 setWebServerCallback( is called EXACTLY ONCE in include/ and src/. WiFiManager keeps one callback, and a second call
     silently replaces the first (WiFiManager.cpp:2820), which would drop the refusals or the [portal] timing.
  L2 inside TimePortalRequests, the loop over portallock::kRefused that calls server->on( sits AFTER setWebServerCallback(
     and BEFORE addMiddleware(: inside the callback, which WiFiManager runs before it registers its own routes
     (WiFiManager.cpp:634-639), so the core picks these handlers first.
  L3 inside the middleware, portallock::Refused( comes BEFORE the first WIFI_CREDS_ON_HOST: the P4's /erase hook runs
     before any handler, so the refusal has to return ahead of it.
  L4 ConfigureWiFiManager sets the menu to exactly {"custom","wifi"} (the setup copy, then Configure WiFi) and calls
     setShowInfoErase(false) and setShowInfoUpdate(false).
  L5 that loop's server->on( call has exactly 3 arguments: NO upload function, so canUpload() is false and no upload byte
     reaches the library.
  L6 ConfigureWiFiManager has exactly one setCustomMenuHTML( call, made only of adjacent raw strings; joined, they hold
     COPY_LAST_LINE exactly once and end with COPY_LAST_LINE + "</div>": the setup copy's last line, word for word.

THESE ARE TEXT CHECKS. They prove the wiring is written, not that the core honours it; only the bench check (K0-K6)
proves that. Comments are stripped before reading, so a rule cannot be satisfied by a comment.

    python -I -B check_portal_lockdown.py [<repo-root>]   exit 0 all six hold, 1 one or more does not, 2 the rig
"""
import os
import re
import sys

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HELPERS = os.path.join("include", "WiFiManagerHelpers.h")
# The setup copy's last line, byte for byte as approved for v21 (a straight apostrophe). L6 holds it.
COPY_LAST_LINE = "If it doesn't join, the password is the usual reason. Reconnect to this hotspot and try again."
LOOP = re.compile(r"for\s*\(\s*const\s+char\s*\*\s*(\w+)\s*:\s*portallock::kRefused\s*\)\s*(\w+)->server->on\(")


def strip_comments(text):
    """C/C++ comments out, string and char literals kept intact (a "//" inside a string is not a comment)."""
    out, i, n = [], 0, len(text)
    while i < n:
        c = text[i]
        if c in "\"'":
            j = i + 1
            while j < n and text[j] != c:
                j += 2 if text[j] == "\\" else 1
            out.append(text[i:j + 1])
            i = j + 1
        elif text.startswith("R\"", i):
            m = re.match(r'R"([^(\s]*)\(', text[i:])
            end = text.find(")" + m.group(1) + '"', i) if m else -1
            if end < 0:
                raise ValueError("an unterminated raw string")
            stop = end + len(m.group(1)) + 2
            out.append(text[i:stop])
            i = stop
        elif text.startswith("//", i):
            j = text.find("\n", i)
            i = n if j < 0 else j
        elif text.startswith("/*", i):
            j = text.find("*/", i + 2)
            if j < 0:
                raise ValueError("an unterminated block comment")
            out.append(" ")
            i = j + 2
        else:
            out.append(c)
            i += 1
    return "".join(out)


def body_of(code, signature):
    """The braces-balanced body that follows the first occurrence of `signature`."""
    at = code.find(signature)
    if at < 0:
        raise KeyError(f"{signature!r} not found")
    open_at = code.find("{", at)
    depth = 0
    for k in range(open_at, len(code)):
        if code[k] == "{":
            depth += 1
        elif code[k] == "}":
            depth -= 1
            if depth == 0:
                return code[open_at:k + 1]
    raise ValueError(f"{signature!r}: unbalanced braces")


def call_args(code, open_paren):
    """The top-level arguments of the call whose '(' is at open_paren."""
    depth, start, args = 0, open_paren + 1, []
    for k in range(open_paren, len(code)):
        ch = code[k]
        if ch in "([{":
            depth += 1
        elif ch in ")]}":
            depth -= 1
            if depth == 0:
                args.append(code[start:k].strip())
                return [a for a in args if a]
        elif ch == "," and depth == 1:
            args.append(code[start:k].strip())
            start = k + 1
    raise ValueError("unbalanced call")


def menu_copy(cfg):
    """The setup copy: the joined raw strings of ConfigureWiFiManager's one setCustomMenuHTML( call. None if there is not
    exactly one such call, or if its arguments are anything but adjacent raw strings."""
    calls = [m.end() for m in re.finditer(r"\bwm\.setCustomMenuHTML\(", cfg)]
    if len(calls) != 1:
        return None
    raw = re.compile(r'\s*R"\((.*?)\)"', re.S)
    i, parts = calls[0], []
    while True:
        m = raw.match(cfg, i)
        if not m:
            break
        parts.append(m.group(1))
        i = m.end()
    if not parts or not re.compile(r"\s*\)\s*;").match(cfg, i):
        return None
    return "".join(parts)


def callback_count(root):
    n = 0
    for top in ("include", "src"):
        for dirpath, _, files in os.walk(os.path.join(root, top)):
            for f in files:
                if f.endswith((".h", ".hpp", ".cpp", ".c", ".inc")):
                    text = open(os.path.join(dirpath, f), encoding="utf-8", errors="replace").read()
                    n += len(re.findall(r"\bsetWebServerCallback\s*\(", strip_comments(text)))
    return n


def main():
    try:
        code = strip_comments(open(os.path.join(ROOT, HELPERS), encoding="utf-8").read())
        tpr = body_of(code, "inline void TimePortalRequests(")
        cfg = body_of(code, "static void ConfigureWiFiManager(")
    except (OSError, KeyError, ValueError) as e:
        print(f"RIG: {HELPERS} cannot be read as expected: {e}")
        return 2

    results = []
    results.append(("L1 setWebServerCallback( is called exactly once in include/ and src/", callback_count(ROOT) == 1))

    loop = LOOP.search(tpr)
    cb, mw = tpr.find("setWebServerCallback("), tpr.find("addMiddleware(")
    results.append(("L2 the kRefused on() loop sits after setWebServerCallback( and before addMiddleware(",
                    loop is not None and 0 <= cb < loop.start() and mw > loop.start()))

    mw_body = tpr[mw:] if mw >= 0 else ""
    ref, p4 = mw_body.find("portallock::Refused("), mw_body.find("WIFI_CREDS_ON_HOST")
    results.append(("L3 the middleware's Refused( comes before the first WIFI_CREDS_ON_HOST",
                    ref >= 0 and (p4 < 0 or ref < p4)))

    menu = re.search(r"const\s+char\s*\*\s*(\w+)\s*\[\]\s*=\s*\{([^}]*)\}\s*;", cfg)
    items = re.findall(r'"([^"]*)"', menu.group(2)) if menu else None
    set_call = bool(menu) and re.search(r"\bwm\.setMenu\(\s*" + re.escape(menu.group(1)) + r"\s*,\s*2\s*\)", cfg)
    results.append(("L4 the menu is exactly {\"custom\",\"wifi\"}, and both info buttons are hidden",
                    items == ["custom", "wifi"] and bool(set_call)
                    and re.search(r"\bwm\.setShowInfoErase\(\s*false\s*\)", cfg) is not None
                    and re.search(r"\bwm\.setShowInfoUpdate\(\s*false\s*\)", cfg) is not None))

    if loop is not None:
        try:
            nargs = len(call_args(tpr, loop.end() - 1))
        except ValueError:
            nargs = -1
    else:
        nargs = -1
    results.append(("L5 the loop's server->on( has exactly 3 arguments (no upload function)", nargs == 3))

    copy = menu_copy(cfg)
    results.append(("L6 the setup copy's last line is COPY_LAST_LINE, word for word",
                    copy is not None and copy.count(COPY_LAST_LINE) == 1 and copy.endswith(COPY_LAST_LINE + "</div>")))

    for label, ok in results:
        print(f"{label}: {ok}")
    bad = sum(1 for _, ok in results if not ok)
    print("PORTAL LOCKDOWN WIRING: all six hold" if bad == 0 else f"PORTAL LOCKDOWN WIRING: {bad} do not hold")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())

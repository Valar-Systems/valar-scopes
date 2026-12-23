#!/usr/bin/env python3
"""Every edition reads touch through include/TouchPoll.h's ReadTouch(), the one place that converts the panel's
coordinates to the UI's (variant::UI_SCALE: 3 on the 4-inch, 2 on the 2.1). A direct tft.getTouch() in an edition
skips that conversion, so on a scaled panel its taps land in panel pixels against UI-pixel targets: the 4-inch's Reset
row ignored a tap on the row and answered one far above it (Sitting 1, 2026-12-07; REG-P4-TOUCHSCALE).

This scan fails on any getTouch( in code under src/ or include/ that is not in TouchPoll.h, not under an allowed path,
and not one of the allowed LINES below (matched by the line's exact text, so a new read, or an edit to an allowed one,
fails and gets read again). Comments are ignored. It reads files only. Every run prints the allowlist and its reasons.

    python scripts/check_touch_reads.py [repo root]
    python scripts/check_touch_reads.py --selftest
"""
import os
import re
import sys

HOME = 'include/TouchPoll.h'
# Whole paths that read the driver raw ON PURPOSE.
ALLOW_PATHS = {
    'src/probe/': 'the probes measure the driver itself, before any conversion',
    'src/animtest_main.cpp': 'a bench harness (env:animtest), never a product image',
    'src/gametest_main.cpp': 'a bench harness (env:gametest), never a product image',
    'src/eam/KeyTouchSampler.cpp': "Missileer's key sampler; its boards are UI_SCALE 1 (s3_128)",
}
# Single lines, by their exact (stripped) text: presence-only reads, which never use the position.
ALLOW_LINES = {
    ('include/WiFiManagerHelpers.h', 'if (tft.getTouch(&x, &y)) { sawTouch = true; break; }'):
        'presence only, never the position: the boot hold-to-reset prompt waits for any finger',
    ('include/WiFiManagerHelpers.h', 'if (tft.getTouch(&x, &y)) {'):
        'presence only, never the position: the boot hold-to-reset times the hold and its release',
}
CALL = re.compile(r'\bgetTouch\s*\(')


def code_only(text):
    text = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), text, flags=re.S)
    return [l.split('//', 1)[0] for l in text.split('\n')]


def path_allowed(rel):
    return rel == HOME or any(rel == a or (a.endswith('/') and rel.startswith(a)) for a in ALLOW_PATHS)


def bad_lines(rel, text):
    """The 1-based line numbers of direct reads in this file that nothing allows."""
    if path_allowed(rel):
        return []
    seen, bad = set(), []
    for n, line in enumerate(code_only(text), 1):
        if not CALL.search(line):
            continue
        key = (rel, line.strip())
        if key in ALLOW_LINES and key not in seen:
            seen.add(key)          # each allowed line is allowed ONCE: a second copy of its text is a new read
            continue
        bad.append(n)
    return bad


def scan(root):
    bad, scanned = [], 0
    for top in ('src', 'include'):
        for d, _, files in os.walk(os.path.join(root, top)):
            for f in files:
                if not f.endswith(('.cpp', '.h', '.hpp', '.c', '.inc')):
                    continue
                p = os.path.join(d, f)
                rel = os.path.relpath(p, root).replace(os.sep, '/')
                scanned += 1
                bad += [f'{rel}:{n}' for n in bad_lines(rel, open(p, encoding='utf-8', errors='replace').read())]
    return bad, scanned


def selftest():
    W = 'include/WiFiManagerHelpers.h'
    ok_body = ('        if (tft.getTouch(&x, &y)) { sawTouch = true; break; }\n'
               '            if (tft.getTouch(&x, &y)) {\n')
    cases = [
        ('the two allowed lines pass', W, ok_body, []),
        ('a NEW read in that file fails', W, ok_body + '    tft.getTouch(&x, &y);\n', [3]),
        ('an EDITED allowed line fails', W, '        if (tft.getTouch(&x, &y)) { sawTouch = true; }\n', [1]),
        ('a SECOND copy of an allowed line fails', W, ok_body + '            if (tft.getTouch(&x, &y)) {\n', [3]),
        ("the radar's old direct read fails", 'src/AircraftManager.cpp', '    touched = tft.getTouch(&tx, &ty);\n', [1]),
        ('a read in a comment is ignored', 'src/AircraftManager.cpp', '    // tft.getTouch(&tx, &ty);\n', []),
        ('TouchPoll.h itself passes', HOME, '    if (!tft.getTouch(&tx, &ty)) return TouchPoll::Idle;\n', []),
        ('an allowed path passes', 'src/probe/GestureProbe.cpp', '  tft.getTouch(&x, &y);\n', []),
    ]
    off = 0
    for name, rel, text, want in cases:
        got = bad_lines(rel, text)
        ok = got == want
        off += not ok
        print(f'  {"ok  " if ok else "FAIL"} {name}: {got} (want {want})')
    print(f'check_touch_reads selftest: {len(cases)} cases, {off} off')
    return 1 if off else 0


if __name__ == '__main__':
    if '--selftest' in sys.argv:
        sys.exit(selftest())
    root = next((a for a in sys.argv[1:] if not a.startswith('--')),
                os.path.join(os.path.dirname(os.path.abspath(__file__)), '..'))
    print('touch reads allowed:')
    for p, why in ALLOW_PATHS.items():
        print(f'  path {p}: {why}')
    for (rel, line), why in ALLOW_LINES.items():
        print(f'  line {rel} "{line}": {why}')
    bad, scanned = scan(root)
    print(f'touch reads: {scanned} files under src/ and include/; {len(bad)} direct getTouch( outside TouchPoll.h')
    for b in bad:
        print(f'  FAIL {b}: read touch through ReadTouch() (include/TouchPoll.h), which converts to UI pixels')
    sys.exit(1 if bad else 0)

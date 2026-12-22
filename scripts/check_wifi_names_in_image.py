#!/usr/bin/env python3
"""check_wifi_names_in_image.py -- does a firmware image still carry the serial lines that printed network names?

Until v21 the setup and join path printed, at WiFiManager's NOTIFY level and in our own event handler: the network name
the buyer typed, the saved network name (every boot), the setup hotspot's name (it carries MAC bytes), the LAN address,
and the device name (MAC bytes) at every STA start. v21 builds with -DWM_NODEBUG (platformio.ini [common]), which compiles
WiFiManager's log lines out of the image, and our own "[WiFi] Associated" and "[WiFi] STA started" lines no longer print
a name. A string that is not in the image cannot be printed, so the
check reads the built image, not the source.

    python3 scripts/check_wifi_names_in_image.py <firmware.bin> --expect absent    (a v21 image: every string gone)
    python3 scripts/check_wifi_names_in_image.py <firmware.bin> --expect present   (the control: v20, or a build without
                                                                                     the flag -- every string found)
    python3 scripts/check_wifi_names_in_image.py --selftest

An "absent" is believed only next to a "present" run on an image that has the lines (released v20, or the same tree built
without the change): a scanner that cannot see them reports "absent" for everything.

Exit: 0 as expected; 1 not as expected (each string named with its count); 2 bad use or an unreadable image.
Prints labels and counts only.
"""
import sys

STRINGS = [
    # The two "Connecting to ... AP:" needles are written in two pieces so that scripts/check_wifi.py, which reads that
    # text followed by anything as a network name, does not read this source line as one. The bytes are the same.
    ("WiFiManager NOTIFY, the typed network name", b"Connecting to NEW" + b" AP:"),
    ("WiFiManager NOTIFY, the saved network name", b"Connecting to SAVED" + b" AP:"),
    ("WiFiManager NOTIFY, the setup hotspot name", b"StartAP with SSID: "),
    ("WiFiManager NOTIFY, the LAN address", b"STA IP Address:"),
    ("WiFiManager DEV, the password", b"Using Password:"),
    ("main.cpp, the network name on association", b'[WiFi] Associated with \\"%s\\"'.replace(b"\\", b"")),
    ("main.cpp, the device name at STA start", b"[WiFi] STA started; hostname=%s"),
]


def counts(blob):
    return [(label, blob.count(s)) for label, s in STRINGS]


def judge(blob, expect):
    """-> (ok, lines). absent: every count 0. present: every count at least 1."""
    rows = counts(blob)
    bad = [(l, n) for l, n in rows if (n != 0 if expect == "absent" else n == 0)]
    lines = ["%-46s %d" % (l, n) for l, n in rows]
    return not bad, lines


def main(argv):
    if argv[1:] == ["--selftest"]:
        return selftest()
    if len(argv) != 4 or argv[2] != "--expect" or argv[3] not in ("absent", "present"):
        print(__doc__.strip().splitlines()[0])
        print("usage: check_wifi_names_in_image.py <firmware.bin> --expect absent|present | --selftest")
        return 2
    try:
        blob = open(argv[1], "rb").read()
    except OSError as e:
        print("cannot read the image: %s" % e.__class__.__name__)
        return 2
    if len(blob) < 65536:
        print("the image is %d B: too small to be a firmware image" % len(blob))
        return 2
    ok, lines = judge(blob, argv[3])
    for ln in lines:
        print(ln)
    print("VERDICT: %s (expect %s, %d strings)" % ("AS EXPECTED" if ok else "NOT AS EXPECTED", argv[3], len(STRINGS)))
    return 0 if ok else 1


def selftest():
    every = b"\x00".join(s for _, s in STRINGS)
    cases = [
        ("every string, expect present", every, "present", True),
        ("every string, expect absent", every, "absent", False),
        ("no string, expect absent", b"\xff" * 4096, "absent", True),
        ("no string, expect present (the blind scanner)", b"\xff" * 4096, "present", False),
    ]
    for i, (label, _) in enumerate(STRINGS):
        one_gone = b"\x00".join(s for j, (_, s) in enumerate(STRINGS) if j != i)
        cases.append(("all but '%s', expect present" % label, one_gone, "present", False))
        cases.append(("only '%s', expect absent" % label, STRINGS[i][1], "absent", False))
    cases.append(("the quote marks matter: name without quotes, expect absent", b"[WiFi] Associated with %s", "absent", True))
    wrong = 0
    for name, blob, expect, want in cases:
        got, _ = judge(blob, expect)
        if got != want:
            wrong += 1
            print("WRONG: %s: got %s, want %s" % (name, got, want))
    print("selftest: %d cases, %d wrong" % (len(cases), wrong))
    return 0 if wrong == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))

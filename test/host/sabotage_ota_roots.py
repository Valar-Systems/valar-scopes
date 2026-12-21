"""The OTA root store's sabotages (v21; test/host/check_ota_roots.py, include/OtaCerts.h, test/fixtures/ota_roots/).
Each plants ONE break into a COPY and requires check_ota_roots.py to turn exactly the predicted rows red, no fewer and no
more. The tree is never touched: the header's and every fixture's sha256 are read before and after, and a change is the
RIG. Nothing is deleted: each plant is undone by writing the copy's original bytes back, and the scratch directory is
left where it is (its path is printed).

  S1 ISRG Root YR's block deleted                              -> O2 K2       (the fix gone; the cross-sign still works)
  S2 one byte of Root YR's signature flipped                   -> O2          (openssl never checks an anchor's own
                                                                               signature: only the pin can see this)
  S3 ISRG Root X1 and X2 swapped                               -> O2          (the same set, another order)
  S4 a stray non-PEM line before X2's block                    -> O1
  S5 Sectigo E46 and USERTrust ECC both deleted                -> O2 K6       (github.com's chain has no anchor left)
  S6 cdn-leaf.pem replaced by github.com's leaf                -> O3 K2 K3 K4
  S7 attime moved to 2027-02-01, after github.com leaf's notAfter -> O4 K6    (openssl: certificate has expired)

    python -I sabotage_ota_roots.py [<repo-root>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig
"""
import base64
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes

if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT = sys.argv[1]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

HEADER = os.path.join("include", "OtaCerts.h")
FIX = os.path.join("test", "fixtures", "ota_roots")
CDN_LEAF = os.path.join(FIX, "cdn-leaf.pem")
GITHUB_LEAF = os.path.join(FIX, "github-leaf.pem")
ATTIME = os.path.join(FIX, "attime.txt")
CHECK = os.path.join("test", "host", "check_ota_roots.py")
TREE = [HEADER] + [os.path.join(FIX, n) for n in ("cdn-leaf.pem", "cdn-yr2.pem", "cdn-yr-by-x1.pem", "github-leaf.pem",
                                                   "github-e36.pem", "github-e46-by-usertrust.pem", "attime.txt")]

# Each block a plant finds, by its first base64 line in include/OtaCerts.h (76 columns).
YR = "MIIFKTCCAxGgAwIBAgIRAOxGNJNgz0sP+KmC2Tqpyj0wDQYJKoZIhvcNAQELBQAwLjELMAkGA1UE"
X1 = "MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAwTzELMAkGA1UE"
X2 = "MIICGzCCAaGgAwIBAgIQQdKd0XLq7qeAwSxs6S+HUjAKBggqhkjOPQQDAzBPMQswCQYDVQQGEwJV"
E46 = "MIICOjCCAcGgAwIBAgIQQvLM2htpN0RfFf51KBC49DAKBggqhkjOPQQDAzBfMQswCQYDVQQGEwJH"
UT_ECC = "MIICjzCCAhWgAwIBAgIQXIuZxVqUxdJxVt7NiYDMJjAKBggqhkjOPQQDAzCBiDELMAkGA1UEBhMC"
CDN_LEAF_LINE = "MIIFPTCCBCWgAwIBAgISBrBEaibxt0QccTZ4vr9tXkxlMA0GCSqGSIb3DQEBCwUA"
ATTIME_LINE = "1797724800\n"     # 2026-12-20T00:00:00Z
LATE_LINE = "1801440000\n"       # 2027-02-01T00:00:00Z: after github-leaf's notAfter, before cdn-leaf's

BEGIN, END = "-----BEGIN CERTIFICATE-----\n", "-----END CERTIFICATE-----\n"


def span(text, line, label):
    """(start, end) of the one PEM block holding `line`, END line included."""
    n = text.count(line)
    if n != 1:
        print(f"  RIG {label}: the anchor occurs {n} times: {line[:40]!r}")
        raise sc.Rig()
    pos = text.index(line)
    start = text.rfind(BEGIN, 0, pos)
    end = text.find(END, pos)
    if start < 0 or end < 0 or text.find(END, start) != end:
        print(f"  RIG {label}: no whole block around the anchor")
        raise sc.Rig()
    return start, end + len(END)


def wrap(der):
    b64 = base64.b64encode(der).decode("ascii")
    return "".join(b64[i:i + 76] + "\n" for i in range(0, len(b64), 76))


def delete(*lines):
    def fn(text, label):
        for a, b in sorted((span(text, line, label) for line in lines), reverse=True):
            text = text[:a] + text[b:]
        return text
    return fn


def flip_last_signature_byte(line):
    def fn(text, label):
        a, b = span(text, line, label)
        body = text[a + len(BEGIN):b - len(END)]
        der = base64.b64decode("".join(body.split()), validate=True)
        if wrap(der) != body:
            print(f"  RIG {label}: re-wrapping the unplanted DER does not give the block back")
            raise sc.Rig()
        bad = der[:-1] + bytes([der[-1] ^ 0x01])
        return text[:a] + BEGIN + wrap(bad) + END + text[b:]
    return fn


def swap(first, second):
    def fn(text, label):
        (a0, a1), (b0, b1) = span(text, first, label), span(text, second, label)
        if not a1 <= b0:
            print(f"  RIG {label}: the first block is not before the second")
            raise sc.Rig()
        return text[:a0] + text[b0:b1] + text[a1:b0] + text[a0:a1] + text[b1:]
    return fn


def stray_before(line):
    def fn(text, label):
        a, _ = span(text, line, label)
        return text[:a] + "not a certificate\n" + text[a:]
    return fn


def replace_with(other_rel):
    def fn(text, label, root):
        if text.count(CDN_LEAF_LINE) != 1:
            print(f"  RIG {label}: the anchor occurs {text.count(CDN_LEAF_LINE)} times")
            raise sc.Rig()
        return sc.read(os.path.join(root, other_rel))
    return fn


def literal(old, new):
    def fn(text, label):
        if text.count(old) != 1:
            print(f"  RIG {label}: the anchor occurs {text.count(old)} times: {old!r}")
            raise sc.Rig()
        return text.replace(old, new)
    return fn


# (label, the file planted, its anchors, the plant, the rows that must go red)
PLANTS = [
    ("S1 Root YR's block deleted", HEADER, [YR], delete(YR), {"O2", "K2"}),
    ("S2 one byte of Root YR's signature flipped", HEADER, [YR], flip_last_signature_byte(YR), {"O2"}),
    ("S3 ISRG Root X1 and X2 swapped", HEADER, [X1, X2], swap(X1, X2), {"O2"}),
    ("S4 a stray non-PEM line before X2's block", HEADER, [X2], stray_before(X2), {"O1"}),
    ("S5 Sectigo E46 and USERTrust ECC both deleted", HEADER, [E46, UT_ECC], delete(E46, UT_ECC), {"O2", "K6"}),
    ("S6 cdn-leaf.pem replaced by github.com's leaf", CDN_LEAF, [CDN_LEAF_LINE], replace_with(GITHUB_LEAF),
     {"O3", "K2", "K3", "K4"}),
    ("S7 attime after github.com leaf's notAfter", ATTIME, [ATTIME_LINE], literal(ATTIME_LINE, LATE_LINE),
     {"O4", "K6"}),
]


def shas():
    return {rel: hashlib.sha256(open(os.path.join(ROOT, rel), "rb").read()).hexdigest() for rel in TREE}


def write_and_prove(path, text):
    open(path, "wb").write(text.encode("utf-8"))
    if open(path, "rb").read().decode("utf-8") != text:
        print(f"  RIG: {path} does not read back as written")
        raise sc.Rig()


def run_check(root, tag):
    return subprocess.run([sys.executable, "-I", "-B", os.path.join(ROOT, CHECK), root, os.path.join(root, f"k_{tag}")],
                          capture_output=True, text=True)


def red(out):
    return {m.group(1) for m in re.finditer(r"^([OK]\d) .*: False$", out, re.M)}


def scratch():
    """A copy of what the plants touch: the header and the fixtures. Left in place afterwards; nothing is deleted."""
    tmp = tempfile.mkdtemp(prefix="ota-roots-sab-")
    os.makedirs(os.path.join(tmp, "include"))
    shutil.copy(os.path.join(ROOT, HEADER), os.path.join(tmp, HEADER))
    shutil.copytree(os.path.join(ROOT, FIX), os.path.join(tmp, FIX))
    return tmp


def main():
    before = shas()
    try:
        tmp = scratch()
        print(f"  scratch (left in place): {tmp}")
        r0 = run_check(tmp, "control")
        if r0.returncode != 0 or red(r0.stdout):
            print(f"  RIG: the unplanted check did not pass (exit {r0.returncode})\n{(r0.stdout + r0.stderr)[-800:]}")
            return 2
        print("  control: check_ota_roots exit 0, no row red")
        bad = 0
        for i, (label, rel, _, fn, want) in enumerate(PLANTS):
            target = os.path.join(tmp, rel)
            original = open(target, "rb").read().decode("utf-8")
            planted = fn(original, label, tmp) if rel == CDN_LEAF else fn(original, label)
            if planted == original:
                print(f"  RIG {label}: the plant did not change the text")
                raise sc.Rig()
            write_and_prove(target, planted)
            r = run_check(tmp, f"s{i + 1}")
            write_and_prove(target, original)
            if r.returncode >= 2:
                print(f"  RIG {label}: the check could not run on the planted copy (exit {r.returncode})\n"
                      f"{(r.stdout + r.stderr)[-600:]}")
                return 2
            got = red(r.stdout)
            ok = r.returncode == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
            bad += 0 if ok else 1
    except sc.Rig:
        return 2
    if shas() != before:
        print("  RIG: a tree file's bytes changed during the run")
        return 2
    print("  the tree's OtaCerts.h and fixtures: the same bytes after as before")
    print("OTA ROOTS SABOTAGES AS PREDICTED" if bad == 0 else f"OTA ROOTS SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    texts = {rel: sc.read(os.path.join(ROOT, rel)) for rel in (HEADER, CDN_LEAF, ATTIME)}
    return [(label, rel, texts[rel], a) for label, rel, anchors, _, _ in PLANTS for a in anchors]


# --control: this driver's unplanted run alone, nothing planted.
CONTROL_TABLE = {"check_ota_roots.py": ("exit", 0)}


def control():
    run_check(scratch(), "control")


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

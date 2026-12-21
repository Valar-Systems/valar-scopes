"""The OTA path's pinned root store, read off the REAL include/OtaCerts.h (v21; ISRG Root YR and Root YE added).

Every OTA connection is verified against OTA_ROOT_CAS and nothing else, so a block dropped, corrupted or reordered there
fails silently on the device: mbedTLS skips a certificate it cannot parse and still connects through whatever is left.
Eleven rows:

  O1 OTA_ROOT_CAS is defined exactly once, as one raw string of PEM CERTIFICATE blocks with only whitespace between them.
  O2 the blocks' DER SHA-256s, in order, are PINS: the eight roots v20 shipped, then ISRG Root YR, then ISRG Root YE.
  O3 the fixtures in test/fixtures/ota_roots/ are the registered captures: each one's DER SHA-256 is its pin.
  O4 attime (attime.txt) lies inside every fixture's validity window, read here by a DER parse, not by openssl, so a
     re-capture whose certificates do not all hold at attime cannot silently change what the K rows mean.

  K1-K7 the captured chains (release-assets.githubusercontent.com, where the update binary is served, and github.com,
     which redirects to it) through `openssl verify`, with trust taken ONLY from a store file written from the header's
     own blocks (-no-CApath -no-CAstore -CAfile) and the clock held at attime (-attime), so no network is used and a
     leaf that expires later cannot turn a row red. "v20's store" is the blocks whose hash is one of the eight v20 pins.
     K1 and K2 are the same inputs against the store without and with Root YR: the gap and the fix. K5 proves the check
     can fail. K7 proves the trust comes only from the store file: ISRG Root X1 is in every system store, so a leak of the
     host's trust would turn it OK.

THESE PROVE WHAT OPENSSL CONCLUDES. The device's verifier is mbedTLS, whose path building differs; that is checked on
the bench, not here.

    python -I -B check_ota_roots.py [<repo-root> [<dir for the store files>]]
        exit 0 all eleven hold, 1 one or more does not, 2 the rig (a file unreadable, openssl missing or not runnable)
    OPENSSL=<path> overrides the openssl binary. The store files are left in place (a new temporary directory when no
    directory is given).
"""
import base64
import calendar
import hashlib
import os
import re
import subprocess
import sys
import tempfile
import time

ROOT = sys.argv[1] if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
HEADER = os.path.join("include", "OtaCerts.h")
FIX = os.path.join("test", "fixtures", "ota_roots")
OPENSSL = os.environ.get("OPENSSL") or "openssl"

V20_PINS = [
    "c90f26f0fb1b4018b22227519b5ca2b53e2ca5b3be5cf18efe1bef47380c5383",  # Sectigo Public Server Authentication Root E46
    "7bb647a62aeeac88bf257aa522d01ffea395e0ab45c73f93f65654ec38f25a06",  # Sectigo Public Server Authentication Root R46
    "4ff460d54b9c86dabfbcfc5712e0400d2bed3fbc4d4fbdaa86e06adcd2a9ad7a",  # USERTrust ECC Certification Authority
    "e793c9b02fd8aa13e21c31228accb08119643b749c898964b1746d46c3d4cbd2",  # USERTrust RSA Certification Authority
    "96bcec06264976f37460779acf28c5a7cfe8a3c0aae11a8ffcee05c0bddf08c6",  # ISRG Root X1
    "69729b8e15a86efc177a57afb7171dfc64add28c2fca8cf1507e34453ccb1470",  # ISRG Root X2
    "cb3ccbb76031e5e0138f8dd39a23f9de47ffc35e43c1144cea27d46a5ab1cb5f",  # DigiCert Global Root G2
    "31ad6648f8104138c738f39ea4320133393e3a18cc02296ef97c2ac9ef6731d0",  # DigiCert Global Root G3
]
PINS = V20_PINS + [
    "e57b7e6f150c419102e8d5c055729ff967b9d1a829bf00cec89ca604ebf4a86f",  # ISRG Root YR (letsencrypt.org = crt.sh)
    "e14ffcad5b0025731006caa43a121a22d8e9700f4fb9cf852f02a708aa5d5666",  # ISRG Root YE (letsencrypt.org = crt.sh)
]
G2_PIN = V20_PINS[6]

# The captures of 2026-12-20, public certificates only (test/fixtures/README.md).
FIXTURES = {
    "cdn-leaf.pem": "8be57550d63d668c077e57efa67a7f2be66118f3ecf5e29f92720e69e68a055a",
    "cdn-yr2.pem": "238b85a0099c65b970477d5724f1a1d475ce5058cffe4efa8733899bdb863c47",
    "cdn-yr-by-x1.pem": "072639d0b140d5bffae16ad9c3f6cc6086040621f51ee61a6d46a8915c07cf76",
    "github-leaf.pem": "7dc4d85cf1e310971225bc9a9257679043a243d70a3cc2a91cc5d389892c2776",
    "github-e36.pem": "873f0ba80e3ac222656dfd04158cc15c2927d42d5d05f01dee4a47eb43a916df",
    "github-e46-by-usertrust.pem": "ea6b89ed6907a209ff9188676fb164e7aced894b8996dfbe5ce5bbcc22de4ddd",
}

DEFINITION = re.compile(r'\bOTA_ROOT_CAS\s*\[\s*\]\s*=\s*R"CERTS\((.*?)\)CERTS"\s*;', re.S)
BLOCK = re.compile(r"-----BEGIN CERTIFICATE-----\n([A-Za-z0-9+/=\n]*?)-----END CERTIFICATE-----\n?")
VERIFY_ERROR = re.compile(r"error (\d+) at (\d+) depth lookup")


class Rig(Exception):
    pass


def read_text(rel):
    try:
        return open(os.path.join(ROOT, rel), "rb").read().decode("utf-8").replace("\r\n", "\n")
    except (OSError, UnicodeDecodeError) as e:
        raise Rig(f"{rel} cannot be read: {e}")


def pem(body):
    return "-----BEGIN CERTIFICATE-----\n" + body + "-----END CERTIFICATE-----\n"


def der_of(body):
    """The DER of one block's base64 body, or None when it does not decode."""
    try:
        return base64.b64decode("".join(body.split()), validate=True)
    except ValueError:
        return None


def sha(der):
    return hashlib.sha256(der).hexdigest() if der is not None else "undecodable"


# --- a minimal DER walk to tbsCertificate.validity (O4), independent of openssl -------------------------------------

def tlv(b, i):
    if i + 2 > len(b):
        raise ValueError("truncated")
    tag, n, i = b[i], b[i + 1], i + 2
    if n & 0x80:
        k = n & 0x7F
        if k == 0 or k > 4 or i + k > len(b):
            raise ValueError("bad length")
        n, i = int.from_bytes(b[i:i + k], "big"), i + k
    if i + n > len(b):
        raise ValueError("truncated")
    return tag, i, i + n


def asn1_time(tag, raw):
    s = raw.decode("ascii")
    if tag == 0x17 and re.fullmatch(r"\d{12}Z", s):          # UTCTime YYMMDDHHMMSSZ
        y, rest = int(s[:2]), s[2:]
        y += 2000 if y < 50 else 1900
    elif tag == 0x18 and re.fullmatch(r"\d{14}Z", s):        # GeneralizedTime YYYYMMDDHHMMSSZ
        y, rest = int(s[:4]), s[4:]
    else:
        raise ValueError("not a UTCTime or GeneralizedTime")
    mo, d, h, mi, se = (int(rest[k:k + 2]) for k in range(0, 10, 2))
    return calendar.timegm((y, mo, d, h, mi, se))


def validity(der):
    """(notBefore, notAfter) as epoch seconds."""
    tag, s, _ = tlv(der, 0)                       # Certificate
    if tag != 0x30:
        raise ValueError("not a SEQUENCE")
    tag, i, _ = tlv(der, s)                       # tbsCertificate
    if tag != 0x30:
        raise ValueError("no tbsCertificate")
    tag, a, b = tlv(der, i)
    if tag == 0xA0:                               # [0] version
        i = b
        tag, a, b = tlv(der, i)
    if tag != 0x02:                               # serialNumber
        raise ValueError("no serialNumber")
    for what in ("signature", "issuer"):
        tag, a, b2 = tlv(der, b)
        if tag != 0x30:
            raise ValueError(f"no {what}")
        b = b2
    tag, a, _ = tlv(der, b)                       # validity
    if tag != 0x30:
        raise ValueError("no validity")
    t1, x, y = tlv(der, a)
    t2, x2, y2 = tlv(der, y)
    return asn1_time(t1, der[x:y]), asn1_time(t2, der[x2:y2])


def stamp(epoch):
    return time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(epoch))


# --- openssl ---------------------------------------------------------------------------------------------------------

def openssl_version():
    try:
        r = subprocess.run([OPENSSL, "version"], capture_output=True, text=True)
    except OSError as e:
        raise Rig(f"openssl cannot be run ({OPENSSL}): {e}")
    if r.returncode != 0 or not r.stdout.startswith("OpenSSL"):
        raise Rig(f"openssl version: exit {r.returncode}: {(r.stdout + r.stderr).strip()[:200]}")
    return r.stdout.strip()


def verify(store, untrusted, leaf, attime):
    """('OK', None, None) or ('FAIL', code, depth) -- both None when no 'error N at D depth lookup' line came back."""
    argv = [OPENSSL, "verify", "-no-CApath", "-no-CAstore", "-CAfile", store]
    if untrusted:
        argv += ["-untrusted", untrusted]
    argv += ["-attime", str(attime), leaf]
    try:
        r = subprocess.run(argv, capture_output=True, text=True)
    except OSError as e:
        raise Rig(f"openssl verify cannot be run: {e}")
    out = r.stdout + r.stderr
    if r.returncode == 0 and re.search(r": OK\s*$", out):
        return "OK", None, None
    m = VERIFY_ERROR.search(out)
    return "FAIL", (int(m.group(1)) if m else None), (int(m.group(2)) if m else None)


def main():
    try:
        version = openssl_version()
        header = read_text(HEADER)
        fixtures = {name: read_text(os.path.join(FIX, name)) for name in FIXTURES}
        attime_text = read_text(os.path.join(FIX, "attime.txt"))
        if not re.fullmatch(r"\d{1,12}\n?", attime_text):
            raise Rig("attime.txt is not one line of digits")
        attime = int(attime_text)
    except Rig as e:
        print(f"RIG: {e}")
        return 2
    print(f"openssl: {version}")

    results = []
    defs = DEFINITION.findall(header)
    body = defs[0] if len(defs) == 1 else ""
    blocks = BLOCK.findall(body)
    results.append(("O1 OTA_ROOT_CAS is defined once, as one raw string of PEM blocks and nothing else",
                    header.count("OTA_ROOT_CAS") == 1 and len(defs) == 1 and bool(blocks)
                    and BLOCK.sub("", body).strip() == ""))
    hashes = [sha(der_of(b)) for b in blocks]
    results.append((f"O2 the {len(PINS)} blocks' DER SHA-256s, in order, are the pins (v20's eight, then YR, YE)",
                    hashes == PINS))

    fixture_ders, fix_ok = {}, True
    for name, want in FIXTURES.items():
        found = BLOCK.findall(fixtures[name])
        der = der_of(found[0]) if len(found) == 1 else None
        fixture_ders[name] = der
        fix_ok = fix_ok and len(found) == 1 and BLOCK.sub("", fixtures[name]).strip() == "" and sha(der) == want
    results.append(("O3 the six fixtures are the registered captures (their DER SHA-256 pins)", fix_ok))

    windows = []
    for name, der in fixture_ders.items():
        try:
            windows.append(validity(der) if der is not None else None)
        except (ValueError, IndexError, UnicodeDecodeError):
            windows.append(None)
    inside = all(w is not None and w[0] <= attime <= w[1] for w in windows)
    results.append(("O4 attime lies inside every fixture's validity window", inside))
    if all(w is not None for w in windows):
        print(f"  windows: latest notBefore {stamp(max(w[0] for w in windows))}, earliest notAfter "
              f"{stamp(min(w[1] for w in windows))}; attime {stamp(attime)}")

    out = sys.argv[2] if len(sys.argv) > 2 else tempfile.mkdtemp(prefix="ota-roots-")
    try:
        os.makedirs(out, exist_ok=True)

        def write(name, text):
            path = os.path.join(out, name)
            open(path, "wb").write(text.encode("ascii"))
            return path

        store_all = write("ota_roots_store_header.pem", "".join(pem(b) for b in blocks))
        store_v20 = write("ota_roots_store_v20.pem", "".join(pem(b) for b, h in zip(blocks, hashes) if h in V20_PINS))
        store_g2 = write("ota_roots_store_g2.pem", "".join(pem(b) for b, h in zip(blocks, hashes) if h == G2_PIN))
        fx = {name: os.path.join(ROOT, FIX, name) for name in FIXTURES}
        u_yr2 = write("ota_roots_u_yr2.pem", fixtures["cdn-yr2.pem"])
        u_cross = write("ota_roots_u_yr2_cross.pem", fixtures["cdn-yr2.pem"] + fixtures["cdn-yr-by-x1.pem"])
        u_gh = write("ota_roots_u_github.pem", fixtures["github-e36.pem"] + fixtures["github-e46-by-usertrust.pem"])
    except (OSError, UnicodeEncodeError) as e:
        print(f"RIG: the store files cannot be written: {e}")
        return 2

    rows = [
        ("K1", "cdn leaf + YR2 vs v20's store", store_v20, u_yr2, "cdn-leaf.pem", "FAIL 20"),
        ("K2", "cdn leaf + YR2 vs the header's store", store_all, u_yr2, "cdn-leaf.pem", "OK"),
        ("K3", "cdn leaf + YR2 + YR(xX1) vs v20's store", store_v20, u_cross, "cdn-leaf.pem", "OK"),
        ("K4", "cdn leaf + YR2 + YR(xX1) vs the header's store", store_all, u_cross, "cdn-leaf.pem", "OK"),
        ("K5", "cdn leaf alone vs the header's store", store_all, None, "cdn-leaf.pem", "FAIL 20"),
        ("K6", "github leaf + E36 + E46(xUSERTrust) vs the header's store", store_all, u_gh, "github-leaf.pem", "OK"),
        ("K7", "cdn leaf + YR2 + YR(xX1) vs DigiCert G2 alone", store_g2, u_cross, "cdn-leaf.pem", "FAIL 20"),
    ]
    try:
        for rid, text, store, untrusted, leaf, want in rows:
            verdict, code, depth = verify(store, untrusted, fx[leaf], attime)
            got = "OK" if verdict == "OK" else f"FAIL {code if code is not None else '?'}"
            shown = got if depth is None else f"{got} (depth {depth})"
            results.append((f"{rid} {text} -> {shown} (want {want})", got == want))
    except Rig as e:
        print(f"RIG: {e}")
        return 2

    for label, ok in results:
        print(f"{label}: {ok}")
    bad = sum(1 for _, ok in results if not ok)
    print("OTA ROOTS: all eleven hold" if bad == 0 else f"OTA ROOTS: {bad} do not hold")
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main())

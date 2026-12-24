"""The truncated-body sabotages (map-client's truncated-body answer, ANSWER.md 61d2225f0e7b; registration REG_TRUNC).
Each plants ONE break into a copy of src/AircraftManager.cpp, src/HttpRequestManager.cpp or src/CloudFeed.cpp and
requires the named check to turn red in exactly the cases named, no fewer and no more. The tree itself is never
touched: the three files' sha256 are read before and after, and a change is the RIG.

  S1  ParseBlips moved above the success test          -> check_truncated_body_wired.py T1
  S2  the merge out from under res->ok                 -> check_truncated_body_wired.py T2
  S3  the gate calls a cut body (IncompleteInput) a success -> test_blips_truncated P1s P2s P1t P2t (the parser's
      codes, P3, come from ArduinoJson, not the gate, and stay green)
  S4  a whole body loses its rows (a row needs 11 fields) -> test_blips_truncated C1s C1t Q1-Q7 R1-R5 (E1 stays green: t
      is read before the rows)

    python -I sabotage_truncated_body.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise,
                                                                         2 rig

With no arguments the root is this file's own repo and the compiler is $CXX, as in sabotage_picture_age.py (run.sh's
--anchors and --control passes run every driver that way). ArduinoJson comes from .pio/libdeps, as run.sh's
JSON_INCLUDES: without it the --control pass is SKIPPED with its reason and the full run is the RIG.
"""
import glob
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
    ROOT, CXX = sys.argv[1:]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    CXX = os.environ.get("CXX") or os.path.expanduser("~/.platformio/packages/toolchain-gccmingw32/bin/g++.exe")
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++",
         "-DFEATURE_CLOUD_FEED", "-DARDUINOJSON_ENABLE_ARDUINO_STRING=1"]

MANAGER = os.path.join("src", "AircraftManager.cpp")
HTTP = os.path.join("src", "HttpRequestManager.cpp")
FEED = os.path.join("src", "CloudFeed.cpp")
SOURCES = (MANAGER, HTTP, FEED)

SUCCESS_ARM = ('        if (!result.success) {\n'
               '            Serial.printf("[WARN] %s request failed: %s\\n", sourceName, result.errorMessage.c_str());')
CLOUD_ARM = ('            if (CloudFeed::ParseBlips(doc, res->aircraft, res->dataEpoch, pictureNow))\n'
             '                res->ok = true;\n'
             '            else // schema-version mismatch or malformed body: never wipe the picture over it\n'
             '                Serial.println("[WARN] Blipscope Cloud: blips schema mismatch; keeping current picture");\n')
MERGE = '    if (res->ok) {\n        const unsigned long now = millis();'
GATE = '        if (err) {\n            result.errorMessage = err.c_str();'
ROW = '        if (row.size() < 10)'

# (label, file, [(old, new)], the cases that must go red: T ids for the wiring, test ids for the parse)
PLANTS = [
    ("S1 ParseBlips above the success test", MANAGER,
     [(SUCCESS_ARM, '#ifdef FEATURE_CLOUD_FEED\n'
                    '        if (req->cloud && CloudFeed::ParseBlips(doc, res->aircraft, res->dataEpoch, 0)) res->ok = true;\n'
                    '#endif\n' + SUCCESS_ARM),
      (CLOUD_ARM, '            ;\n')],
     {"T1"}),
    ("S2 the merge out from under res->ok", MANAGER,
     [(MERGE, '    if (true) {\n        const unsigned long now = millis();')], {"T2"}),
    ("S3 a cut body called a success", HTTP,
     [(GATE, '        if (err) {\n'
             '            if (err == DeserializationError::IncompleteInput) result.success = true;\n'
             '            result.errorMessage = err.c_str();')],
     {"P1s", "P2s", "P1t", "P2t"}),
    ("S4 a whole body loses its rows", FEED, [(ROW, '        if (row.size() < 11)')],
     {"C1s", "C1t", "Q1", "Q2", "Q3", "Q4", "Q5", "Q6", "Q7", "R1", "R2", "R3", "R4", "R5", "V1", "V2"}),
]

TEST = os.path.join("test", "host", "test_blips_truncated.cpp")
SHIM = os.path.join("test", "host", "arduino_shim")
EXTRACT = os.path.join("test", "host", "extract_blips_parse.py")
WIRED = os.path.join("test", "host", "check_truncated_body_wired.py")
INC = "blips_parse_real.inc"
TEST_COUNT = 24


def ajson():
    found = sorted(glob.glob(os.path.join(ROOT, ".pio", "libdeps", "*", "ArduinoJson", "src")))
    return found[0] if found else None


def pin():
    try:
        m = re.search(r"bblanchon/ArduinoJson @ ([0-9.]+)", open(os.path.join(ROOT, "platformio.ini"), encoding="utf-8").read())
    except OSError:
        return None
    return m.group(1) if m else None


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+(\w+)\s", output, re.M)}


def wired_red(output):
    return {m.group(1) for m in re.finditer(r"^(T\d) .*: False$", output, re.M)}


def build_and_run(src_root, tmp, tag, aj, version):
    """Cut the pieces out of src_root, build the test against them, run it."""
    inc_dir = os.path.join(tmp, f"inc_{tag}")
    os.makedirs(inc_dir)
    x = subprocess.run([sys.executable, "-I", "-B", os.path.join(ROOT, EXTRACT), src_root, os.path.join(inc_dir, INC)],
                       capture_output=True, text=True)
    if x.returncode != 0:
        print(f"  RIG {tag}: the extractor could not cut the pieces (exit {x.returncode})\n{x.stdout[-600:]}")
        raise sc.Rig()
    exe = os.path.join(tmp, f"t_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, "-I" + os.path.join(ROOT, SHIM), "-I" + os.path.join(ROOT, "src"),
                        "-I" + os.path.join(ROOT, "include"), "-I" + aj, "-I" + inc_dir, os.path.join(ROOT, TEST),
                        "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe, version], capture_output=True, text=True)


def run_wired(root):
    return subprocess.run([sys.executable, "-I", "-B", os.path.join(ROOT, WIRED), root], capture_output=True, text=True)


def shas():
    return {rel: hashlib.sha256(open(os.path.join(ROOT, rel), "rb").read()).hexdigest() for rel in SOURCES}


def main():
    aj, version = ajson(), pin()
    if aj is None or version is None:
        print("  RIG: no ArduinoJson under .pio/libdeps (run pio run once), or no pin in platformio.ini")
        return 2
    before = shas()
    tmp = tempfile.mkdtemp(prefix="tb-sab-")
    bad = 0
    try:
        try:
            r0 = build_and_run(ROOT, tmp, "control", aj, version)
        except sc.Rig:
            return 2
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        w0 = run_wired(ROOT)
        if w0.returncode != 0:
            print(f"  RIG: the unplanted wiring check did not pass (exit {w0.returncode})\n{w0.stdout[-600:]}")
            return 2
        print(f"  control: test_blips_truncated {TEST_COUNT} checks, 0 failures; check_truncated_body_wired exit 0")
        for i, (label, rel, edits, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            planted = original
            for old, new in edits:
                if planted.count(old) != 1:
                    print(f"  RIG {label}: the anchor occurs {planted.count(old)} times: {old[:60]!r}")
                    return 2
                planted = planted.replace(old, new)
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, "src"))
            for other in SOURCES:
                shutil.copy(os.path.join(ROOT, other), os.path.join(root, other))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(planted)
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            if rel == MANAGER:
                r = run_wired(root)
                if r.returncode >= 2:
                    print(f"  RIG {label}: the wiring check could not read the planted copy (exit {r.returncode})")
                    return 2
                got = wired_red(r.stdout)
            else:
                try:
                    r = build_and_run(root, tmp, f"p{i}", aj, version)
                except sc.Rig:
                    return 2
                if r.returncode >= 2:
                    print(f"  RIG {label}: the planted test did not run (exit {r.returncode})")
                    return 2
                got = test_red(r.stdout)
                for line in r.stdout.splitlines():
                    if re.match(r"\s*(stream|string): ", line):
                        print(f"       {line.strip()}")
            ok = r.returncode == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if shas() != before:
        print("  RIG: a tree file's bytes changed during the run")
        return 2
    print("  the tree's AircraftManager.cpp, HttpRequestManager.cpp and CloudFeed.cpp: the same bytes after as before")
    print("TRUNCATED BODY SABOTAGES AS PREDICTED" if bad == 0 else f"TRUNCATED BODY SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, edits, _ in PLANTS for old, _ in edits]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_blips_truncated": ("checks", TEST_COUNT), "check_truncated_body_wired.py": ("exit", 0),
                 "extract_blips_parse.py": ("exit", 0)}


def control():
    aj, version = ajson(), pin()
    if aj is None or version is None:
        raise sc.Skip("no ArduinoJson under .pio/libdeps (run pio run once), or no pin in platformio.ini")
    with tempfile.TemporaryDirectory() as td:
        try:
            build_and_run(ROOT, td, "control", aj, version)
        except sc.Rig:
            pass   # the recorder holds the suite that failed; control_mode grades it against the table
        run_wired(ROOT)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

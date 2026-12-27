"""The logbook's sabotages (src/Logbook.cpp). Each plants ONE break into a copy of the logbook, or of the two files that read it, and
requires the checks to turn red in exactly the cases named, no fewer and no more. The tree itself is never touched.

    python -I sabotage_logbook.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX (run.sh's --anchors and --control passes run
every driver that way).
"""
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
         "-std=gnu++14", "-Wno-format-truncation"]

BOOK_H = os.path.join("src", "Logbook.h")
BOOK = os.path.join("src", "Logbook.cpp")
ALLOC = os.path.join("include", "PsramAllocator.h")
MANAGER = os.path.join("src", "AircraftManager.cpp")
PAGE = os.path.join("src", "ConfigurationWebServer.cpp")
SHIM = os.path.join("test", "host", "logbook_shim")
COPIED = (BOOK_H, BOOK, ALLOC, MANAGER, PAGE)
COMPILED = (BOOK_H, BOOK, ALLOC)

# (label, file, old, new, the cases that must go red: L rows of the test, K rows of the wiring check)
PLANTS = [
    ("X1 no memory to read a store with counts as an empty store", BOOK, "    if (!b)\n        return false;\n", "    if (!b)\n        return true;\n", {"L15"}),
    ("X2 a store whose bytes are not read counts as an empty one", BOOK, "        if (p.getBytes(key, b.get(), n) != n)\n            return false;\n",
     "        if (p.getBytes(key, b.get(), n) != n)\n            return true;\n", {"L8", "L10", "L16"}),
    ("X3 so does a text", BOOK, "p.getString(key, b.get(), n) == 0) {\n        return false;\n", "p.getString(key, b.get(), n) == 0) {\n        return true;\n", {"L8", "L11"}),
    ("X4 a part counts as read whether it was or not", BOOK, "if (ok) loadedParts |= part;", "(void)ok; loadedParts |= part;", {"L8", "L11", "L15", "L16"}),
    ("X5 the contact count and the records are saved unread", BOOK, "    if (has(StCount)) {\n", "    if (true) {\n", {"L8", "L15"}),
    ("X6 a contact count that is not read is 0", BOOK, "    if (n == 0 && prefs.getUInt(\"contacts\", 1) != 0 && !provenAbsent(\"contacts\"))\n        return false;\n", "", {"L8"}),
    ("X7 what is missing is not read again", BOOK, "        loadMissing();\n    if (!dirty)\n", "        lastLoadTry = millis();\n    if (!dirty)\n", {"L13", "L16"}),
    ("X8 the page's document does not say a part is missing", BOOK, "            if (partial) pending += \",\\\"partial\\\":true\";\n", "", {"L10", "L17"}),
    ("X9 nor that a record is", BOOK, "                if (text.isEmpty()) partial = true; // it is there, and was never saved empty\n", "", {"L10"}),
    ("X10 names are ordered by signed bytes", BOOK_H, "    template <typename T>\n    using Shelf = std::map<Key, T, std::less<Key>, PsramAllocator<std::pair<const Key, T>>>;\n",
     "    struct Signed { bool operator()(const Key& a, const Key& b) const { "
     "for (size_t i = 0; i < a.size() && i < b.size(); ++i) if (a[i] != b[i]) return (signed char)a[i] < (signed char)b[i]; return a.size() < b.size(); } };\n"
     "    template <typename T>\n    using Shelf = std::map<Key, T, Signed, PsramAllocator<std::pair<const Key, T>>>;\n", {"L5"}),
    ("X11 a count of 0 stays 0", BOOK, "        if (st.count == 0) st.count = 1;\n", "", {"L4"}),
    ("X12 a store's text is not asked for in PSRAM", BOOK, "    char* p = static_cast<char*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));\n",
     "    char* p = static_cast<char*>(heap_caps_malloc(n, MALLOC_CAP_8BIT));\n", {"L14"}),
    ("X13 the entries are not", ALLOC, "        void* p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);\n",
     "        void* p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_8BIT);\n", {"L14"}),
    ("X17 a store whose lookup failed is not there", BOOK, "        return provenAbsent(key);\n", "        return true;\n", {"L8", "L10"}),
    ("X18 nor is a contact count", BOOK, " != 0 && !provenAbsent(\"contacts\"))\n", " != 0 && prefs.isKey(\"contacts\"))\n", {"L8"}),
    ("X19 a record whose lookup failed is not told", BOOK, "if (!provenAbsent(r.key)) partial = true; ", "", {"L10"}),
    ("X20 a retry reads the types again", BOOK, "if (!has(StTypes)) take(", "if (true) take(", {"L16"}),
    ("X21 or the airlines", BOOK, "        if (!has(StOperators)) {\n", "        if (true) {\n", {"L16"}),
    ("X22 or the countries", BOOK, "if (!has(StCountries)) take(", "if (true) take(", {"L16"}),
    ("X23 a book that does not open is an empty one", BOOK, "    partial = !open && !provenAbsent(\"types\"); // any other failure to open it is not an empty one\n", "", {"L17"}),
    ("X24 a new board's book is a part missing", BOOK, "    partial = !open && !provenAbsent(\"types\");", "    partial = !open;", {"L17"}),
    ("X14 the leaderboard is sent with a part missing", MANAGER, " || !logbook.WholeInMemory())\n", ")\n", {"K1"}),
    ("X15 the page does not ask again", PAGE, "                    if (d.partial) {\n                        colLoaded = false;\n", "                    if (d.partial) {\n", {"K2"}),
    ("X16 a store is a map of Strings again", BOOK_H, "    Shelf<SeenStat> airports;", "    std::map<String, SeenStat> airports;", {"K3"}),
]

# The suite counts live here and nowhere else (lint_driver_counts.py): the run path and --control both read them.
BOOK_CHECKS = 17
TESTS = {"test_logbook": BOOK_CHECKS}   # test file -> its checks
WIRED = os.path.join("test", "host", "check_logbook_wired.py")


def red(output):
    return ({m.group(1) for m in re.finditer(r"^\s*FAIL\s+(L\d+)\s", output, re.M)}
            | {m.group(1) for m in re.finditer(r"^(K\d) .*: False$", output, re.M)})


def build_and_run(root, tmp, tag):
    """The test, built and run. Returns its output and the set of exit codes."""
    out, codes = "", set()
    for name in TESTS:
        exe = os.path.join(tmp, f"{name}_{tag}.exe")
        c = subprocess.run([CXX, *FLAGS, "-I" + os.path.join(ROOT, SHIM), "-I" + os.path.join(root, "src"), "-I" + os.path.join(root, "include"),
                            os.path.join(ROOT, "test", "host", name + ".cpp"), os.path.join(root, BOOK), "-o", exe],
                           capture_output=True, text=True)
        if c.returncode != 0:
            print(f"  RIG {tag}: {name} did not compile\n{c.stderr[-600:]}")
            raise sc.Rig()
        r = subprocess.run([exe], capture_output=True, text=True)
        out += r.stdout
        codes.add(r.returncode)
    return out, codes


def run_wired(root):
    r = subprocess.run([sys.executable, "-I", os.path.join(ROOT, WIRED), root], capture_output=True, text=True)
    return r.stdout, {r.returncode}


def main():
    tmp = tempfile.mkdtemp(prefix="lb-sab-")
    try:
        try:
            out, codes = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if codes != {0} or [int(n) for n in re.findall(r"(\d+) checks, 0 failures", out)] != list(TESTS.values()):
            print(f"  RIG: the unplanted test did not pass with {list(TESTS.values())} checks\n{out[-600:]}")
            return 2
        out, codes = run_wired(ROOT)
        if codes != {0}:
            print(f"  RIG: the unplanted wiring check did not pass (exit {codes})\n{out[-600:]}")
            return 2
        print("  control: " + ", ".join(f"{name} {n}" for name, n in TESTS.items()) + " checks, 0 failures; check_logbook_wired exit 0")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            for f in COPIED:
                os.makedirs(os.path.dirname(os.path.join(root, f)), exist_ok=True)
                shutil.copy(os.path.join(ROOT, f), os.path.join(root, f))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            out, codes = run_wired(root)
            if rel in COMPILED and not (want <= {"K3"}):
                try:
                    out2, codes2 = build_and_run(root, tmp, f"p{i}")
                except sc.Rig:
                    return 2
                out, codes = out + out2, codes | codes2
            if codes - {0, 1}:
                print(f"  RIG {label}: a check did not run (exit {sorted(codes)})")
                return 2
            got = red(out)
            ok = 1 in codes and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)})")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("LOGBOOK SABOTAGES AS PREDICTED" if bad == 0 else f"LOGBOOK SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_logbook": ("checks", BOOK_CHECKS), "check_logbook_wired.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        build_and_run(ROOT, td, "control")
        run_wired(ROOT)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

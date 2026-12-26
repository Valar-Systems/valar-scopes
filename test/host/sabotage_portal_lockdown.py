"""The setup-network lockdown's sabotages (REG_SETUP_MENU, v21; include/PortalLockdown.h).
Each plants ONE break into a COPY and requires the named checks to turn red exactly as predicted, no fewer and no more.
The tree is never touched: include/PortalLockdown.h's and include/WiFiManagerHelpers.h's sha256 are read before and
after, and a change is the RIG. Nothing is deleted: each plant is undone by writing the copy's original bytes back, and
the scratch directory is left where it is (its path is printed).

  test_portal_lockdown (24 checks), planted in a copy of PortalLockdown.h:
  P1-P5  one path dropped from kRefused         -> that path's T (T1..T5) and T24
  P6     a case-insensitive compare             -> T18 (/UPDATE)
  P7     a prefix compare                       -> T17 T19 T20 T21 (/update/ /u2 /info2 /erase?x=1)
  P8     Refused() never true                   -> T1-T5
  check_portal_lockdown.py (L1-L6), planted in a copy of include/ + src/:
  PL1    a second setWebServerCallback          -> L1
  PL2    the kRefused loop moved above the callback -> L2
  PL3    a P4-style hook above the refusal      -> L3
  PL4    the menu gains "info"                  -> L4
  PL5    the handler gains an upload function   -> L5
  PL6    one word of the copy's last line changed -> L6

    python -I sabotage_portal_lockdown.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise,
                                                                          2 rig
"""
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
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "PortalLockdown.h")
HELPERS = os.path.join("include", "WiFiManagerHelpers.h")
TEST = os.path.join("test", "host", "test_portal_lockdown.cpp")
LINT = os.path.join("test", "host", "check_portal_lockdown.py")
TEST_COUNT = 24

LIST = 'constexpr const char* kRefused[] = { "/update", "/u", "/erase", "/info", "/restart" };'
CMP = "        if (std::strcmp(path, kRefused[i]) == 0) return true;\n"


def drop(path):
    rest = [p for p in ("/update", "/u", "/erase", "/info", "/restart") if p != path]
    return "constexpr const char* kRefused[] = { " + ", ".join(f'"{p}"' for p in rest) + " };"


# (label, [(old, new)], the T ids that must go red)
TEST_PLANTS = [
    ("P1 /update dropped", [(LIST, drop("/update"))], {"T1", "T24"}),
    ("P2 /u dropped", [(LIST, drop("/u"))], {"T2", "T24"}),
    ("P3 /erase dropped", [(LIST, drop("/erase"))], {"T3", "T24"}),
    ("P4 /info dropped", [(LIST, drop("/info"))], {"T4", "T24"}),
    ("P5 /restart dropped", [(LIST, drop("/restart"))], {"T5", "T24"}),
    ("P6 a case-insensitive compare",
     [(CMP, "        {\n"
            "            const char* a = path;\n"
            "            const char* b = kRefused[i];\n"
            "            while (*a && *b && (*a | 32) == (*b | 32)) { ++a; ++b; }\n"
            "            if (*a == 0 && *b == 0) return true;\n"
            "        }\n")], {"T18"}),
    ("P7 a prefix compare",
     [(CMP, "        if (std::strncmp(path, kRefused[i], std::strlen(kRefused[i])) == 0) return true;\n")],
     {"T17", "T19", "T20", "T21"}),
    ("P8 Refused() never true", [(CMP, "        if (std::strcmp(path, kRefused[i]) == 0) return false;\n")],
     {"T1", "T2", "T3", "T4", "T5"}),
]

LOOP = ('            for (const char* p : portallock::kRefused)\n'
        '                wmp->server->on(p, HTTP_ANY, [wmp]() { wmp->server->send(404, "text/plain", "Not found"); });\n')
LOOP_NOTE = ('            // v21 (PortalLockdown.h): a 404 for each refused route, registered HERE because WiFiManager runs this\n'
             '            // callback before it registers its own routes, and the core takes the first handler that matches.\n'
             '            // No upload function: canUpload() is false, so not one byte of a POST /u reaches the library. (The\n'
             '            // middleware below cannot do this: the core has parsed the upload before any middleware runs.)\n')
CB_OPEN = '        WiFiManager* const wmp = &wm;\n        wm.setWebServerCallback([wmp]() {\n'
REFUSE = '                if (portallock::Refused(path.c_str())) {\n'
HANDLER = '[wmp]() { wmp->server->send(404, "text/plain", "Not found"); });'

LINT_PLANTS = [
    ("PL1 a second setWebServerCallback",
     [("        TimePortalRequests(wm);\n", "        TimePortalRequests(wm);\n        wm.setWebServerCallback([]() {});\n")],
     {"L1"}),
    ("PL2 the loop moved above the callback",
     [(LOOP_NOTE + LOOP, ""),
      (CB_OPEN, '        WiFiManager* const wmp = &wm;\n'
                '        for (const char* p : portallock::kRefused)\n'
                '            wmp->server->on(p, HTTP_ANY, [wmp]() { wmp->server->send(404, "text/plain", "Not found"); });\n'
                '        wm.setWebServerCallback([wmp]() {\n')],
     {"L2"}),
    ("PL3 a P4-style hook above the refusal",
     [(REFUSE, '                if constexpr (variant::WIFI_CREDS_ON_HOST) { if (path == "/erase") '
               'factoryreset::Perform(factoryreset::Tier::Wifi, [wmp]() { wmp->resetSettings(); }); }\n' + REFUSE)],
     {"L3"}),
    ("PL4 the menu gains \"info\"",
     [('        const char* kSetupMenu[] = { "custom", "wifi" };\n        wm.setMenu(kSetupMenu, 2);\n',
       '        const char* kSetupMenu[] = { "custom", "wifi", "info" };\n        wm.setMenu(kSetupMenu, 3);\n')],
     {"L4"}),
    ("PL5 the handler gains an upload function",
     [(HANDLER, '[wmp]() { wmp->server->send(404, "text/plain", "Not found"); }, []() {});')], {"L5"}),
    ("PL6 one word of the copy's last line changed",
     [('the password is the usual reason. )"', 'the password is the common reason. )"')], {"L6"}),
]


def shas():
    return {rel: hashlib.sha256(open(os.path.join(ROOT, rel), "rb").read()).hexdigest() for rel in (HEADER, HELPERS)}


def plant(text, edits, label):
    out = text
    for old, new in edits:
        n = out.count(old)
        if n != 1:
            print(f"  RIG {label}: the anchor occurs {n} times: {old[:60]!r}")
            raise sc.Rig()
        out = out.replace(old, new)
    if out == text:
        print(f"  RIG {label}: the plant did not change the text")
        raise sc.Rig()
    return out


def write_and_prove(path, text):
    open(path, "wb").write(text.encode("utf-8"))
    if open(path, "rb").read().decode("utf-8") != text:
        print(f"  RIG: {path} does not read back as written")
        raise sc.Rig()


def build_and_run(root, tag):
    exe = os.path.join(root, f"t_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, os.path.join(root, TEST), "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe], capture_output=True, text=True)


def run_lint(root):
    return subprocess.run([sys.executable, "-I", "-B", os.path.join(ROOT, LINT), root], capture_output=True, text=True)


def test_red(out):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+(T\d+)\s", out, re.M)}


def lint_red(out):
    return {m.group(1) for m in re.finditer(r"^(L\d) .*: False$", out, re.M)}


def scratch():
    """A copy of what the plants touch: the test + header for the T plants, include/ + src/ for the lint (L1 reads
    both trees). Left in place afterwards; nothing is deleted."""
    tmp = tempfile.mkdtemp(prefix="portal-lockdown-sab-")
    os.makedirs(os.path.join(tmp, "test", "host"))
    shutil.copy(os.path.join(ROOT, TEST), os.path.join(tmp, TEST))
    shutil.copytree(os.path.join(ROOT, "include"), os.path.join(tmp, "include"))
    shutil.copytree(os.path.join(ROOT, "src"), os.path.join(tmp, "src"))
    return tmp


def main():
    before = shas()
    try:
        tmp = scratch()
        print(f"  scratch (left in place): {tmp}")
        r0 = build_and_run(tmp, "control")
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        w0 = run_lint(tmp)
        if w0.returncode != 0:
            print(f"  RIG: the unplanted wiring check did not pass (exit {w0.returncode})\n{w0.stdout[-600:]}")
            return 2
        print(f"  control: test_portal_lockdown {TEST_COUNT} checks, 0 failures; check_portal_lockdown exit 0")
        bad = 0
        for i, (label, edits, want) in enumerate(TEST_PLANTS):
            target = os.path.join(tmp, HEADER)
            original = open(target, "rb").read().decode("utf-8")
            write_and_prove(target, plant(original, edits, label))
            r = build_and_run(tmp, f"p{i}")
            write_and_prove(target, original)
            if r.returncode >= 2:
                print(f"  RIG {label}: the planted test did not run (exit {r.returncode})")
                return 2
            got = test_red(r.stdout)
            ok = r.returncode == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
            bad += 0 if ok else 1
        for label, edits, want in LINT_PLANTS:
            target = os.path.join(tmp, HELPERS)
            original = open(target, "rb").read().decode("utf-8")
            write_and_prove(target, plant(original, edits, label))
            r = run_lint(tmp)
            write_and_prove(target, original)
            if r.returncode >= 2:
                print(f"  RIG {label}: the wiring check could not read the planted copy (exit {r.returncode})")
                return 2
            got = lint_red(r.stdout)
            ok = r.returncode == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
            bad += 0 if ok else 1
    except sc.Rig:
        return 2
    if shas() != before:
        print("  RIG: a tree file's bytes changed during the run")
        return 2
    print("  the tree's PortalLockdown.h and WiFiManagerHelpers.h: the same bytes after as before")
    print("PORTAL LOCKDOWN SABOTAGES AS PREDICTED" if bad == 0 else f"PORTAL LOCKDOWN SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    header = sc.read(os.path.join(ROOT, HEADER))
    helpers = sc.read(os.path.join(ROOT, HELPERS))
    return ([(label, HEADER, header, old) for label, edits, _ in TEST_PLANTS for old, _ in edits]
            + [(label, HELPERS, helpers, old) for label, edits, _ in LINT_PLANTS for old, _ in edits])


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_portal_lockdown": ("checks", TEST_COUNT), "check_portal_lockdown.py": ("exit", 0)}


def control():
    tmp = scratch()
    try:
        build_and_run(tmp, "control")
    except sc.Rig:
        pass   # the recorder holds the suite that failed; control_mode grades it against the table
    run_lint(tmp)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

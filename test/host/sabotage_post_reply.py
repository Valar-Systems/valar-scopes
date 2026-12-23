"""test_post_reply.cpp's sabotages (src/HttpRequestManager.cpp, Post). Each plants ONE break into a COPY of the file and
requires exactly the named checks to turn red. The tree is never written. Nothing is deleted: the scratch directory is
left where it is (its path is printed).

  P1  Post reads with getString() again          -> T2 T4 T8-T12 T15 T16
  P2  a chunked reply isn't recognised           -> T3 T6 T11 T14
  P3  the Transfer-Encoding header isn't collected -> the same
  P4  a reply that was cut leaves the socket open  -> T9-T12 T15 T16
  P5  no limit on the whole time                 -> T10 T11
  P6  no limit on the size                       -> T12
  P7  an empty reply is waited for               -> T5
  P8  15 s of silence instead of 8               -> T8
  P9  a reply without an end mark always counts as whole -> T15 T16

    python -I sabotage_post_reply.py [<repo-root> <c++ compiler>]     exit 0 all as predicted, 1 otherwise, 2 the rig
"""
import os
import re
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
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-O1", "-static-libgcc", "-static-libstdc++"]

HTTP = os.path.join("src", "HttpRequestManager.cpp")
TEST = os.path.join(ROOT, "test", "host", "test_post_reply.cpp")
EXTRACT = os.path.join(ROOT, "test", "host", "extract_post_reply.py")
TEST_COUNT = 16

READ = "            whole = ReadMarkedReply(http.getStream(), chunked, declared, result.response);\n"
CHUNKED = 'indexOf("chunked") >= 0;'
MARKED = "        if (chunked || declared >= 0) {\n"
STALL = "constexpr uint32_t REPLY_STALL_MS = 8000;"
LOOP = "while (out.length() < MAX_REPLY && millis() - start < REPLY_TOTAL_MS && (c = body.read()) >= 0)"
CUT = "        if (!whole)\n"
UNPACK = {"T3", "T6", "T11", "T14"}

# (label, old, new, the checks that must go red)
PLANTS = [
    ("P1 getString() again", MARKED + READ, "        if (chunked || declared >= -1) {\n            result.response = http.getString();\n            whole = true;\n",
     {"T2", "T4", "T8", "T9", "T10", "T11", "T12", "T15", "T16"}),
    ("P2 chunked not recognised", CHUNKED, CHUNKED.replace("chunked", "packed"), UNPACK),
    ("P3 the header not collected", "    http.collectHeaders(kReplyHeaders, 1);\n", "    http.collectHeaders(kReplyHeaders, 0);\n", UNPACK),
    ("P4 a cut reply leaves the socket open", CUT, "        if (!whole && declared < -1)\n", {"T9", "T10", "T11", "T12", "T15", "T16"}),
    ("P5 no limit on the time", LOOP, LOOP.replace("millis() - start < REPLY_TOTAL_MS", "millis() >= start"), {"T10", "T11"}),
    ("P6 no limit on the size", LOOP, LOOP.replace("out.length() < MAX_REPLY && ", ""), {"T12"}),
    ("P7 an empty reply is waited for", MARKED, MARKED.replace(">= 0", "> 0"), {"T5"}),
    ("P8 15 s of silence", STALL, STALL.replace("8000", "15000"), {"T8"}),
    ("P9 without an end mark it always counts as whole", "            whole = !http.connected();", "            whole = true;", {"T15", "T16"}),
]


def build_and_run(tmp, text, tag):
    """The test over a copy of the file holding `text`."""
    root = os.path.join(tmp, tag)
    os.makedirs(os.path.join(root, "src"))
    with open(os.path.join(root, HTTP), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    c = subprocess.run([sys.executable, "-I", "-B", EXTRACT, root, os.path.join(root, "post_reply_real.inc")],
                       capture_output=True, text=True)
    exe = os.path.join(root, "test_post_reply.exe")
    if c.returncode == 0:
        c = subprocess.run([CXX, *FLAGS, "-I" + root, TEST, "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test could not be built\n{(c.stdout + c.stderr)[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe], capture_output=True, text=True)


def main():
    src = sc.read(os.path.join(ROOT, HTTP))
    tmp = tempfile.mkdtemp(prefix="post-reply-sab-")
    print(f"  scratch (left in place): {tmp}")
    try:
        r = build_and_run(tmp, src, "control")
        if r.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r.stdout[-600:]}")
            return 2
        print(f"  control: {TEST_COUNT} checks, 0 failures")
        bad = 0
        for label, old, new, want in PLANTS:
            if src.count(old) != 1 or old == new:
                print(f"  RIG {label}: the anchor occurs {src.count(old)} times")
                return 2
            r = build_and_run(tmp, src.replace(old, new), label.split()[0])
            got = set(re.findall(r"^\s*FAIL\s+(T\d+)\s", r.stdout, re.M))
            ok = r.returncode == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
            bad += not ok
    except sc.Rig:
        return 2
    if sc.read(os.path.join(ROOT, HTTP)) != src:
        print("  RIG: the tree's file changed during the run")
        return 2
    print("POST REPLY SABOTAGES AS PREDICTED" if bad == 0 else f"POST REPLY SABOTAGES: {bad} NOT AS PREDICTED")
    return 1 if bad else 0


def anchor_entries():
    src = sc.read(os.path.join(ROOT, HTTP))
    return [(label, HTTP, src, old) for label, old, _, _ in PLANTS]


CONTROL_TABLE = {"test_post_reply": ("checks", TEST_COUNT), "extract_post_reply.py": ("exit", 0)}


def control():
    try:
        build_and_run(tempfile.mkdtemp(prefix="post-reply-ctl-"), sc.read(os.path.join(ROOT, HTTP)), "control")
    except sc.Rig:
        pass   # the recorder holds the suite that failed; control_mode grades it against the table


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

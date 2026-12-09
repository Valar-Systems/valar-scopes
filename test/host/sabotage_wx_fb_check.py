"""The frame checker's two gaps and their follow-ups (docs/wx-device.md, "The checker's two gaps" and "The checker's
follow-ups", 2026-10-30): each plant breaks one rule in an IN-MEMORY copy of scripts/wx-fb-check.py, run as if it were
the real file (so it reads the real source), and the selftest must turn red in exactly the cases named. The fixture
plants write a moved COPY of the measured screen-dot fixture into a temporary directory and point the copy of the
checker at it. Neither the real checker nor the real fixture is written; their sha256 are compared before and after.
An unplanted run must pass first, or nothing here means anything.

    python -I test/host/sabotage_wx_fb_check.py      exit 0 = as predicted, 1 = not, 2 = rig

  S-hl-colour      every 0xF81F set apart by colour, not by geometry    -> exactly H2 and MR3a-d
  S-hl-off         the highlight not set apart at all                   -> exactly H1, H3, MR2a, MR2b and MR4
  S-hl-fixed       the tags' boxes as main had them before #883: one    -> exactly H3 (H3's red first; REG-BADGE-128
                   fixed box left of the aircraft, never placed            Correction 11)
  S-dot-anywhere   a dot's pixels set apart without the whole dot       -> exactly D2
  S-dot-slot       the checker's dots placed for SCREEN_COUNT, not - 1  -> exactly D1 (its first run, before the
                   fixture, turned nothing red: the miss stays on record)
  S-dot-slot'      the fixture's slot 2 moved 1 px                      -> exactly D1; its control, the copy unmoved,
                                                                           nothing red
  S-dot-silent     a dot-touched marker passed and not counted          -> exactly D1
  S-label-pass     a label-touched marker passed and not counted        -> exactly L1 and D2
  S-label-all      every weather neighbour read as a label's            -> exactly L2, "no outline, look A", "the old
                                                                           r=4 disc outline", and look B's twin
                                                                           "look B, no edge, weather across the outer
                                                                           ring" (2026-11-06)
  S-head-join-off  RP6 B's head: the ring-pixel join removed            -> exactly J1
  S-head-join-any  the join's colour test dropped (a ring position of   -> exactly J2
                   any colour bridges two pieces)
  The neighbour step and the keep-out (docs/wx-device.md, "The neighbour step and the frame checker"):
  S-read-off       a moved tag is not read                              -> exactly MR2a, MR2b and MR4
  S-read-any       a moved place accepted without reading it            -> exactly MR3a, MR3b, MR3c and MR5
  S-centre-any     every centre highlight_centres returns is used       -> exactly MR3b, and KR1 and KR2 (one circle
                                                                           is then counted several times)
  S-kr-off         KR-KO never red                                      -> exactly KR1
  S-kr-circle      a circle over the clock counted as tag ink           -> exactly KR2 and KR3
  S-kr-box         KR-KO's "exercised" by boxes, not by ink             -> exactly KR8
  And two small tables, run the same way: a capture run's exit code with each fixture missing or damaged (RUNS), and
  --glyphs against a font file and a version that differ (GLYPH_RUNS).
"""
import contextlib
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors pass (main's #506; docs/wx-device.md, "CI's anchors pass")

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CHECKER = os.path.join(ROOT, "scripts", "wx-fb-check.py")
FIXTURE = os.path.join(ROOT, "test", "host", "fixtures", "wx_screen_dots.json")

GLYPHS = os.path.join(ROOT, "test", "host", "fixtures", "glcd_glyphs.json")
CLOCK = os.path.join(ROOT, "test", "host", "fixtures", "wx_clock.json")

HL_BLOCK = ('                    if c == src["hl"]["colour"]:\n'
            '                        if centres is None: centres = highlight_centres(f, src)\n'
            '                        if in_highlight((x, y), centres, src):\n'
            '                            hl += 1; continue   # the NEAR/HIGH/FAST highlight, by its geometry (ruled 2026-10-30)\n'
            '                        if moved is None: moved = moved_tags(f, src, in_mask)\n'
            '                        if in_moved((x, y), moved):\n'
            '                            hl += 1; mv += 1; continue   # a tag the neighbour step moved, read whole where it is\n'
            '                        lost.append((x, y))\n')
FIXTURE_LINE = 'DOT_FIXTURE = os.path.join(ROOT, "test", "host", "fixtures", "wx_screen_dots.json")\n'
SABOTAGES = {
    "S-hl-colour": (["H2", "MR3a", "MR3b", "MR3c", "MR3d"], [(HL_BLOCK,
        '                    if c == src["hl"]["colour"]:\n'
        '                        hl += 1; continue   # SABOTAGE S-hl-colour: set apart by colour\n')]),
    "S-hl-off": (["H1", "H3", "MR2a", "MR2b", "MR4"], [(HL_BLOCK, "                    pass   # SABOTAGE S-hl-off\n")]),
    "S-hl-fixed": (["H3"], [("any(b[0] <= p[0] < b[2] and b[1] <= p[1] < b[3] for b in tag_boxes(q, src))",
                             "any(b[0] <= p[0] < b[2] and b[1] <= p[1] < b[3]   # SABOTAGE S-hl-fixed\n"
                             "                   for b in [(q[0] - 33, q[1] - 22, q[0] - 9, q[1] + 4)])")]),
    "S-dot-anywhere": (["D2"], [("        if all(at(f, *p) == c for p in s): out |= s\n",
                                 "        out |= {p for p in s if at(f, *p) == c}   # SABOTAGE S-dot-anywhere\n")]),
    "S-dot-slot": (["D1"], [("    shown, dots = len(in_carousel), []\n", "    shown, dots = count, []   # SABOTAGE S-dot-slot\n")]),
    "S-dot-silent": (["D1"], [('            if dot_wet: causes.append("screen dot")\n',
                               "            pass   # SABOTAGE S-dot-silent\n")]),
    "S-label-pass": (["L1", "D2"], [('            if wet: causes.append("label")\n',
                                     "            pass   # SABOTAGE S-label-pass\n")]),
    "S-label-all": (["L2", "look B, no edge, weather across the outer ring", "no outline, look A",
                     "the old r=4 disc outline"],
                    [('            if wet and not all(at(f, *p) in src["label"] for p in wet):\n',
                      "            if False:   # SABOTAGE S-label-all\n")]),
    "S-head-join-off": (["J1"], [("    comps = join_across_rings(f, head_pieces(hs), src)\n",
                                  "    comps = head_pieces(hs)   # SABOTAGE S-head-join-off\n")]),
    "S-head-join-any": (["J2"], [("        if at(f, *p) != col: continue\n",
                                  "        pass   # SABOTAGE S-head-join-any\n")]),
    "S-read-off": (["MR2a", "MR2b", "MR4"], [("                        if in_moved((x, y), moved):\n",
                                              "                        if False:   # SABOTAGE S-read-off\n")]),
    "S-read-any": (["MR3a", "MR3b", "MR3c", "MR5"],
                   [("            if ink <= lit and all(p in circles or (in_mask is not None and in_mask(*p)) for p in lit - ink):\n",
                     "            if True:   # SABOTAGE S-read-any\n")]),
    "S-centre-any": (["MR3b", "KR1", "KR2"],
                     [("            if all(v > got[o][0] for o in neighbours({q}) if o in got)}\n",
                       "            }   # SABOTAGE S-centre-any\n")]),
    "S-kr-off": (["KR1"], [('        if r["clock"] or r["dots"]:\n', "        if False:   # SABOTAGE S-kr-off\n")]),
    "S-kr-circle": (["KR2", "KR3"], [('at(f, *p) == h["colour"] and p not in circles and not masked(p)',
                                      'at(f, *p) == h["colour"] and not masked(p)')]),
    "S-kr-box": (["KR8"], [("        ex += all(tag_ink(word, bp_apply(p, row_box(q, 0, h), q[0])) & open_px\n",
                            "        ex += all(box_pixels(bp_apply(p, row_box(q, 0, h), q[0])) & (rects[\"clock\"] | rects[\"dots\"])"
                            "   # SABOTAGE S-kr-box\n")]),
}
# The fixture plants: (name, wanted red cases, slot-2 x shift). Shift 0 is the control: the same route, unmoved.
FIXTURE_PLANTS = [("S-dot-slot'", ["D1"], 1), ("S-dot-slot' control", [], 0)]


# A capture run's exit code: (name, the scene it grades, every tag at home, the fixture plant, the exit wanted). A plant is
# (the checker's constant, how the copy differs: missing, cut short, or this JSON instead): None is the real fixtures.
RUNS = [
    ("a frame the checker passes", "KR2", False, None, 0),
    ("a tag over the clock", "KR2", True, None, 5),
    ("the same frame, no glyph fixture", "KR2", True, ("GLYPH_FIXTURE", "missing"), 4),
    ("the same frame, the glyph fixture cut short", "KR2", True, ("GLYPH_FIXTURE", "cut"), 4),
    ("the same frame, no clock fixture", "KR2", True, ("CLOCK_FIXTURE", "missing"), 4),
    ("the same frame, the dots fixture without its key", "KR2", True, ("DOT_FIXTURE", {}), 4),
    ("the same frame, the dots fixture a list", "KR2", True, ("DOT_FIXTURE", []), 4),
]
# --glyphs against a glcdfont.h written from the fixture itself, so no .pio is needed: (name, a byte of the font changed,
# the version the fixture names, the exit wanted).
GLYPH_RUNS = [("the fixture's own bytes", False, None, 0), ("one byte of the font changed", True, None, 1),
              ("a fixture of another LovyanGFX", False, "0.0.0", 1)]
HITS_LINE = re.compile(r"^    hits = sorted\(glob\.glob\(.*\)\)\n", re.M)


def load(text):
    """The checker whose source is `text`, loaded as the real file but not run."""
    ns = {"__name__": "wxfb_sabotage", "__file__": CHECKER}
    exec(compile(text, CHECKER, "exec"), ns)
    return ns


def capture_runs(td):
    """RUNS: [(name, the exit code, the exit wanted, the last line printed)]."""
    out = []
    for i, (name, scene, home, what, want) in enumerate(RUNS):
        ns = load(sc.read(CHECKER))
        f = ns["scene_frame"](ns["load_source"](), scene, home=home, clock="12:34", dots=True)
        raw = os.path.join(td, f"run{i}.raw")
        with open(raw, "wb") as fh: fh.write(b"".join(bytes((c >> 8, c & 255)) for c in f))
        if what:
            path = os.path.join(td, f"run{i}.json")
            if what[1] == "cut":
                whole = open(ns[what[0]], "rb").read()
                with open(path, "wb") as fh: fh.write(whole[:len(whole) // 2])
            elif what[1] != "missing":
                with open(path, "w", encoding="utf-8") as fh: json.dump(what[1], fh)
            ns[what[0]] = path
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            try:
                rc = ns["main"](["wx-fb-check.py", "--look", "A", raw])
            except Exception as e:   # what a shell would see: a traceback, exit 1
                rc = 1
                print(f"uncaught {type(e).__name__}: {e}")
        out.append((name, rc, want, buf.getvalue().strip().splitlines()[-1]))
    return out


def glyph_runs(td):
    """GLYPH_RUNS: [(name, the exit code, the exit wanted, the last line printed)]."""
    out = []
    for i, (name, changed, version, want) in enumerate(GLYPH_RUNS):
        ns = load(sc.read(CHECKER))
        g, _ = ns["fixture_glyphs"]()
        table = [0] * (256 * 5)
        for ch, cols in g.items(): table[ord(ch) * 5: ord(ch) * 5 + 5] = cols
        if changed: table[ord("N") * 5] ^= 1
        font = os.path.join(td, f"glcdfont{i}.h")
        with open(font, "w", encoding="utf-8") as fh:
            fh.write("static const uint8_t font[] PROGMEM = {" + ", ".join(f"0x{v:02X}" for v in table) + "};\n")
        text, n = HITS_LINE.subn(lambda m: f"    hits = [{font!r}]   # the rig\'s font\n", sc.read(CHECKER))
        if n != 1: raise RuntimeError(f"GLYPH_RUNS: the font search occurs {n} times")
        ns = load(text)
        if version:
            d = json.load(open(GLYPHS, encoding="utf-8")); d["lovyangfx"] = version
            path = os.path.join(td, f"glyphs{i}.json")
            with open(path, "w", encoding="utf-8") as fh: json.dump(d, fh)
            ns["GLYPH_FIXTURE"] = path
        buf = io.StringIO()
        with contextlib.redirect_stdout(buf):
            rc = ns["main"](["wx-fb-check.py", "--glyphs"])
        out.append((name, rc, want, buf.getvalue().strip().splitlines()[-1]))
    return out


def sha(p):
    return hashlib.sha256(open(p, "rb").read()).hexdigest()


def red_cases(text):
    """Run the selftest of a checker whose source is `text`, as the real file; its exit and the labels of its red cases."""
    buf = io.StringIO()
    with contextlib.redirect_stdout(buf):
        ns = load(text)
        rc = ns["selftest"](ns["load_source"]())
    return rc, [m.group(1) for m in re.finditer(r"^  FAIL (.+?): ", buf.getvalue(), re.M)], buf.getvalue()


def short(label):
    """A case's name as the predictions use it: its code (H1, D2, ...) when it has one, else the whole label."""
    m = re.match(r"([HDLJ]\d|MR\d[a-d]?|KR\d) ", label)
    return m.group(1) if m else label


def plant(text, name, edits):
    for old, new in edits:
        if text.count(old) != 1:
            raise RuntimeError(f"{name}: the anchor occurs {text.count(old)} times")
        text = text.replace(old, new)
    return text


def main():
    files = (CHECKER, FIXTURE, GLYPHS, CLOCK)
    before = [sha(p) for p in files]
    src = sc.read(CHECKER)
    rc, reds, out = red_cases(src)
    if rc != 0 or reds or len(re.findall(r"^\s*ok\b", out, re.M)) != OK_COUNT:
        print(f"control (the real checker): the selftest is not green ({reds}) -- the rig is broken\n{out[-800:]}")
        return 2
    print("control (the real checker): the selftest passes")
    bad = 0
    runs = [(name, want, edits) for name, (want, edits) in SABOTAGES.items()]
    with tempfile.TemporaryDirectory() as td:
        for name, want, dx in FIXTURE_PLANTS:
            d = json.load(open(FIXTURE, encoding="utf-8"))
            d["dots"][2]["x"] += dx
            path = os.path.join(td, name.replace("'", "p").replace(" ", "-") + ".json")
            json.dump(d, open(path, "w", encoding="utf-8"))
            runs.append((name, want, [(FIXTURE_LINE, f"DOT_FIXTURE = {path!r}   # SABOTAGE {name}\n")]))
        for name, want, edits in runs:
            try:
                planted = plant(src, name, edits)
            except RuntimeError as e:
                print(f"  RIG {e}"); return 2
            assert planted != src, f"{name}: the sabotage did not apply"
            rc, reds, _ = red_cases(planted)
            got = sorted(short(r) for r in reds)
            ok = got == sorted(want) and rc == (1 if want else 0)
            bad += not ok
            print(f"  {'ok  ' if ok else 'FAIL'} {name}: red {got} (want {sorted(want)}), selftest exit {rc}")
        for what, rows in (("a capture run", capture_runs(td)), ("--glyphs", glyph_runs(td))):
            for name, rc, want, last in rows:
                bad += rc != want
                print(f"  {'ok  ' if rc == want else 'FAIL'} {what}, {name}: exit {rc} (want {want}) -- {last[:110]}")
    after = [sha(p) for p in files]
    print(f"real scripts/wx-fb-check.py and its three fixtures unchanged: {before == after} "
          f"({', '.join(v[:12] for v in after)})")
    print("WX FB CHECK SABOTAGES AS PREDICTED" if not bad and before == after else
          f"WX FB CHECK SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if not bad and before == after else 1


# --control (#510; docs/wx-device.md, "#510's --control"): this driver's unplanted run alone, its suite against
# its own count, nothing planted. OK_COUNT is the one place the count lives: main()'s unplanted run reads it too.
OK_COUNT = 50   # with the look-B no-edge case and the synthetic ungradable-ring case (2026-11-06), H3 (#883), and the
                # neighbour step's MR2a-MR5 and the keep-out's KR1-KR8
CONTROL_TABLE = {"wx-fb-check.py": ("ok", OK_COUNT)}


def control():
    subprocess.run([sys.executable, "-I", CHECKER, "--selftest"], capture_output=True, text=True)


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    text = sc.read(CHECKER)
    out = [(name, "scripts/wx-fb-check.py", text, a) for name, (_, edits) in SABOTAGES.items() for a, _ in edits]
    return out + [(name, "scripts/wx-fb-check.py", text, FIXTURE_LINE) for name, _, _ in FIXTURE_PLANTS]


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

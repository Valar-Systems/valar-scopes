"""Step B's sabotages so far (docs/blipscope-map-client-steps.md, step B; registered 2026-11-11, "the refusal's commit"):
two plants, each in a COPY of the tree, and each must turn red exactly CD4 in check_map_draw.py, no fewer and no more.

  S-CD-NOREFUSAL  CB10's #if / #error / #endif deleted from src/AircraftManager.h, the region kept: {CD4}
  S-CD-STEPC      `#define BLIPSCOPE_MAP_STEP_C 1` added to src/AircraftManager.cpp: {CD4}
  S-CB-SECONDPATH DrawAirports draws its code at x + 6 without radarbox::Airport: {CB8}
  S-CB-PINS       RING_LABEL_OUTER_INSET becomes 13 in src/AircraftManager.cpp: {CB8b}
  S-CB-PINVAL     MapPlaces.h's kDotsX0 becomes 100 while the drawers stay: {CB8b}
  S-CB-DOTCONST   ChromeBox.h's DOTS_ROW_FROM_BOTTOM becomes 17: {CB8b}
  S-CB-DOTFORM    ChromeBox.h's DotX loses its "- 1": {CB8b}
  S-CB-DOTOWN     DrawScreenIndicator states its own row again, the same number: {CB8b}
The wiring's (registered 2026-11-12, "The wiring: registered before its code"):
  S-CD-NVS        a Preferences write planted in DrawMapBase's draw region: {CD1}
  S-CD-PRINTNAME  a town's label printed in DrawMapBase's draw region: {CD2}
  S-CD-VIEW       DrawMapBase's view.rLat filled from radLat, not viewRadLat: {CD3}
  S-CD-NOSPIRAM   MapAlloc's MALLOC_CAP_SPIRAM dropped: {CD5}
  S-CD-NOGEN      the arrival's ++mapAirportsGen removed (its Changed call kept): {CD6}
  S-CD-CULL       MapAirportBoxes' strip threshold 0.55f becomes 0.5f: {CD7}
The map bench's (registered 2026-11-12, "The mapbench env"):
  S-CB-BENCHLEAK  a `#ifdef MAP_BENCH` block planted outside every bench region in AircraftManager.cpp: {CB-B1}
  S-CB-BENCHPRINT a print of `lat` planted in RecordFrameUs's bench region (not inside a draw region): {CB-B2}
Step C's (registered 2026-11-12, "Step C: the wedge's green added to the map"), one per CD8 guard:
  S-CD8-BLENDOUT  the weather's wxsweeplut::Blend( call in DrawSweepOverWeather becomes mapsweep::Blend( (P5 1b:
                  a call of the Table overload outside DrawSweepOverMap): {CD8} (a)
  S-CD8-NOGATE    step C's gate deleted from DrawSweepOverWeather: {CD8} (b)
  S-CD8-EARLY     mapFrameDrawn set true in DrawMapBase's draw region before the copy, a second set: {CD8} (c)
  S-CD8-NOCLEAR   DrawWeatherUnder's clear of mapFrameDrawn deleted: {CD8} (d)
  S-CD8-STALE     the code source reads wxPixels without withWx (a stale crop's codes under the map): {CD8} (e)
Step C's scope addition (registered 2026-11-15, "airportsGen moves only when the airports CONTENT changes"), one per
CD6b clause:
  S-CD-NOHASH     the clear's reset of mapAirportsHeld deleted: {CD6b}
  S-CD-UNCOND     the arrival's bump made unconditional again (the Changed call kept): {CD6b}
  S-CD-BOOTINIT   mapAirportsHeld declared with an initializer, {0}: {CD6b}
Step D's (registered 2026-11-18, "Step D's other half" (b), (d), (e) and D5), one per row:
  S-DW1           p.putString("map-layer", "false") planted in a copy of src/Logbook.cpp: {DW1}
  S-DH1           a hand-written map-layer box literal planted in the page: {DH1}
  S-D5            TrySaveParam("map-terrain") moved outside the map's gate: {D5}
  S-E3            mapLayerOn removed from MapEnabled()'s return: {E3}
  S-D5-INC        MapSettingsHtml.h #included outside the map's gate: {D5}
  Each is graded AS PREDICTED only when the red set PARSED from the check's output equals its frozen set, so a FAIL
  regex that could not read a "CB-B" row would turn these plants off-prediction, never silently green.

And three controls of the instrument's own direction (registered with L1's fix; none is a {CD4}-set plant):
  R-CD-RAWOK      a raw-string file added under include/: exit 0, all SOURCE_CHECKS pass (L1's input now reads clean)
  R-CD-CRASH      a raw string added to src/AircraftManager.h after CB10's region, which strip() still parses: exit 2,
                  "RIG: ...", never 1
  R-CD-DECODE     a file of undecodable bytes added under include/: exit 2, "RIG: ...", never 1

Method: include/, src/, platformio.ini and the text files under tools/ are copied into a temporary tree with the repo's
own layout (no git: this also runs under WSL in a worktree, where git cannot follow the worktree). The plant goes into
the copy only, after asserting its anchor occurs exactly once and that the copy changed. The real files' sha256 are
compared before and after. The unplanted copy runs first, as the control.
    python -I test/host/sabotage_map_draw.py [--anchors | --control]   exit 0 = as predicted, 1 = not, 2 = the rig"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CHECK = os.path.join(ROOT, "test", "host", "check_map_draw.py")
AMH = os.path.join("src", "AircraftManager.h")
AMCPP = os.path.join("src", "AircraftManager.cpp")
PY = sys.executable
TOOL_EXTS = (".sh", ".ini", ".py", ".mjs", ".js", ".json")

REFUSAL = ("#if defined(BLIPSCOPE_MAP_FETCH) && !defined(WX_LOOK_AB) && !defined(BLIPSCOPE_MAP_STEP_C)\n"
           "#error \"step B draws the map without step C: the sweep erases it. Land step C before WX_LAYER_SHIPS ships.\"\n"
           "#endif\n")
STEPC_AT = '#include "MapLayer.h"       // maplayer::Load: the gate (CRC and format section 8), run on the fetch task\n'

PLACES = os.path.join("include", "MapPlaces.h")
CHROME = os.path.join("include", "ChromeBox.h")
LOGBOOK = os.path.join("src", "Logbook.cpp")
CWS = os.path.join("src", "ConfigurationWebServer.cpp")
MAP_GATE_LINE = "#if defined(FEATURE_CLOUD_FEED) && defined(WX_LAYER_SHIPS) && !defined(BLIPSCOPE_WEB_RENDERER)"
SOURCE_CHECKS = 19   # CD4, CB8, CB8b, CD1-CD3, CD5, CD6, CD6b, CD7, CB-B1, CB-B2, CD8, step D's DW1, DH1, D5, E3, D4's D4C, D4B: the one
                     # place the count lives
ARRIVAL_BUMP_AT = ("                if (mapairports::Changed(mapAirportsHeld, apHash)) ++mapAirportsGen;   // CD6, CD6b: only "
                   "on a change\n")
MAPBASE_AT = "    k.airportsGen = mapAirportsGen;\n"   # a line in DrawMapBase's draw region
BENCH_TICK_AT = "    MapBenchTick();   // after every [health] line of this interval: the next phase starts on a clean tick\n"

SABOTAGES = {
    "S-CD-NOREFUSAL": (AMH, [(REFUSAL, "")], {"CD4"}),
    "S-CD-STEPC": (AMCPP, [(STEPC_AT, STEPC_AT + "#define BLIPSCOPE_MAP_STEP_C 1\n")], {"CD4"}),
    # CB8: DrawAirports draws its code at x + 6 without the helper.
    "S-CB-SECONDPATH": (AMCPP, [("        backbuffer.drawString(code, codeBox.x0, codeBox.y0);\n",
                                 "        backbuffer.drawString(code, x + 6, y - 3);\n")], {"CB8"}),
    # CB8b: a drawer's constant moves (the expression's value changes)...
    "S-CB-PINS": (AMCPP, [("static constexpr int RING_LABEL_OUTER_INSET = 14;",
                           "static constexpr int RING_LABEL_OUTER_INSET = 13;")], {"CB8b"}),
    # ...and a value the names use moves while the drawers stay (no C++ row sees it: places_plants.py read 0).
    "S-CB-PINVAL": (PLACES, [("constexpr int kDotsX0 = 99;", "constexpr int kDotsX0 = 100;")], {"CB8b"}),
    # ...and the dots' one definition (ChromeBox.h): its constant, its formula, and the drawer going round it.
    "S-CB-DOTCONST": (CHROME, [("constexpr int DOTS_ROW_FROM_BOTTOM = 16;", "constexpr int DOTS_ROW_FROM_BOTTOM = 17;")],
                      {"CB8b"}),
    "S-CB-DOTFORM": (CHROME, [("return screenSize / 2 - (shown - 1) * (DOT_PITCH / 2) + slot * DOT_PITCH;",
                               "return screenSize / 2 - shown * (DOT_PITCH / 2) + slot * DOT_PITCH;")], {"CB8b"}),
    "S-CB-DOTOWN": (AMCPP, [("    const int y = chromebox::DotsRowY(SCREEN_SIZE);\n", "    const int y = SCREEN_SIZE - 16;\n")],
                    {"CB8b"}),
    # The wiring's six (CD1-CD3, CD5-CD7), one row each.
    "S-CD-NVS": (AMCPP, [(MAPBASE_AT, MAPBASE_AT + '    { Preferences mapPrefs; mapPrefs.putUInt("mapgen", mapAirportsGen); }\n')],
                 {"CD1"}),
    "S-CD-PRINTNAME": (AMCPP, [(MAPBASE_AT, MAPBASE_AT + '    if (mapDraw.nPlaced > 0) Serial.printf("[map] %s\\n", '
                                                         'mapDraw.places->t[mapDraw.placed[0].town].label);\n')], {"CD2"}),
    "S-CD-VIEW": (AMCPP, [("    k.view.rLat = viewRadLat;\n", "    k.view.rLat = radLat;\n")], {"CD3"}),
    "S-CD-NOSPIRAM": (AMCPP, [("    return heap_caps_aligned_alloc(8, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);",
                               "    return heap_caps_aligned_alloc(8, bytes, MALLOC_CAP_8BIT);")], {"CD5"}),
    "S-CD-NOGEN": (AMCPP, [(ARRIVAL_BUMP_AT, "                (void)mapairports::Changed(mapAirportsHeld, apHash);   // the "
                                             "plant: no bump\n")], {"CD6"}),
    "S-CD-CULL": (AMCPP, [("        const bool wide = viewRadLat > 0.55f;   // CD7: DrawAirports' strip threshold\n",
                           "        const bool wide = viewRadLat > 0.5f;   // CD7: DrawAirports' strip threshold\n")], {"CD7"}),
    # The map bench's two (CB-B1, CB-B2).
    "S-CB-BENCHLEAK": (AMCPP, [('// THE MAP BENCH END\n#include "PollCadence.h"',
                                '// THE MAP BENCH END\n#ifdef MAP_BENCH\n#endif\n#include "PollCadence.h"')], {"CB-B1"}),
    "S-CB-BENCHPRINT": (AMCPP, [(BENCH_TICK_AT, BENCH_TICK_AT + '    Serial.printf("[map-bench] %f\\n", lat);\n')],
                        {"CB-B2"}),
    # Step C's five (CD8 (a)-(e)), one guard each.
    "S-CD8-BLENDOUT": (AMCPP, [("    const uint32_t blended = wxsweeplut::Blend(\n",
                               "    const uint32_t blended = mapsweep::Blend(\n")], {"CD8"}),
    "S-CD8-NOGATE": (AMCPP, [("    if (mapFrameDrawn) return DrawSweepOverMap(canvas, cx, cy, radius, angle);   "
                             "// step C: the map's frame (S7)\n", "")], {"CD8"}),
    "S-CD8-EARLY": (AMCPP, [(MAPBASE_AT, MAPBASE_AT + "    mapFrameDrawn = true;\n")], {"CD8"}),
    "S-CD8-NOCLEAR": (AMCPP, [("    mapFrameDrawn = false;   // step C: nothing of the map is on this frame until "
                              "DrawMapBase copies it\n", "")], {"CD8"}),
    "S-CD8-STALE": (AMCPP, [("{ return withWx ? wxPixels[(size_t)y * SCREEN_SIZE + x] : 0; });",
                            "{ return wxPixels[(size_t)y * SCREEN_SIZE + x]; });")], {"CD8"}),
    # Step C's scope addition (airportsGen moves only on a content change), one per CD6b clause.
    "S-CD-NOHASH": (AMCPP, [("        mapAirportsHeld.h = mapairports::kEmptyHash;   // CD6b: the list is empty again, so an "
                             "empty arrival is no change\n", "")], {"CD6b"}),
    "S-CD-UNCOND": (AMCPP, [(ARRIVAL_BUMP_AT, "                (void)mapairports::Changed(mapAirportsHeld, apHash);\n"
                                              "                ++mapAirportsGen;   // the plant: unconditional again\n")],
                    {"CD6b"}),
    "S-CD-BOOTINIT": (AMH, [("    mapairports::Held mapAirportsHeld;\n", "    mapairports::Held mapAirportsHeld{0};\n")],
                      {"CD6b"}),
    # Step D's (docs/blipscope-map-client-steps.md, "Step D's other half" (b), (d), (e) and D5), one per row.
    "S-DW1": (LOGBOOK, [('#include "Logbook.h"\n',
                         '#include "Logbook.h"\nstatic void PlantMapLayer(Preferences& p) { p.putString("map-layer", "false"); }\n')],
              {"DW1"}),
    "S-DH1": (CWS, [('#include "MapSettingsHtml.h"',
                     'static const char* kPlantBox = "<input name=\\"map-layer\\" type=\\"checkbox\\">";\n'
                     '#include "MapSettingsHtml.h"')], {"DH1"}),
    "S-D5": (CWS, [('        TrySaveParam("map-terrain");\n', ''),
                   ('        TrySaveParam("wx-look");', '        TrySaveParam("map-terrain");\n        TrySaveParam("wx-look");')],
             {"D5"}),
    "S-E3": (AMCPP, [("    return mapLayerOn && useCloudSource", "    return useCloudSource")], {"E3"}),
    # D4 (the owner, 2026-11-25, "clamp: map only"): a build WITHOUT the map would show the 100-mile line.
    # D4 FORM B: the gate dropped from DrawMapBase's early return
    "S-D4B-WIRE": (AMCPP, [("        !mapquery::MapDrawsInView(viewRadLat * 111.0)) return false;\n",
                            "        false) return false;   // SABOTAGE S-D4B-WIRE\n")], {"D4B"}),
    "S-D4C": (CWS, [('                if (var == "MAPCOVERS")      return "";   // no map in this build, so no line about it\n',
                    '                if (var == "MAPCOVERS")      return "The map covers up to 100 miles.";   // SABOTAGE S-D4C\n')],
              {"D4C"}),
    # D5's header exemption (ruled 2026-11-19 ~02:08Z): the exempt header #included OUTSIDE its own gate.
    "S-D5-INC": (CWS, [(MAP_GATE_LINE + '\n#include "MapSettingsHtml.h"', '#include "MapSettingsHtml.h"\n' + MAP_GATE_LINE)],
                 {"D5"}),
}

# The instrument's two directions (registered with L1's fix): none is a {CD4}-set plant. Each runs in its own copy and is
# graded on its exit code and output. ("add", path, bytes) writes a new file; ("edit", path, old, new) edits one.
RAW = b'static const char* const kRaw = R"RAW(\nline one\nline two\n)RAW";\n'
CB10_END = REFUSAL + "// THE MAP DRAW END\n"   # CB10's region end: unique, now the header holds four draw regions
CONTROLS = {
    "R-CD-RAWOK": (("add", os.path.join("include", "zz_rawok.h"), RAW), 0, f"{SOURCE_CHECKS} checks, 0 failures"),
    "R-CD-CRASH": (("edit", AMH, CB10_END, CB10_END + RAW.decode("utf-8")), 2, "RIG: "),
    "R-CD-DECODE": (("add", os.path.join("include", "zz_badbyte.h"), b"// \xff\xfe\n"), 2, "RIG: "),
}


def sha(p):
    return hashlib.sha256(open(p, "rb").read()).hexdigest()


def copy_tree(dst):
    for top in ("include", "src"):
        shutil.copytree(os.path.join(ROOT, top), os.path.join(dst, top))
    shutil.copy2(os.path.join(ROOT, "platformio.ini"), os.path.join(dst, "platformio.ini"))
    for d, dirs, names in os.walk(os.path.join(ROOT, "tools")):
        dirs[:] = [x for x in dirs if x not in ("node_modules", ".git")]
        for n in names:
            if n.endswith(TOOL_EXTS):
                src = os.path.join(d, n)
                out = os.path.join(dst, os.path.relpath(src, ROOT))
                os.makedirs(os.path.dirname(out), exist_ok=True)
                shutil.copy2(src, out)


def make_tree(td, tag, target=None, edits=()):
    tree = os.path.join(td, tag)
    copy_tree(tree)
    if target:
        p = os.path.join(tree, target)
        src = open(p, "rb").read().decode("utf-8").replace("\r\n", "\n")
        out = src
        for old, new in edits:
            assert out.count(old) == 1, f"{tag}: the anchor occurs {out.count(old)} times, need exactly 1"
            out = out.replace(old, new)
        assert out != src, f"{tag}: the sabotage did not apply"
        open(p, "w", encoding="utf-8", newline="\n").write(out)
    return tree


def run_check(tree):
    """(red row names, None) or (None, why)."""
    c = subprocess.run([PY, "-I", CHECK, tree], capture_output=True, text=True)
    m = sc.COUNT.search(c.stdout)
    if c.returncode not in (0, 1) or not m or int(m.group(1)) != SOURCE_CHECKS:
        return None, f"the check did not run as {SOURCE_CHECKS} row(s) (exit {c.returncode})\n" + c.stdout + c.stderr
    return {mm.group(1) for mm in re.finditer(r"^\s*FAIL\s+([A-Za-z][\w-]*):", c.stdout, re.M)}, None


def control_tree(td, tag, spec):
    """A copy with one control's input applied, asserted before anything reads it."""
    tree = make_tree(td, tag)
    kind, rel = spec[0], spec[1]
    p = os.path.join(tree, rel)
    if kind == "add":
        assert not os.path.exists(p), f"{tag}: {rel} already exists in the copy"
        open(p, "wb").write(spec[2])
        assert open(p, "rb").read() == spec[2], f"{tag}: the planted file does not hold its bytes"
    else:
        old, new = spec[2], spec[3]
        src = open(p, "rb").read().decode("utf-8").replace("\r\n", "\n")
        assert src.count(old) == 1, f"{tag}: the anchor occurs {src.count(old)} times, need exactly 1"
        out = src.replace(old, new)
        assert out != src, f"{tag}: the control did not apply"
        open(p, "w", encoding="utf-8", newline="\n").write(out)
    return tree


def run_raw(tree):
    c = subprocess.run([PY, "-I", CHECK, tree], capture_output=True, text=True)
    return c.returncode, c.stdout + c.stderr


def real_files():
    return [os.path.join(ROOT, p) for p in (AMH, AMCPP, PLACES, CHROME)]


def main():
    before = [sha(p) for p in real_files()]
    rigs = sc.Rigs()
    ok = True
    with tempfile.TemporaryDirectory() as td:
        red, why = run_check(make_tree(td, "control"))
        if why or red:
            print(f"CONTROL (the real files): not clean -- the rig. {why or ''} red {sorted(red or [])}")
            return 2
        print(f"control (the real files): {SOURCE_CHECKS} check(s), all pass")
        for i, (name, (target, edits, want)) in enumerate(SABOTAGES.items()):
            def one():
                red, why = run_check(make_tree(td, f"s{i}", target, edits))
                if why:
                    print(f"{name}: {why}")
                    raise sc.Rig()
                return red
            red = rigs.run(name, one)
            if red is None:
                ok = False
                continue
            good = red == want
            extra, missing = sorted(red - want), sorted(want - red)
            print(f"{name}: {len(red)} red (want {len(want)}); extra {extra or 'none'}; missing {missing or 'none'}"
                  f" -> {'AS PREDICTED' if good else 'OFF-PREDICTION'}")
            ok &= good
        print(f"MAP DRAW SABOTAGES ({len(SABOTAGES)}) AS PREDICTED" if ok else "MAP DRAW SABOTAGES: NOT AS PREDICTED")
        cok = True
        for j, (name, (spec, want_rc, want_text)) in enumerate(CONTROLS.items()):
            rc, out = run_raw(control_tree(td, f"c{j}", spec))
            first = out.strip().splitlines()[-1] if want_rc == 0 and out.strip() else out.strip()
            good = rc == want_rc and (want_text in out if want_rc == 0 else out.lstrip().startswith(want_text))
            print(f"{name}: exit {rc} (want {want_rc}); {first[:100]!r} -> {'AS PREDICTED' if good else 'OFF-PREDICTION'}")
            cok &= good
        print(f"MAP DRAW CONTROLS ({len(CONTROLS)}) AS PREDICTED" if cok else "MAP DRAW CONTROLS: NOT AS PREDICTED")
        ok &= cok
    same = before == [sha(p) for p in real_files()]
    print(f"real files unchanged: {same}")
    return rigs.close(0 if ok and same else 1)


# --control: the unplanted run alone, against this table. SOURCE_CHECKS (defined above) is the one place the count
# lives. The entry is a ("line", text) DERIVED from it, not a ("checks", n) count (W9's first run, ruled fix (A)): the
# exact line still carries the count and "0 failures", with exit 0.
CONTROL_TABLE = {"check_map_draw.py": ("line", f"{SOURCE_CHECKS} checks, 0 failures")}


def control():
    with tempfile.TemporaryDirectory() as td:
        run_check(make_tree(td, "control"))


def anchor_entries():
    """Every plant's anchor in the real files, for run.sh's --anchors pass (no plant runs)."""
    out = []
    for name, (target, edits, _) in SABOTAGES.items():
        text = sc.read(os.path.join(ROOT, target))
        for old, _ in edits:
            out.append((name, target, text, old))
    for name, (spec, _, _) in CONTROLS.items():
        if spec[0] == "edit":
            out.append((name, spec[1], sc.read(os.path.join(ROOT, spec[1])), spec[2]))
    return out


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

"""The auto card's sabotages (#427: include/AutoCard.h and its wiring in src/AircraftManager.cpp). Each plants ONE break
into a copy and requires the named checks to turn red, no fewer and no more. The tree itself is never touched. X1 (the
switch's default) is graded by test_autocard_settings.cpp and is not planted here.

    python -I sabotage_autocard.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise, 2 rig

With no arguments the root is this file's own repo and the compiler is $CXX, as in sabotage_picture_age.py (run.sh's
--anchors and --control passes run every driver that way). An explicit pair is still honoured.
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
FLAGS = ["-std=c++11", "-Wall", "-Wextra", "-Werror", "-O1", "-static-libgcc", "-static-libstdc++"]

HEADER = os.path.join("include", "AutoCard.h")
AGE = os.path.join("include", "PictureAge.h")   # the test asks the age rule itself (AG4)
CAPTION = os.path.join("include", "PhotoCaption.h")   # ... and the photo's caption (PC1 to PC6)
HEADERS = (HEADER, AGE, CAPTION)                # what test_autocard.cpp includes
SOURCE = os.path.join("src", "AircraftManager.cpp")
PAGE = os.path.join("src", "ConfigurationWebServer.cpp")
README = "README.md"
# every file check_autocard_open.py reads, so a planted copy can be checked on its own
FEED = os.path.join("src", "CloudFeed.cpp")
ALLOC = os.path.join("include", "PsramAllocator.h")   # S19: the radar's lists
READS = [SOURCE, FEED, PAGE, HEADER, ALLOC, README, os.path.join("docs", "autocard.md"), os.path.join("proxy", "photos", "manifest.json"),
         os.path.join("proxy", "src", "photolicense.ts"), os.path.join("proxy", "src", "enrich.ts")]
TEST = os.path.join("test", "host", "test_autocard.cpp")
CHECK = os.path.join("test", "host", "check_autocard_open.py")
TEST_COUNT = 72

GAP = "    if (g.haveLastCard && Recent(g.nowMs, g.lastCardEndMs, GAP_MS)) return none;\n"
RECENT = "    return d > -(int32_t)limit && d < (int32_t)limit;\n"
TOUCHED = "    if (o.touched) return false;\n"
SKIPS = "        if (c[i].onGround || c[i].firedThisPass || c[i].tooOld) continue;\n"
OPENS = "    tracked.autoCardFired = true;   // once per pass\n"
SPARES = "    if (inDetail && !(autoCardOpen && !autoCard.touched) &&\n"
ASKS = "                     !PictureFreshForAlert(kv.second), AutoCardPhoto(kv.first, kv.second)};"
LINE = "    if (g.staleLine) return none;\n"
CLOUD = "    if (!g.cloudSource) return none;\n"
ASKS_LINE = "    g.staleLine = StaleLineShows();     // ... nor while the STALE line shows\n"
ASKS_CLOUD = "    g.cloudSource = useCloudSource; "
SHOWS = "    return NeedsReverify() || CurrentStaleStage() != StaleStage::Live;\n"
PAINTS = "    if (!StaleLineShows())\n        return false;\n"
NOPHOTO = "        if (c[i].photo == Photo::None) continue;\n"
LOADING = "        if (i == loading) { best = i; break; }\n"
ANSWER = "    return Choice{best, best >= 0 && c[best].photo == Photo::Ready};\n"
DWELL = "constexpr uint32_t DWELL_MS = 15000;\n"
CHOICE = "    if (choice.open)\n        AutoOpenCard("
READY = "    if (PhotoHeld(icao))\n        return autocard::Photo::Ready;\n"
DRAWS = "    const bool hasPhoto = PhotoHeld(selectedIcao);\n    const bool showPhoto"
EACH = "            loading = n;\n"
EMPTIED = "    int n = 0;\n    int loading = -1;\n"
ALL = "autocard::Pick(g, cand, n, "
HOLDS = "std::max(trackedAircraft.size(), (size_t)(2 * MAX_AIRCRAFT))"
PSRAM = "heap_caps_malloc(cap * sizeof(autocard::Candidate), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)"
BLOCK = "    static autocard::Candidate* cand = nullptr;\n"
BEHIND = "        if (autoCardOpen && !autoCard.touched)\n            ProcessAlerts();\n"
SAYS = "a photo of its type shows for about 15 seconds"
H1 = "<h1 align=center>"   # README.md carries no auto-card line yet (public text, full lane): X-TXT1 adds a wrong one
PRINTS = "a photo of its type shows for about %LOOKUP_CARD_S% seconds"
NAMES = "        photocaption::Write(stock, tracked.photoUrl.c_str());\n"
LIBRARY = "centered(stockPhoto ? CaptionForDisc(backbuffer, stock, photocaption::PLAIN) : \"tap: details\","
DECIDES = "photocaption::Shows(tracked.photoRepresentative, tracked.typeCode.c_str());"
DETAILS = "            centered(photocaption::PLAIN, cardlayout::DATA_CAPTION_Y);\n"
BEHIND_IT = "        if (stockPhoto) {\n"
KNOWN = "    return representative && typeCode && *typeCode;\n"
PK = "(doc[\"pk\"].as<String>() == \"type\")"
LETTERS = "    if (n < 2 || n > 4 || key[n] != '-')\n"
KEY = "return `photo:${target}-${hash8}`;"
# only a touched sample makes an auto card the owner's (docs/autocard-save.md)
MARKED = "        if (!autoCard.touched && autoCardGlass) {\n"
RESTS = "    lastTouchActivityMs = millis();\n\n    // spawn the background fetch task"
CLEARS = "    autoCardGlass = false;   // no touch on this card yet\n"
MARKS = "    if (autoCardOpen) autoCardGlass = true;\n"

# (label, file, old, new, the checks that must go red: test ids for the header, S ids for the source)
PLANTS = [
    ("X2 the gap is ignored", HEADER, GAP, "", {"A11", "A17"}),
    ("X-WRAP1 the old signed test: a stamp 2^31 ms old reads as newer than now", HEADER, RECENT,
     "    return d < (int32_t)limit;\n", {"A16", "A17"}),
    ("X-WRAP2 no stamp may be newer than now", HEADER, RECENT, "    return (uint32_t)d < limit;\n", {"A16", "A17"}),
    ("X3 a touched card is closed", HEADER, TOUCHED, "", {"C4"}),
    ("X4 the open counts as a card open", SOURCE, OPENS, OPENS + "    usageStore.CardOpened();\n", {"S1"}),
    ("X6 the idle close shuts an auto card", SOURCE, SPARES, "    if (inDetail &&\n", {"S3"}),
    ("X-OLD1 a too-old contact is not skipped", HEADER, SKIPS,
     "        if (c[i].onGround || c[i].firedThisPass) continue;\n", {"AG1", "AG2", "AG4"}),
    ("X-OLD2 the card does not ask the age rule", SOURCE, ASKS,
     "                     false, AutoCardPhoto(kv.first, kv.second)};", {"S4"}),
    ("X-OLD3 only too-old contacts qualify", HEADER, SKIPS,
     "        if (c[i].onGround || c[i].firedThisPass || !c[i].tooOld) continue;\n",
     {"A1", "A2", "A3", "A7", "A11", "A12", "A13", "A15", "A16", "A17", "AG1", "AG2", "AG3", "AG4", "AL2", "AS2", "AP1",
      "AP3", "AP4", "AP5", "AP6", "AP7"}),
    ("X-LINE1 the rule ignores the STALE line", HEADER, LINE, "", {"AL1"}),
    ("X-LINE2 the card does not ask about the line", SOURCE, ASKS_LINE, "", {"S5"}),
    ("X-LINE3 NEEDS VERIFY is not the line", SOURCE, SHOWS,
     "    return CurrentStaleStage() != StaleStage::Live;\n", {"S6"}),
    ("X-LINE4 the banner decides for itself again", SOURCE, PAINTS,
     "    if (!NeedsReverify() && CurrentStaleStage() == StaleStage::Live)\n        return false;\n", {"S6"}),
    ("X-SRC1 the rule ignores the source", HEADER, CLOUD, "", {"AS1"}),
    ("X-SRC2 every board counts as a cloud board", SOURCE, ASKS_CLOUD, "    g.cloudSource = true; ", {"S7"}),
    ("X-PH1 a plane with no photo is not skipped", HEADER, NOPHOTO, "", {"AP1", "AP2", "AP7"}),
    ("X-PH2 a photo still loading opens the card", HEADER, ANSWER, "    return Choice{best, best >= 0};\n", {"AP3", "AP5", "AP7"}),
    ("X-PH3 the plane being loaded is not kept", HEADER, LOADING, "        (void)loading;\n", {"AP5"}),
    ("X-T1 the card stays 30 s", HEADER, DWELL, "constexpr uint32_t DWELL_MS = 30000;\n", {"CD1"}),
    ("X-PH4 the card opens for whatever was chosen", SOURCE, CHOICE, "    if (choice.index >= 0)\n        AutoOpenCard(", {"S8"}),
    ("X-PH5 ready from the photo's address alone", SOURCE, READY,
     "    if (!tracked.photoUrl.isEmpty())\n        return autocard::Photo::Ready;\n", {"S9"}),
    ("X-PH6 the card draws its photo page by another test", SOURCE, DRAWS,
     "    const bool hasPhoto = photoReady;\n    const bool showPhoto", {"S9"}),
    ("X-B1 no alerts behind the card", SOURCE, BEHIND, "", {"S10"}),
    ("X-B2 alerts behind every card", SOURCE, BEHIND, "        ProcessAlerts();\n", {"S10"}),
    ("X-CAP1 the list stops at one answer's number", SOURCE, EACH,
     EACH + "        if (n == (int)MAX_AIRCRAFT)\n            break;\n", {"S12"}),
    ("X-CAP2 the last check's contacts are still in the list", SOURCE, EMPTIED, "    static int n = 0;\n    int loading = -1;\n", {"S12"}),
    ("X-CAP3 the choice is given only the first 60", SOURCE, ALL,
     "autocard::Pick(g, cand, std::min(n, (int)MAX_AIRCRAFT), ", {"S12"}),
    ("X-CAP4 the block stays at 120 whatever the map holds", SOURCE, HOLDS, "(size_t)(2 * MAX_AIRCRAFT)", {"S12"}),
    ("X-MEM1 the list in fast memory", SOURCE, PSRAM,
     "heap_caps_malloc(cap * sizeof(autocard::Candidate), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)", {"S18"}),
    ("X-MEM2 a vector of candidates comes back", SOURCE, BLOCK,
     "    static std::vector<autocard::Candidate> kept;\n" + BLOCK, {"S18"}),
    ("X-MEM3 one radar list is a plain vector again", SOURCE, "static RadarList<badgeplace::Avoided> gBadgeAt;",
     "static std::vector<badgeplace::Avoided> gBadgeAt;", {"S19"}),
    ("X-MEM4 the two hold lists are plain vectors again", SOURCE, "static RadarList<BadgeHold> gBadgeHold, gBadgeHoldNext;",
     "static std::vector<BadgeHold> gBadgeHold, gBadgeHoldNext;", {"S19"}),
    ("X-MEM6 the alias itself is a plain vector", SOURCE, "using RadarList = std::vector<T, PsramAllocator<T>>;",
     "using RadarList = std::vector<T>;", {"S19"}),
    ("X-MEM5 the radar's allocator asks for fast memory", ALLOC, "n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT",
     "n * sizeof(T), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT", {"S19"}),
    ("X-TXT1 README.md says 30 seconds", README, H1, "a photo of its type shows for about 30 seconds\n\n" + H1, {"S11"}),
    ("X-TXT2 the settings page has its own number", PAGE, PRINTS, SAYS, {"S11"}),
    ("X-TXT3 the settings page says its photo again", PAGE, PRINTS, "its photo shows for about %LOOKUP_CARD_S% seconds", {"S11", "S14"}),
    ("X-PC1 the caption names the plane's type", SOURCE, NAMES,
     "        snprintf(stock, sizeof stock, \"stock photo: %s\", tracked.typeCode.c_str());\n", {"S13", "S17"}),
    ("X-PC2 an aircraft's own photo is captioned too", SOURCE, LIBRARY, LIBRARY.replace("stockPhoto", "true"), {"S13", "S16"}),
    ("X-PC3 anything in the address is a type", CAPTION, LETTERS, "    if (false)\n", {"PC3"}),
    ("X-PC4 the server's key changes shape", os.path.join("proxy", "src", "photolicense.ts"), KEY,
     "return `photo:${hash8}-${target}`;", {"S15"}),
    ("X-SW1 Santa's picture, sent as a library photo, is captioned", CAPTION, KNOWN, "    return representative && typeCode;\n", {"PC6"}),
    ("X-SW2 every photo of a known type is captioned", CAPTION, KNOWN, "    (void)representative;\n    return typeCode && *typeCode;\n", {"PC5"}),
    ("X-SW3 the card captions any library photo", SOURCE, DECIDES, "tracked.photoRepresentative;", {"S16"}),
    ("X-SW4 the details page says representative photo again", SOURCE, DETAILS,
     "            centered(\"representative photo\", cardlayout::DATA_CAPTION_Y);\n", {"S17"}),
    ("X-SW5 the details page has its own copy of the word", SOURCE, DETAILS,
     "            centered(\"stock photo\", cardlayout::DATA_CAPTION_Y);\n", {"S17"}),
    ("X-SW6 the details page asks the flag itself", SOURCE, BEHIND_IT, "        if (tracked.photoRepresentative) {\n", {"S16", "S17"}),
    ("X-SW7 the feed calls every photo a library photo", FEED, PK, "!out.photoPath.isEmpty()", {"S16"}),
    ("X-SV1 the card asks the touch clock again", SOURCE, MARKED,
     "        if (!autoCard.touched && autocard::Since((uint32_t)lastTouchActivityMs, autoCard.openedMs) > 0) {\n", {"S20"}),
    ("X-SV2 a settings save goes through NoteTouch", SOURCE, RESTS, "    NoteTouch(millis());\n" + RESTS, {"S20"}),
    ("X-SV3 a new card keeps the last one's mark", SOURCE, CLEARS, "", {"S20"}),
    ("X-SV4 a touch stamps the clock and never marks the card", SOURCE, MARKS, "", {"S20"}),
]


def test_red(output):
    return {m.group(1) for m in re.finditer(r"^\s*FAIL\s+([A-Z]+\d+)\s", output, re.M)}


def check_red(output):
    red = set()
    m = re.search(r"^S1 .*forbidden calls found: (.*)$", output, re.M)
    if m and m.group(1).strip() != "none":
        red.add("S1")
    return red | {m.group(1) for m in re.finditer(r"^(S(?:[3-9]|1[0-9]|20)) .*: False$", output, re.M)}


def build_and_run(root, tmp, tag):
    exe = os.path.join(tmp, f"t_{tag}.exe")
    c = subprocess.run([CXX, *FLAGS, os.path.join(root, TEST), "-o", exe], capture_output=True, text=True)
    if c.returncode != 0:
        print(f"  RIG {tag}: the test did not compile\n{c.stderr[-600:]}")
        raise sc.Rig()
    return subprocess.run([exe], capture_output=True, text=True)


def run_check(root):
    return subprocess.run([sys.executable, "-I", os.path.join(ROOT, CHECK), root], capture_output=True, text=True)


def main():
    tmp = tempfile.mkdtemp(prefix="ac-sab-")
    try:
        try:
            r0 = build_and_run(ROOT, tmp, "control")
        except sc.Rig:
            return 2
        if r0.returncode != 0 or f"{TEST_COUNT} checks, 0 failures" not in r0.stdout:
            print(f"  RIG: the unplanted test did not pass with {TEST_COUNT} checks\n{r0.stdout[-600:]}")
            return 2
        c0 = run_check(ROOT)
        if c0.returncode != 0:
            print(f"  RIG: the unplanted source check did not pass (exit {c0.returncode})\n{c0.stdout[-600:]}")
            return 2
        print(f"  control: test_autocard {TEST_COUNT} checks, 0 failures; check_autocard_open exit 0")
        bad = 0
        for i, (label, rel, old, new, want) in enumerate(PLANTS):
            original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
            if original.count(old) != 1:
                print(f"  RIG {label}: the anchor occurs {original.count(old)} times: {old!r}")
                return 2
            root = os.path.join(tmp, f"p{i}")
            os.makedirs(os.path.join(root, os.path.dirname(rel)), exist_ok=True)
            if rel in HEADERS:
                os.makedirs(os.path.join(root, "test", "host"))
                for other in (TEST, *HEADERS):
                    shutil.copy(os.path.join(ROOT, other), os.path.join(root, other))
            else:
                for other in READS:
                    os.makedirs(os.path.join(root, os.path.dirname(other)), exist_ok=True)
                    shutil.copy(os.path.join(ROOT, other), os.path.join(root, other))
            target = os.path.join(root, rel)
            open(target, "w", encoding="utf-8", newline="").write(original.replace(old, new))
            assert open(target, encoding="utf-8", newline="").read() != original, "the plant did not apply"
            if rel in HEADERS:
                try:
                    r = build_and_run(root, tmp, f"p{i}")
                except sc.Rig:
                    return 2
                got = test_red(r.stdout)
            else:
                r = run_check(root)
                if r.returncode >= 2:
                    print(f"  RIG {label}: the source check could not read the planted copy (exit {r.returncode})")
                    return 2
                got = check_red(r.stdout)
            ok = r.returncode == 1 and got == want
            print(f"  {'ok  ' if ok else 'FAIL'} {label}: red {sorted(got)} (want {sorted(want)}), exit {r.returncode}")
            bad += 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    print("AUTO CARD SABOTAGES AS PREDICTED" if bad == 0 else f"AUTO CARD SABOTAGES: {bad} NOT AS PREDICTED")
    return 0 if bad == 0 else 1


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), old) for label, rel, old, _, _ in PLANTS]


# --control: this driver's unplanted run alone, each suite against its own table, nothing planted.
CONTROL_TABLE = {"test_autocard": ("checks", TEST_COUNT), "check_autocard_open.py": ("exit", 0)}


def control():
    with tempfile.TemporaryDirectory() as td:
        exe = os.path.join(td, "test_autocard.exe")
        subprocess.run([CXX, *FLAGS, os.path.join(ROOT, TEST), "-o", exe], capture_output=True, text=True)
        subprocess.run([exe], capture_output=True, text=True)
        subprocess.run([sys.executable, "-I", os.path.join(ROOT, CHECK), ROOT], capture_output=True, text=True)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

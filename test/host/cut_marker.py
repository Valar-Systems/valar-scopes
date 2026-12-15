"""Cuts today's aircraft marker out of src/AircraftManager.cpp for test_marker_shape.cpp, and checks how the kept shapes
(include/MarkerShape.h) are wired there (W1).

    python -I cut_marker.py <repo-root> <today_marker.inc>     exit 0 ok, 1 W1 failed, 2 the rig (an anchor is gone)

"Today" is the file's own text: DrawAircraftTriangle's whole body, and the marker block's 8-copy loop. The test draws with
it and with the kept shapes and compares the pictures, so a marker changed in one place only is red.
"""
import sys

HEAD = ("void AircraftManager::DrawAircraftTriangle(BandCanvas& backbuffer, int x, int y, const TrackedAircraft& tracked, "
        "uint32_t color) const\n{")
BLOCK = ("            const bool outline = WxOutlineNow();\n", "        // special contact")
LOOP = """                for (int oy = -1; oy <= 1; ++oy)
                    for (int ox = -1; ox <= 1; ++ox) {
                        if (ox == 0 && oy == 0) continue;
                        if (displayTriangles) DrawAircraftTriangle(backbuffer, x + ox, y + oy, tracked, 0u);
                        else backbuffer.fillCircle(x + ox, y + oy, 3, 0u);
                    }
"""
FIND = """            const markershape::Shape* const kept =
                outline ? markershape::Find(markerShapes, markerFrame, markerScratch, markerScratchPx, x, y, tracked.state.category,
                                            displayTriangles, tracked.state.trueTrack, radarUpDeg, &edgeFull)
                        : nullptr;
"""
# The [health] frame line's edge=<drawn>/<copies>/<full> (docs/marker-shape.md): counted right after the lookup, so every
# marker drawn with the edge on is counted once, and a copy exactly when no shape came back.
COUNT = "            if (outline) { ++edgeDrawn; if (!kept) ++edgeCopies; }"
TODAY = """            if (outline && !kept)
""" + LOOP
MARKER = """            if (kept) markershape::Paint(backbuffer, *kept, x, y, 0u, markerColor);
            else if (displayTriangles) DrawAircraftTriangle(backbuffer, x, y, tracked, markerColor);
            else backbuffer.fillCircle(x, y, 3, markerColor);
"""


class Gone(Exception):
    pass


def cut(src):
    """The marker function's text and the marker block's, or Gone."""
    if src.count(HEAD) != 1 or src.count(BLOCK[0]) != 1:
        raise Gone("the marker function or the marker block is not where it was")
    a = src.index(HEAD)
    body = src[a:src.index("\n}\n", a) + 3]
    b = src.index(BLOCK[0])
    return body, src[b:src.index(BLOCK[1], b)]


def wiring(src, block):
    """W1's faults."""
    bad = []
    parts = [("the shape is looked up", FIND), ("the 8 copies are the fall-back", TODAY), ("the marker, kept or drawn", MARKER)]
    at = [block.find(t) for _, t in parts]
    bad += [f"missing: {name}" for (name, _), i in zip(parts, at) if i < 0]
    if not bad and at != sorted(at):
        bad.append("the three parts are out of order")
    if src.count("markershape::Find(") != 1 or src.count("markershape::Paint(") != 1:
        bad.append("a second place looks up or paints a shape")
    if not bad and not block.startswith(COUNT, block.index(FIND) + len(FIND)):
        bad.append("edge= is not counted right after the lookup")
    if (src.count("++edgeDrawn") != 1 or src.count("++edgeCopies") != 1 or src.count("&edgeFull") != 1
            or any(w in src for w in ("++edgeFull", "edgeFull++", "edgeFull =", "edgeFull +="))):
        bad.append("edge= is counted in a second place, or its full count is not markershape::Find's")
    # The website never has a table: the only assignment sits under its guard.
    give = "        markerShapes = (markershape::Shape*)kept;\n"
    if src.count("markerShapes = ") != 1 or src.count(give) != 1:
        bad.append("the table is not assigned in exactly one place")
    else:
        before = src[:src.index(give)]
        guard = before.rfind("#ifndef BLIPSCOPE_WEB_RENDERER\n")
        if guard < 0 or "#endif" in before[guard:]:
            bad.append("the table is assigned in the website's build")
    if src.count("++markerFrame;") != 1:
        bad.append("the frame number does not move in exactly one place")
    return bad


def main():
    root, out = sys.argv[1:]
    with open(root + "/src/AircraftManager.cpp", encoding="utf-8", newline="") as f:
        src = f.read().replace("\r\n", "\n")
    try:
        body, block = cut(src)
    except Gone as e:
        print(f"  RIG  {e}")
        return 2
    if "#if" in body:
        print("  RIG  the marker function has an #if: the test compiles only one side of it")
        return 2
    text = body.replace("void AircraftManager::DrawAircraftTriangle(", "void TodayDraw(").replace(") const\n{", ")\n{", 1)
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write(text + "\nvoid TodayBlock(BandCanvas& backbuffer, int x, int y, const TrackedAircraft& tracked, bool displayTriangles, "
                "uint32_t markerColor)\n{\n#define DrawAircraftTriangle TodayDraw\n" + LOOP +
                MARKER.split("\n", 1)[1].replace("else if", "if", 1) + "#undef DrawAircraftTriangle\n}\n")
    bad = wiring(src, block)
    print(f"  {'FAIL' if bad else 'ok  '}  W1  " + ("; ".join(bad) if bad else
          "the kept shape first, the 8 copies where there is none, no table on the website"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())

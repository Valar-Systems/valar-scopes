// A radar badge never runs past the round edge (include/BadgePlace.h; REG-BADGE-128).
//
// THE SWEEP. Every integer aircraft position on the 1.28's disc (pixel centre within 120 px of (120, 120)), times
// every badge group DrawRadar draws: the highlight stack (NEAR/HIGH/FAST, 1 to 3 tags) on the left, and the special
// tag (MIL/SPC/HELI) with or without NEW on the right. For each, the badges are placed as DrawRadar places them and
// every badge pixel is tested against the edge.
//
// THE COUNTER IS NOT THE CODE UNDER TEST. "Past the edge" is decided here pixel by pixel, in double precision, and
// "fits" likewise -- never by badgeplace::Fits -- so a wrong Fits cannot grade itself. TODAY'S placement runs through
// the same counter as the control: it must find badges past the edge, or the counter is blind.
//
// THE GEOMETRY IS TRANSCRIBED from DrawRadar (src/AircraftManager.cpp): the offsets below are its x - 9 / y - 4 / 9 px
// stack and x + 11 / y - 3 / y + 6, and Font0 at size 1 (6 px a character, 8 px high). A transcription is the weaker
// form; the host-render pictures (REG-BADGE-128 P rows) are the check on the firmware's own drawing.
//
// -DBADGE_TEST_SABOTAGE: the test uses today's placement instead of badgeplace::Place, and must then FAIL (row SR).
//
// Exit: 0 every property holds and every control is non-vacuous; 1 a property failed.

#include <cstdio>
#include <cstring>
#include "../../include/BadgePlace.h"

using badgeplace::Box;
using badgeplace::Placement;

namespace {

const int SCREEN = 240;
const double CD = 120.0, RD = 120.0;   // the counter's disc
const float CF = 120.0f, RF = 120.0f;  // the code's disc (DrawRadar: SCREEN_SIZE / 2 and SCREEN_SIZE * 0.5)
const int INSET = 4;                   // DrawRadar: discgeom::DISC_TEXT_INSET_PX / 2
const int CW = 6, FH = 8;              // Font0 at size 1

// Pixels of b whose centre lies farther than `lim` from the centre.
long PixelsBeyond(const Box& b, double lim)
{
    long n = 0;
    for (int py = b.y0; py < b.y1; ++py)
        for (int px = b.x0; px < b.x1; ++px) {
            const double dx = px + 0.5 - CD, dy = py + 0.5 - CD;
            if (dx * dx + dy * dy > lim * lim) ++n;
        }
    return n;
}
bool FitsHere(const Box& b) { return PixelsBeyond(b, RD - INSET) == 0; }

Box MirrorHere(const Box& b, int ax) { return Box{ 2 * ax - b.x1 + 1, b.y0, 2 * ax - b.x0 + 1, b.y1 }; }
bool Same(const Placement& p, bool m, int dx, int dy) { return p.mirrored == m && p.dx == dx && p.dy == dy; }
bool Overlap(const Box& a, const Box& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }

// A badge group as DrawRadar has it: today's boxes of its badges, and the group's box.
struct Group {
    int n;
    Box badge[3];
    Box box;
};

Group Left(int ax, int ay, int tags)   // NEAR/HIGH/FAST: 4 characters each
{
    Group g;
    g.n = tags;
    const int w = 4 * CW;
    for (int i = 0; i < tags; ++i) g.badge[i] = Box{ ax - w - 9, ay - 4 - 9 * i, ax - 9, ay - 4 - 9 * i + FH };
    g.box = Box{ ax - w - 9, ay - 4 - 9 * (tags - 1), ax - 9, ay - 4 + FH };
    return g;
}
Group Right(int ax, int ay, int specialChars, bool withNew)   // specialChars 0 = no special tag
{
    Group g;
    g.n = 0;
    const int ws = specialChars * CW, wn = withNew ? 3 * CW : 0;
    if (specialChars) g.badge[g.n++] = Box{ ax + 11, ay - 3, ax + 11 + ws, ay - 3 + FH };
    if (withNew) g.badge[g.n++] = Box{ ax + 11, ay + 6, ax + 11 + wn, ay + 6 + FH };
    g.box = Box{ ax + 11, specialChars ? ay - 3 : ay + 6, ax + 11 + (ws > wn ? ws : wn), (withNew ? ay + 6 : ay - 3) + FH };
    return g;
}

Placement PlaceHere(const Box& box, int ax)
{
#ifdef BADGE_TEST_SABOTAGE
    (void)box; (void)ax;
    return Placement{ false, 0, 0 };
#else
    return badgeplace::Place(box, ax, CF, RF, INSET);
#endif
}

struct Tally {
    long fixCases = 0, fixPx = 0, todayCases = 0, todayPx = 0;
    long fitting = 0, notFitting = 0, idViolations = 0;
    long mirrorCases = 0, mirrorViolations = 0, moved = 0, groupOutside = 0;
};

void Grade(const Group& g, int ax, Tally& t, Box placed[3])
{
    const Placement p = PlaceHere(g.box, ax);
    long fpx = 0, tpx = 0;
    for (int i = 0; i < g.n; ++i) {
        placed[i] = badgeplace::Apply(p, g.badge[i], ax);
        fpx += PixelsBeyond(placed[i], RD);
        tpx += PixelsBeyond(g.badge[i], RD);
        // a badge stays inside the box its group was placed by
        const Box gb = badgeplace::Apply(p, g.box, ax);
        if (placed[i].x0 < gb.x0 || placed[i].x1 > gb.x1 || placed[i].y0 < gb.y0 || placed[i].y1 > gb.y1) ++t.groupOutside;
    }
    if (fpx) { ++t.fixCases; t.fixPx += fpx; }
    if (tpx) { ++t.todayCases; t.todayPx += tpx; }
    if (!Same(p, false, 0, 0)) ++t.moved;
    if (FitsHere(g.box)) {
        ++t.fitting;
        if (!Same(p, false, 0, 0)) ++t.idViolations;
    } else {
        ++t.notFitting;
        if (FitsHere(MirrorHere(g.box, ax))) {
            ++t.mirrorCases;
            if (!Same(p, true, 0, 0)) ++t.mirrorViolations;
        }
    }
}

}  // namespace

int main()
{
    struct Config { const char* name; bool left; int tags; int specialChars; bool withNew; };
    const Config configs[] = {
        { "LEFT 1 tag", true, 1, 0, false },  { "LEFT 2 tags", true, 2, 0, false }, { "LEFT 3 tags", true, 3, 0, false },
        { "RIGHT MIL", false, 0, 3, false },  { "RIGHT SPC", false, 0, 3, false },  { "RIGHT HELI", false, 0, 4, false },
        { "RIGHT NEW", false, 0, 0, true },   { "RIGHT MIL+NEW", false, 0, 3, true }, { "RIGHT SPC+NEW", false, 0, 3, true },
        { "RIGHT HELI+NEW", false, 0, 4, true },
    };
    const int NC = (int)(sizeof configs / sizeof configs[0]);
    Tally tally[NC];
    long positions = 0, pairOverlapFix = 0, pairOverlapToday = 0, pairs = 0;

    for (int ay = 0; ay < SCREEN; ++ay)
        for (int ax = 0; ax < SCREEN; ++ax) {
            const double dx = ax + 0.5 - CD, dy = ay + 0.5 - CD;
            if (dx * dx + dy * dy > RD * RD) continue;
            ++positions;
            Box placedL[3][3], placedR[NC][3];
            Group groups[NC];
            for (int c = 0; c < NC; ++c) {
                const Config& k = configs[c];
                groups[c] = k.left ? Left(ax, ay, k.tags) : Right(ax, ay, k.specialChars, k.withNew);
                Grade(groups[c], ax, tally[c], k.left ? placedL[c] : placedR[c]);
            }
            // S4: an aircraft with a LEFT and a RIGHT group: do its badges overlap each other?
            for (int l = 0; l < 3; ++l)
                for (int r = 3; r < NC; ++r) {
                    ++pairs;
                    bool fix = false, today = false;
                    for (int i = 0; i < groups[l].n; ++i)
                        for (int j = 0; j < groups[r].n; ++j) {
                            if (Overlap(placedL[l][i], placedR[r][j])) fix = true;
                            if (Overlap(groups[l].badge[i], groups[r].badge[j])) today = true;
                        }
                    pairOverlapFix += fix;
                    pairOverlapToday += today;
                }
        }

    printf("badge sweep: %ld aircraft positions on the disc (centre within %.0f px of (%.0f, %.0f)), %d groups%s\n",
           positions, RD, CD, CD, NC,
#ifdef BADGE_TEST_SABOTAGE
           " -- SABOTAGED: today's placement stands in for badgeplace::Place"
#else
           ""
#endif
    );
    int fail = 0;
    long anyMirror = 0;
    for (int c = 0; c < NC; ++c) {
        const Tally& t = tally[c];
        printf("  %-15s S1 fix past the edge: %ld cases (%ld px) | S1c today: %ld cases (%ld px) | S2 fit %ld / not %ld, "
               "identity violations %ld | S3 mirror cases %ld, violations %ld | moved %ld | outside own group %ld\n",
               configs[c].name, t.fixCases, t.fixPx, t.todayCases, t.todayPx, t.fitting, t.notFitting, t.idViolations,
               t.mirrorCases, t.mirrorViolations, t.moved, t.groupOutside);
        if (t.fixCases != 0) { printf("FAIL S1 %s: %ld cases past the edge\n", configs[c].name, t.fixCases); fail = 1; }
        if (t.todayCases == 0) { printf("FAIL S1c %s: the control found nothing -- the counter is blind\n", configs[c].name); fail = 1; }
        if (t.idViolations != 0) { printf("FAIL S2 %s: %ld fitting groups moved\n", configs[c].name, t.idViolations); fail = 1; }
        if (t.fitting == 0 || t.notFitting == 0) { printf("FAIL S2 %s: vacuous (fit %ld, not %ld)\n", configs[c].name, t.fitting, t.notFitting); fail = 1; }
        if (t.mirrorViolations != 0) { printf("FAIL S3 %s: %ld not on the inner side\n", configs[c].name, t.mirrorViolations); fail = 1; }
        if (t.groupOutside != 0) { printf("FAIL %s: %ld badges outside their group's box\n", configs[c].name, t.groupOutside); fail = 1; }
        anyMirror += t.mirrorCases;
    }
    if (anyMirror == 0) { printf("FAIL S3: vacuous (no mirror case anywhere)\n"); fail = 1; }
    printf("  S4 LEFT x RIGHT pairs: %ld; badges overlapping each other: fix %ld, today %ld (descriptive)\n",
           pairs, pairOverlapFix, pairOverlapToday);
    printf("%s\n", fail ? "badge sweep: FAIL" : "badge sweep: PASS");
    return fail;
}

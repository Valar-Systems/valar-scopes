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
// THE PAIRS (REG-BADGE-128 Correction 3). An aircraft can carry both groups; DrawRadar places them AS ONE
// (badgeplace::PlaceAll), so moving one never lands it on the other. Every LEFT x RIGHT pair is placed jointly and
// graded the same way (S1p-S3p), and the two groups' badges must not overlap (S5). S5's control is the same overlap
// counter over the groups placed one at a time (badgeplace::Place, called directly), which did overlap (S5c).
//
// THE OWNER'S TWO EDGE CASES (REG-BADGE-128 Correction 8): a HIGH+FAST aircraft at the very top and the very bottom
// of the screen, panel (120, 0) and (120, 239). Those are the 240 panel's first and last rows, both on the disc in its
// centre column, where an aircraft due north or south of home lands. Each is placed as DrawRadar places it and counted
// in BOX pixels (the tags' 24 x 8 text cells, including any off the panel) past the round edge (120 px) and past the
// 4 px text rule (116 px). Today's placement, through the same counter, is the control: it put tags past the edge in
// both cases (rows E1/E2, E1c/E2c).
//
// AN AIRCRAFT PAST THE EDGE (rows G1-G4, badgeplace::MarkerOnGlass). PlaceAll brings a badge in from any distance, so
// DrawRadar gives badges only to an aircraft on the glass. Every position from 400 px left of the disc to 400 px right:
// where the rule says no, no pixel of the ring (7 px) or the diamond (9 px) is on the disc; where the aircraft is on
// the disc, or any such pixel is, the rule says yes. G3 is the control: without the rule PlaceAll puts whole tags on
// the glass for aircraft it refuses.
//
// -DBADGE_TEST_SABOTAGE: the test uses today's placement instead of badgeplace::Place and badgeplace::PlaceAll, and
// must then FAIL (row SR).
//
// Exit: 0 every property holds and every control is non-vacuous; 1 a property failed.

#include <cmath>
#include <cstdio>
#include <cstdlib>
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

Placement PlaceAllHere(const Box* boxes, int n, int ax)
{
#ifdef BADGE_TEST_SABOTAGE
    (void)boxes; (void)n; (void)ax;
    return Placement{ false, 0, 0 };
#else
    return badgeplace::PlaceAll(boxes, n, ax, CF, RF, INSET);
#endif
}

struct PairTally {
    long pastFix = 0, pastToday = 0, bothFit = 0, notBothFit = 0, idViolations = 0;
    long mirrorCases = 0, mirrorViolations = 0, todayClear = 0, overlapJoint = 0, overlapPerGroup = 0;
    long movedForOther = 0, groupOutside = 0;
};

// Grade one LEFT x RIGHT pair at one position: placed jointly, as DrawRadar places them.
void GradePair(const Group& L, const Group& R, int ax, PairTally& t)
{
    const Box boxes[2] = { L.box, R.box };
    const Placement p = PlaceAllHere(boxes, 2, ax);
    const Group* g[2] = { &L, &R };
    Box placed[2][3];
    long fpx = 0, tpx = 0;
    for (int s = 0; s < 2; ++s) {
        const Box gb = badgeplace::Apply(p, g[s]->box, ax);
        for (int i = 0; i < g[s]->n; ++i) {
            placed[s][i] = badgeplace::Apply(p, g[s]->badge[i], ax);
            fpx += PixelsBeyond(placed[s][i], RD);
            tpx += PixelsBeyond(g[s]->badge[i], RD);
            const Box& b = placed[s][i];
            if (b.x0 < gb.x0 || b.x1 > gb.x1 || b.y0 < gb.y0 || b.y1 > gb.y1) ++t.groupOutside;
        }
    }
    if (fpx) ++t.pastFix;
    if (tpx) ++t.pastToday;
    const bool fitL = FitsHere(L.box), fitR = FitsHere(R.box);
    if (fitL && fitR) {
        ++t.bothFit;
        if (!Same(p, false, 0, 0)) ++t.idViolations;
    } else {
        ++t.notBothFit;
        if (FitsHere(MirrorHere(L.box, ax)) && FitsHere(MirrorHere(R.box, ax))) {
            ++t.mirrorCases;
            if (!Same(p, true, 0, 0)) ++t.mirrorViolations;
        }
        if (!Same(p, false, 0, 0) && (fitL || fitR)) ++t.movedForOther;
    }
    // S5: wherever today's badges are clear of each other, the placed ones are too. S5c: the same counter over the
    // groups placed one at a time (badgeplace::Place directly, never through the sabotage seam).
    const Placement pl = badgeplace::Place(L.box, ax, CF, RF, INSET), pr = badgeplace::Place(R.box, ax, CF, RF, INSET);
    bool today = false, joint = false, perGroup = false;
    for (int i = 0; i < L.n; ++i)
        for (int j = 0; j < R.n; ++j) {
            if (Overlap(L.badge[i], R.badge[j])) today = true;
            if (Overlap(placed[0][i], placed[1][j])) joint = true;
            if (Overlap(badgeplace::Apply(pl, L.badge[i], ax), badgeplace::Apply(pr, R.badge[j], ax))) perGroup = true;
        }
    if (!today) {
        ++t.todayClear;
        if (joint) ++t.overlapJoint;
        if (perGroup) ++t.overlapPerGroup;
    }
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
    PairTally pt;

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
                    GradePair(groups[l], groups[r], ax, pt);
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
    printf("  S1p pairs placed as one, past the edge: %ld cases | S1pc today: %ld cases\n", pt.pastFix, pt.pastToday);
    printf("  S2p both fit %ld / not both %ld, identity violations %ld | S3p both mirrors fit %ld, violations %ld\n",
           pt.bothFit, pt.notBothFit, pt.idViolations, pt.mirrorCases, pt.mirrorViolations);
    printf("  S5 LEFT x RIGHT overlaps, placed as one: %ld (of %ld pairs clear today) | S5c control, placed one at a "
           "time: %ld | S5d a fitting group moved for the other: %ld (descriptive) | outside own group %ld\n",
           pt.overlapJoint, pt.todayClear, pt.overlapPerGroup, pt.movedForOther, pt.groupOutside);
    if (pt.pastFix != 0) { printf("FAIL S1p: %ld pairs past the edge\n", pt.pastFix); fail = 1; }
    if (pt.pastToday == 0) { printf("FAIL S1pc: the control found nothing -- the counter is blind\n"); fail = 1; }
    if (pt.idViolations != 0) { printf("FAIL S2p: %ld fitting pairs moved\n", pt.idViolations); fail = 1; }
    if (pt.bothFit == 0 || pt.notBothFit == 0) { printf("FAIL S2p: vacuous (both fit %ld, not %ld)\n", pt.bothFit, pt.notBothFit); fail = 1; }
    if (pt.mirrorViolations != 0) { printf("FAIL S3p: %ld pairs not mirrored\n", pt.mirrorViolations); fail = 1; }
    if (pt.mirrorCases == 0) { printf("FAIL S3p: vacuous (no pair whose mirrors both fit)\n"); fail = 1; }
    if (pt.overlapJoint != 0) { printf("FAIL S5: %ld pairs overlap\n", pt.overlapJoint); fail = 1; }
    if (pt.overlapPerGroup == 0) { printf("FAIL S5c: the control found no overlap -- the counter is blind\n"); fail = 1; }
    if (pt.groupOutside != 0) { printf("FAIL pairs: %ld badges outside their group's box\n", pt.groupOutside); fail = 1; }

    // The owner's two edge cases (header): tag 0 is HIGH and tag 1 FAST, DrawRadar's order with NEAR absent.
    struct EdgeCase { const char* name; int ax, ay; };
    const EdgeCase edges[] = { { "E-TOP", 120, 0 }, { "E-BOTTOM", 120, SCREEN - 1 } };
    const char* const tagName[2] = { "HIGH", "FAST" };
    for (const EdgeCase& e : edges) {
        const Group g = Left(e.ax, e.ay, 2);
        const Placement p = PlaceAllHere(&g.box, 1, e.ax);
        printf("  %s aircraft (%d, %d): placement %s, dx %d, dy %d\n", e.name, e.ax, e.ay,
               p.mirrored ? "mirrored" : "as today", p.dx, p.dy);
        long fix120 = 0, fix116 = 0, today120 = 0;
        for (int i = 0; i < 2; ++i) {
            const Box b = badgeplace::Apply(p, g.badge[i], e.ax), t = g.badge[i];
            const long f120 = PixelsBeyond(b, RD), f116 = PixelsBeyond(b, RD - INSET);
            const long t120 = PixelsBeyond(t, RD), t116 = PixelsBeyond(t, RD - INSET);
            printf("    %s fix (%d,%d)-(%d,%d): past 120 %ld box px, past 116 %ld box px | today (%d,%d)-(%d,%d): past 120 "
                   "%ld box px, past 116 %ld box px\n", tagName[i], b.x0, b.y0, b.x1, b.y1, f120, f116, t.x0, t.y0, t.x1,
                   t.y1, t120, t116);
            fix120 += f120;
            fix116 += f116;
            today120 += t120;
        }
        printf("    %s: fix past the edge %ld box px (past the 4 px rule %ld box px) | today past the edge %ld box px\n",
               e.name, fix120, fix116, today120);
        if (fix120 != 0 || fix116 != 0) { printf("FAIL %s: tags past the edge\n", e.name); fail = 1; }
        if (today120 == 0) { printf("FAIL %s: the control found nothing -- the counter is blind\n", e.name); fail = 1; }
    }
    // G1-G4: an aircraft past the edge (header).
    long refusedShowing = 0, onDiscRefused = 0, showingRefusedNear = 0, refused = 0, orphans = 0;
    for (int ay = -400; ay < SCREEN + 400; ++ay)
        for (int ax = -400; ax < SCREEN + 400; ++ax) {
            const bool yes = badgeplace::MarkerOnGlass(ax, ay, CF, RF);
            const double dx = ax - CD, dy = ay - CD, d = sqrt(dx * dx + dy * dy);
            if (d <= RD && !yes) ++onDiscRefused;
            if (d > RD + 30) { if (yes) ++showingRefusedNear; }   // far off: never
            if (yes) continue;
            ++refused;
            if (d <= RD + 14)   // no farther pixel can reach the disc
                for (int oy = -9; oy <= 9; ++oy)
                    for (int ox = -9; ox <= 9; ++ox) {
                        const double q = sqrt((double)(ox * ox + oy * oy));
                        if (!(abs(ox) + abs(oy) == 9 || (q > 6.4 && q < 7.6))) continue;
                        const double px = ax + ox + 0.5 - CD, py = ay + oy + 0.5 - CD;
                        if (px * px + py * py <= (RD - 1.0) * (RD - 1.0)) ++refusedShowing;   // 1 px: the rim's own pixels
                    }
            if ((ax + ay) % 7 == 0) {
                const Group g = Left(ax, ay, 1);
                if (PixelsBeyond(badgeplace::Apply(PlaceAllHere(&g.box, 1, ax), g.badge[0], ax), RD) == 0) ++orphans;
            }
        }
    const bool far = badgeplace::MarkerOnGlass(2000000, -2000000, CF, RF);
    printf("  G past the edge: refused %ld positions | G1 ring or diamond still showing %ld px | G2 on the disc but refused "
           "%ld, allowed far off %ld | G3 control, whole tags without the rule %ld | G4 two million px away: %s\n",
           refused, refusedShowing, onDiscRefused, showingRefusedNear, orphans, far ? "allowed" : "refused");
    if (refusedShowing != 0) { printf("FAIL G1: a badge is taken from a marker that still shows\n"); fail = 1; }
    if (onDiscRefused != 0 || showingRefusedNear != 0) { printf("FAIL G2: the rule is not the glass\n"); fail = 1; }
    if (orphans == 0) { printf("FAIL G3: the control found nothing -- the counter is blind\n"); fail = 1; }
    if (far) { printf("FAIL G4: a far aircraft is on the glass\n"); fail = 1; }
    printf("%s\n", fail ? "badge sweep: FAIL" : "badge sweep: PASS");
    return fail;
}

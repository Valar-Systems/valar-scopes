// No radar badge over another aircraft's badges, or under the screen's fixed boxes (include/BadgePlace.h
// PlaceAvoiding / ResolveAll, include/ChromeBox.h KeepOuts; REG_BADGES (F)-(H11)).
//
// THE OWNER'S CASE. HIGH on one contact and NEAR on its neighbour were printed into the same pixels, and a tag near
// the bottom centre sat under the clock and the page dots. #883's PlaceAll knows one aircraft; the neighbour step
// moves a whole aircraft's badge set by a short fixed list of candidates (K0..K13) when PlaceAll's answer meets an
// obstacle: a group already placed for an aircraft earlier in key order, or a box painted over the badges.
//
// THE COUNTER IS NOT THE CODE UNDER TEST. "Meets" is decided here by this file's own Overlap and "fits" by this file's
// own corner test in double precision -- never by badgeplace::Meets / Fits / Clear -- so a wrong step cannot grade
// itself. The STEP-OFF run (every aircraft at PlaceAll's answer: main after #883) goes through the same counter and
// must find the collisions, or the counter is blind (N1c, KO1c: red first).
//
// THE GEOMETRY IS TRANSCRIBED from DrawRadar (src/AircraftManager.cpp), as test_badge_edge.cpp does: the left stack
// at x - 9 / y - 4 with a 9 px pitch, the right group at x + 11 / y - 3 / y + 6, Font0 at size 1 (6 px a character,
// 8 px high). Each aircraft's label is the default two-line box at (x + 5, y + 5): 8 characters wide (48 px) and two
// lines at Font0's 9 px pitch (18 px) -- the size is this file's statement, REG_BADGES (F). The fixed boxes come
// from the functions the firmware draws them with (ChromeBox.h, StaleLook.h, TouchWedgePolicy.h), fed the widths the
// draw measures: the clock "88:88" (30 px), the STALE banner at Font0 size 2 (12 px a character, 16 high), the
// strip's "Device ID: " plus a 16-character id, and the remedy row's widest IPv4 form (15 characters). No address or
// id is written here, only their lengths.
//
// Rows (REG_BADGES): P2 / P3 sweeps -> N1 N1c N3 N4 N5 O1 NG graded, N2 and candidate use printed; NC1 NC3 controls,
// NC2 graded on DEFECT; J1C (the reversal counter's control) and J1+ (the hold: no HOME reversal); KO1 KO1c KO1n KO3
// KO4 graded, KO2 printed (the fixed keep-outs).
//
// WHAT IS PRINTED AND NOT GRADED (fe's ruling A, REG_BADGES (H14)). A REFUSED aircraft keeps PlaceAll's answer: a
// collision main already draws. Refusals sit at the disc's edge (two aircraft: 0.73% of tagged aircraft) and, in the top
// band, under the STALE box / touch strip / remedy row while the screen is degraded -- where the box is painted over the
// tag and stays readable. The graded property is NEW-GAP = 0: the step never leaves a collision main draws clear.
//
// CR1 is the clock's row itself: ClockRowY / ClockBox at 240 are the values DrawClock has always drawn at.
//
// --sparse runs every row on a subset of the same positions (P2 and NC2: A every 24th; P2: B's offsets step 4; the
// one-aircraft sweeps: every 3rd). It is for sabotage_badge_neighbour.py, which runs this test once per plant; the
// result of record is the full run, no argument.
//
// Exit: 0 every row as registered; 1 a row is not; 2 an unknown argument.

#include <cstdio>
#include <cstring>
#include "../../include/BadgePlace.h"
#include "../../include/ChromeBox.h"
#include "../../include/StaleLook.h"
#include "../../include/TouchWedgePolicy.h"

using badgeplace::Avoided;
using badgeplace::Box;
using badgeplace::Contact;
using badgeplace::Placement;

namespace {

const int SCREEN = 240;
const double CD = 120.0, RD = 120.0;   // the counter's disc
const float CF = 120.0f, RF = 120.0f;  // the code's disc (DrawRadar: SCREEN_SIZE / 2 and SCREEN_SIZE * 0.5)
const int INSET = 4;                   // DrawRadar: discgeom::DISC_TEXT_INSET_PX / 2
const int CW = 6, FH = 8;              // Font0 at size 1
const int STEP = 9;                    // BADGE_ROW_PX: the tag stack's pitch, and the step
const int HOLD = 2;                    // BADGE_HOLD_PX
const int LABEL_W = 8 * CW, LABEL_H = 2 * (FH + 1), LABEL_D = 5;
const int STALE_PAD_X = 4, STALE_PAD_Y = 3, STALE_STRIP_GAP = 2;   // AM.cpp :192-195
const int ID_CHARS = 16, IP_CHARS = 15;
const int MAXC = 3;
// The sweeps' strides: the full run's, unless --sparse (main).
int strideP2A = 12, strideP2B = 2, strideFarA = 12, strideOne = 1;

// ---- this file's own counter --------------------------------------------------------------------------------------

bool Overlap(const Box& a, const Box& b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }

// Every pixel centre of b within RD - INSET of the centre: the farthest pixel of a box is one of its four corners.
bool FitsHere(const Box& b)
{
    const double lim = RD - INSET;
    const int xs[2] = { b.x0, b.x1 - 1 }, ys[2] = { b.y0, b.y1 - 1 };
    for (int i = 0; i < 2; ++i)
        for (int j = 0; j < 2; ++j) {
            const double dx = xs[i] + 0.5 - CD, dy = ys[j] + 0.5 - CD;
            if (dx * dx + dy * dy > lim * lim) return false;
        }
    return true;
}

bool OnDisc(int x, int y)
{
    const double dx = x + 0.5 - CD, dy = y + 0.5 - CD;
    return dx * dx + dy * dy <= RD * RD;
}

bool SameP(const Placement& a, const Placement& b) { return a.mirrored == b.mirrored && a.dx == b.dx && a.dy == b.dy; }

// ---- aircraft --------------------------------------------------------------------------------------------------

struct Spec { int tags; int special; bool withNew; };   // tags: the NEAR/HIGH/FAST stack (0..3); special: 0, 3 or 4 chars

Box LeftBox(int ax, int ay, int tags)
{
    const int w = 4 * CW;
    return Box{ ax - w - 9, ay - 4 - STEP * (tags - 1), ax - 9, ay - 4 + FH };
}
Box RightBox(int ax, int ay, int specialChars, bool withNew)
{
    const int ws = specialChars * CW, wn = withNew ? 3 * CW : 0;
    return Box{ ax + 11, specialChars ? ay - 3 : ay + 6, ax + 11 + (ws > wn ? ws : wn), (withNew ? ay + 6 : ay - 3) + FH };
}
int Badges(const Spec& s, int group) { return group == 0 ? (s.special ? 1 : 0) + (s.withNew ? 1 : 0) : s.tags; }

// DrawRadar's order: the right group first, then the left stack.
Contact Make(unsigned long key, int x, int y, const Spec& s, bool label, bool wasHome, int* badgesPerGroup = nullptr)
{
    Contact c{};
    c.key = key;
    c.ax = x;
    c.n = 0;
    if (s.special || s.withNew) {
        if (badgesPerGroup) badgesPerGroup[c.n] = Badges(s, 0);
        c.groups[c.n++] = RightBox(x, y, s.special, s.withNew);
    }
    if (s.tags) {
        if (badgesPerGroup) badgesPerGroup[c.n] = Badges(s, 1);
        c.groups[c.n++] = LeftBox(x, y, s.tags);
    }
    c.hasLabel = label;
    c.label = Box{ x + LABEL_D, y + LABEL_D, x + LABEL_D + LABEL_W, y + LABEL_D + LABEL_H };
    c.wasHome = wasHome;
    return c;
}

void Resolve(const Contact* cs, int n, const Box* fixed, int nFixed, Avoided* out)
{
    int order[MAXC];
    Box obstacles[chromebox::kMaxKeepOuts + 2 * MAXC];
    Box labels[MAXC];
    badgeplace::ResolveAll(cs, n, fixed, nFixed, CF, RF, INSET, STEP, HOLD, out, order, obstacles, labels);
}

// Main after #883: every aircraft at PlaceAll's answer.
void StepOff(const Contact* cs, int n, Avoided* out)
{
    for (int i = 0; i < n; ++i) out[i] = Avoided{ badgeplace::PlaceAll(cs[i].groups, cs[i].n, cs[i].ax, CF, RF, INSET), 0, false };
}

Box Placed(const Contact& c, const Avoided& a, int g) { return badgeplace::Apply(a.p, c.groups[g], c.ax); }

int CrossPairs(const Contact* cs, int n, const Avoided* out)
{
    int pairs = 0;
    for (int i = 0; i < n; ++i)
        for (int j = i + 1; j < n; ++j)
            for (int a = 0; a < cs[i].n; ++a)
                for (int b = 0; b < cs[j].n; ++b) pairs += Overlap(Placed(cs[i], out[i], a), Placed(cs[j], out[j], b));
    return pairs;
}
int OwnOverlaps(const Contact* cs, int n, const Avoided* out)
{
    int k = 0;
    for (int i = 0; i < n; ++i)
        if (cs[i].n == 2 && Overlap(Placed(cs[i], out[i], 0), Placed(cs[i], out[i], 1))) ++k;
    return k;
}
int NotFit(const Contact* cs, int n, const Avoided* out)
{
    int k = 0;
    for (int i = 0; i < n; ++i)
        for (int g = 0; g < cs[i].n; ++g) k += !FitsHere(Placed(cs[i], out[i], g));
    return k;
}
int LabelHitsOf(const Contact* cs, int n, const Avoided* out, int i)
{
    int k = 0;
    for (int g = 0; g < cs[i].n; ++g)
        for (int j = 0; j < n; ++j)
            if (j != i && cs[j].hasLabel) k += Overlap(Placed(cs[i], out[i], g), cs[j].label);
    return k;
}
int KbMeets(const Contact* cs, int n, const Avoided* out, const Box* fixed, int nFixed)
{
    int k = 0;
    for (int i = 0; i < n; ++i)
        for (int g = 0; g < cs[i].n; ++g)
            for (int f = 0; f < nFixed; ++f) k += Overlap(Placed(cs[i], out[i], g), fixed[f]);
    return k;
}

// ---- the fixed boxes, from the firmware's functions ---------------------------------------------------------------

enum Fam { F_NONE = -1, F_STALE = 0, F_NODATA = 1, F_VERIFY = 2, F_VERIFY_REMEDY = 3 };
const char* const kFamName[4] = { "Stale", "NoData", "Verify", "Verify+remedy" };

struct KbSet { int fam; bool strip; bool clock; int dots; };

Box FromRect(const chromebox::Rect& r) { return Box{ r.x0, r.y0, r.x1, r.y1 }; }
chromebox::Rect FromStale(const stalelook::Rect& r) { return chromebox::Rect{ r.x, r.y, r.x + r.w, r.y + r.h }; }

// The list the pre-pass builds for this state, through chromebox::KeepOuts.
int BuildKb(const KbSet& k, Box* out)
{
    const int stripW = (11 + ID_CHARS) * CW + 12, stripH = 3 * (FH + 2) + 6;   // StripBoxFor: line3 + 12; 3 rows
    const int stripY = touchwedge::StripTopY(stripW, stripH, SCREEN);
    const chromebox::Rect strip{ SCREEN / 2 - 1 - stripW / 2, stripY, SCREEN / 2 - 1 - stripW / 2 + stripW, stripY + stripH };
    chromebox::Rect stale{}, remedy{};
    bool hasRemedy = false;
    if (k.fam != F_NONE) {
        const stalelook::Family f = k.fam == F_STALE ? stalelook::Family::Stale
                                  : k.fam == F_NODATA ? stalelook::Family::NoData : stalelook::Family::Verify;
        const int belowY = k.strip ? strip.y1 + STALE_STRIP_GAP : 0;
        const stalelook::Rect b = stalelook::BannerBox(2 * CW * (int)strlen(stalelook::Widest(f, "NEEDS VERIFY")),
                                                       2 * FH, STALE_PAD_X, STALE_PAD_Y, belowY, SCREEN);
        stale = FromStale(b);
        stalelook::Remedy rr;
        if (k.fam == F_VERIFY_REMEDY && stalelook::RemedyRow(b, IP_CHARS * CW, FH, SCREEN, &rr)) {
            remedy = FromStale(rr.ground);
            hasRemedy = true;
        }
    }
    chromebox::Rect r[chromebox::kMaxKeepOuts];
    const int n = chromebox::KeepOuts(k.fam != F_NONE ? &stale : nullptr, hasRemedy ? &remedy : nullptr,
                                      k.strip ? &strip : nullptr, k.clock, 5 * CW, FH, k.dots, SCREEN, r);
    for (int i = 0; i < n; ++i) out[i] = FromRect(r[i]);
    return n;
}

void PrintKb(const char* name, const Box* kb, int n)
{
    printf("    %-34s", name);
    for (int i = 0; i < n; ++i) printf(" (%d,%d)-(%d,%d)", kb[i].x0, kb[i].y0, kb[i].x1, kb[i].y1);
    printf("\n");
}

// #883's configurations (test_badge_edge.cpp): the ten single groups and every LEFT x RIGHT pair.
int Configs883(Spec* out)
{
    int n = 0;
    for (int t = 1; t <= 3; ++t) out[n++] = Spec{ t, 0, false };
    const Spec right[7] = { { 0, 3, false }, { 0, 3, false }, { 0, 4, false }, { 0, 0, true },
                            { 0, 3, true },  { 0, 3, true },  { 0, 4, true } };   // MIL SPC HELI NEW MIL+NEW SPC+NEW HELI+NEW
    for (int r = 0; r < 7; ++r) out[n++] = right[r];
    for (int t = 1; t <= 3; ++t)
        for (int r = 0; r < 7; ++r) out[n++] = Spec{ t, right[r].special, right[r].withNew };
    return n;   // 31
}

// ---- P2: two aircraft ---------------------------------------------------------------------------------------------

// The tag assignments of NEAR/HIGH/FAST over A and B (each to A, to B, or to neither: 27) collapse to the counts each
// aircraft holds, since all three tags are 4 characters; each count pair is weighted by how many assignments give it.
struct Pair { int ta, tb; long mult; };
const Pair kPairs[10] = { { 0, 0, 1 }, { 1, 0, 3 }, { 0, 1, 3 }, { 2, 0, 3 }, { 0, 2, 3 },
                          { 1, 1, 6 }, { 3, 0, 1 }, { 0, 3, 1 }, { 2, 1, 3 }, { 1, 2, 3 } };
const Spec kRight[4] = { { 0, 0, false }, { 0, 3, false }, { 0, 0, true }, { 0, 3, true } };   // none MIL NEW MIL+NEW
const char* const kRightName[4] = { "none", "MIL", "NEW", "MIL+NEW" };

struct SweepStats {
    long scenes = 0, placedScenes = 0, refusedScenes = 0;
    long crossPlaced = 0, crossRefused = 0, crossStepOff = 0, crossStepOffScenes = 0;
    long notFit = 0, ownFix = 0, ownStepOff = 0;
    long labelWorse = 0, labelBefore = 0, labelAfter = 0;
    long moved = 0, flips = 0, kUse[badgeplace::kAvoidCandidates] = {}, maxRows = 0;
    long orderDiffs = 0;
    long refusedAircraft = 0, refusedTall = 0, refusedWide = 0, refusedColocated = 0, refusedSingle = 0;
    long kbPlaced = 0, kbStepOff = 0, kbStepOffTop = 0, kbStepOffBottom = 0;
    long refusedByCfg[10][4][4] = {};
    // The denominators (REG_BADGES (H14), fe's ruling A): aircraft with a badge; scenes the fix leaves a meet in
    // (residual); scenes main draws a meet in; NEW-GAP = residual scenes main draws clear (graded 0); WORSE = residual
    // scenes with more meets than main's (printed).
    long withBadge = 0, residual = 0, mainColliding = 0, newGap = 0, worseThanMain = 0;
};

// Grade one scene (cs in key order). w: the scene's weight. badges[i][g]: badges in contact i's group g.
void GradeScene(const Contact* cs, int n, int (*badges)[2], const Box* kb, int nKb, long w, SweepStats& st,
                int cfgPair, int cfgRa, int cfgRb)
{
    Avoided fix[MAXC], off[MAXC], rev[MAXC];
    Resolve(cs, n, kb, nKb, fix);
    StepOff(cs, n, off);
    // O1: the same contacts, input reversed, same keys.
    Contact rc[MAXC] = {};
    for (int i = 0; i < n; ++i) rc[i] = cs[n - 1 - i];
    Resolve(rc, n, kb, nKb, rev);
    for (int i = 0; i < n; ++i) {
        const Avoided& a = fix[i];
        const Avoided& b = rev[n - 1 - i];
        if (!SameP(a.p, b.p) || a.k != b.k || a.refused != b.refused) { st.orderDiffs += w; break; }
    }

    st.scenes += w;
    bool refused = false;
    for (int i = 0; i < n; ++i)
        if (fix[i].refused) {
            refused = true;
            st.refusedAircraft += w;
            bool tall = false, colocated = cs[i].n == 2;
            for (int g = 0; g < cs[i].n; ++g) tall = tall || badges[i][g] >= 2;
            for (int j = 0; j < n; ++j) colocated = colocated || cs[j].n == 2;
            (tall ? st.refusedTall : st.refusedWide) += w;
            (colocated ? st.refusedColocated : st.refusedSingle) += w;
            if (cfgPair >= 0) st.refusedByCfg[cfgPair][cfgRa][cfgRb] += w;
        }
    const int cross = CrossPairs(cs, n, fix);
    if (refused) { st.refusedScenes += w; st.crossRefused += (long)cross * w; }
    else { st.placedScenes += w; st.crossPlaced += (long)cross * w; }
    const int crossOff = CrossPairs(cs, n, off);
    st.crossStepOff += (long)crossOff * w;
    if (crossOff) st.crossStepOffScenes += w;
    st.notFit += (long)NotFit(cs, n, fix) * w;
    st.ownFix += (long)OwnOverlaps(cs, n, fix) * w;
    st.ownStepOff += (long)OwnOverlaps(cs, n, off) * w;
    bool worse = false;
    for (int i = 0; i < n; ++i) {
        const int before = LabelHitsOf(cs, n, off, i), after = LabelHitsOf(cs, n, fix, i);
        st.labelBefore += (long)before * w;
        st.labelAfter += (long)after * w;
        if (after > before) worse = true;
        if (fix[i].k != 0) {
            st.moved += w;
            st.kUse[fix[i].k] += w;
            const long rows = (fix[i].p.dy - off[i].p.dy) / STEP;
            if ((rows < 0 ? -rows : rows) > st.maxRows) st.maxRows = rows < 0 ? -rows : rows;
            if (fix[i].p.mirrored != off[i].p.mirrored) st.flips += w;
        }
    }
    if (worse) st.labelWorse += w;
    long fixKb = 0, offKb = 0;
    if (nKb) {
        fixKb = KbMeets(cs, n, fix, kb, nKb);
        offKb = KbMeets(cs, n, off, kb, nKb);
        if (!refused) st.kbPlaced += fixKb * w;
        st.kbStepOff += offKb * w;
    }
    for (int i = 0; i < n; ++i)
        if (cs[i].n > 0) st.withBadge += w;
    const long fixMeets = cross + fixKb, mainMeets = crossOff + offKb;
    if (mainMeets > 0) st.mainColliding += w;
    if (fixMeets > 0) {
        st.residual += w;
        if (mainMeets == 0) st.newGap += w;
        if (fixMeets > mainMeets) st.worseThanMain += w;
    }
}

// P2 (band: 0 every A position, 1 only A with y <= 60 or y >= 180). nKb boxes in kb.
void SweepP2(const Box* kb, int nKb, int band, SweepStats& st, long* topOff, long* bottomOff)
{
    for (int ay = 0; ay < SCREEN; ay += strideP2A)
        for (int ax = 0; ax < SCREEN; ax += strideP2A) {
            if (!OnDisc(ax, ay)) continue;
            const bool top = ay <= 60, bottom = ay >= 180;
            if (band == 1 && !top && !bottom) continue;
            for (int dy = -24; dy <= 24; dy += strideP2B)
                for (int dx = -36; dx <= 36; dx += strideP2B) {
                    const int bx = ax + dx, by = ay + dy;
                    if (!OnDisc(bx, by)) continue;
                    for (int p = 0; p < 10; ++p)
                        for (int ra = 0; ra < 4; ++ra)
                            for (int rb = 0; rb < 4; ++rb) {
                                const Spec sa{ kPairs[p].ta, kRight[ra].special, kRight[ra].withNew };
                                const Spec sb{ kPairs[p].tb, kRight[rb].special, kRight[rb].withNew };
                                int badges[2][2] = {};
                                const Contact cs[2] = { Make(1, ax, ay, sa, true, true, badges[0]),
                                                        Make(2, bx, by, sb, true, true, badges[1]) };
                                const long before = st.kbStepOff;
                                GradeScene(cs, 2, badges, kb, nKb, kPairs[p].mult, st, p, ra, rb);
                                if (nKb && top) *topOff += st.kbStepOff - before;
                                if (nKb && bottom) *bottomOff += st.kbStepOff - before;
                            }
                }
        }
}

// NC2: far neighbours, |dx| >= 80 or |dy| >= 40. Returns the aircraft moved (weighted); *cases the scenes; *defect the
// movers in a scene where main's placement has no meeting pair (graded 0, REG_BADGES (H14)). A far neighbour can still
// move a tag: PlaceAll's inward walk brings two far-apart aircraft's tags together (REG_BADGES (H13) D3: every mover
// clears a collision main draws).
long SweepFar(long* cases, long* defect)
{
    long moved = 0;
    for (int ay = 0; ay < SCREEN; ay += strideFarA)
        for (int ax = 0; ax < SCREEN; ax += strideFarA) {
            if (!OnDisc(ax, ay)) continue;
            int offs[200][2], no = 0;
            for (int dy = -24; dy <= 24; dy += 2) { offs[no][0] = -80; offs[no++][1] = dy; offs[no][0] = 80; offs[no++][1] = dy; }
            for (int dx = -36; dx <= 36; dx += 2) { offs[no][0] = dx; offs[no++][1] = -40; offs[no][0] = dx; offs[no++][1] = 40; }
            for (int o = 0; o < no; ++o) {
                const int bx = ax + offs[o][0], by = ay + offs[o][1];
                if (!OnDisc(bx, by)) continue;
                for (int p = 0; p < 10; ++p)
                    for (int ra = 0; ra < 4; ++ra)
                        for (int rb = 0; rb < 4; ++rb) {
                            const Spec sa{ kPairs[p].ta, kRight[ra].special, kRight[ra].withNew };
                            const Spec sb{ kPairs[p].tb, kRight[rb].special, kRight[rb].withNew };
                            const Contact cs[2] = { Make(1, ax, ay, sa, true, true), Make(2, bx, by, sb, true, true) };
                            Avoided out[2], off[2];
                            Resolve(cs, 2, nullptr, 0, out);
                            StepOff(cs, 2, off);
                            *cases += kPairs[p].mult;
                            const bool mainMeets = CrossPairs(cs, 2, off) > 0;
                            for (int i = 0; i < 2; ++i)
                                if (out[i].k != 0) {
                                    moved += kPairs[p].mult;
                                    if (!mainMeets) *defect += kPairs[p].mult;
                                }
                        }
            }
        }
    return moved;
}

// P3: three aircraft, one highlight tag each (NEAR, HIGH, FAST), no right group.
void SweepP3(SweepStats& st)
{
    const Spec one{ 1, 0, false };
    for (int ay = 0; ay < SCREEN; ay += 24)
        for (int ax = 0; ax < SCREEN; ax += 24) {
            if (!OnDisc(ax, ay)) continue;
            for (int by = -16; by <= 16; by += 4)
                for (int bx = -24; bx <= 24; bx += 4) {
                    if (!OnDisc(ax + bx, ay + by)) continue;
                    for (int cy = -16; cy <= 16; cy += 4)
                        for (int cx = -24; cx <= 24; cx += 4) {
                            if (!OnDisc(ax + cx, ay + cy)) continue;
                            int badges[3][2] = {};
                            const Contact cs[3] = { Make(1, ax, ay, one, true, true, badges[0]),
                                                    Make(2, ax + bx, ay + by, one, true, true, badges[1]),
                                                    Make(3, ax + cx, ay + cy, one, true, true, badges[2]) };
                            GradeScene(cs, 3, badges, nullptr, 0, 1, st, -1, 0, 0);
                        }
                }
        }
}

// One pass of B (HIGH) by A (NEAR, at the centre) at 1 px a frame along (dx, dy), s = -40..+40, offset `offset` px across
// the pass plus the fixed noise (0, +1, 0, -1). A REVERSAL is a frame whose choice differs from the last frame's and
// equals the one before it. Counted without the hold (every frame "was at home") and with it, split into HOME reversals
// (K0 on either side) and reversals inside the away set. aMoved: frames where A, first in key order, moved.
struct PassCount { long noHold, home, away, aMoved; };
PassCount Pass(int dx, int dy, int offset)
{
    static const int noise[4] = { 0, 1, 0, -1 };
    const Spec one{ 1, 0, false };
    const int px = -dy, py = dx;
    PassCount c{ 0, 0, 0, 0 };
    for (int mode = 0; mode < 2; ++mode) {
        int prev1 = -1, prev2 = -1;
        bool wasHome = true;
        for (int s = -40; s <= 40; ++s) {
            const int t = s + 40, across = offset + noise[t % 4];
            const Contact cs[2] = { Make(1, 120, 120, one, true, true),
                                    Make(2, 120 + s * dx + across * px, 120 + s * dy + across * py, one, true,
                                         mode == 0 ? true : wasHome) };
            Avoided out[2];
            Resolve(cs, 2, nullptr, 0, out);
            if (out[0].k != 0) ++c.aMoved;
            const int k = out[1].k;
            if (t >= 2 && k != prev1 && k == prev2) {
                if (mode == 0) ++c.noHold;
                else if (k == 0 || prev1 == 0) ++c.home;
                else ++c.away;
            }
            prev2 = prev1;
            prev1 = k;
            wasHome = k == 0;
        }
    }
    return c;
}

void PrintSweep(const char* name, const SweepStats& s)
{
    printf("  %s: scenes %ld (placed %ld, refused %ld)\n", name, s.scenes, s.placedScenes, s.refusedScenes);
    printf("    D   aircraft with a badge %ld, refused %ld (%.4f%%) | scenes %ld: residual %ld (%.4f%%), main colliding %ld "
           "(%.4f%%) | NEW-GAP %ld | WORSE than main %ld\n", s.withBadge, s.refusedAircraft,
           s.withBadge ? 100.0 * s.refusedAircraft / s.withBadge : 0.0, s.scenes, s.residual,
           s.scenes ? 100.0 * s.residual / s.scenes : 0.0, s.mainColliding, s.scenes ? 100.0 * s.mainColliding / s.scenes : 0.0,
           s.newGap, s.worseThanMain);
    printf("    N1  cross-aircraft group pairs meeting, placed scenes: %ld | in refused scenes: %ld\n", s.crossPlaced, s.crossRefused);
    printf("    N1c the same, step OFF (PlaceAll only, main): %ld pairs in %ld scenes\n", s.crossStepOff, s.crossStepOffScenes);
    printf("    N2  refused aircraft: %ld (an aircraft with a group of 2+ badges: %ld, else %ld; in a scene with a "
           "two-group aircraft: %ld, else %ld)\n", s.refusedAircraft, s.refusedTall, s.refusedWide, s.refusedColocated,
           s.refusedSingle);
    printf("    N3  placed groups that do not fit: %ld\n", s.notFit);
    printf("    N4  own LEFT/RIGHT groups meeting: fix %ld, step off %ld\n", s.ownFix, s.ownStepOff);
    printf("    N5  scenes with an aircraft's label pairs AFTER > BEFORE: %ld | label pairs before %ld, after %ld\n",
           s.labelWorse, s.labelBefore, s.labelAfter);
    printf("    O1  scenes whose answer changes with the input order reversed: %ld\n", s.orderDiffs);
    printf("    moved aircraft %ld, of them flipped %ld; largest move %ld rows (%ld px); candidate use:", s.moved, s.flips,
           s.maxRows, s.maxRows * STEP);
    for (int k = 1; k < badgeplace::kAvoidCandidates; ++k) printf(" K%d %ld", k, s.kUse[k]);
    printf("\n");
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && strcmp(argv[1], "--sparse") == 0) {
        strideP2A = 24;
        strideP2B = 4;
        strideFarA = 24;
        strideOne = 3;
        printf("SPARSE: P2 A every 24th, B step 4; NC2 A every 24th; one-aircraft sweeps every 3rd\n");
    } else if (argc != 1) {
        printf("usage: test_badge_neighbour [--sparse]\n");
        return 2;
    }
    int fail = 0;
    auto Fail = [&](const char* row, const char* what, long v) { printf("FAIL %s: %s (%ld)\n", row, what, v); fail = 1; };

    // ---- NC3: the counter ----------------------------------------------------------------------------------------
    {
        const Box a{ 10, 10, 20, 20 }, over{ 15, 15, 25, 25 }, apart{ 30, 30, 40, 40 }, touch{ 20, 10, 30, 20 };
        const int o = Overlap(a, over), d = Overlap(a, apart), t = Overlap(a, touch);
        printf("NC3 the counter: overlapping %d, disjoint %d, touching at an exclusive edge %d\n", o, d, t);
        if (o != 1 || d != 0 || t != 0) Fail("NC3", "the counter is wrong", o * 100 + d * 10 + t);
    }

    // ---- the fixed boxes ---------------------------------------------------------------------------------------
    const chromebox::Rect clock = chromebox::ClockBox(5 * CW, FH, SCREEN), dots4 = chromebox::DotsBox(4, SCREEN),
                          dots2 = chromebox::DotsBox(2, SCREEN);
    printf("KB the clock (\"88:88\", 30 x 8): (%d,%d)-(%d,%d); dots, 4: (%d,%d)-(%d,%d); dots, 2: (%d,%d)-(%d,%d)\n",
           clock.x0, clock.y0, clock.x1, clock.y1, dots4.x0, dots4.y0, dots4.x1, dots4.y1, dots2.x0, dots2.y0, dots2.x1,
           dots2.y1);
    printf("CR1 the clock's row: ClockRowY(240) = %d (graded 210); its box graded (105,210)-(135,218)\n",
           chromebox::ClockRowY(SCREEN));
    if (chromebox::ClockRowY(SCREEN) != 210 || clock.x0 != 105 || clock.y0 != 210 || clock.x1 != 135 || clock.y1 != 218)
        Fail("CR1", "the clock's row or box moved", chromebox::ClockRowY(SCREEN));
    KbSet sets[16];
    int nSets = 0;
    for (int f = 0; f < 4; ++f)
        for (int s = 0; s < 2; ++s)
            for (int d = 0; d < 2; ++d) sets[nSets++] = KbSet{ f, s == 1, true, d == 0 ? 4 : 2 };
    for (int i = 0; i < nSets; ++i) {
        Box kb[chromebox::kMaxKeepOuts];
        const int n = BuildKb(sets[i], kb);
        char name[64];
        snprintf(name, sizeof name, "%s, strip %s, dots %d:", kFamName[sets[i].fam], sets[i].strip ? "on" : "off", sets[i].dots);
        PrintKb(name, kb, n);
    }

    // ---- P2 ------------------------------------------------------------------------------------------------------
    SweepStats p2;
    long unusedT = 0, unusedB = 0;
    SweepP2(nullptr, 0, 0, p2, &unusedT, &unusedB);
    PrintSweep("P2 (A every 12th position, B at (-36..36, -24..24) step 2, 27 tag assignments x 16 right groups)", p2);
    {
        long r = 0;
        for (int p = 0; p < 10; ++p)
            for (int a = 0; a < 4; ++a)
                for (int b = 0; b < 4; ++b)
                    if (p2.refusedByCfg[p][a][b] && r++ < 24)
                        printf("    N2 refused: A %d tags + %s, B %d tags + %s: %ld\n", kPairs[p].ta, kRightName[a],
                               kPairs[p].tb, kRightName[b], p2.refusedByCfg[p][a][b]);
    }

    // The owner's single case: A NEAR at the centre, B HIGH at (+4, +2).
    long ownerStepOff = 0, ownerFix = 0;
    {
        const Spec one{ 1, 0, false };
        const Contact cs[2] = { Make(1, 120, 120, one, true, true), Make(2, 124, 122, one, true, true) };
        Avoided fix[2], off[2];
        Resolve(cs, 2, nullptr, 0, fix);
        StepOff(cs, 2, off);
        ownerStepOff = CrossPairs(cs, 2, off);
        ownerFix = CrossPairs(cs, 2, fix);
        printf("  N1c owner's case (A NEAR at (120,120), B HIGH at (124,122)): step off %ld pair(s); fix %ld (B: K%d%s)\n",
               ownerStepOff, ownerFix, fix[1].k, fix[1].refused ? ", REFUSED" : "");
    }

    // ---- P3 ------------------------------------------------------------------------------------------------------
    SweepStats p3;
    SweepP3(p3);
    PrintSweep("P3 (three aircraft, one tag each; A every 24th, B and C at (-24..24, -16..16) step 4)", p3);

    if (p2.crossPlaced != 0) Fail("N1", "P2 placed scenes with meeting pairs", p2.crossPlaced);
    if (p3.crossPlaced != 0) Fail("N1", "P3 placed scenes with meeting pairs", p3.crossPlaced);
    if (p2.crossStepOff == 0) Fail("N1c", "P2 step off found nothing: the counter is blind", 0);
    if (p3.crossStepOff == 0) Fail("N1c", "P3 step off found nothing: the counter is blind", 0);
    if (ownerStepOff == 0) Fail("N1c", "the owner's case does not collide with the step off", 0);
    if (ownerFix != 0) Fail("N1", "the owner's case still collides", ownerFix);
    // N2 is printed, not graded (fe's ruling A, REG_BADGES (H14)): a refusal leaves a collision main already draws, so
    // what is graded is that the step never makes one main does not (NEW-GAP).
    printf("  N2 refused, printed (ruling A): P2 %ld of %ld aircraft with a badge, P3 %ld of %ld | NG NEW-GAP: P2 %ld, P3 %ld\n",
           p2.refusedAircraft, p2.withBadge, p3.refusedAircraft, p3.withBadge, p2.newGap, p3.newGap);
    if (p2.newGap || p3.newGap) Fail("NG", "a residual collision main draws clear", p2.newGap + p3.newGap);
    if (p2.residual == 0 || p2.mainColliding == 0) Fail("NG", "vacuous (no residual or no main collision in P2)", 0);
    if (p2.notFit || p3.notFit) Fail("N3", "placed groups that do not fit", p2.notFit + p3.notFit);
    if (p2.ownFix || p2.ownStepOff) Fail("N4", "an aircraft's own groups meet", p2.ownFix + p2.ownStepOff);
    if (p2.labelWorse || p3.labelWorse) Fail("N5", "an aircraft over more labels than before", p2.labelWorse + p3.labelWorse);
    if (p2.orderDiffs || p3.orderDiffs) Fail("O1", "the answer depends on the input order", p2.orderDiffs + p3.orderDiffs);

    // ---- NC1: no neighbour ---------------------------------------------------------------------------------------
    Spec c883[31];
    const int n883 = Configs883(c883);
    {
        long cases = 0, diffs = 0;
        for (int ay = 0; ay < SCREEN; ay += strideOne)
            for (int ax = 0; ax < SCREEN; ax += strideOne) {
                if (!OnDisc(ax, ay)) continue;
                for (int c = 0; c < n883; ++c)
                    for (int h = 0; h < 2; ++h) {
                        const Contact cs[1] = { Make(1, ax, ay, c883[c], true, h == 1) };
                        Avoided fix[1], off[1];
                        Resolve(cs, 1, nullptr, 0, fix);
                        StepOff(cs, 1, off);
                        ++cases;
                        if (!SameP(fix[0].p, off[0].p) || fix[0].k != 0 || fix[0].refused) ++diffs;
                    }
            }
        printf("NC1 no neighbour (every position, #883's %d configurations, both hold bits): %ld cases, %ld differ from "
               "PlaceAll\n", n883, cases, diffs);
        if (diffs != 0) Fail("NC1", "a lone aircraft moved", diffs);
        if (cases == 0) Fail("NC1", "vacuous", 0);
    }

    // ---- NC2: far neighbour --------------------------------------------------------------------------------------
    {
        long cases = 0, defect = 0;
        const long moved = SweepFar(&cases, &defect);
        printf("NC2 far neighbour (|dx| = 80 or |dy| = 40 from A): %ld scenes, %ld aircraft moved (printed), DEFECT %ld "
               "(a mover main drew clear; graded 0)\n", cases, moved, defect);
        if (defect != 0) Fail("NC2", "a far neighbour moved a badge main drew clear", defect);
        if (cases == 0 || moved == 0) Fail("NC2", "vacuous (no scene, or no mover to grade)", cases * 10 + moved);
    }

    // ---- J1: jitter ----------------------------------------------------------------------------------------------
    {
        const int dirs[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, -1 }, { 1, -1 }, { -1, 1 } };
        long aMoved = 0;
        // Run 1's pass through the centre: printed, not graded (REG_BADGES (H14)). It never crosses a boundary twice.
        PassCount centre{ 0, 0, 0, 0 };
        for (int d = 0; d < 8; ++d) {
            const PassCount c = Pass(dirs[d][0], dirs[d][1], 0);
            centre.noHold += c.noHold;
            centre.home += c.home;
            centre.away += c.away;
            aMoved += c.aMoved;
        }
        printf("J1 B (HIGH) passes A (NEAR, at the centre) at 1 px a frame, -40..+40, noise (0,+1,0,-1) px across the pass\n");
        printf("  J1 through the centre (printed): no hold %ld reversals | hold HOME %ld, away-set %ld\n", centre.noHold,
               centre.home, centre.away);
        // J1C, the counter's control: B along x with its left box's top on A's left box's bottom (offset 8: B's y - 4 =
        // A's y + 4), so the noise alternates touching (clear) and meeting.
        const PassCount jc = Pass(1, 0, 8);
        aMoved += jc.aMoved;
        printf("  J1C touching pass: no hold %ld reversals (graded > 0: the counter sees a reversal) | hold HOME %ld (graded 0), "
               "away-set %ld\n", jc.noHold, jc.home, jc.away);
        // J1+: every direction, every offset across the pass from -12 to +12.
        PassCount plus{ 0, 0, 0, 0 };
        long passes = 0;
        for (int d = 0; d < 8; ++d) {
            PassCount dir{ 0, 0, 0, 0 };
            for (int o = -12; o <= 12; ++o) {
                const PassCount c = Pass(dirs[d][0], dirs[d][1], o);
                dir.noHold += c.noHold;
                dir.home += c.home;
                dir.away += c.away;
                aMoved += c.aMoved;
                ++passes;
            }
            printf("    J1+ direction (%d,%d), offsets -12..12: no hold %ld | hold HOME %ld, away-set %ld\n", dirs[d][0],
                   dirs[d][1], dir.noHold, dir.home, dir.away);
            plus.noHold += dir.noHold;
            plus.home += dir.home;
            plus.away += dir.away;
        }
        printf("  J1+ %ld passes: no hold %ld reversals (printed) | hold HOME %ld (graded 0), away-set %ld (printed) | A moved "
               "%ld\n", passes, plus.noHold, plus.home, plus.away, aMoved);
        if (jc.noHold == 0) Fail("J1C", "the touching pass shows no reversal: the counter cannot see one", 0);
        if (jc.home != 0) Fail("J1C", "home reversals with the hold", jc.home);
        if (plus.home != 0) Fail("J1+", "home reversals with the hold", plus.home);
        if (aMoved != 0) Fail("J1", "A (first in key order, no obstacle) moved", aMoved);
    }

    // ---- KO1(a) / KO2: A alone in the top and bottom bands, every fixed-box state -----------------------------------
    SweepStats ko;
    long koTopOff = 0, koBottomOff = 0, koCases = 0;
    long koStN[16][2] = {}, koStR[16][2] = {};   // per fixed-box state, top / bottom band: with a badge, refused
    for (int i = 0; i < nSets; ++i) {
        Box kb[chromebox::kMaxKeepOuts];
        const int nKb = BuildKb(sets[i], kb);
        for (int ay = 0; ay < SCREEN; ay += strideOne) {
            const bool top = ay <= 60, bottom = ay >= 180;
            if (!top && !bottom) continue;
            for (int ax = 0; ax < SCREEN; ax += strideOne) {
                if (!OnDisc(ax, ay)) continue;
                for (int c = 0; c < n883; ++c) {
                    int badges[1][2] = {};
                    const Contact cs[1] = { Make(1, ax, ay, c883[c], true, true, badges[0]) };
                    const long before = ko.kbStepOff, nBefore = ko.withBadge, rBefore = ko.refusedAircraft;
                    GradeScene(cs, 1, badges, kb, nKb, 1, ko, -1, 0, 0);
                    ++koCases;
                    (top ? koTopOff : koBottomOff) += ko.kbStepOff - before;
                    koStN[i][top ? 0 : 1] += ko.withBadge - nBefore;
                    koStR[i][top ? 0 : 1] += ko.refusedAircraft - rBefore;
                }
            }
        }
    }
    printf("KO1(a) A alone, top band (y <= 60) and bottom band (y >= 180), #883's configurations, %d fixed-box states: "
           "%ld cases\n", nSets, koCases);
    printf("  KO1  groups meeting a fixed box, placed cases: %ld | KO1c step off: top band %ld, bottom band %ld\n",
           ko.kbPlaced, koTopOff, koBottomOff);
    PrintSweep("KO1(a)", ko);
    printf("  KO2  refused, printed (ruling A): %ld of %ld aircraft with a badge (a group of 2+ badges: %ld, single-badge: "
           "%ld); by state, top band | bottom band:\n", ko.refusedAircraft, ko.withBadge, ko.refusedTall, ko.refusedWide);
    for (int i = 0; i < nSets; ++i)
        printf("    %-14s strip %-3s dots %d: top %ld/%ld (%.4f%%) | bottom %ld/%ld (%.4f%%)\n", kFamName[sets[i].fam],
               sets[i].strip ? "on" : "off", sets[i].dots, koStR[i][0], koStN[i][0],
               koStN[i][0] ? 100.0 * koStR[i][0] / koStN[i][0] : 0.0, koStR[i][1], koStN[i][1],
               koStN[i][1] ? 100.0 * koStR[i][1] / koStN[i][1] : 0.0);
    if (ko.kbPlaced != 0) Fail("KO1", "placed groups meet a fixed box", ko.kbPlaced);
    if (koTopOff == 0) Fail("KO1c", "the top band's step off meets nothing: blind", 0);
    if (koBottomOff == 0) Fail("KO1c", "the bottom band's step off meets nothing: blind", 0);
    if (ko.notFit != 0) Fail("N3", "KO1(a) placed groups that do not fit", ko.notFit);

    // ---- KO1(b): P2 with A in the bands --------------------------------------------------------------------------
    SweepStats kob;
    long kobTopOff = 0, kobBottomOff = 0;
    const KbSet bSets[4] = { { F_STALE, false, true, 4 }, { F_NODATA, false, true, 2 }, { F_VERIFY_REMEDY, false, true, 4 },
                             { F_STALE, true, true, 4 } };
    for (int i = 0; i < 4; ++i) {
        Box kb[chromebox::kMaxKeepOuts];
        const int nKb = BuildKb(bSets[i], kb);
        SweepP2(kb, nKb, 1, kob, &kobTopOff, &kobBottomOff);
    }
    PrintSweep("KO1(b) P2 with A in the bands, 4 fixed-box states (Stale/4 dots, NoData/2, Verify+remedy/4, Stale+strip/4)", kob);
    printf("  KO1  groups meeting a fixed box, placed scenes: %ld | KO1c step off: top %ld, bottom %ld\n", kob.kbPlaced,
           kobTopOff, kobBottomOff);
    if (kob.kbPlaced != 0) Fail("KO1", "KO1(b) placed groups meet a fixed box", kob.kbPlaced);
    if (kob.crossPlaced != 0) Fail("N1", "KO1(b) placed scenes with meeting pairs", kob.crossPlaced);
    if (kobTopOff == 0 || kobBottomOff == 0) Fail("KO1c", "KO1(b) step off meets nothing in a band: blind", kobTopOff * 1000 + kobBottomOff);
    if (kob.notFit != 0) Fail("N3", "KO1(b) placed groups that do not fit", kob.notFit);
    if (kob.orderDiffs != 0) Fail("O1", "KO1(b) answer depends on the input order", kob.orderDiffs);

    // KO2 is printed, not graded (ruling A): a refused tag is drawn where main draws it and the box is painted over it,
    // so the box stays readable; what is graded is NEW-GAP.
    printf("  NG NEW-GAP: KO1(a) %ld, KO1(b) %ld\n", ko.newGap, kob.newGap);
    if (ko.newGap || kob.newGap) Fail("NG", "a residual collision main draws clear", ko.newGap + kob.newGap);

    // ---- KO1c / KO1n: the named case ---------------------------------------------------------------------------
    {
        const Spec nearTag{ 1, 0, false };
        const Box tag = LeftBox(120, 226, 1);
        const Box d4 = FromRect(dots4), d2 = FromRect(dots2);
        printf("KO1c named case: NEAR at (120,226), tag box (%d,%d)-(%d,%d); dots 4 (%d,%d)-(%d,%d), dots 2 (%d,%d)-(%d,%d)\n",
               tag.x0, tag.y0, tag.x1, tag.y1, d4.x0, d4.y0, d4.x1, d4.y1, d2.x0, d2.y0, d2.x1, d2.y1);
        const bool geomOk = tag.x0 == 87 && tag.y0 == 222 && tag.x1 == 111 && tag.y1 == 230 && d4.x0 == 99 && d4.y0 == 221 &&
                            d4.x1 == 142 && d4.y1 == 228 && d2.x0 == 111 && d2.y0 == 221 && d2.x1 == 130 && d2.y1 == 228;
        if (!geomOk) Fail("KO1c", "the named case's rects are not the registered ones", 0);
        for (int dn = 4; dn >= 2; dn -= 2) {
            Box kb[chromebox::kMaxKeepOuts];
            const int nKb = BuildKb(KbSet{ F_NONE, false, true, dn }, kb);
            const Contact cs[1] = { Make(1, 120, 226, nearTag, true, true) };
            Avoided fix[1], off[1];
            Resolve(cs, 1, kb, nKb, fix);
            StepOff(cs, 1, off);
            const long mOff = KbMeets(cs, 1, off, kb, nKb), mFix = KbMeets(cs, 1, fix, kb, nKb);
            const bool moved = !SameP(fix[0].p, off[0].p);
            printf("  dots %d: step off meets %ld | fix meets %ld, K%d%s, %s\n", dn, mOff, mFix, fix[0].k,
                   fix[0].refused ? " REFUSED" : "", moved ? "moved" : "not moved");
            if (dn == 4 && (mOff == 0 || mFix != 0 || fix[0].refused)) Fail("KO1c", "the named case, 4 dots", mOff * 10 + mFix);
            if (dn == 2 && (mOff != 0 || mFix != 0 || moved)) Fail("KO1n", "the named case, 2 dots (touching only)", mOff * 10 + mFix);
        }
    }

    // ---- KO3: the clock not drawn ---------------------------------------------------------------------------------
    {
        Box listOff[chromebox::kMaxKeepOuts], listOn[chromebox::kMaxKeepOuts];
        const int nOff = BuildKb(KbSet{ F_NONE, false, false, 4 }, listOff);   // KeepOuts, the clock not drawn
        const int nOn = BuildKb(KbSet{ F_NONE, false, true, 4 }, listOn);
        const Box manual[1] = { FromRect(dots4) };                              // KB3 removed by hand: the dots only
        long cases = 0, diffs = 0, clockSeen = 0;
        for (int ay = 180; ay < SCREEN; ay += strideOne)
            for (int ax = 0; ax < SCREEN; ax += strideOne) {
                if (!OnDisc(ax, ay)) continue;
                for (int c = 0; c < n883; ++c) {
                    const Contact cs[1] = { Make(1, ax, ay, c883[c], true, true) };
                    Avoided a[1], b[1], on[1];
                    Resolve(cs, 1, listOff, nOff, a);
                    Resolve(cs, 1, manual, 1, b);
                    Resolve(cs, 1, listOn, nOn, on);
                    ++cases;
                    if (!SameP(a[0].p, b[0].p) || a[0].k != b[0].k) ++diffs;
                    if (!SameP(on[0].p, b[0].p)) ++clockSeen;
                }
            }
        printf("KO3 the clock not drawn (bottom band, #883's configurations): %ld cases, %ld differ from the list with KB3 "
               "removed | with the clock drawn, %ld cases move (the band can see the clock)\n", cases, diffs, clockSeen);
        if (diffs != 0) Fail("KO3", "the not-drawn clock still moves badges", diffs);
        if (cases == 0 || clockSeen == 0) Fail("KO3", "vacuous", cases * 10 + clockSeen);
    }

    // ---- KO4: the middle band, no fixed box within 3 steps ----------------------------------------------------------
    {
        long cases = 0, diffs = 0;
        for (int i = 0; i < nSets; ++i) {
            Box kb[chromebox::kMaxKeepOuts];
            const int nKb = BuildKb(sets[i], kb);
            for (int ay = 61; ay < 180; ay += strideOne)
                for (int ax = 0; ax < SCREEN; ax += strideOne) {
                    if (!OnDisc(ax, ay)) continue;
                    for (int c = 0; c < n883; ++c) {
                        const Contact cs[1] = { Make(1, ax, ay, c883[c], true, true) };
                        Avoided fix[1], off[1];
                        StepOff(cs, 1, off);
                        bool close = false;
                        for (int g = 0; g < cs[0].n && !close; ++g) {
                            const Box b = Placed(cs[0], off[0], g);
                            const int m = 3 * STEP;
                            for (int f = 0; f < nKb && !close; ++f)
                                close = Overlap(Box{ b.x0 - m, b.y0 - m, b.x1 + m, b.y1 + m }, kb[f]);
                        }
                        if (close) continue;
                        Resolve(cs, 1, kb, nKb, fix);
                        ++cases;
                        if (!SameP(fix[0].p, off[0].p) || fix[0].k != 0) ++diffs;
                    }
                }
        }
        printf("KO4 the middle band, no fixed box within 3 steps (%d fixed-box states): %ld cases, %ld differ from "
               "PlaceAll\n", nSets, cases, diffs);
        if (diffs != 0) Fail("KO4", "moved with no fixed box near", diffs);
        if (cases == 0) Fail("KO4", "vacuous", 0);
    }

    printf("%s\n", fail ? "badge neighbour: FAIL" : "badge neighbour: PASS");
    return fail;
}

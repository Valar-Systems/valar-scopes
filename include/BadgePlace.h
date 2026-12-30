#pragma once

// Where a radar badge goes, so it never runs past the round edge.
//
// A BADGE BESIDE AN AIRCRAFT NEAR THE EDGE RAN OFF THE GLASS. The highlight tags (NEAR, HIGH, FAST) sit to the
// aircraft's left and the special tag (MIL, SPC, HELI) and NEW to its right, at fixed offsets, so a contact near the
// left or right of the disc had its tag drawn partly or wholly past the curve: on the 1.28, a NEAR tag 31 px past it
// (REG-SHARP-CAPS). The owner's rule (2026-12-08): a badge never runs past the round edge; near the edge it goes on
// the inner side of its aircraft. Every radar badge goes through this (REG-BADGE-128).
//
// THE RULE, in the order it is tried:
//   1. today's box, wherever it fits -- so the picture only changes near the edge;
//   2. its mirror about the aircraft's column -- the inner side;
//   3. that mirror moved toward the disc's centre, a whole pixel at a time along the line to it, until it fits (near
//      the top and bottom both sides can leave the disc; the centre always fits, so this ends).
// "Fits" keeps every pixel of the box `inset` px inside the curve, as the disc's text rule does (DiscGeometry.h).
// One aircraft's groups (left and right) take each step TOGETHER (PlaceAll), so moving one never lands it on the other.
//
// Pure geometry, no hardware: graded on the workstation by test/host/test_badge_edge.cpp, which sweeps every aircraft
// position on the disc. The disc is a parameter (centre, radius, inset), so a bigger panel calls the same function.

#include <cmath>

namespace badgeplace {

/// A badge's box in screen pixels; x1/y1 exclusive.
struct Box { int x0, y0, x1, y1; };

/// True when every pixel of `b` has its centre within `r - inset` of (c, c).
inline bool Fits(const Box& b, float c, float r, int inset)
{
    if (b.x1 <= b.x0 || b.y1 <= b.y0) return true;
    // The farthest pixel centre is a corner's: per axis, whichever end is farther from the centre.
    const float dx0 = (float)b.x0 + 0.5f - c, dx1 = (float)(b.x1 - 1) + 0.5f - c;
    const float dy0 = (float)b.y0 + 0.5f - c, dy1 = (float)(b.y1 - 1) + 0.5f - c;
    const float dx = std::fabs(dx0) > std::fabs(dx1) ? dx0 : dx1;
    const float dy = std::fabs(dy0) > std::fabs(dy1) ? dy0 : dy1;
    const float lim = r - (float)inset;
    return lim > 0.0f && dx * dx + dy * dy <= lim * lim;
}

/// `b` mirrored about the pixel column `ax`: column p goes to 2 * ax - p.
inline Box Mirror(const Box& b, int ax)
{
    return Box{ 2 * ax - (b.x1 - 1), b.y0, 2 * ax - b.x0 + 1, b.y1 };
}

/// How a badge group is moved: mirrored about the aircraft's column or not, then shifted by (dx, dy).
struct Placement { bool mirrored; int dx, dy; };

/// One badge of a group, moved as its group is: mirrored on its own (so a narrower badge still sits against its
/// aircraft), then shifted. A group's mirror is the union of its badges' mirrors, so each badge stays inside the box
/// the group was placed by.
inline Box Apply(const Placement& p, const Box& b, int ax)
{
    const Box m = p.mirrored ? Mirror(b, ax) : b;
    return Box{ m.x0 + p.dx, m.y0 + p.dy, m.x1 + p.dx, m.y1 + p.dy };
}

/// ONLY AN AIRCRAFT ON THE GLASS HAS BADGES. PlaceAll moves a badge inward until it fits, from any distance, so an
/// aircraft past the edge (the cloud feed sends some, up to twice the chosen range) got its HIGH, FAST, NEAR, MIL or
/// NEW at the rim with nothing beside it. kMarkerReachPx is how far the badge's own ring (7 px) and diamond (9 px)
/// reach: while any of that shows, the badge stays, so it does not blink as an aircraft crosses the edge.
constexpr int kMarkerReachPx = 9;
inline bool MarkerOnGlass(int x, int y, float c, float r)
{
    const float dx = (float)x - c, dy = (float)y - c, reach = r + (float)kMarkerReachPx;   // float: x can be huge
    return dx * dx + dy * dy <= reach * reach;
}

/// Where ALL the badge groups of one aircraft go, as one (the rule above, applied to every group at once).
///
/// ONE PLACEMENT FOR EVERY GROUP, SO THE TWO SIDES CANNOT MEET. Placed one at a time, a group that had to move went
/// to the aircraft's other side and landed on the group that stayed: a highlight tag drawn over MIL/SPC/HELI/NEW near
/// the edge (REG-BADGE-128, row S4: 324,766 such pairs on the 1.28). Today the left group ends at x - 9 and the right
/// one starts at x + 11, so they never touch; a mirror about the aircraft's column and one common shift keep it so.
/// So: every group stays where it is if every group fits; else every group is mirrored if every mirror fits; else
/// every mirror is moved by the same whole-pixel steps toward the disc's centre (from the centre of their union)
/// until all of them fit.
inline Placement PlaceAll(const Box* groups, int n, int ax, float c, float r, int inset)
{
    bool all = true;
    for (int i = 0; i < n && all; ++i) all = Fits(groups[i], c, r, inset);
    if (all) return Placement{ false, 0, 0 };
    bool allMirrored = true;
    int ux0 = 0, uy0 = 0, ux1 = 0, uy1 = 0;   // the union of the mirrors
    for (int i = 0; i < n; ++i) {
        const Box m = Mirror(groups[i], ax);
        if (!Fits(m, c, r, inset)) allMirrored = false;
        if (i == 0 || m.x0 < ux0) ux0 = m.x0;
        if (i == 0 || m.y0 < uy0) uy0 = m.y0;
        if (i == 0 || m.x1 > ux1) ux1 = m.x1;
        if (i == 0 || m.y1 > uy1) uy1 = m.y1;
    }
    if (allMirrored) return Placement{ true, 0, 0 };
    // Inward from the mirrors: their union's centre walks along the line to the disc's centre.
    const float bx = 0.5f * (float)(ux0 + ux1), by = 0.5f * (float)(uy0 + uy1);
    const float vx = c - bx, vy = c - by;
    const float len = std::sqrt(vx * vx + vy * vy);
    const int steps = (int)std::ceil(len);
    for (int k = 1; k <= steps; ++k) {
        const float t = (float)k / len;
        const int ox = (int)std::lround(vx * (t > 1.0f ? 1.0f : t));
        const int oy = (int)std::lround(vy * (t > 1.0f ? 1.0f : t));
        bool fit = true;
        for (int i = 0; i < n && fit; ++i) {
            const Box m = Mirror(groups[i], ax);
            fit = Fits(Box{ m.x0 + ox, m.y0 + oy, m.x1 + ox, m.y1 + oy }, c, r, inset);
        }
        if (fit) return Placement{ true, ox, oy };
    }
    return Placement{ true, 0, 0 };   // only for groups wider than the disc, which no badge set is
}

/// Where a badge group whose box today is `group`, beside an aircraft at column `ax`, goes (the rule above): the
/// one-group case of PlaceAll.
inline Placement Place(const Box& group, int ax, float c, float r, int inset)
{
    return PlaceAll(&group, 1, ax, c, r, inset);
}

// ---------------------------------------------------------------------------------------------------------------
// THE NEIGHBOUR STEP: no badge over another aircraft's badges, or over the screen's fixed boxes (REG_BADGES (F)-(H8)).
//
// TWO TAGS PRINTED OVER EACH OTHER. PlaceAll knows one aircraft, so HIGH on one contact and NEAR on its neighbour
// were drawn into the same pixels (the owner, 2026-12-08, on the front page), and a tag near the bottom centre sat
// under the clock and the page dots. PlaceAvoiding takes PlaceAll's answer and, only when that answer meets an
// OBSTACLE, tries a short fixed list of moves of the WHOLE set of groups (so one aircraft's two sides still cannot
// meet). Obstacles are boxes the caller has already committed: badge groups placed for aircraft earlier in key order,
// and the boxes painted over the badges (the STALE box, the touch strip, the clock, the page dots). Other aircraft's
// LABELS are not obstacles; a move is only refused if it puts a group over MORE labels than PlaceAll's answer does.
//
// The candidates, in order (k -> flip PlaceAll's mirror?, rows of `step` added to dy):
//   K0 PlaceAll's answer; K1/K2 up/down 1; K3 flipped; K4/K5 flipped up/down 1; K6/K7 up/down 2; K8/K9 flipped
//   up/down 2; K10/K11 up/down 3; K12/K13 flipped up/down 3.  3 rows is at least the tallest single group.
// K0 is PlaceAll's own edge answer, so it is tested only against obstacles; every other candidate must also Fit.
//
// THE HOLD (two answers, never more): `wasHome` says whether the aircraft was at K0 last frame. At home, K0 is kept
// while it meets no obstacle. Away, K0 is taken back only when it is clear of every obstacle grown by `hold` px;
// otherwise the first acceptable of K1..K13. Which candidate that is depends on the labels and on the key order, and a
// frame shows neither: scripts/wx-fb-check.py therefore READS a moved badge at K1..K13 and never predicts it
// (docs/wx-device.md, "The neighbour step and the frame checker").
//
// Pure geometry, unit-agnostic like PlaceAll: `step` and `hold` are in the caller's pixels.

/// True when two boxes share a pixel. x1/y1 are exclusive, so boxes that only touch do not meet.
inline bool Meets(const Box& a, const Box& b)
{
    return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1;
}

/// The number of candidates PlaceAvoiding tries (K0..K13).
constexpr int kAvoidCandidates = 14;

/// Candidate k built from PlaceAll's answer `p0` (the table above).
inline Placement Candidate(const Placement& p0, int k, int step)
{
    static constexpr bool kFlip[kAvoidCandidates] = { false, false, false, true, true, true, false,
                                                      false, true, true, false, false, true, true };
    static constexpr int kRows[kAvoidCandidates] = { 0, -1, 1, 0, -1, 1, -2, 2, -2, 2, -3, 3, -3, 3 };
    return Placement{ kFlip[k] ? !p0.mirrored : p0.mirrored, p0.dx, p0.dy + kRows[k] * step };
}

/// How many (group, label) pairs meet when the groups are placed by `p`.
inline int LabelHits(const Placement& p, const Box* groups, int n, int ax, const Box* labels, int nLabels)
{
    int hits = 0;
    for (int i = 0; i < n; ++i) {
        const Box g = Apply(p, groups[i], ax);
        for (int j = 0; j < nLabels; ++j) hits += Meets(g, labels[j]) ? 1 : 0;
    }
    return hits;
}

/// True when no group placed by `p` meets any obstacle grown by `grow` px on every side.
inline bool Clear(const Placement& p, const Box* groups, int n, int ax, const Box* obstacles, int nObstacles, int grow)
{
    for (int i = 0; i < n; ++i) {
        const Box g = Apply(p, groups[i], ax);
        for (int j = 0; j < nObstacles; ++j) {
            const Box& o = obstacles[j];
            if (Meets(g, Box{ o.x0 - grow, o.y0 - grow, o.x1 + grow, o.y1 + grow })) return false;
        }
    }
    return true;
}

/// PlaceAvoiding's answer: the placement, which candidate it is (0..13), and whether it is a refusal (K0 kept
/// although it meets an obstacle, because no candidate was acceptable).
struct Avoided { Placement p; int k; bool refused; };

/// Where ALL the badge groups of one aircraft go, clear of `obstacles` where a candidate allows (the rule above).
inline Avoided PlaceAvoiding(const Box* groups, int n, int ax, float c, float r, int inset, int step, int hold,
                             const Box* obstacles, int nObstacles, const Box* labels, int nLabels, bool wasHome)
{
    const Placement p0 = PlaceAll(groups, n, ax, c, r, inset);
    const bool k0Clear = Clear(p0, groups, n, ax, obstacles, nObstacles, 0);
    if (k0Clear && (wasHome || Clear(p0, groups, n, ax, obstacles, nObstacles, hold)))
        return Avoided{ p0, 0, false };
    const int labels0 = LabelHits(p0, groups, n, ax, labels, nLabels);
    for (int k = 1; k < kAvoidCandidates; ++k) {
        const Placement q = Candidate(p0, k, step);
        bool fits = true;
        for (int i = 0; i < n && fits; ++i) fits = Fits(Apply(q, groups[i], ax), c, r, inset);
        if (!fits || !Clear(q, groups, n, ax, obstacles, nObstacles, 0)) continue;
        if (LabelHits(q, groups, n, ax, labels, nLabels) > labels0) continue;
        return Avoided{ q, k, false };
    }
    return Avoided{ p0, 0, !k0Clear };
}

/// One aircraft as the neighbour step sees it. `key` orders the resolution (ascending): the radar passes its
/// trackedAircraft position, so the order is the map's key order. n == 0: no badge, it takes part only by its label.
struct Contact {
    unsigned long key;
    int ax;          // the aircraft's column (the mirror axis)
    int n;           // badge groups, 0..2
    Box groups[2];   // today's group boxes
    bool hasLabel;
    Box label;
    bool wasHome;    // the hold bit: placed at K0 last frame (an aircraft not seen last frame: true)
};

/// Every contact's placement, resolved in ASCENDING KEY ORDER whatever order `cs` is in, so the input order cannot
/// change the answer. Each contact gets PlaceAvoiding against `fixed` (the screen's keep-outs) plus the groups already
/// placed for contacts earlier in key order, with every OTHER contact's label. out[i] answers cs[i].
/// Scratch, caller-owned so nothing is allocated per frame: order[n], obstacles[nFixed + 2 n], labels[n].
inline void ResolveAll(const Contact* cs, int n, const Box* fixed, int nFixed, float c, float r, int inset, int step,
                       int hold, Avoided* out, int* order, Box* obstacles, Box* labels)
{
    for (int i = 0; i < n; ++i) {   // insertion sort by key: n is a screenful, and nothing is allocated
        int j = i;
        while (j > 0 && cs[order[j - 1]].key > cs[i].key) { order[j] = order[j - 1]; --j; }
        order[j] = i;
    }
    int nObstacles = 0;
    for (int i = 0; i < nFixed; ++i) obstacles[nObstacles++] = fixed[i];
    int nLabels = 0;
    for (int t = 0; t < n; ++t)
        if (cs[order[t]].hasLabel) labels[nLabels++] = cs[order[t]].label;
    int own = 0;   // the next labelled contact's slot in `labels` (they were added in key order)
    for (int t = 0; t < n; ++t) {
        const Contact& a = cs[order[t]];
        Avoided& res = out[order[t]];
        // Its own label is moved to the end and left out of the count, then put back.
        if (a.hasLabel) { const Box tmp = labels[own]; labels[own] = labels[nLabels - 1]; labels[nLabels - 1] = tmp; }
        res = a.n > 0 ? PlaceAvoiding(a.groups, a.n, a.ax, c, r, inset, step, hold, obstacles, nObstacles, labels,
                                      a.hasLabel ? nLabels - 1 : nLabels, a.wasHome)
                      : Avoided{ Placement{ false, 0, 0 }, 0, false };
        if (a.hasLabel) {
            const Box tmp = labels[own]; labels[own] = labels[nLabels - 1]; labels[nLabels - 1] = tmp;
            ++own;
        }
        for (int g = 0; g < a.n; ++g) obstacles[nObstacles++] = Apply(res.p, a.groups[g], a.ax);
    }
}

}  // namespace badgeplace

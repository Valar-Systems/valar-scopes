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

/// Where a badge group whose box today is `group`, beside an aircraft at column `ax`, goes (the rule above).
inline Placement Place(const Box& group, int ax, float c, float r, int inset)
{
    if (Fits(group, c, r, inset)) return Placement{ false, 0, 0 };
    const Box m = Mirror(group, ax);
    if (Fits(m, c, r, inset)) return Placement{ true, 0, 0 };
    // Inward from the mirror: the box's centre walks along the line to the disc's centre.
    const float bx = 0.5f * (float)(m.x0 + m.x1), by = 0.5f * (float)(m.y0 + m.y1);
    const float vx = c - bx, vy = c - by;
    const float len = std::sqrt(vx * vx + vy * vy);
    const int steps = (int)std::ceil(len);
    for (int k = 1; k <= steps; ++k) {
        const float t = (float)k / len;
        const int ox = (int)std::lround(vx * (t > 1.0f ? 1.0f : t));
        const int oy = (int)std::lround(vy * (t > 1.0f ? 1.0f : t));
        if (Fits(Box{ m.x0 + ox, m.y0 + oy, m.x1 + ox, m.y1 + oy }, c, r, inset)) return Placement{ true, ox, oy };
    }
    return Placement{ true, 0, 0 };   // only for a box wider than the disc, which no badge is
}

}  // namespace badgeplace

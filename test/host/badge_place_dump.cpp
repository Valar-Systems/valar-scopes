// The C++ side of scripts/wx-fb-check.py --parity (REG-BADGE-128 Corrections 11-12). wx-fb-check.py ports
// include/BadgePlace.h to Python for its highlight test -- a THIRD copy of the rule -- and this program runs the rule
// ITSELF on the cases the port generates, so the two can be compared line for line (test/host/run.sh's "badge port
// parity" block; test/host/sabotage_badge_port.py proves that comparison can fail).
//
// It has NO copy of DrawRadar's group construction: the groups arrive on stdin, built by the port from the lines
// wx-fb-check.py's load_source asserts in src/AircraftManager.cpp. What this program contributes is BadgePlace.h only.
//
//   stdin:  "c r inset", then one case a line: "ax ng x0 y0 x1 y1 [x0 y0 x1 y1]"
//   stdout: one line a case: "mirrored dx dy", then badgeplace::Apply of each group; last, "DUMP <cases>"
//   exit:   0; 2 on input it cannot read (the RIG)
//
// Two more modes since the neighbour step (docs/wx-device.md, "The neighbour step and the frame checker"), each again
// BadgePlace.h only:
//
//   --candidates   stdin: "c r inset step", then the same case lines. One line a case: for each candidate K1..K13 of
//                  PlaceAvoiding's table, "mirrored dx dy fits" (1 when every group fits the disc there), then each
//                  group's box. This is the table and the disc test the frame check reads a MOVED tag by.
//   --scenes       stdin: "c r inset step hold", then scenes: "nFixed nContacts", nFixed boxes, then a line a contact:
//                  "key ax ng <boxes> hasLabel [box] wasHome". One line a scene: for each contact in input order, "k
//                  refused mirrored dx dy", then each group's box, from ResolveAll. This is where the selftest's scenes
//                  get the place of a moved tag from.
//
// The comparison proves the port equals the C++ AS THE HOST COMPILER BUILDS IT. The device's xtensa arithmetic is a
// separate claim, not tested here: Fits is exact for integer boxes at c = 120 (half-integer squares, sums under 2^18),
// but the walk's k / len and v * t are not proven equal on the device.
#include <cstdio>
#include <cstring>
#include "../../include/BadgePlace.h"

namespace {

const int MAX_FIXED = 8, MAX_CONTACTS = 8;

bool readBox(badgeplace::Box& b) { return std::scanf("%d %d %d %d", &b.x0, &b.y0, &b.x1, &b.y1) == 4; }

void printPlaced(const badgeplace::Placement& p, const badgeplace::Box* g, int ng, int ax)
{
    for (int i = 0; i < ng; ++i) {
        const badgeplace::Box b = badgeplace::Apply(p, g[i], ax);
        std::printf(" %d %d %d %d", b.x0, b.y0, b.x1, b.y1);
    }
}

int rig(long n, const char* what)
{
    std::fprintf(stderr, "case %ld: %s\n", n, what);
    return 2;
}

int candidates()
{
    float c = 0.0f, r = 0.0f;
    int inset = 0, step = 0;
    if (std::scanf("%f %f %d %d", &c, &r, &inset, &step) != 4) return rig(0, "no header");
    long cases = 0;
    int ax = 0, ng = 0;
    while (std::scanf("%d %d", &ax, &ng) == 2) {
        if (ng < 1 || ng > 2) return rig(cases, "not 1 or 2 groups");
        badgeplace::Box g[2];
        for (int i = 0; i < ng; ++i)
            if (!readBox(g[i])) return rig(cases, "a short group");
        const badgeplace::Placement p0 = badgeplace::PlaceAll(g, ng, ax, c, r, inset);
        for (int k = 1; k < badgeplace::kAvoidCandidates; ++k) {
            const badgeplace::Placement q = badgeplace::Candidate(p0, k, step);
            bool fits = true;
            for (int i = 0; i < ng; ++i) fits = fits && badgeplace::Fits(badgeplace::Apply(q, g[i], ax), c, r, inset);
            std::printf("%s%d %d %d %d", k == 1 ? "" : " ", q.mirrored ? 1 : 0, q.dx, q.dy, fits ? 1 : 0);
            printPlaced(q, g, ng, ax);
        }
        std::printf("\n");
        ++cases;
    }
    if (!std::feof(stdin)) return rig(cases, "unreadable");
    std::printf("DUMP %ld\n", cases);
    return 0;
}

int scenes()
{
    float c = 0.0f, r = 0.0f;
    int inset = 0, step = 0, hold = 0;
    if (std::scanf("%f %f %d %d %d", &c, &r, &inset, &step, &hold) != 5) return rig(0, "no header");
    long n = 0;
    int nf = 0, nc = 0;
    while (std::scanf("%d %d", &nf, &nc) == 2) {
        if (nf < 0 || nf > MAX_FIXED || nc < 1 || nc > MAX_CONTACTS) return rig(n, "too many boxes or contacts");
        badgeplace::Box fixed[MAX_FIXED];
        for (int i = 0; i < nf; ++i)
            if (!readBox(fixed[i])) return rig(n, "a short fixed box");
        badgeplace::Contact cs[MAX_CONTACTS];
        for (int i = 0; i < nc; ++i) {
            badgeplace::Contact k = {};
            int has = 0, home = 0;
            if (std::scanf("%lu %d %d", &k.key, &k.ax, &k.n) != 3 || k.n < 0 || k.n > 2) return rig(n, "a short contact");
            for (int g = 0; g < k.n; ++g)
                if (!readBox(k.groups[g])) return rig(n, "a short group");
            if (std::scanf("%d", &has) != 1 || (has && !readBox(k.label)) || std::scanf("%d", &home) != 1)
                return rig(n, "a short label or hold bit");
            k.hasLabel = has != 0;
            k.wasHome = home != 0;
            cs[i] = k;
        }
        badgeplace::Avoided at[MAX_CONTACTS];
        int order[MAX_CONTACTS];
        badgeplace::Box obstacles[MAX_FIXED + 2 * MAX_CONTACTS], labels[MAX_CONTACTS];
        badgeplace::ResolveAll(cs, nc, fixed, nf, c, r, inset, step, hold, at, order, obstacles, labels);
        for (int i = 0; i < nc; ++i) {
            std::printf("%s%d %d %d %d %d", i ? " " : "", at[i].k, at[i].refused ? 1 : 0, at[i].p.mirrored ? 1 : 0,
                        at[i].p.dx, at[i].p.dy);
            printPlaced(at[i].p, cs[i].groups, cs[i].n, cs[i].ax);
        }
        std::printf("\n");
        ++n;
    }
    if (!std::feof(stdin)) return rig(n, "unreadable");
    std::printf("DUMP %ld\n", n);
    return 0;
}

}  // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && std::strcmp(argv[1], "--candidates") == 0) return candidates();
    if (argc == 2 && std::strcmp(argv[1], "--scenes") == 0) return scenes();
    if (argc != 1) {
        std::fprintf(stderr, "usage: badge_place_dump [--candidates | --scenes]\n");
        return 2;
    }
    float c = 0.0f, r = 0.0f;
    int inset = 0;
    if (std::scanf("%f %f %d", &c, &r, &inset) != 3) {
        std::fprintf(stderr, "no header\n");
        return 2;
    }
    long cases = 0;
    int ax = 0, ng = 0;
    while (std::scanf("%d %d", &ax, &ng) == 2) {
        if (ng < 1 || ng > 2) {
            std::fprintf(stderr, "case %ld: %d groups\n", cases, ng);
            return 2;
        }
        badgeplace::Box g[2];
        for (int i = 0; i < ng; ++i) {
            if (std::scanf("%d %d %d %d", &g[i].x0, &g[i].y0, &g[i].x1, &g[i].y1) != 4) {
                std::fprintf(stderr, "case %ld: a short group\n", cases);
                return 2;
            }
        }
        const badgeplace::Placement p = badgeplace::PlaceAll(g, ng, ax, c, r, inset);
        std::printf("%d %d %d", p.mirrored ? 1 : 0, p.dx, p.dy);
        for (int i = 0; i < ng; ++i) {
            const badgeplace::Box b = badgeplace::Apply(p, g[i], ax);
            std::printf(" %d %d %d %d", b.x0, b.y0, b.x1, b.y1);
        }
        std::printf("\n");
        ++cases;
    }
    if (!std::feof(stdin)) {
        std::fprintf(stderr, "case %ld: unreadable\n", cases);
        return 2;
    }
    std::printf("DUMP %ld\n", cases);
    return 0;
}

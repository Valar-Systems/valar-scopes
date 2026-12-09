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
// The comparison proves the port equals the C++ AS THE HOST COMPILER BUILDS IT. The device's xtensa arithmetic is a
// separate claim, not tested here: Fits is exact for integer boxes at c = 120 (half-integer squares, sums under 2^18),
// but the walk's k / len and v * t are not proven equal on the device.
#include <cstdio>
#include "../../include/BadgePlace.h"

int main()
{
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

// REG-P4-SHARP720-PROTO H1: the bench's synthetic traffic (include/SynthTraffic.h) is the scene it claims to be.
// Exactly N contacts, all inside the range circle, unique addresses, the same output for the same time, and every
// contact moved between t and t + 10 s. CONTROL: a generator that ignores the radius fails "inside".
#include "SynthTraffic.h"
#include <set>
#include <stdio.h>

static int fails = 0;
static void check(bool ok, const char* what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

int main()
{
    const int n = 40;
    const double lat0 = 37.62, lon0 = -122.38, rangeKm = 100.0, t = 1234.5;
    char buf[160];

    std::set<uint32_t> ids;
    int inside = 0, moved = 0, same = 0;
    for (int i = 0; i < n; ++i) {
        const synthtraffic::Contact a = synthtraffic::At(i, n, t, lat0, lon0, rangeKm);
        const synthtraffic::Contact b = synthtraffic::At(i, n, t, lat0, lon0, rangeKm);
        const synthtraffic::Contact c = synthtraffic::At(i, n, t + 10.0, lat0, lon0, rangeKm);
        ids.insert(a.icao);
        inside += synthtraffic::DistKm(a, lat0, lon0) < rangeKm ? 1 : 0;
        // Within 1e-12 degrees, not ==: the 32-bit MinGW build computes doubles on the x87 FPU at 80 bits, and two identical
        // calls differ in their last bits by which result was spilled to memory (REG-P4-SHARP720-PROTO, H1 OUTSIDE).
        same += (fabs(a.lat - b.lat) < 1e-12 && fabs(a.lon - b.lon) < 1e-12) ? 1 : 0;
        moved += (a.lat != c.lat || a.lon != c.lon) ? 1 : 0;
    }
    snprintf(buf, sizeof buf, "%d contacts generated, %zu unique addresses (want %d, %d)", n, ids.size(), n, n);
    check((int)ids.size() == n, buf);
    snprintf(buf, sizeof buf, "%d of %d inside the %.0f km circle", inside, n, rangeKm);
    check(inside == n, buf);
    snprintf(buf, sizeof buf, "%d of %d identical for the same time", same, n);
    check(same == n, buf);
    snprintf(buf, sizeof buf, "%d of %d moved in 10 s", moved, n);
    check(moved == n, buf);

    // CONTROL: the same check against a generator that ignores the radius (every contact at 1.5 x the range) fails.
    int ctlInside = 0;
    for (int i = 0; i < n; ++i) {
        synthtraffic::Contact a = synthtraffic::At(i, n, t, lat0, lon0, rangeKm);
        a.lat = lat0 + (a.lat - lat0) * 1.5 / 0.92;   // pushed past the rim (the generator's largest radius is 0.92 x)
        a.lon = lon0 + (a.lon - lon0) * 1.5 / 0.92;
        ctlInside += synthtraffic::DistKm(a, lat0, lon0) < rangeKm ? 1 : 0;
    }
    snprintf(buf, sizeof buf, "CONTROL: a generator past the radius reads %d of %d inside (want fewer than %d)", ctlInside,
             n, n);
    check(ctlInside < n, buf);

    if (fails) printf("SYNTH TRAFFIC: %d check(s) failed\n", fails);
    else printf("SYNTH TRAFFIC: all checks passed\n");
    return fails ? 1 : 0;
}

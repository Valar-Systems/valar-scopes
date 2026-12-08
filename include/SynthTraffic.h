#pragma once

// REG-P4-SHARP720-PROTO S1: synthetic traffic for a BENCH frame-cost measurement, never a product image. N contacts on
// deterministic circular tracks around a centre, all inside the range circle, moving with time: the same time gives the
// same picture, so two images measured against it see the same sky. Pure (no Arduino), so test/host grades it
// (test_synth_traffic.cpp). The firmware seam (AircraftManager.cpp, -DBLIPSCOPE_SYNTH_TRAFFIC) turns each contact into
// an Aircraft in place of the cloud reply.

#include <math.h>
#include <stdint.h>

namespace synthtraffic {

struct Contact {
    uint32_t icao;       // unique 24-bit address, 0xF0xxxx (no real block is claimed by this bench range)
    double   lat, lon;   // degrees
    float    altM;       // metres, 1,000 .. 11,000
    float    gsMps;      // ground speed, 120 .. 250 m/s
    float    trackDeg;   // degrees clockwise from north, tangent to its circle
};

// Contact i of n at time t (seconds), around (lat0, lon0), inside rangeKm.
inline Contact At(int i, int n, double t, double lat0, double lon0, double rangeKm)
{
    const double kPi = 3.14159265358979323846;
    const double golden = (sqrt(5.0) - 1.0) / 2.0;                    // the golden ratio's fraction
    const double f = fmod((i + 1) * golden, 1.0);                       // spread 0..1, no two the same
    const double radiusKm = rangeKm * (0.12 + 0.80 * f);               // never the centre, never the rim
    const double gs = 120.0 + 130.0 * fmod((i + 1) * 0.7548776662, 1.0);
    const double dir = (i % 2 == 0) ? 1.0 : -1.0;                      // half clockwise, half anticlockwise
    const double omega = dir * gs / (radiusKm * 1000.0);               // rad/s along the circle
    const double theta = 2.0 * kPi * (double)i / (double)(n > 0 ? n : 1) + omega * t;   // from north, clockwise
    const double dxKm = radiusKm * sin(theta), dyKm = radiusKm * cos(theta);
    Contact c;
    c.icao = 0xF00000u + (uint32_t)i;
    c.lat = lat0 + dyKm / 111.32;
    c.lon = lon0 + dxKm / (111.32 * cos(lat0 * kPi / 180.0));
    c.altM = (float)(1000.0 + 10000.0 * fmod((i + 1) * 0.5698402910, 1.0));
    c.gsMps = (float)gs;
    double trk = theta * 180.0 / kPi + (dir > 0 ? 90.0 : -90.0);       // tangent, in the direction of travel
    trk = fmod(trk, 360.0);
    if (trk < 0) trk += 360.0;
    c.trackDeg = (float)trk;
    return c;
}

// The great-circle-free distance this generator uses (flat, the box is small): km from the centre.
inline double DistKm(const Contact& c, double lat0, double lon0)
{
    const double kPi = 3.14159265358979323846;
    const double dy = (c.lat - lat0) * 111.32, dx = (c.lon - lon0) * 111.32 * cos(lat0 * kPi / 180.0);
    return sqrt(dx * dx + dy * dy);
}

} // namespace synthtraffic

// The night the panel dims for (include/DimNight.h; docs/no-location-dim.md). Rows N0 to N5, one line each, so
// test/host/sabotage_dim_night.py can require exactly the sabotaged rows to go red.
//
//   test_dim_night.exe      exit 0 all pass, 1 a check failed
#include <cstdio>

#include "../../include/DimNight.h"
#include "../../include/SolarDim.h"

static int checks = 0, failures = 0;
static void row(bool ok, const char* id, const char* what)
{
    ++checks;
    if (!ok) ++failures;
    std::printf("  %s  %s %s\n", ok ? "ok  " : "FAIL", id, what);
}

static const time_t AFTERNOON = 1798228800;   // 2026-12-25 20:00:00Z: 2 PM US Central
static int asked = 0;
static bool SunDown(double lat, double lon)
{
    ++asked;
    return SunElevationDeg(lat, lon, AFTERNOON) < -0.833f;
}

int main()
{
    const auto atZero = [] { return SunDown(0.0, 0.0); };
    const auto atUs = [] { return SunDown(40.0, -100.0); };

    row(atZero() && !atUs(), "N0", "CONTROL: at 20:00Z the sun is down at 0,0 and up at 40,-100");
    row(!dimnight::IsNight(true, false, atZero), "N1", "no location saved: not night, whatever the sun does at 0,0");
    asked = 0;
    const bool noClock = dimnight::IsNight(false, true, atZero);
    row(!noClock && asked == 0, "N2", "no clock: not night, and the sun is not asked");
    row(dimnight::IsNight(true, true, [] { return SunDown(50.0, 10.0); }), "N3", "a location where the sun is down: night");
    row(!dimnight::IsNight(true, true, atUs), "N4", "a location where the sun is up: not night");
    row(dimnight::IsNight(true, true, atZero), "N5", "0,0 saved as a location is a real place: night");

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

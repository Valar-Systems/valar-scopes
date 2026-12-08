// Host render: the fixture scene (host_scene.h). Synthetic: no recorded position, no real flight. Each aircraft
// flies a straight line across a 42 km disc at constant speed; t is the harness's virtual seconds since boot.
// Hex codes sit in the US civil block, clear of military and non-ICAO ranges, so the radar enriches each one through
// /enrich like a real contact. Callsigns, types, operators and routes are illustrative, not records.
#include "host_scene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace {
double g_lat = 0, g_lon = 0;
double g_k = 1.0;   // SetScale: every distance times k (x * 1.0 is exact, so the default run is unchanged)

struct Plane {
    const char *hex, *cs, *type, *typeName, *op, *from, *to;
    int altFt, gsKt, hdg, vrateFpm, cat;   // cat: the emitter category the wire carries
    double crossKm;                        // signed distance of the track from the centre
    double alongKm;                        // along-track position at t = 0, km from abeam the centre
};
// clang-format off
const Plane PLANES[] = {
    {"a4f2c1", "ASA321",  "B739", "Boeing 737-900",     "Alaska Airlines",    "SEA", "SFO",  9500, 250, 168, -1200, 4,  12.0, -14.0},
    {"a6b3d2", "SWA2177", "B38M", "Boeing 737 MAX 8",   "Southwest Airlines", "OAK", "LAS", 14000, 300, 132,  1800, 4,  -8.0,   6.0},
    {"a8e6a9", "UAL1734", "A320", "Airbus A320",        "United Airlines",    "SFO", "SEA", 23000, 380, 348,  2200, 4, -25.0,  10.0},
    {"a2f7b4", "DAL1520", "A321", "Airbus A321",        "Delta Air Lines",    "SLC", "SFO", 11000, 260, 281, -1500, 4,   5.0, -20.0},
    {"a5a8c6", "FDX1288", "B763", "Boeing 767-300F",    "FedEx",              "MEM", "OAK",  8000, 230, 302, -1100, 6, -15.0,  -8.0},
    {"a7b9d8", "AAL2490", "A21N", "Airbus A321neo",     "American Airlines",  "PHX", "SFO", 37000, 455, 316,     0, 4,  30.0,  -2.0},
    {"a9c1e2", "N731DM",  "C172", "Cessna 172",         "",                   "",    "",     3500, 108,  75,     0, 2,   3.0,  -5.0},
    {"a0d2f3", "MED12",   "EC35", "Airbus H135",        "",                   "",    "",     1800, 122, 210,     0, 8,  -4.0,  12.0},
    {"a6f5b7", "EJA512",  "C68A", "Cessna Citation Latitude", "NetJets",      "SUN", "SJC", 16000, 330, 152, -1600, 4,  24.0,  16.0},
    {"a8a6c9", "UPS2915", "B748", "Boeing 747-8F",      "UPS Airlines",       "ANC", "ONT", 40000, 488, 148,     0, 6, -33.0,  -6.0},
    {"a1b7d1", "N522SR",  "SR22", "Cirrus SR22",        "",                   "",    "",     6500, 172, 255,     0, 2,  17.0,  -9.0},
    {"a7d9f5", "SKW3307", "CRJ9", "Bombardier CRJ900",  "SkyWest Airlines",   "SFO", "SBA", 19000, 340, 138,  2000, 4, -20.0, -18.0},
    {"a5a3c2", "ASA602",  "B39M", "Boeing 737 MAX 9",   "Alaska Airlines",    "PAE", "SJC", 31000, 430, 165,     0, 4,  36.0,  -4.0},
    {"a0c5e6", "SWA1394", "B737", "Boeing 737-700",     "Southwest Airlines", "BUR", "OAK",  5500, 210, 330,  -900, 4,  -1.0,   4.0},
};
// clang-format on
constexpr double DISC_KM = 42.0;
constexpr double KT_TO_KMS = 1.852 / 3600.0;
constexpr double KM_PER_DEG = 111.32;

struct Fix { bool on; double lat, lon; int altFt; };

Fix FixAt(const Plane& p, double t)
{
    const double v = p.gsKt * KT_TO_KMS;
    const double cross = p.crossKm * g_k;
    const double s = p.alongKm * g_k + t * v;
    if (std::sqrt(s * s + cross * cross) > DISC_KM * g_k) return {false, 0, 0, 0};
    const double h = p.hdg * M_PI / 180.0;
    const double ex = std::sin(h), ny = std::cos(h);
    const double x = -ny * cross + ex * s, y = ex * cross + ny * s;
    const double lat = g_lat + y / KM_PER_DEG;
    const double lon = g_lon + x / (KM_PER_DEG * std::cos(g_lat * M_PI / 180.0));
    int alt = p.altFt + (int)(p.vrateFpm * (t / 60.0));
    if (alt < 1000) alt = 1000;
    return {true, lat, lon, alt};
}
}

void scene::SetCentre(double lat, double lon)
{
    g_lat = lat;
    g_lon = lon;
}

void scene::SetScale(double k)
{
    g_k = k;
}

std::string scene::Blips(long nowEpoch, double nowSec)
{
    std::string out = "{\"v\":1,\"t\":" + std::to_string(nowEpoch) + ",\"a\":[";
    bool first = true;
    for (const Plane& p : PLANES) {
        const Fix f = FixAt(p, nowSec);
        if (!f.on) continue;
        char row[200];
        std::snprintf(row, sizeof row, "%s[\"%s\",\"%s\",%ld,%ld,%d,%d,%d,%d,%d,1]", first ? "" : ",", p.hex, p.cs,
                      std::lround(f.lat * 1e4), std::lround(f.lon * 1e4), f.altFt, p.gsKt, p.hdg, p.vrateFpm, p.cat);
        out += row;
        first = false;
    }
    return out + "]}";
}

bool scene::Enrich(const std::string& hex, std::string& out)
{
    for (const Plane& p : PLANES) {
        if (hex != p.hex) continue;
        out = std::string("{\"v\":1,\"r\":\"\",\"t\":\"") + p.type + "\",\"tn\":\"" + p.typeName + "\",\"op\":\"" + p.op +
              "\",\"o\":\"" + p.from + "\",\"d\":\"" + p.to + "\",\"p\":null,\"pk\":\"\"}";
        return true;
    }
    return false;
}

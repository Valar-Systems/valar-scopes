#include "AircraftManager.h"
#include "RadarProjection.h"   // ProjectAt's rule, shared with the weather layer
#include "AirportBoxes.h"      // an airport's mark and code: the one rule the map's names avoid (CB8)
#include "DrawHelpers.h"       // DrawRadarSweepBeam: today's beam over the weather sweep (WD6)
#include "BrightnessCarry.h"
#include "NightOverride.h"
#include "DimNight.h"          // is it night, for the panel: never without a saved location
#include "BrightnessLog.h"
#include "LocalOffset.h"
#include "FollowLabel.h"
#include "DiscGeometry.h"
#include "BadgePlace.h"        // a radar badge near the edge goes to its aircraft's inner side (REG-BADGE-128)
#include "PsramAllocator.h"    // the radar's per-frame lists live in PSRAM
#include "NewFlags.h"          // the gold NEW: only the three nearest that qualify
#include "ChromeBox.h"         // the clock's and the page dots' rects: drawn from here, kept out of by the badges
#include "DisplayUnits.h"
#include "RouteLabel.h"
#include "ConfigMigration.h"
#include "TlsAllocator.h"
#include "Registration.h"
#include "LabelLines.h"
#include "CardLayout.h"       // the detail card's vertical layout, graded on the host (#670)
#include "PhotoCaption.h"     // the photo page's caption names the photo's type (pure, host-tested)

#include <algorithm>
#include <cmath>
#include <time.h>
#include <utility>
#include <cstring>
#include <vector>

#include <WiFi.h> // WiFi.localIP() for the device address on the Stats screen

#include "SpecialAircraft.h"
#include "AlertEdge.h"      // one rule for when an alert edge is spent: once it can be seen
#include "WireLocation.h"   // precise on device, coarse on the wire: every location sent is 2 dp
#include "WxCrop.h"         // the WXC1 decoder: the weather crop is validated before WxPolicy sees it (WD5)
#include "WxLayer.h"        // which crop cell each screen pixel shows, inverting ProjectAt (WD2)
#include "WxLayerSwitch.h"  // "wx-layer": on when unset, the owner's saved choice after that
#include "WxSweepLut.h"     // P5 1b: the lit wedge's colour as one table, for both sweep blends
// THE MAP FETCH BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
#include "MapLayer.h"       // maplayer::Load: the gate (CRC and format section 8), run on the fetch task
// The 480 map gate: a derived constant, not a product flag. The map's composite is maplayer::kSize px, so only a screen
// of that size fetches, builds or copies it (MapEnabled, and the static_assert beside DrawMapBase's copy).
namespace variant {
constexpr bool MAP_LAYER = maplayer::DrawsAt(SCREEN_SIZE);
}
// A 200 the gate never read (over the cap, short or stalled): logged as "unread", never as a bmpk::Status it was not.
constexpr uint8_t kMapWhyUnread = 0xFF;
#endif
// THE MAP FETCH END
// THE MAP BENCH BEGIN
#ifdef MAP_BENCH
// The map's bench image (docs/blipscope-map-client-steps.md, "The mapbench env"). The two packages are built in
// (board_build.embed_files); nothing is fetched. Every line it prints is counts: no place name, anchor or coordinate.
extern const uint8_t kMapBenchBend[] asm("_binary_test_fixtures_wx_basemap_bend_bmpk_start");
extern const uint8_t kMapBenchBendEnd[] asm("_binary_test_fixtures_wx_basemap_bend_bmpk_end");
extern const uint8_t kMapBenchKsfo[] asm("_binary_test_fixtures_wx_basemap_ksfo_bmpk_start");
extern const uint8_t kMapBenchKsfoEnd[] asm("_binary_test_fixtures_wx_basemap_ksfo_bmpk_end");

// One built-in package into PSRAM, as step A's landing buffer would hold a fetched one, through the gate
// (maplayer::Load), and accepted: the package, its length and a new sequence, as ConsumeBasemap's Accepted does.
void AircraftManager::MapBenchAccept(int which)
{
    const uint8_t* s = which == 1 ? kMapBenchKsfo : kMapBenchBend;
    const size_t len = (size_t)((which == 1 ? kMapBenchKsfoEnd : kMapBenchBendEnd) - s);
    if (mapLanding == nullptr || mapLandingCap < len) {
        if (mapLanding != nullptr) heap_caps_free(mapLanding);
        mapLanding = (uint8_t*)heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        mapLandingCap = mapLanding != nullptr ? len : 0;
    }
    if (mapLanding == nullptr) {
        Serial.println("[map-bench] package refused: no PSRAM for it");
        return;
    }
    memcpy(mapLanding, s, len);
    bmpk::Package pk;
    const maplayer::Verdict v = maplayer::Load(mapLanding, len, &pk);
    if (!v.accepted) {
        Serial.printf("[map-bench] package %d refused by the gate (status %d)\n", which, (int)v.why);
        return;
    }
    mapPkg = pk;
    mapHeldLen = len;
    ++mapPkgSeq;
}

// The phases, one step per 30 s health tick (the registered table): P0 holds until the first allocation; P1 the
// weather off and the map alternating, 20 pairs; P2 the weather on and the map alternating, 20 pairs; P3 Bend's zoom
// ladder stepped once a tick, 25 ticks; P4 KSFO's, 25 ticks, after Initialise moves the home (the radar's own
// config-change path, on this loop task); then done. Each line says the state the NEXT interval runs in.
void AircraftManager::MapBenchTick()
{
    if (mapBench.phase == 0 || mapBench.phase == 3 || mapBench.phase == 4) {
        const maplayer::BuildInfo& bi = mapDraw.info;   // the last rebuild's passes (CF5): one zoom step per tick
        Serial.printf("[map-bench] passes s1=%lu water=%lu rivers=%lu roads=%lu colour=%lu total=%lu\n",
                      (unsigned long)bi.usS1, (unsigned long)bi.usWater, (unsigned long)bi.usRivers,
                      (unsigned long)bi.usRoads, (unsigned long)bi.usColour, (unsigned long)bi.usTotal);
    }
    ++mapBench.ticks;
    const auto next = [&](int phase) {
        mapBench.phase = phase;
        mapBench.ticks = 0;
    };
    const auto zoomStep = [&]() {
        ApplyZoom((zoomIdx + 1) % (zoomLadder.Top() + 1), radarzoom::Edge::None, "map-bench");
    };
    switch (mapBench.phase) {
    case 0:
        if (mapDraw.allocated) next(1);
        break;
    case 1:
        mapBench.wxOff = true;
        mapBench.mapOff = !mapBench.mapOff;
        if (mapBench.ticks >= 40) next(2);
        break;
    case 2:
        mapBench.wxOff = false;
        mapBench.mapOff = !mapBench.mapOff;
        if (mapBench.ticks >= 40) {
            mapBench.mapOff = false;
            next(3);
        }
        break;
    case 3:
        zoomStep();
        if (mapBench.ticks >= 25) {
            next(4);
            mapBench.which = 1;   // KSFO: Initialise's bench region moves the home, MapConfigure drops Bend
            Initialise();
        }
        break;
    case 4:
        zoomStep();
        if (mapBench.ticks >= 25) next(5);
        break;
    default:
        break;
    }
    Serial.printf("[map-bench] phase P%d map=%s wx=%s zoom=%.0f%s\n", mapBench.phase, mapBench.mapOff ? "off" : "on",
                  mapBench.wxOff ? "off" : "on", viewRadiusDisplay, rangeUnit.c_str());
}
#endif
// THE MAP BENCH END
#include "PollCadence.h"    // the poll cadence and the weekly reboot; the web build's kiosk (docs/web-kiosk-airfield.md)
#include "mbedtls/sha256.h" // WD5t1: each weather 200 logs its sha256 prefix

// Swipe-to-zoom returns to the configured radius after radarzoom::IDLE_RETURN_MS
// (10 min, RadarZoom.h) with no touch. RADAR_ZOOM_IDLE_MS is a BENCH-ONLY override --
// Z5 ran at 30 s with it -- and it refuses to compile without ALERT_BENCH, which
// check-no-bench-hooks.sh keeps out of every shipping image. A test value cannot
// ride into a release by an ini line or a PLATFORMIO_BUILD_FLAGS left set.
#ifdef RADAR_ZOOM_IDLE_MS
#ifndef ALERT_BENCH
#error "RADAR_ZOOM_IDLE_MS is a bench-only override (ALERT_BENCH); shipping builds use radarzoom::IDLE_RETURN_MS"
#endif
static constexpr uint32_t ZOOM_IDLE_MS = RADAR_ZOOM_IDLE_MS;
#else
static constexpr uint32_t ZOOM_IDLE_MS = radarzoom::IDLE_RETURN_MS;
#endif

#ifdef CARD_BENCH
#if defined(ALERT_BENCH) || defined(FOLLOW_BENCH) || defined(SOAK_TEST) || defined(TOUCH_WEDGE_BENCH)
#error "CARD_BENCH reads the serial console and scripts the touch sample: build it alone"
#endif
// BENCH ONLY (env:blipscope-s3-128-cardbench; docs/card-nophoto-fix.md, section 5). Every bench contact's key starts
// with this prefix. A tap on one claims nothing (ClaimTappedAircraft), and its outbound paths are pre-marked as sent.
static const char* const CARD_BENCH_PREFIX = "zzcard";
// A scripted tap, substituted in HandleTouch where SOAK_TEST substitutes its own: pressed for `left - 1` polls, then
// one release sample. The touch watchdog still sees only the real chip.
struct CardBenchTap { int x, y, left; };
static CardBenchTap g_cardBenchTap = { 0, 0, 0 };
// M7, FT's control (I-6 style): a planted busy-wait inside DrawDetailCard, set by `Z <us>`. The graded frame time must
// move by it, or the instrument cannot see a slowdown.
static uint32_t g_cardBenchDelayUs = 0;
// M7 (2): local details switched to Cloud while a bench PHOTO card is open under fixed traffic, so the card's own
// lookup can fetch its library photo. Cleared by ExitDetail -- every way a card closes -- BEFORE the same Update can
// reach the radar enrichment, so a fixed contact is never enriched.
static bool g_cardBenchCloudDetails = false;
#endif

// The touch-wedge cap: one driver for the radar and Weatherscope (TouchWedgeCap.h, A12.119),
// which also resolves the bench-only timer overrides and refuses one without TOUCH_WEDGE_BENCH.
// TouchWedgeDevice.h is its NVS, cause stamp, restart and serial.
#include "TouchWedgeCap.h"
#include "TouchWedgeDevice.h"
#ifdef TOUCH_WEDGE_BENCH
#include "TouchBench.h"   // bench only: the simulated dead chip
#endif
#include <esp_system.h>   // esp_reset_reason(): a power-on resets the touch-wedge run

// How far below the top of the outer ring its distance label sits (clear of the
// bezel and the N). The ZOOM tag mirrors that label across the centre line, so both
// read this one value -- two copies of a layout number drift apart.
static constexpr int RING_LABEL_OUTER_INSET = 14;
// The stale banner's box (StaleBanner / DrawStaleIndicator; include/StaleLook.h): padding inside it, its corner
// radius, and the gap left under the touch strip when the banner has to sit below that strip.
static constexpr int STALE_PAD_X = 4;
static constexpr int STALE_PAD_Y = 3;
static constexpr int STALE_BOX_RADIUS = 3;
static constexpr int STALE_STRIP_GAP = 2;
#include "IcaoCountry.h"      // origin country from the ICAO address, for feeds that omit it
#include "DeviceIdentity.h"
#include "Layout.h"
#include "StatsRowPriority.h"  // what this face drops when it fills, decided once
#include "QrRender.h"
#include "ConnectLayout.h"
#include "TouchPoll.h"     // ReadTouch: the panel-to-UI touch conversion (REG-P4-TOUCHSCALE)
static_assert(connectlayout::QR_MAX_VERSION == qr::MAX_VERSION && connectlayout::QR_QUIET == qr::QUIET,
              "ConnectLayout.h transcribes QrRender.h's limits; they disagree, so the strip-vs-QR bound is wrong");
#include "Board.h"
#include "OtaUpdater.h" // FW_VERSION, compared against the cloud config's minFw gate
#include "TouchWatchdog.h" // CST816 supervisor; inert unless variant::TOUCH_WATCHDOG
#ifdef SOAK_TEST
#include "SoakHarness.h" // sparse human-scale gesture script (soak builds only)
#endif

// The detail card's photo is FULL BLEED: the sprite is the whole round panel, so
// it is the panel's size on every SKU rather than a fixed 150x100 slot.
//
// The server decides which artifact a device receives -- the enrich response
// carries the photo PATH (`p`), so the Worker picks the square variant for
// firmware new enough to draw it and the legacy 150x100 for everything else.
// That gate is not cosmetic: our drawJpg call site passes no scale, so maxWidth/
// maxHeight CLIP rather than shrink, and a square blob reaching old firmware
// would render as its own top-left corner.
//
constexpr int PHOTO_W = SCREEN_SIZE;
constexpr int PHOTO_H = SCREEN_SIZE;

// Where the two surviving lines sit on the full-bleed page. Kept next to each
// other because the scrim's ramp is solved against them: the band reaches full
// strength at 0.80 of height (y=192 on a 240 panel) and the first glyph must
// land below that, or the contrast measurement in #209 does not describe the
// pixels the text is actually on.
constexpr int FULLBLEED_TITLE_Y = SCREEN_SIZE - 46; // callsign, size 2
constexpr int FULLBLEED_HINT_Y  = SCREEN_SIZE - 22; // "tap: details", size 1

// The longest of two captions that survives the round bezel at FULLBLEED_HINT_Y.
//
// THE ROW THAT DECIDES IS THE LOWEST ONE, NOT THE FIRST. A disc narrows across
// the height of a glyph, so a string can begin comfortably inside the circle and
// lose its first and last characters where it ends. Measured on the s3-128:
// "representative photo" (the caption until v21) is 120 px at size 1; the chord at the caption's top row
// (y=218) is 138 px and at its bottom row (y=226) only 112 px. It fit where it
// started and was clipped where it finished -- which is why it read as a font or
// centring problem rather than a geometry one.
//
// THE ROOM TODAY (tests PC4): 104 px at 240, 138 at 412, 150 at 480. The caption is
// "stock photo: " and a type of up to four letters, at most 102 px, so every panel
// shows it whole. It's still measured on the panel it's on, never assumed.
//
// Only the caption is chosen this way. Text is NOT truncated to fit: a caption
// clipped by software looks identical to one clipped by the bezel, and the whole
// point is to stop producing that.
static const char* CaptionForDisc(BandCanvas& canvas, const char* preferred, const char* fallback)
{
    // Match the ring the card actually draws -- centre (cx-1, cx-1), radius
    // SCREEN_SIZE_DIV_2-1 -- rather than the panel square. Clearing the panel is
    // not the test; clearing the circle someone is looking through is.
    const int r  = SCREEN_SIZE_DIV_2 - 1;
    const int dy = (FULLBLEED_HINT_Y + canvas.fontHeight() - 1) - (SCREEN_SIZE_DIV_2 - 1);
    if (dy >= r)
        return fallback; // the row is off the disc entirely; nothing fits
    const int half   = (int)sqrtf((float)(r * r - dy * dy));
    const int usable = 2 * half - 4; // a couple of px so glyphs don't sit on the ring
    return ((int)canvas.textWidth(preferred) <= usable) ? preferred : fallback;
}

// Display-unit conversions. The feeds are normalised to OpenSky's SI internally
// (metres, m/s); aviation/US convention shows altitude in feet and ground speed
// in knots, so convert at each on-screen/notification site that shows telemetry.
constexpr float METRES_TO_FEET = 3.28084f;
constexpr float MS_TO_KNOTS    = 1.94384f;

// There is deliberately NO numeric heap floor here any more. ENRICH_TLS_HEAP_FLOOR
// (16000) used to gate every enrichment HTTPS lookup by comparing it against
// ESP.getMaxAllocHeap(); issue #163 and src/probe/HeapProbe.cpp proved on hardware
// that the comparison could not work -- getMaxAllocHeap() is a max ACROSS REGIONS
// and latches onto reserves nothing allocates from, so over a 54 h soak it took
// five distinct values in 6,466 samples and the gate never fired once, including
// at the two moments an allocation genuinely failed.
//
// The replacement is not a better constant, because no constant answers the
// question: ask the allocator. heaphealth::CanHandshake() trial-allocates the real
// size and believes the result. If you came here looking for the heap gate, that
// is it -- see src/HeapHealth.h.

#include <esp_heap_caps.h>
#include <esp_timer.h> // Follow track draw-cost timing (§18.1)

// Follow track draw budget (§4.5). A build flag rather than a bare constant
// because the FIRST thing anyone will want after seeing one number is the shape
// of the curve -- 64 / 128 / 256 / 512 -- and re-editing a header between runs is
// how a measurement session turns into a bisect. -DFOLLOW_DRAW_SEGMENT_CAP=N.
#ifndef FOLLOW_DRAW_SEGMENT_CAP
#define FOLLOW_DRAW_SEGMENT_CAP 256
#endif

// The local face's usable disc (§10). Derived from SCREEN_SIZE, never a literal
// -- this draws on a 240 round, a 412 round and a 480 square, and the inset is
// what keeps the outer ring's label off the bezel on all three.
static constexpr int FOLLOW_FACE_RADIUS_PX = SCREEN_SIZE_DIV_2 - SCREEN_SIZE / 10;

// TWO FITS, AND THEY ARE DELIBERATELY NOT THE SAME FUNCTION.
//
//   ContradictionFitRadius  fits the ROUTE ONLY -- origin and destination.
//   DrawnFitRadius          fits the route AND the aircraft, for drawing.
//
// DO NOT "SIMPLIFY" THESE INTO ONE. The contradiction check asks whether the
// aircraft lands inside the view fitted to its own route. If the aircraft is a
// TERM in that fit, it is inside BY CONSTRUCTION and the check can never fire
// again. SWA4083 -- 1,450 km from its own origin, carrying a route that belonged
// to a different leg -- would then render as a confident three-point zigzag
// across half the continent instead of falling back to the bearing face.
//
// That is this week's recurring pattern with the sign flipped: not a guard with
// a path around it, but a NEW FEATURE DISSOLVING A GUARD'S PRECONDITION. The
// order in DrawFollow is therefore fixed and must stay fixed: fit to the route,
// run the check, refuse or proceed -- and only then may the aircraft become a
// vertex of the drawn line.
//
// R = usable / sin(half-angle) puts the outermost fitted point exactly on the
// usable circle, clamped below by the panel radius (never zoom OUT past the
// sphere) and above by R_MAX. The full derivation, the bisection that settled
// R_MAX_SPHERE at 500, and the ONT->PDX reconciliation are in DrawRouteGlobe.
static float FitRadiusForHalfAngle(float halfAngleRad)
{
    const float k      = (float)SCREEN_SIZE / 240.0f;
    const float panelR = k * 119.0f;
    const float usable = (float)FOLLOW_FACE_RADIUS_PX - k * 10.0f;

    constexpr float SEGMENT_PX_TOLERANCE    = 3.0f;
    constexpr float COASTLINE_TOLERANCE_DEG = 0.15f;
    const float R_MAX_FIDELITY = (SEGMENT_PX_TOLERANCE * 180.0f) /
                                 (3.14159265f * COASTLINE_TOLERANCE_DEG);
    constexpr float R_MAX_SPHERE = 500.0f;
    const float R_MAX = R_MAX_FIDELITY < R_MAX_SPHERE ? R_MAX_FIDELITY : R_MAX_SPHERE;

    const float sh = sinf(halfAngleRad);
    if (!(sh > 1e-6f)) return panelR;
    const float rFit = usable / sh;
    return rFit < panelR ? panelR : (rFit > R_MAX ? R_MAX : rFit);
}

/// The route's great-circle midpoint -- the centre MakeBasis() uses at tilt 0,
/// so every angle below is measured from the ACTUAL view centre rather than from
/// an approximation of it.
static bool RouteCentre(const follow::Endpoint& org, const follow::Endpoint& dst,
                        float* out)
{
    if (!org.known || !dst.known) return false;
    float ov[3], dv[3];
    globeproj::UnitVec(org.lon, org.lat, ov);
    globeproj::UnitVec(dst.lon, dst.lat, dv);
    out[0] = ov[0] + dv[0]; out[1] = ov[1] + dv[1]; out[2] = ov[2] + dv[2];
    const float m = sqrtf(out[0]*out[0] + out[1]*out[1] + out[2]*out[2]);
    if (m < 1e-4f) return false;               // antipodal: no meaningful centre
    out[0] /= m; out[1] /= m; out[2] /= m;
    return true;
}

static float AngleFromCentre(const float* c, float lat, float lon)
{
    float v[3];
    globeproj::UnitVec(lon, lat, v);
    float d = globeproj::Dot3(c, v);
    if (d >  1.0f) d =  1.0f;
    if (d < -1.0f) d = -1.0f;
    return acosf(d);
}

/// THE CHECK'S FIT. Route only; the aircraft is deliberately absent.
static float ContradictionFitRadius(const follow::Endpoint& org,
                                    const follow::Endpoint& dst)
{
    float c[3];
    if (!RouteCentre(org, dst, c)) return FitRadiusForHalfAngle(0.0f);
    // Both endpoints are equidistant from their own midpoint, so either one
    // gives the route's half-angle.
    return FitRadiusForHalfAngle(AngleFromCentre(c, org.lat, org.lon));
}

/// THE DRAWING FIT. Route AND aircraft, so a plane legitimately off the geodesic
/// still lands on the glass once it has become a vertex of the drawn line.
///
/// Reached ONLY after the contradiction check has passed -- see DrawFollow. With
/// havePos false this is exactly ContradictionFitRadius, because the max over
/// {origin, destination} of the angle to their own midpoint IS the route's
/// half-angle. The two agree in that case by construction, not by coincidence.
static float DrawnFitRadius(const follow::Endpoint& org, const follow::Endpoint& dst,
                            float acLat, float acLon, bool havePos)
{
    float c[3];
    if (!RouteCentre(org, dst, c)) return FitRadiusForHalfAngle(0.0f);
    float half = AngleFromCentre(c, org.lat, org.lon);
    if (havePos) {
        const float a = AngleFromCentre(c, acLat, acLon);
        if (a > half) half = a;
    }
    return FitRadiusForHalfAngle(half);
}

// The follow palette, in one place, because the two faces MUST agree about
// which colour means which kind of absence. §6's whole argument is that an
// expected absence must not look like a fault; that argument is worth nothing
// if the local face says amber and the arc face says red for the same state.
static const uint32_t FOLLOW_GREEN   = lgfx::color888(0, 220, 0);
static const uint32_t FOLLOW_AMBER   = lgfx::color888(255, 176, 0);
static const uint32_t FOLLOW_RED     = lgfx::color888(255, 60, 60);
static const uint32_t FOLLOW_DIM     = lgfx::color888(110, 110, 110);
static const uint32_t FOLLOW_TRACK   = lgfx::color888(0, 96, 160);
static const uint32_t FOLLOW_HOME    = lgfx::color888(200, 200, 200);
// The unflown arc and the dead bezel: present, never competing with data.
static const uint32_t FOLLOW_NEUTRAL = lgfx::color888(52, 52, 52);

// Scale a colour toward black. §8 asks for the bearing wedge at "~40% opacity"
// and there is no alpha in this draw path -- the backbuffer is opaque and the
// wedge sits on the bezel, so scaling the colour is the same picture.
static uint32_t FollowFade(uint32_t c, float f)
{
    return lgfx::color888((uint8_t)(((c >> 16) & 0xFF) * f),
                          (uint8_t)(((c >> 8)  & 0xFF) * f),
                          (uint8_t)(( c        & 0xFF) * f));
}

// State -> colour. ONE mapping, and the single parameter is the one place the
// two faces are allowed to differ.
//
// §8 IS EMPHATIC ABOUT APPROACH_LOST: "Not the warning colour. Use the active
// accent... Getting this one wrong alarms someone watching a family member
// land. It is the single most important state in the feature." So on the arc
// face it is green.
//
// §10 says nothing about the local face's colour for it, and the local face has
// already been eyeballed on the bench with amber. Changing it here would be an
// unreviewed change to a composition that was signed off, so it keeps amber
// until the absence-copy session judges the two side by side. That session is
// where this belongs: it is a question about how a colour READS, and no
// argument in a comment settles it.
static uint32_t FollowStateColour(follow::State st, bool benignApproach)
{
    if (st == follow::State::ApproachLost)
        return benignApproach ? FOLLOW_GREEN : FOLLOW_AMBER;
    if (st == follow::State::SignalLost)             return FOLLOW_RED;
    if (follow::Machine::IsExpectedAbsence(st))      return FOLLOW_AMBER;
    if (st == follow::State::Ground ||
        st == follow::State::Landed)                 return FOLLOW_HOME;
    return FOLLOW_GREEN;
}

#include "HeapHealth.h"
#include "StarvationPolicy.h"

namespace {
    // Outcome-based soak criteria (2026-07-10): count what actually fails instead of
    // policing a fixed heap floor (7.7 KB largest is the measured operating level at
    // 25 aircraft, and feed TLS re-handshakes demonstrably succeed there).
    uint32_t allocFailures = 0;
    uint32_t fetchHardFailures = 0; // statusCode <= 0: TLS/DNS/connect/timeout class
    void OnAllocFailed(size_t size, uint32_t caps, const char* fn)
    {
        // A heap gate asking "would this fit?" is not a failure, and must not be
        // logged as one -- otherwise the gate WORKING is indistinguishable from
        // the failure it just prevented, and the soak's outcome counters fill up
        // with its own successes. Task-scoped, so a genuine failure on another
        // task inside the same few microseconds still counts (see HeapHealth.h).
        if (heaphealth::InTrial())
            return;
        allocFailures++;
        Serial.printf("[health] ALLOC FAILED: %u B (caps 0x%x) in %s (#%lu)\n",
                      (unsigned)size, (unsigned)caps, fn ? fn : "?", (unsigned long)allocFailures);
    }
}

// aircraft list-view layout, shared by the renderer and the row hit-test. Everything is
// derived from SCREEN_SIZE so the list stays centred on any SKU: the columns are laid out
// inside a fixed-width block that DrawList centres horizontally, and the row count fills the
// panel down to the clock. (The old absolute 40/120/162 columns + 9 rows were 240-only and
// clustered the whole list into the top-left quadrant of the 412 panel.)
constexpr int LIST_ROW_TOP = 40;
constexpr int LIST_ROW_H = 18;
constexpr int LIST_BOTTOM_RESERVE = 38; // leaves the clock row (chromebox::ClockRowY) clear; yields 9 rows on the 240 C3
constexpr int LIST_ROWS = (SCREEN_SIZE - LIST_ROW_TOP - LIST_BOTTOM_RESERVE) / LIST_ROW_H;
// Row columns, relative to the centred block's left edge (block-relative, not absolute):
constexpr int LIST_BLOCK_W  = 160; // nominal block width used to centre the columns (== the 240 C3's 40..200 span)
constexpr int LIST_COL_CS   = 0;   // callsign (<= 8 chars = 48 px at size 1)
constexpr int LIST_COL_TYPE = 52;  // type (4 chars)
constexpr int LIST_COL_DIST = 80;  // distance from centre (<= 5 chars, e.g. "123km")
constexpr int LIST_COL_ALT  = 118; // altitude

#include <ArduinoJson.h>

#include "Airports.h"     // baked major-airport table for the radar overlay
#include "GlobeProjection.h"  // the orthographic globe, shared with src/anim (§7.2)
#include "SevenSegment.h" // shared 7-seg renderer, for the night clock face

// Cap on aircraft retained per fetch, applied to BOTH sources: keep only the nearest this-many to
// the configured location so a busy feed (a local dump1090/readsb receiver, or a wide OpenSky box)
// can't flood RAM, the tracked map, or the per-frame render.
static constexpr size_t MAX_AIRCRAFT = 60;

// Handoff payloads for the background OpenSky fetch task. Both are passed between
// tasks by pointer through a queue, transferring ownership: the receiver frees it.
// The same task also serves the cloud feed and its /api/v1/blipscope/config fetch (kind), so all
// blocking cloud I/O shares the one TLS client + keep-alive connection.
enum class FetchKind : uint8_t { Feed, CloudConfig, Airports, Weather,
// THE MAP FETCH BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    Basemap,   // the map package (step A)
#endif
// THE MAP FETCH END
};

struct FetchRequest {
    FetchKind kind = FetchKind::Feed;
    double lat, lon, radLat, radLon; // scan box, snapshotted on the loop task
    String token;                    // bearer token (empty = anonymous request)
    bool   local = false;            // true: poll the local receiver instead of OpenSky
    String url;                      // local aircraft.json URL (only when local)
#ifdef FEATURE_CLOUD_FEED
    bool   cloud = false;            // true: poll the Blipscope Cloud proxy
    String cloudBase;                // normalised proxy base URL (cloud + CloudConfig)
    String cloudKey;                 // X-Blip-Key value (cloud + CloudConfig)
    double rangeKm = 100.0;          // /api/v1/blipscope/blips r param
    uint32_t place = 0;              // placeSeq when this was asked for (pictureage::MarkFor)
    String otaMem;                   // X-Blip-OTA-Mem value, "" when nothing to report.
                                     // Read (and cleared) on the LOOP task at request
                                     // build time -- TakeOtaMemReport touches NVS, and
                                     // this task owns that, like every other snapshot here.
    String bootReason;               // X-Blip-Boot value, "" after the first check-in
                                     // of a boot. Same loop-task rule as the two below.
    String usage;                    // X-Blip-Usage value, "" unless a report is due.
                                     // Same rule and the same reason as otaMem: taken on
                                     // the LOOP task at request build time, because the
                                     // take writes NVS and commits the delta.
    uint8_t* wxBuf = nullptr;        // Weather: the loop's landing buffer (PSRAM). Written only while this
                                     // request is in flight -- one in flight at most, behind fetchInFlight.
    String wxIfNoneMatch;            // Weather: WxPolicy's If-None-Match, "" for none
    wxpolicy::Query wxAsked;         // Weather: the query this request carries
    uint32_t wxSeq = 0;              // Weather: this request's number from wxpolicy::OnSend (WD5 addendum 6)
#endif
    // THE MAP FETCH BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    uint8_t* mapBuf = nullptr;       // Basemap: the loop's landing buffer (PSRAM), written only while this is in flight
    size_t mapCap = 0;               // Basemap: GetBytes' cap, 32,768 + sum(8 + N^2) for this request (CA3)
    std::vector<std::pair<String, String>> mapParams;   // Basemap: r, eps, layers[, levels], exactly mapquery's string
    uint32_t mapSeq = 0;             // Basemap: this request's number from mappolicy::OnSend (CA11)
#endif
    // THE MAP FETCH END
};
struct FetchResult {
    FetchKind kind = FetchKind::Feed;
    bool ok = false;                 // false on network / parse failure
    bool authFailed = false;         // OpenSky said 401/403: the token needs a refetch
    std::vector<Aircraft> aircraft;  // parsed state vectors (empty unless ok)
    uint32_t pictureMark = 0;        // changes with the picture's own time (EmergencyCode.h); 0 = the source gave none
    uint8_t emergencyNeeds = emergencycode::ANSWERS_NEEDED; // reports in a row before a code is an emergency
#ifdef FEATURE_CLOUD_FEED
    bool cloudAuthRejected = false;  // the PROXY said 401/403: this board's key is refused
    long dataEpoch = 0;              // cloud blips snapshot time t (0 = not cloud)
    uint32_t place = 0;              // the request's place, brought back (0 = not cloud)
    long servedEpoch = 0;            // the reply's Date, 0 = none: what the picture's age is judged by (PictureAge.h)
    unsigned long servedAtMs = 0;    // millis() when it arrived
    CloudFeed::Config config;        // CloudConfig kind only
    std::vector<CloudFeed::CloudAirport> airports; // Airports kind only
    int wxStatus = 0;                // Weather: HTTP status (<= 0 = network failure)
    size_t wxLen = 0;                // Weather: bytes landed (0 unless a whole body fit)
    size_t wxClaimed = 0;            // Weather: the length the server claimed (> cap = refused for size)
    String wxEtag;                   // Weather: the reply's ETag
    String wxMaxAge;                 // Weather: the reply's X-Wx-Max-Age, "" when absent (WxPolicy (h))
    wxpolicy::Query wxAsked;         // Weather: the query this answers
    uint32_t wxSeq = 0;              // Weather: the request number this answers
#endif
    // THE MAP FETCH BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    int mapStatus = 0;               // Basemap: HTTP status (<= 0 = network failure)
    size_t mapLen = 0;               // Basemap: bytes landed (0 unless a whole body fit)
    size_t mapClaimed = 0;           // Basemap: the length the server claimed (> cap = refused for size)
    String mapRetryAfter;            // Basemap: Retry-After verbatim, "" when absent; MapPolicy judges it
    mappolicy::Gate mapGate = mappolicy::Gate::NotRun;   // Basemap: what maplayer::Load said of a 200's body
    uint8_t mapWhy = 0;              // Basemap: the gate's bmpk::Status, for the log
    bmpk::Package mapPkg;            // Basemap: the accepted package, pointing into the landing buffer
    uint32_t mapSeq = 0;             // Basemap: the request number this answers
#endif
    // THE MAP FETCH END
    // Measurement carried back to the loop task, which owns the counters (this
    // struct crosses a queue; the fetch task must not touch loop state).
    // receivedCount is taken BEFORE the MAX_AIRCRAFT cut -- the gap between it and
    // aircraft.size() is exactly the work spent parsing contacts that get thrown
    // away, which is the case for Worker-side truncation if it is large.
    size_t receivedCount = 0;
    size_t bodyBytes = 0;
    unsigned long parseMs = 0;
    unsigned long requestMs = 0;
    String cacheState;   // X-Cache from the proxy
    String upstream;     // X-Upstream from the proxy
};

// Handoff payloads for the background enrichment task (adsbdb metadata/route +
// aircraft photo, the cloud /api/v1/blipscope/enrich join, and the ntfy alert POSTs -- anything
// blocking that must never run on the loop). Like the fetch payloads above,
// ownership transfers by pointer through a depth-1 queue: the receiver frees it.
// The task fills a result the loop applies; it never touches trackedAircraft,
// the photo sprite, or the logbook.
// Metadata and Route were the two adsbdb lookups; both are gone. CloudEnrich
// replaces them with one pre-joined request to our own proxy.
enum class EnrichKind : uint8_t { Photo, CloudEnrich, Ntfy, Leaderboard };

struct EnrichRequest {
    EnrichKind kind;
    String icao24;    // aircraft the result applies to (Metadata/Route/Photo/CloudEnrich)
    String callsign;  // Route + CloudEnrich (the route half of the join)
    String url;       // Photo: image URL; Ntfy: the topic URL
    // CloudEnrich: proxy endpoint + auth, and the aircraft's live position for
    // the route plausibility check (callsigns get reused across legs).
    String cloudBase, cloudKey;
    float  acLat = 0.0f, acLon = 0.0f;
    bool   hasPos = false;
    // Direction of travel, sent as `trk`. NOT for the plausibility check -- that
    // is symmetric and cannot see a reversal -- but for the proxy's route CACHE
    // KEY. A flight number flies both directions in a day and the cache TTL is
    // 24 h, so without this the first leg to be fetched owns the entry and the
    // return leg draws its card backwards. See routeCacheKey() in enrich.ts.
    float  acTrack = 0.0f;
    bool   hasTrack = false;
    // Ntfy: the alert content, POSTed off-loop with the usual ntfy headers. The kind
    // is what serial names; the title can be the followed flight and is never printed.
    String ntfyTitle, ntfyTags, ntfyBody;
    ntfypost::Kind ntfyKind = ntfypost::Kind::COUNT;
    // Leaderboard: the JSON submission body, POSTed to cloudBase + /api/v1/blipscope/leaderboard.
    String lbBody;
};

struct EnrichResult {
    EnrichKind kind = EnrichKind::Photo;
    String icao24;
    bool definitive = false; // a final HTTP answer arrived; false = transient failure (retry)
    // How long the loop should hold off a retry after a non-definitive result.
    // adsbdb outages back off 30 s; a cloud proxy still warming its caches
    // answers in seconds, so its retries come quicker.
    unsigned long retryCooldownMs = 30000;
    // MEASUREMENT: wall time this request held the shared HTTP client. Summed on
    // the loop task into the [perf] window's enrich share.
    unsigned long busyMs = 0;

    // Metadata / CloudEnrich
    String typeCode, typeName, operatorName, registration, photoUrl;
    // Route (CloudEnrich carries the route in the same fields)
    String routeCallsign, routeOrigin, routeDest;
    // CloudEnrich stock-photo join: the proxy's relative /api/v1/blipscope/photo path (made
    // absolute in ApplyEnrichment) and whether it's a generic type shot.
    String photoPath;
    bool photoRepresentative = false;
    // Photo: the raw JPEG body, decoded on the loop so the sprite stays single-task
    bool photoFetched = false;
    String photoBytes;

    // Leaderboard: this device's standing, parsed from the submit response, for
    // the Stats-screen rank block. lbOk gates whether the loop adopts them.
    bool lbOk = false;
    int lbRank = 0, lbSeasonRank = 0, lbTotal = 0;
    long lbPoints = 0, lbSeasonPoints = 0;
    String lbResolvedName;
    String lbRarestType;
    int lbRarestPct = 0;
};

namespace {

// Marker color by barometric altitude (meters), low to high. Deliberately
// avoids red, which is reserved for the emergency alert.
uint32_t altitudeColor(float altMeters)
{
    if (altMeters < 1000.0f) return lgfx::color888(0, 255, 0);     // green   - low
    if (altMeters < 3000.0f) return lgfx::color888(170, 255, 0);   // lime
    if (altMeters < 6000.0f) return lgfx::color888(255, 255, 0);   // yellow
    if (altMeters < 9000.0f) return lgfx::color888(0, 255, 255);   // cyan
    return lgfx::color888(255, 255, 255);                          // white   - high
}

// Scale a packed RGB888 colour's brightness by f (0..1). Used to fade a blip as
// its radar return ages between sweep passes.
uint32_t scaleColor(uint32_t rgb, float f)
{
    if (f >= 1.0f) return rgb;
    if (f < 0.0f) f = 0.0f;
    const uint8_t r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return lgfx::color888((uint8_t)(r * f), (uint8_t)(g * f), (uint8_t)(b * f));
}

// True when the sun is below the horizon at (lat, lon) for the given UTC time.
// Uses the NOAA solar-position equations and evaluates the sun's elevation
// directly, which sidesteps the UTC day-wrap pitfalls of comparing against
// sunrise/sunset clock times.
bool isNightNow(double latDeg, double lonDeg, time_t nowUtc)
{
    struct tm t;
    gmtime_r(&nowUtc, &t);

    const double gamma = 2.0 * PI / 365.0 * (t.tm_yday + (t.tm_hour - 12) / 24.0);
    const double eqTime = 229.18 * (0.000075 + 0.001868 * cos(gamma) - 0.032077 * sin(gamma)
                          - 0.014615 * cos(2 * gamma) - 0.040849 * sin(2 * gamma));
    const double decl = 0.006918 - 0.399912 * cos(gamma) + 0.070257 * sin(gamma)
                        - 0.006758 * cos(2 * gamma) + 0.000907 * sin(2 * gamma)
                        - 0.002697 * cos(3 * gamma) + 0.00148 * sin(3 * gamma);

    const double nowMin = t.tm_hour * 60.0 + t.tm_min + t.tm_sec / 60.0;
    const double trueSolarMin = nowMin + eqTime + 4.0 * lonDeg; // longitude east-positive
    const double hourAngle = radians(trueSolarMin / 4.0 - 180.0);
    const double latRad = radians(latDeg);
    const double elevation = asin(sin(latRad) * sin(decl) + cos(latRad) * cos(decl) * cos(hourAngle));

    return degrees(elevation) < -0.833; // standard sunrise/sunset refraction angle
}

// Turn whatever the user typed for their receiver into a usable aircraft.json URL.
// Accepts a bare host/IP ("192.168.1.50"), a base URL, or a full .json URL: we add
// a default scheme and the conventional dump1090/readsb path only when they're
// missing, so someone who pasted an exact URL is left untouched.
String normalizeLocalUrl(String url)
{
    url.trim();
    if (url.isEmpty())
        return url;

    if (url.indexOf("://") < 0)
        url = "http://" + url;

    String lower = url;
    lower.toLowerCase();
    if (lower.indexOf(".json") < 0) {
        while (url.endsWith("/"))
            url.remove(url.length() - 1);
        url += "/data/aircraft.json";
    }
    return url;
}

// --- Enrichment producers ---------------------------------------------------
// Each runs on the enrichment task: one blocking GET + parse, returning a
// heap-allocated result for the loop to apply. They reference nothing the loop
// owns -- only the shared, mutex-guarded HTTP client -- so an aircraft leaving
// range (erased on the loop) can never be written under them. Always non-null,
// so the loop's in-flight gate is always cleared by the matching result.

// fetchAircraftMetadata() and fetchRoute() USED TO LIVE HERE.
//
// They called api.adsbdb.com directly from the device for aircraft metadata and
// routes. Both are deleted: adsbdb is out of the stack entirely, on both halves
// (the Worker's fallback went first; this is the firmware half).
//
// WHY THE DEVICE STOPPED TALKING TO THEM AT ALL. We have no written permission to
// use adsbdb commercially. These call sites never appeared in the measured
// request volume because they originate from CUSTOMER HOME IPs, so the exposure
// was understated by exactly the traffic we could not see.
//
// WHAT REPLACED THEM: fetchCloudEnrich() below, one GET to our own Worker that
// pre-joins metadata + route + photo pointer. BYO is about POSITIONS -- a local
// receiver, one-second updates, a radar that survives an internet outage -- and
// it was never about enrichment. So a local-receiver or OpenSky device keeps its
// own position source and gets its cards from us. During an internet outage the
// cards degrade while the radar keeps working, which is already exactly how
// photos behave.
//
// See docs/follow-mode-consolidated.md §10 for the licensing reasoning.

EnrichResult* fetchPhoto(HttpRequestManager& http, const String& url, const String& authKey)
{
    EnrichResult* res = new EnrichResult();

    // The BYO adsbdb thumbnail host is public; the cloud /api/v1/blipscope/photo route needs
    // the device key. authKey is "" for BYO, the proxy key in cloud mode.
    //
    // USE THE FULL HEADER SET, not just X-Blip-Key. This hand-rolled the one
    // header and was correct for exactly as long as every device shared one key.
    // With per-device keys it broke: the proxy only tries its per-device auth path
    // when a request carries X-Blip-Device, so a photo request without it fell
    // back to the shared BLIP_KEYS list, did not find the minted key, and got a
    // 401 -- whose 30-byte JSON body then reached the JPEG decoder:
    //     [photo] a8dc3a: decode FAILED (bytes=30 head=7b22)   ("{\"" = JSON)
    // Feed and enrichment were unaffected (they already use CloudFeed::Headers),
    // so a provisioned board looked entirely healthy and simply never showed a
    // single photo.
    // The full header set exists only on cloud builds -- this function is also
    // compiled into the plain radar envs for the BYO adsbdb thumbnail, where
    // CloudFeed is not included at all. authKey is always "" on those, so the
    // branch is dead there; it still has to COMPILE.
    std::vector<std::pair<String, String>> headers;
    if (!authKey.isEmpty()) {
#ifdef FEATURE_CLOUD_FEED
        headers = CloudFeed::Headers(authKey);
#else
        headers.push_back({ "X-Blip-Key", authKey });
#endif
    }

    HttpResult result = http.Get(url, {}, headers);
    if (!result.success) {
        Serial.printf("[photo] fetch failed: %s\n", result.errorMessage.c_str());
        return res; // photoFetched stays false
    }
    // A JSON body here is an error envelope, not an image. Say so plainly rather
    // than letting it reach drawJpg and surface as a decode failure.
    if (result.response.length() > 0 && result.response[0] == '{') {
        Serial.printf("[photo] rejected: proxy returned JSON, not an image: %s\n",
                      result.response.substring(0, 96).c_str());
        return res; // photoFetched stays false
    }

    res->photoFetched = true;
    res->photoBytes = std::move(result.response); // decoded on the loop into the shared sprite
    return res;
}

#ifdef FEATURE_CLOUD_FEED
// One GET to the proxy replaces the old two adsbdb lookups: /api/v1/blipscope/enrich pre-joins
// registration/type/operator AND the route. Streams the ~200 B body straight
// into the document like the feed fetch does.
EnrichResult* fetchCloudEnrich(HttpRequestManager& http, const EnrichRequest& req)
{
    EnrichResult* res = new EnrichResult();

    std::vector<std::pair<String, String>> params;
    if (!req.callsign.isEmpty()) params.push_back({ "cs", req.callsign });
    if (req.hasPos) {
        // 2 dp on the wire (WireLocation.h): enrichment runs nearest-first, so these
        // positions cluster around the device; the corridor test needs tens of km.
        params.push_back({ "lat", wireloc::Center(req.acLat) });
        params.push_back({ "lon", wireloc::Center(req.acLon) });
    }
    // Omitted rather than sent as 0 when unknown: the proxy falls back to the
    // legacy callsign-only key on absence, and a bogus 0 would claim "due north"
    // and pin every trackless contact into one bucket.
    if (req.hasTrack) params.push_back({ "trk", String(req.acTrack, 1) });

    JsonDocument doc;
    // Headers(key) deliberately, NOT Headers(key, otaMem): the OTA memory report
    // rides the cloud feed/config fetches only. A local-receiver device on
    // details=cloud makes neither of those, and heap telemetry has no business
    // riding a detail tap -- do not add otaMem here.
    const HttpResult result = http.GetJson(
        CloudFeed::EnrichUrl(req.cloudBase, req.icao24), doc, params,
        CloudFeed::Headers(req.cloudKey));

    if (!result.success || result.statusCode < 200 || result.statusCode >= 300) {
        // Network failure, 429, or the proxy's fast 503s: transient, retry soon
        // (the proxy warms its caches in the background after a cold miss).
        Serial.printf("[cloud] enrich %s: HTTP %d %s\n", req.icao24.c_str(),
                      result.statusCode, result.errorMessage.c_str());
        res->retryCooldownMs = 5000;
        return res;
    }

    CloudFeed::Enrichment e;
    if (!CloudFeed::ParseEnrich(doc, e)) {
        Serial.printf("[cloud] enrich %s: schema mismatch\n", req.icao24.c_str());
        res->retryCooldownMs = 60000; // wrong schema won't fix itself quickly
        return res;
    }

    // An all-empty 200 is ambiguous: unknown aircraft, or the proxy still
    // warming. Non-definitive with a short cooldown lets the loop retry a
    // bounded number of times (TrackedAircraft::enrichAttempts) before
    // accepting "unknown".
    res->definitive = e.AnyField();
    res->retryCooldownMs = 4000;
    res->registration = e.registration;
    res->typeCode     = e.typeCode;
    res->typeName     = e.typeName;
    res->operatorName = e.operatorName;
    res->routeOrigin  = e.routeOrigin;
    res->routeDest    = e.routeDest;
    res->photoPath          = e.photoPath;
    res->photoRepresentative = e.photoRepresentative;
    res->routeCallsign = req.callsign;
    return res;
}
#endif // FEATURE_CLOUD_FEED

// ntfy alert POST, moved off the loop task: a slow ntfy.sh (or a TLS handshake
// after an idle period) used to stall the loop for seconds, eating taps. The
// result carries nothing to apply -- success/failure is logged here and the
// caller's un-marked notified flag retries a failed alert on a later tick.
EnrichResult* postNtfy(HttpRequestManager& http, const EnrichRequest& req)
{
    EnrichResult* res = new EnrichResult();
    const HttpResult result = http.Post(
        req.url, req.ntfyBody,
        { { "Title", req.ntfyTitle }, { "Tags", req.ntfyTags } });
    res->definitive = result.success;
    char line[80];
    ntfypost::LogLine(req.ntfyKind, result.statusCode, line, sizeof(line));
    Serial.println(line);
    return res;
}

#ifdef FEATURE_CLOUD_FEED
// Leaderboard submission POST, off the loop like ntfy: send the logbook tallies
// as JSON, parse back this device's rank/points for the Stats block. Failure is
// non-fatal (the block just keeps the last standing until the next hour).
EnrichResult* postLeaderboard(HttpRequestManager& http, const EnrichRequest& req)
{
    EnrichResult* res = new EnrichResult();
    res->kind = EnrichKind::Leaderboard;
    auto headers = CloudFeed::Headers(req.cloudKey);
    headers.push_back({ "Content-Type", "application/json" });
    const HttpResult result = http.Post(req.url, req.lbBody, headers);
    if (!result.success || result.statusCode < 200 || result.statusCode >= 300) {
        Serial.printf("[leaderboard] submit failed: HTTP %d %s\n",
                      result.statusCode, result.errorMessage.c_str());
        return res;
    }
    JsonDocument doc;
    if (deserializeJson(doc, result.response) == DeserializationError::Ok && doc["ok"].as<bool>()) {
        res->lbOk = true;
        res->lbRank = doc["rank"].as<int>();
        res->lbPoints = doc["points"].as<long>();
        res->lbSeasonRank = doc["seasonRank"].as<int>();
        res->lbSeasonPoints = doc["seasonPoints"].as<long>();
        res->lbTotal = doc["total"].as<int>();
        res->lbResolvedName = doc["name"].as<String>();
        res->lbRarestType = doc["rarestType"].as<String>();
        res->lbRarestPct = doc["rarestPct"].as<int>();
        Serial.printf("[leaderboard] rank #%d/%d, %ld pts\n", res->lbRank, res->lbTotal, res->lbPoints);
    }
    res->definitive = true;
    return res;
}
#endif

// Hand a request to the enrichment task. Frees it (and reports failure) if the
// depth-1 queue is somehow full -- which can't happen while the loop only ever
// queues one request at a time behind the enrichInFlight gate.
bool enqueueEnrich(QueueHandle_t queue, EnrichRequest* req)
{
    if (xQueueSend(queue, &req, 0) == pdTRUE)
        return true;
    delete req;
    return false;
}

} // namespace

void AircraftManager::Initialise()
{
    // get centre point + radius
    const String latStr = configServer.GetStoredString("latitude");
    const String lonStr = configServer.GetStoredString("longitude");
    lat = latStr.toDouble();
    lon = lonStr.toDouble();
    // Read from the STRINGS, before parsing collapses "unset" into 0.0 -- see the
    // note on hasLocation in the header. A factory-fresh or factory-reset device
    // lands here with both empty, and the radar has nothing to centre on.
    hasLocation = latStr.length() > 0 && lonStr.length() > 0;
    // THE MAP BENCH BEGIN
#ifdef MAP_BENCH
    // The bench's home is the held package's centre, so the radar, the weather and the map agree. Set here, before the
    // radius is computed from the latitude below; nothing prints it.
    if (mapBench.which < 0) {
        mapBench.which = 0;
        Serial.println("[map-bench] the map's bench image: Bend, then KSFO, built in; nothing fetched");
    }
    {
        const uint8_t* s = mapBench.which == 1 ? kMapBenchKsfo : kMapBenchBend;
        const size_t len = (size_t)((mapBench.which == 1 ? kMapBenchKsfoEnd : kMapBenchBendEnd) - s);
        bmpk::Package pk;
        if (bmpk::Validate(s, len, &pk) == bmpk::Status::kOk) {
            lat = pk.lat0Micro / 1e6;
            lon = pk.lon0Micro / 1e6;
            hasLocation = true;
        }
    }
#endif
    // THE MAP BENCH END
    // Follow's home field is resolved once and cached (see ResolveHomeField).
    // Initialise re-runs on every config save, and a save is the only way the
    // location can move -- so this is exactly where the cache must be dropped.
    // Left stale, a customer who moved the device would keep the old field's
    // code under the marker the whole local face is built around.
    followHomeCodeResolved = false;
    // FIRST-RUN LANDING. A device that has never been told where it is used to
    // boot to the Radar face and draw DrawNoLocation over it: the right words on
    // the wrong screen. The QR that opens the config page lives on Connect, one
    // swipe away, and a new owner has no reason to know that -- so the face that
    // ASKS for a location now also carries the way to provide one.
    //
    // The rule was in the v12 design and only ever existed as prose. Prose does
    // not run, and a photograph of a first boot is what found it.
    //
    // BOOT ONLY. Initialise() re-runs on every config save, so an unguarded rule
    // here would yank the face back to Connect while somebody was looking at the
    // device -- the device taking the screen from its owner, which is exactly
    // what spec 13.3 forbids and what the Follow dwell got wrong on the swipe
    // path. A customer who swipes away from Connect stays away from it.
    if (!hasLocation) {
        // Said out loud, because "the screen is asking me to set a location" is a
        // support conversation and this is the line that answers it in one look.
        Serial.println("[config] no location set -- landing on Connect, which carries the QR");
        if (!bootLandingDone && InCarousel(Screen::Connect)) {
            screen = Screen::Connect;
            tookScreenForSetup = true;
        }
    } else if (tookScreenForSetup && screen == Screen::Connect) {
        // Setup is done and this screen was ours, not the customer's, so give it
        // back rather than making them find their way off it.
        Serial.println("[config] location saved -- returning to the radar");
        screen = Screen::Radar;
        tookScreenForSetup = false;
    }
    bootLandingDone = true;

    // The touch-wedge run is read ONCE per boot (Initialise re-runs on every save).
    if constexpr (variant::TOUCH_WATCHDOG) {
        if (!touchWedgeBooted) {
            touchWedgeBooted = true;
            touchCap.Boot(touchwedge::Device(), esp_reset_reason() == ESP_RST_POWERON);
        }
    }

    // "radius" is stored as a real-world distance (km or mi). Convert it into
    // separate latitude/longitude degree spans: 1 deg latitude is ~111 km
    // everywhere, but 1 deg longitude is ~111 km * cos(latitude), so the box
    // must be wider in degrees near the equator and narrower near the poles to
    // stay square on the ground.
    // Default to 100 when unset/empty, matching the config form's default (it shows "100" only when
    // the key is absent -- a stored empty string would otherwise read as 0). Without this, a device
    // with a location but no saved radius scans a ~111 m box (the MIN_DEGREES floor) and shows no
    // aircraft until the radius is explicitly changed.
    const String radiusStr = configServer.GetStoredString("radius");
    const double distance = radiusStr.isEmpty() ? 100.0 : radiusStr.toDouble();
    // Normalise once, here, and pass the unit around -- never re-read and
    // re-branch at a render site. units::Normalise falls back to the default for
    // anything unrecognised, so a value written by a NEWER firmware cannot be
    // treated as a unit this build does not know.
    const String cfgUnit = units::Normalise(configServer.GetStoredString("radius-unit"));
    const double distanceKm = units::ToKm(distance, cfgUnit);

    constexpr double KM_PER_DEGREE = 111.0;
    constexpr double MAX_DEGREES = 2.0; // keep the OpenSky box within rate-limit area

    double cosLat = std::cos(radians(lat));
    if (cosLat < 0.01) cosLat = 0.01; // guard against div-by-zero near the poles

    constexpr double MIN_DEGREES = 0.001; // ~111 m floor; keeps the projection from dividing by zero

    radLat = std::min(std::max(distanceKm / KM_PER_DEGREE, MIN_DEGREES), MAX_DEGREES);
    radLon = std::min(std::max(distanceKm / (KM_PER_DEGREE * cosLat), MIN_DEGREES), MAX_DEGREES);

    // outer range-ring distance in the user's unit (derived from the clamped
    // radLat so the labels match what's actually drawn), for the ring labels
    rangeRadiusDisplay = radLat * KM_PER_DEGREE;
    rangeRadiusDisplay = units::FromKm(rangeRadiusDisplay, cfgUnit);
    rangeUnit = cfgUnit;

    // ZOOM RESETS HERE, on boot and on every config save: the ladder is built from
    // the radius the rings will actually show (the clamped one), so its top IS the
    // default view, and a radius change on the config page lands on the new default.
    zoomLadder = radarzoom::BuildLadder((float)rangeRadiusDisplay);
    ApplyZoom(zoomLadder.Top(), radarzoom::Edge::None, "reset");

    // configuration
    const String renderText = configServer.GetStoredString("infotext");
    const String renderTris = configServer.GetStoredString("triangle");
    const String renderAirports = configServer.GetStoredString("airports");
    if (!renderAirports.isEmpty()) displayAirports = renderAirports == "true";
    // Minimum airport size to draw (cloud /api/v1/blipscope/airports overlay only; the baked
    // majors are all major-class so the filter is a no-op there). Default: all.
    const String airportsMinStr = configServer.GetStoredString("airports-min");
    airportsMin = airportsMinStr == "large" ? AirportsMin::LargeOnly
                : airportsMinStr == "med"   ? AirportsMin::MedLarge
                                            : AirportsMin::All;
    // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    ++mapAirportsGen;   // displayAirports and airportsMin, just written: the names' obstacles may have changed (CD6)
#endif
    // THE MAP DRAW END
    const String renderTrail = configServer.GetStoredString("trail");
    const String renderAltColor = configServer.GetStoredString("altcolor");
    const String renderHighlight = configServer.GetStoredString("highlight");
    if (!renderText.isEmpty()) displayInfoText = renderText == "true" ? true : false;
    if (!renderTris.isEmpty()) displayTriangles = renderTris == "true" ? true : false;
    if (!renderTrail.isEmpty()) displayTrails = renderTrail == "true" ? true : false;
    if (!renderAltColor.isEmpty()) displayAltColor = renderAltColor == "true" ? true : false;
    if (!renderHighlight.isEmpty()) displayHighlight = renderHighlight == "true" ? true : false;

    // sweep beam: unset (or "true") = on, matching the radar's drawScan gate in main.cpp
    const String renderSweep = configServer.GetStoredString("scanline");
    displaySweep = renderSweep.isEmpty() || renderSweep == "true";

#ifdef FEATURE_CLOUD_FEED
    // Weather under the planes (docs/wx-device.md, "The layer on by default"): ABSENT MEANS ON, from v19. No
    // ConfigMigration entry (CLAUDE.md, "a default only reaches keys that were never saved"): v18 has no such key,
    // so every board that updates reads it as unset, and a saved "false" stands. See include/WxLayerSwitch.h.
    // test/host/check_wx_wiring.py reads this line and the config page's default.
    wxLayerEnabled = wxlayerswitch::On(configServer.GetStoredString("wx-layer").c_str());
    if (wxlayerswitch::kShips && wxLayerEnabled) AllocateWeatherBuffers();   // compiled out with the switch, like the fetch
    // The look (docs/wx-device.md, K1): a shipping setting since 2026-10-29, read through the one rule the page uses,
    // so absence means look A, the default Daniel chose.
    wxLook = wxs2::LookFromStored(configServer.GetStoredString("wx-look").c_str());
#ifdef WX_LOOK_AB
    // check-no-bench-hooks.sh's marker for this bench image: absent from every slug-ful image (it was the look
    // select's "(bench)" label until the look became a shipping setting).
    Serial.println("[wx-bench] the weather bench image (WX_LOOK_AB)");
#endif
    wxSpriteReady = false;   // a save can change the look, the home or the range: rebuild on the next shown frame
    // THE MAP FETCH BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    // The map's request, from the STORED distance and the unit's exact factor (units::ToKm of 1 is the factor itself,
    // exactly), never from the view's float radii; the ladder just rebuilt above says which steps exist (step A, 1).
    MapConfigure(distance, units::ToKm(1.0, cfgUnit));
    // Step D: the map's settings, as the page saved them (a save applies here, as today; nothing needs a reboot). The
    // toggles through ResolveToggle and nothing else (DO1, DN1): unset or "" is ON. Terrain through mapterrain::Resolve
    // (D1): unset or unknown is Strong. The map off asks for nothing (MapEnabled) and leaves a held package held, so
    // turned back on it draws at the next shown frame with no new request (Q-D3: the query key is unchanged).
    mapLayerOn = configmigration::ResolveToggle(configServer.GetStoredString("map-layer").c_str(),
                                                configmigration::MAP_DEFAULT_ON);
    mapNamesOn = configmigration::ResolveToggle(configServer.GetStoredString("map-names").c_str(),
                                                configmigration::MAP_NAMES_DEFAULT_ON);
    mapShade = mapterrain::Resolve(configServer.GetStoredString("map-terrain").c_str());
#endif
    // THE MAP FETCH END
#endif

    // paint-and-fade blips: unset (or "true") = on. Only takes effect with the sweep on.
    const String renderFade = configServer.GetStoredString("fade");
    displayFade = renderFade.isEmpty() || renderFade == "true";

    // which individual info lines to show. An unset key (device never saved, or
    // an older save predating this field) falls back to the field's default.
    infoFieldEnabled.resize(AIRCRAFT_INFO_FIELD_COUNT);
    metadataNeeded = false;
    for (size_t i = 0; i < AIRCRAFT_INFO_FIELD_COUNT; ++i) {
        const String stored = configServer.GetStoredString(AIRCRAFT_INFO_FIELDS[i].key);
        infoFieldEnabled[i] = stored.isEmpty() ? AIRCRAFT_INFO_FIELDS[i].defaultOn
                                               : (stored == "true");
        // only spend network calls on adsbdb when an enrichment field is shown
        if (infoFieldEnabled[i] && AIRCRAFT_INFO_FIELDS[i].needsLookup)
            metadataNeeded = true;
    }

    // watchlist: split on commas/newlines/semicolons into lowercased prefixes
    watchlist.clear();
    const String wl = configServer.GetStoredString("watchlist");
    int tokenStart = 0;
    for (int i = 0; i <= (int)wl.length(); ++i) {
        const char c = (i < (int)wl.length()) ? wl[i] : ',';
        if (c == ',' || c == ';' || c == '\n' || c == '\r') {
            String token = wl.substring(tokenStart, i);
            token.trim();
            token.toLowerCase();
            if (!token.isEmpty()) watchlist.push_back(token);
            tokenStart = i + 1;
        }
    }
    ntfyTopic = configServer.GetStoredString("ntfy-topic");
    ntfyTopic.trim();

    // a watchlist needs registration/type, so make sure metadata gets fetched
    if (!watchlist.empty()) metadataNeeded = true;

    // "Color these aircraft" (hl-list, hl-color): ONE block in PSRAM, allocated on the first load and refilled on every
    // load after it, so this object grows by a pointer only (AircraftManager.h). A stored list or color the rule refuses
    // colors nothing, and serial says why: the reason and the entry's INDEX, never its text. metadataNeeded is left
    // alone on purpose -- Highlight asks for no lookup of its own (a registration or type entry waits for one).
    if (hlList == nullptr) {
        hlList = (HlBlock*)heap_caps_malloc(sizeof(HlBlock), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (hlList == nullptr)
            Serial.printf("[hl] no PSRAM for the list (%u B): nothing is colored\n", (unsigned)sizeof(HlBlock));
    }
    if (hlList != nullptr) {
        hlList->list.n = 0;
        hlList->hlColor = 0;
        const String hlText = configServer.GetStoredString("hl-list");
        int hlBad = -1;
        const prefixmatch::ParseResult hlParsed = prefixmatch::Parse(hlText.c_str(), hlList->list, &hlBad);
        if (hlParsed != prefixmatch::ParseResult::Ok)
            Serial.printf("[hl] stored hl-list refused (%s, entry %d): nothing is colored\n",
                          hlParsed == prefixmatch::ParseResult::TooMany ? "more than 16 entries"
                                                                        : "an entry over 15 characters",
                          hlBad);
        const String hlColorText = configServer.GetStoredString("hl-color");
        uint8_t hlIndex = 0;
        if (hlcolor::ColorIndexOf(hlColorText.c_str(), hlIndex)) {
            hlList->hlColor = hlIndex;
        } else {
            hlList->list.n = 0;
            Serial.println("[hl] stored hl-color is not a colour this firmware has: nothing is colored");
        }
    }

    // ---- Follow Mode stage 1 (docs/follow-mode-consolidated.md §4, §14) ------
    //
    // ONE field gates the feature. Empty means the track is never allocated, the
    // draw is never entered and nothing changes for anyone who did not ask --
    // which is §15's argument for the default, restated as code so a later reader
    // does not have to trust a table.
    //
    // Initialise() runs on EVERY config save, so this is written to be safe to
    // re-enter: Enable() is idempotent, and after a failure it latches degraded
    // and short-circuits. The retry that §4.3 forbids is a retry in a LOOP; a
    // person pressing Save is not a loop, and clearing the field re-arms it.
    {
        String want = configServer.GetStoredString("follow");
        want.trim();
        want.toLowerCase();
        const String followTrackStr = configServer.GetStoredString("follow-track");
        followDrawTrack = followTrackStr.isEmpty() ? true : (followTrackStr == "true");

        // 15: these defaults are frozen the first time anybody saves the form,
        // and setting a location IS a whole-form save -- so they are the defaults
        // for everyone who ever owns this. They match the config page exactly;
        // two copies of a default disagreeing is how a box renders ticked on a
        // device that behaves as though it is not.
        const String upStr   = configServer.GetStoredString("follow-up");
        const String downStr = configServer.GetStoredString("follow-down");
        const String lostStr = configServer.GetStoredString("follow-lost");
        followAlertUp   = upStr.isEmpty()   ? true  : (upStr   == "true");
        followAlertDown = downStr.isEmpty() ? true  : (downStr == "true");
        followAlertLost = lostStr.isEmpty() ? false : (lostStr == "true");

        if (want != followTarget) {
            // Identity changed -- including to or from empty. THE PATH belongs to
            // the aircraft and is dropped here; THE BUFFER does not, and is not
            // touched. See the allocation block below.
            const bool goingIdle = want.isEmpty() && followSessionTarget.isEmpty();
            followTrack.ResetFlight();
            if (!goingIdle && !followTarget.isEmpty()) {
                // Following somebody else now -- so DROP THE CARD. A previous
                // aeroplane's flight is not this aeroplane's history, and a
                // souvenir attributed to the wrong aircraft is the one way the
                // post-flight card can be wrong, which is the entire reason it
                // is allowed to persist at all.
                followLog.Clear();
            }
            followStats.Reset();
            followLastState = follow::State::Idle;
            followTarget = want;
        }

        // THE USAGE REPORT'S FOLLOW FLAG (v15). Whether Follow is configured, as a
        // boolean -- never the target (UsageStore.h, §17). Written HERE, after the
        // one place Initialise() changes followTarget, so it covers set, cleared
        // AND the load at boot (Initialise() runs at boot and on every config
        // save). Until v15 nothing called SetFollowEnabled() at all, and every
        // usage report said "not configured": 0 of 1,493 reports in 30 days.
        // test/host/test_follow_flag.cpp fails if this call is removed.
        usageStore.SetFollowEnabled(!followTarget.isEmpty());

        // THE TRAIL BUFFER BELONGS TO THE TRAIL TOGGLE, NOT TO A TARGET (#273).
        //
        // It used to belong to whoever was being followed, and that owner went
        // from one to two the day the swipe existed -- which is how clearing the
        // config field freed 12 KB out from under a live SESSION follow, with the
        // face still drawing. The fix at the time made the free site aware of both
        // owners. This is the fix that stops there being an ownership question.
        //
        // WHY ALLOCATE WITH NO TARGET SET, which is the part that looks wasteful:
        //
        //   - it is 12 KB of PSRAM, not internal heap. FollowTrack::Enable
        //     allocates MALLOC_CAP_SPIRAM and FREES THE BLOCK AND DEGRADES if it
        //     lands on the internal heap instead -- so this cannot become the
        //     #245 fragmentation source, by construction rather than by care.
        //   - Enable() is idempotent (`if (buf) return true`), so "allocate at
        //     boot and on every save" is one allocation for the life of the boot.
        //   - the alternative starves exactly the case the new spec creates. A
        //     swipe would have to allocate 12 KB inside the gesture, and the local
        //     face -- the one a route-less contact now gets -- IS the trail: rings
        //     and a path. Deferring the allocation means the first face the
        //     customer sees after their first swipe is the empty version of the
        //     only face that swipe can produce.
        //
        // So 4.3's "freed only when follow is disabled" now reads: freed when the
        // TRAIL is disabled. The disable test still has a trigger and it is the
        // draw-track toggle rather than the target field.
        if (followDrawTrack && !followTrack.Active()) {
            if (!followTrack.Enable()) {
                // Degraded: notification-only. The state is real and the HUD says
                // so rather than looking like a bug.
                Serial.println("[follow] notification-only: no track buffer");
            }
        } else if (!followDrawTrack && followTrack.Active()) {
            followTrack.Disable();   // the ONLY free site (§4.3)
        }
        // Read once per boot. Initialise() re-runs on every config save, so this
        // is guarded rather than unconditional -- re-reading NVS would be
        // harmless but would also overwrite an in-RAM record written since, and
        // "harmless today" is how a re-read becomes a data-loss bug later.
        if (!followLogLoaded) {
            followLogLoaded = true;
            followLog.Load();
        }
#ifdef FOLLOW_BENCH
        // SELF-ENABLE. The config page has no "follow" field yet -- §19 orders the
        // config surface AFTER this measurement, so it is deliberately not built.
        // Without this the bench image is unusable: there is no way to set the key
        // the feature gates on, so the track never allocates and the build cannot
        // produce the one number it exists to produce.
        //
        // Found by flashing it and reading the board back, not by reading the code.
        // The banner said env=follow-bench-s3-128 and the board came up in its
        // Wi-Fi setup AP with no stored config at all -- which is exactly the state
        // a fresh bench board is in, and exactly the state this build could not
        // work in.
        //
        // A real follow target overrides it, so setting the key changes nothing
        // here.
        //
        // ARMED ONCE PER BOOT, and that is a bench finding rather than a tidy-up.
        // The self-enable used to fire on EVERY Initialise, and Initialise re-runs
        // on every config save -- so clearing the follow field and saving fell
        // straight back to the synthetic target. Correct-looking, and it made the
        // §4.3 DISABLE path (allocation freed, screen hidden entirely) impossible
        // to exercise on the only image that can reach this code.
        //
        // Now: one auto-enable at boot so the face has something to draw, and
        // after that an empty field means the owner CLEARED it and is honoured.
        // A reboot re-arms, which is what a bench image should do.
        if (followBenchArmed) {
            followBenchArmed = false;
            if (followTarget.isEmpty()) {
                followTarget = "bench";
                usageStore.SetFollowEnabled(true); // a second site that sets followTarget

                // NO Enable() HERE ANY MORE (#273): the buffer is allocated
                // above from the trail toggle alone and does not wait on a
                // target. A second enable site would re-imply the ownership
                // this change exists to remove.
                Serial.println("[follow] FOLLOW_BENCH: self-enabled once for this boot; "
                               "clearing the field now hides the face (the 4.3 screen "
                               "half); the buffer follows the draw-track toggle");
            }
        }
        // ---- bench only: make the §18.1 measurement obtainable ---------------
        //
        // The question this build exists to answer is the draw cost of a FULL
        // 1024-point track. Waiting for one is not a plan: 1024 points at 150 m
        // separation is ~150 km of flown path, i.e. a couple of hours of a real
        // aeroplane near a real bench, and nobody runs that before deciding
        // whether to build the feature. What would happen instead is that the
        // number gets taken off a half-empty buffer and is quietly optimistic --
        // which is the worst outcome, because it decides the product.
        //
        // So the bench env fills the worst case directly, at boot, with no
        // aircraft required. Empty follow field still means no allocation and no
        // fill: this exercises the feature, it does not switch it on.
        // distanceKm, not rangeKmCfg: rangeKmCfg is assigned further down and
        // only inside #ifdef FEATURE_CLOUD_FEED, so reading it here would give a
        // stale 100 km on the first boot and nothing at all on a non-cloud build.
        // distanceKm is the configured radius, already normalised to km above.
        if (!followTarget.isEmpty() && followTrack.Active())
            followTrack.FillSynthetic((float)lat, (float)lon, (float)distanceKm);
#endif
        // THE TARGET IS NOT PRINTED. §17 lists serial output among the places
        // the follow value must never appear, with the Wi-Fi password incident
        // as the precedent -- a tail number tied to a named person is the same
        // class of data, and a serial log is copied into bug reports, pasted
        // into chats and committed to bench-logs/ without anyone rereading it.
        //
        // It WAS printed here, from stage 1 until 2026-08-27, and it was found
        // by scripts/check_follow_privacy.py on the first run rather than by
        // anyone rereading this line. The length is safe to state and is the
        // only part that helps diagnose ("did the field save?").
        //
        // The length is lifted into a local rather than called inside the
        // printf, and that is not style. scripts/check_follow_privacy.py's one
        // absolute rule is that the token never appears in a statement that
        // reaches a sink -- no exceptions, no allow list -- because a rule with
        // "unless it is only the length" in it needs a reader to judge
        // `.length()` against `.substring()` against `.charAt()`, and a rule
        // that needs judgement is one that gets judged wrong.
        const unsigned targetLen = (unsigned)followTarget.length();
        if (targetLen)
            Serial.printf("[follow] target set (%u chars) track=%d active=%d degraded=%d\n",
                          targetLen, (int)followDrawTrack,
                          (int)followTrack.Active(), (int)followTrack.Degraded());
    }

    // military / special-aircraft detection (offline, ICAO-address based; needs no
    // enrichment). Highlighting defaults on; the ntfy alert defaults off.
    const String milShow = configServer.GetStoredString("mil-show");
    showMilitary = milShow.isEmpty() ? true : (milShow == "true");
    const String milAlert = configServer.GetStoredString("mil-alert");
    alertMilitary = milAlert.isEmpty() ? false : (milAlert == "true");
    alertEmergency = configServer.GetStoredString("emg-alert") == "true";
    const String heliShow = configServer.GetStoredString("heli-show");
    showHelicopters = heliShow.isEmpty() ? false : (heliShow == "true");
    const String spcShow = configServer.GetStoredString("spc-show");
    showSpecial = spcShow.isEmpty() ? false : (spcShow == "true");

    // visual alerts (screen-level attention; the primary alert channel on SKUs
    // without a speaker): "off" | "ring" (edge pulse while in range) | "flash"
    // (full-screen burst on first appearance, then the ring). Emergency squawks
    // default to the ring -- they're rare and always worth a glance; military
    // defaults off (near a base, MIL contacts are routine).
    const auto visualMode = [](const String& s, VisualAlertMode fallback) {
        if (s == "off")   return VisualAlertMode::Off;
        if (s == "ring")  return VisualAlertMode::Ring;
        if (s == "flash") return VisualAlertMode::Flash;
        return fallback;
    };
    milVisual = visualMode(configServer.GetStoredString("mil-visual"), VisualAlertMode::Off);
    emgVisual = visualMode(configServer.GetStoredString("emg-visual"), VisualAlertMode::Ring);
    visualNightOverride = configServer.GetStoredString("visual-night") == "true";
    flashBurstUntilMs = 0; // a config reload cancels any in-progress burst

    // alert tones (HAS_AUDIO boards; inert elsewhere). Default on -- it subsumes
    // the original unconditional new-contact chirp.
    const String tonesStr = configServer.GetStoredString("tones");
    tonesEnabled = tonesStr.isEmpty() ? true : (tonesStr == "true");

    // spotting logbook: when on, learn each contact's type/airline (so it needs
    // the adsbdb enrichment) and start the persistent store once.
    //
    // The PREVIOUS state is captured because turning the logbook on mid-session
    // has to backfill from what is already on screen -- see the seed call below.
    const bool logbookWasEnabled = logbookEnabled;
    const String logbookStr = configServer.GetStoredString("logbook");
    // The default lives in ConfigMigration.h, NOT as a literal here -- the config
    // page resolves the same toggle and the two must not be able to disagree
    // about what "unset" means.
    logbookEnabled = configmigration::ResolveToggle(logbookStr.c_str(),
                                                    configmigration::LOGBOOK_DEFAULT_ON);
    if (logbookEnabled) {
        metadataNeeded = true;
        logbook.Begin(); // idempotent: only the first call loads from NVS
    }
    // WHAT THE TOGGLE MEANS, decided and written down because today it silently
    // meant the other thing.
    //
    // It means STOP COLLECTING. It does not, and must not, mean "stop saving
    // what you already collected" -- but that is exactly what it did: the only
    // writer is gated on this same flag, so unchecking the box stranded every
    // change made since the last flush, permanently. With the 10-minute debounce
    // that could be a whole session's spotting, and the customer's own Collection
    // page would then show a book that had gone backwards.
    //
    // So the disable EDGE flushes before logging stops. The customer keeps what
    // they collected; only new collecting ceases, which is what the checkbox
    // says on the page.
    if (logbookWasEnabled && !logbookEnabled) {
        Serial.println("[logbook] disabled -- flushing before logging stops");
        logbook.PersistNow();
    }

#ifdef FEATURE_CLOUD_FEED
    // Public spotting leaderboard (opt-in, off by default). Submits the logbook
    // tallies hourly through the proxy; needs both the logbook (the numbers) and
    // the cloud feed (the transport), so it's inert without them.
    lbEnabled = configServer.GetStoredString("lb-enabled") == "true";
    lbName = configServer.GetStoredString("lb-name");
    lbName.trim();
    if (lbEnabled) {
        logbookEnabled = true; // the leaderboard's numbers ARE the logbook
        metadataNeeded = true;
        logbook.Begin();
        lastLeaderboardSubmit = 0; // submit promptly after (re)initialise
    }
#endif

    // BACKFILL WHEN THE LOGBOOK IS SWITCHED ON MID-SESSION. Checked here, after
    // the leaderboard block, because opting into the leaderboard forces the
    // logbook on too and that edge has to seed as well.
    //
    // Without this the toggle silently did nothing until unfamiliar traffic
    // wandered into range. The logbook is only ever written where a contact is
    // FIRST emplaced, so every aircraft already on screen had been emplaced
    // before the toggle and never revisited that branch -- contacts stayed 0, no
    // type was ever noted, and because ClaimType() rejects a type that was never
    // seen, tapping those aircraft produced no claim AND no toast. The owner taps,
    // nothing happens, and nothing says why: exactly the "did that do anything?"
    // failure the claim confirmation exists to prevent. It hits everyone who
    // enables the logbook while their scope is already populated, which is the
    // only way anyone would ever do it.
    if (logbookEnabled && !logbookWasEnabled)
        SeedLogbookFromTracked();

    // "look up!" overhead alert. The distance is entered in the same unit as the
    // radar radius; store it in km for the centre-distance comparison.
    showOverhead = configServer.GetStoredString("lookup") == "true";
    alertOverhead = configServer.GetStoredString("lookup-alert") == "true";
    double lookupDist = configServer.GetStoredString("lookup-dist").toDouble();
    if (lookupDist <= 0.0) lookupDist = 3.0;
    overheadKm = units::ToKm(lookupDist, cfgUnit);
    // The auto card (#427): its own switch, ON for everyone unless the owner unticked it. Read through ResolveToggle,
    // as the config page reads it, so a key no page ever wrote (every device before this release) resolves ON with no
    // migration -- test_autocard_settings.cpp proves no older page can have written it.
    autoCardEnabled = configmigration::ResolveToggle(configServer.GetStoredString("lookup-card").c_str(),
                                                     autocard::DEFAULT_ON);

    // Home Assistant / MQTT publishing (off by default).
    mqttEnabled = configServer.GetStoredString("mqtt") == "true";
    mqttDiscovery = configServer.GetStoredString("mqtt-disco") != "false"; // default on
    mqttBase = configServer.GetStoredString("mqtt-base");
    mqttBase.trim();
    if (mqttBase.isEmpty()) mqttBase = "blipscope";

    MqttPublisher::Config mc;
    mc.enabled = mqttEnabled;
    mc.host = configServer.GetStoredString("mqtt-host");  mc.host.trim();
    const String mqttPort = configServer.GetStoredString("mqtt-port");
    mc.port = mqttPort.isEmpty() ? 1883 : (uint16_t)mqttPort.toInt();
    mc.user = configServer.GetStoredString("mqtt-user");
    mc.pass = configServer.GetStoredString("mqtt-pass");
    mc.statusTopic = mqttBase + "/status";
    mqtt.Begin(mc); // spawns the publisher task once; reconfigures it thereafter
    lastMqttState = millis() - 5000; // publish a first snapshot promptly once connected

    // data source: Blipscope Cloud (the proxy; default on cloud builds), the
    // OpenSky cloud API (BYO credentials -- the user's own ToS relationship), or
    // the user's own ADS-B receiver. URLs are normalised once here so the fetch
    // task gets ready-to-GET endpoints.
    const String dataSource = configServer.GetStoredString("data-source");
    useLocalSource = dataSource == "local";
    localUrl = useLocalSource ? normalizeLocalUrl(configServer.GetStoredString("local-url")) : "";

    // Detail-card source for a local receiver. There is NO default: only an exact,
    // explicitly-saved value selects a source, and anything else (unset, or a value
    // this firmware does not recognise) falls to Off. That is the one fallback that
    // can never surprise a user -- a device does not begin contacting anything
    // because of an upgrade, a downgrade, or a config it could not parse. The config
    // page enforces the choice up front; this is the belt-and-braces half.
    {
        const String det = configServer.GetStoredString("local-details");
        // "adsbdb" is migrated to "cloud" at boot (ConfigMigration rev 4), so by the
        // time this runs the stored value is never "adsbdb". The mapping is NOT
        // repeated here: a stored value must resolve in exactly one place, and a
        // second silent translation would hide a migration that failed to run.
        localDetails = det == "cloud" ? LocalDetails::Cloud : LocalDetails::Off;
    }

#ifdef FEATURE_CLOUD_FEED
    // An unset key defaults to cloud on cloud builds: new devices land on the
    // proxy out of the box; an explicit "opensky"/"local" choice is respected.
    useCloudSource = !useLocalSource && dataSource != "opensky";
    rangeKmCfg = distanceKm;
    cloudUrl = CloudFeed::NormalizeBaseUrl(configServer.GetStoredString("cloud-url"));
    if (cloudUrl.isEmpty())
        cloudUrl = CloudFeed::NormalizeBaseUrl(CLOUD_FEED_BASE);
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    // Ruling Q-ID, condition 1 (DeviceIdentity.h): a P4 with no identity is held on TEST-NET-1
    // (RFC 5737, unroutable) WHATEVER the stored cloud-url says, so it can reach no backend at all.
    if (!DeviceIdentity::Known())
        cloudUrl = CloudFeed::NormalizeBaseUrl("https://192.0.2.1");
#endif
    // Access key, in priority order: the user-editable override, then the key
    // burned in at assembly, then the compile-time default.
    //
    // "cloud-key-fac" is written once by scripts/provision-device.py and is NEVER
    // shown or writable on the config page, so nothing a customer does in a browser
    // can destroy it. That makes an EMPTY "cloud-key" the repair rather than the
    // injury: clearing the box on the settings page restores the key the device
    // shipped with. Before this, a wiped key was unrecoverable on the device --
    // the page only ever displayed asterisks, so the customer had never seen the
    // value they had just deleted, and every instance became a support round-trip
    // to re-derive it from the fleet secret.
    cloudKey = configServer.GetStoredString("cloud-key");
    cloudKey.trim();
    if (cloudKey.isEmpty()) {
        cloudKey = configServer.GetStoredString("cloud-key-fac");
        cloudKey.trim();
        if (!cloudKey.isEmpty())
            Serial.println("[cloud] no key override; using the factory-provisioned key");
    }
    if (cloudKey.isEmpty())
        cloudKey = CLOUD_FEED_KEY;

    if (useCloudSource) {
        // Cadence is the /api/v1/blipscope/config-driven active/idle/night state machine (see
        // CurrentPollIntervalMs); fetchInterval only seeds the pre-config default.
        fetchInterval = cloudCfg.pollActiveMs;
        lastCloudCfgFetch = 0; // re-fetch the fleet config promptly after any (re)initialise
        // Location / radius / toggle may just have changed: drop the airport
        // long tail and re-fetch (the baked majors serve in the gap).
        lastCloudAirportsFetch = 0;
        cloudAirportsRetryMs = 0; // a config save clears any failure backoff too
        cloudAirports.clear();
        // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
        mapAirportsHeld.h = mapairports::kEmptyHash;   // CD6b: the list is empty again, so an empty arrival is no change
        ++mapAirportsGen;   // the long tail dropped: the names' obstacles change (CD6)
#endif
        // THE MAP DRAW END
        Serial.printf("[source] Blipscope Cloud: %s (active %lu ms; cfg pending)\n",
                      cloudUrl.c_str(), cloudCfg.pollActiveMs);
    } else
#endif
    if (useLocalSource) {
        // A local receiver has no API rate limit and refreshes about once a second;
        // poll at that rate. The GET + parse runs on the background fetch task, so
        // this cadence doesn't stall the render loop. No OpenSky token is needed.
        constexpr unsigned long LOCAL_FETCH_INTERVAL = 1000;
        fetchInterval = LOCAL_FETCH_INTERVAL;
        Serial.printf("[source] local receiver: %s (every %lu ms)\n",
                      localUrl.c_str(), fetchInterval);
    } else {
        // calculate how often we can call OpenSky API before being rate limited
        constexpr int MS_PER_DAY = 24 * 60 * 60 * 1000;
        constexpr int ANONYMOUS_TOKENS_PER_DAY = 400;
        constexpr int AUTHED_TOKENS_PER_DAY = 4000;
        constexpr int TOKEN_BUFFER = 3;
        int dailyRequestBudget = ANONYMOUS_TOKENS_PER_DAY - TOKEN_BUFFER; // non-authed tokens minus buffer

        const String token = authHandler.GetValidToken(configServer.GetStoredString("opensky-id"), configServer.GetStoredString("opensky-secret"));
        if (!token.isEmpty())
            dailyRequestBudget = AUTHED_TOKENS_PER_DAY - TOKEN_BUFFER; // authed tokens minus buffer

        fetchInterval = MS_PER_DAY / dailyRequestBudget;
    }

    // backlight brightness (PWM). Default full; clamp away from 0 so the screen
    // can't be saved completely dark. This is the daytime/base level; auto-dim
    // reduces it at night.
    const String brightnessStr = configServer.GetStoredString("brightness");
    configuredBrightness = brightnessStr.isEmpty()
        ? 255 : (uint8_t)constrain(brightnessStr.toInt(), 10, 255);
    // DO NOT RE-APPLY THE BASE LEVEL HERE. This line used to be
    // `tft.setBrightness(configuredBrightness)`, and it is what made every
    // reboot flash: main.cpp has already put the CARRIED level on the panel at
    // first light, and this threw it away and went to full brightness until the
    // first dim evaluation caught up ~3 s later. Observed on glass 2026-09-10
    // ("the startup screen remained dim, then the radar got very bright for the
    // first 3 seconds") -- the split is the giveaway, because the splash is
    // drawn before this runs and the radar after.
    //
    // The requirement is the one the carry already promised in its own comment
    // below: the screen never brightens across a reboot while it is dimmed. Not
    // "not during the quiet hour" -- during ANY reboot, including a button
    // press, a watchdog, or a power cut.
    //
    // So adopt what is already lit rather than imposing a level. UpdateBrightness
    // owns every change from here, and lastBrightnessCheck = 0 makes it evaluate
    // on the very next tick rather than up to 20 s later.
    const uint8_t carriedLevel = brightcarry::Recall();
    if (carriedLevel != 0) {
        // main.cpp applied exactly this at first light; record it as the truth
        // about the panel so UpdateBrightness can see whether a change is needed.
        currentBrightness = carriedLevel;
    } else {
        // Nothing carried (a factory-fresh unit): main.cpp lit 255, so the base
        // level still has to be applied. This can only ever dim DOWN from 255,
        // never up, so it cannot produce the flash.
        brightlog::Applied("init/base-no-carry", configuredBrightness);
        tft.setBrightness(configuredBrightness);
        currentBrightness = configuredBrightness;
        brightcarry::Remember(configuredBrightness);
    }
    lastBrightnessCheck = 0; // evaluate as soon as there is a verdict to act on

    const String autoDimStr = configServer.GetStoredString("autodim");
    autoDim = autoDimStr.isEmpty() ? true : (autoDimStr == "true");

    // night clock: opt-in clock face for an empty night sky
    nightClockEnabled = configServer.GetStoredString("night-clock") == "true";
#ifdef BLIPSCOPE_WEB_RENDERER
    // The web build's kiosk (docs/web-kiosk-airfield.md): an always-on screen polls at the active rate, day and night,
    // with no touch. Read only here, so the key exists in no device image.
    kioskOn = pollcadence::KioskOn(configServer.GetStoredString("kiosk").c_str());
#endif

    // window-up rotation: the compass bearing at the top of the screen
    // (0 / unset = classic north-up). Normalised into [0, 360).
    radarUpDeg = ((configServer.GetStoredString("radar-up").toInt() % 360) + 360) % 360;
    const float rotRad = radians((float)radarUpDeg);
    rotCos = cosf(rotRad);
    rotSin = sinf(rotRad);

    // Clock offset: explicit setting, else the nominal zone from longitude.
    // THE RULE LIVES IN include/LocalOffset.h AND THIS IS A CALLER, not a copy.
    // It used to be spelled out here, and when the quiet-hour scheduler needed
    // the same quantity in main.cpp it was re-derived WITHOUT the fallback --
    // resolving every unset board to UTC and scheduling its 03:00 reboot at
    // 20:00 Pacific. One derivation, two callers, so that cannot recur.
    const String tzStr = configServer.GetStoredString("tz-offset");
    utcOffsetSec = localoffset::Resolve(tzStr.c_str(), lon);

    lastBrightnessCheck = 0; // re-evaluate dimming promptly after a reload

    // Force the next Update() to fetch immediately. On a config reload this means
    // a changed location/radius refreshes the radar right away rather than after
    // a full interval; subtracting the interval (unsigned millis() wraparound)
    // makes the next "now - lastFetch >= fetchInterval" check true at any uptime.
    lastFetch = millis() - fetchInterval;
    // Nothing merged yet: what was just saved may be the cure, so it gets its own full time (docs/no-first-picture.md).
    if (lastGoodDataMs == 0) pictureAskedMs = 0;
    pollOwn = pollcadence::OwnNumber(DeviceIdentity::LeaderboardId().c_str());
#ifdef FEATURE_CLOUD_FEED
    cloudRefusedLast = false;   // rule 8 of StaleLook.h: that answer was to the old settings
    // A saved location is a new sky: its first tile is merged whatever its time, even during a freeze (StaleLook.h 6a).
    mergedEpoch = 0;
    ++placeSeq;   // and no picture of the old one, even one still on its way, sets a mark for it (PictureAge.h)
#endif

    // seed the touch clock to now, so enrichment is paused for the first few seconds after
    // boot/reload -- that gives the touch poll the bus first while the radar populates.
    lastTouchActivityMs = millis();

    // spawn the background fetch task (once; survives config reloads -- it picks up
    // new location/credentials from each RequestFetch snapshot)
    StartFetchTask();

    // spawn the background enrichment task (once; same lifetime as the fetch task)
    StartEnrichTask();
}

void AircraftManager::Update()
{
    unsigned long now = millis();

#ifdef FOLLOW_BENCH
    // Every loop, not on the merge path: the state override has to answer a
    // keypress on an idle board with no feed, which is exactly the condition
    // the absence copy is being judged under.
    PollBenchSerial();
#endif
#ifdef ALERT_BENCH
    PollAlertBench();
#endif
#ifdef TOUCH_WEDGE_BENCH
    PollTouchBench();
#endif
#ifdef CARD_BENCH
    PollCardBench();
#endif

    // THE HOLD (include/StaleLook.h, rule 3): before the sweep advances and before anything below reads a position, so
    // every reader this frame -- the sweep's paint, the merge's blend, the radar, the list, a tap -- sees one sky.
    const stalelook::Hold holdBefore = TrackedAircraft::skyHold;
    stalelook::StepHold(TrackedAircraft::skyHold, HoldsSky(), now);
    // THE JUMP (StaleLook.h, rule 3): on the frame the hold releases, every contact with a fix since the stop
    // finishes its blend, so it is drawn at its new place on this frame -- no slide from where it was held.
    if (holdBefore.on && !TrackedAircraft::skyHold.on)
        for (auto& [icao, t] : trackedAircraft)
            if (stalelook::JumpOnRelease(holdBefore, TrackedAircraft::skyHold, t.lastSeen)) t.blendAlpha = 1.0f;

    // advance the radar sweep + paint the contacts it crossed this frame, before
    // any early-return below, so the beam keeps turning even while a card is open
    AdvanceSweep();

    // refresh the military/emergency visual-alert layer (ring colour + flash burst
    // edges) before the brightness pass so its night override applies the same frame
    UpdateVisualAlerts();

    // solar day/night backlight dimming (self-throttled)
    UpdateBrightness();

    // Touch-wedge last rung: the supervisor's re-init ladder has been failing for
    // over 90 s. Reboot -- historically the one recovery a stuck chip always
    // responded to -- but silently: only once the user has been away a while, so
    // the ~10 s boot never interrupts someone actually watching the scope.
    //
    // CAPPED (v16, TouchWedgePolicy.h): after touchwedge::CAP consecutive touch reboots
    // with no touch in between, a chip that is still dead is not going to answer the
    // next one either -- one fleet unit went through 30. So the device stops rebooting,
    // shows "touch unavailable" with the support address and its device id, and keeps
    // the radar running. The soft/hard re-init rungs keep going, and a real touch
    // clears it all (ProcessTouchSample). Never while a settings save or a flash write
    // is in progress (A12.119). The driver is shared with Weatherscope: TouchWedgeCap.h.
    if constexpr (variant::TOUCH_WATCHDOG)
        touchCap.Tick(touchwedge::Device(), now, TouchWatchdog::RebootRecommended(), lastTouchActivityMs);

    // Preventive weekly reboot (2026-07-10 decision): fragmentation insurance beyond
    // the soak horizon. Same "nobody is watching" bar as the wedge reboot above --
    // >= 10 min touch idle, no card open -- plus solar night and a valid clock so the
    // ~10 s boot blank never happens in front of anyone. millis() wraps at ~49.7 d,
    // so the 7-day default always fires well before wrap.
#ifndef PREVENTIVE_REBOOT_DAYS
#define PREVENTIVE_REBOOT_DAYS 7
#endif
    {
        constexpr unsigned long PREVENTIVE_REBOOT_MS = PREVENTIVE_REBOOT_DAYS * 24UL * 3600UL * 1000UL;
        const time_t utcNow = time(nullptr);
        if (pollcadence::PreventiveRebootDue(now, PREVENTIVE_REBOOT_MS, inDetail, utcNow > 1600000000,
                                             now - lastTouchActivityMs, [&] { return isNightNow(lat, lon, utcNow); })) {
            Serial.printf("[health] preventive reboot: uptime %lu d, solar night + idle\n", now / 86400000UL);
            Serial.flush();
            delay(100);
            ESP.restart();
        }
    }

    // Optional on-board peripherals (compiled out on SKUs without them). Both run before the
    // inDetail early-return below so the buzzer still finishes its beep and the tilt readout
    // keeps updating while a card is open.
    if constexpr (variant::HAS_AUDIO) {
        board::BuzzerUpdate();
        UpdateTones(); // step any in-progress alert-tone pattern
    }
    if constexpr (variant::HAS_IMU) {
        if (now - lastImuReadMs >= 200) { // ~5 Hz is ample for a tilt readout
            lastImuReadMs = now;
            board::Imu s;
            if (board::ImuRead(s)) {
                constexpr float RAD2DEG = 57.2957795f;
                // The QMI8658 sits with +Z pointing away from the screen, so it reads az = -1g when
                // the board lies flat. Referencing roll against -az makes "flat" read ~0 instead of
                // ~180; pitch's denominator is sign-independent so it already reads 0 at flat.
                imuPitch = atan2f(-s.ax, sqrtf(s.ay * s.ay + s.az * s.az)) * RAD2DEG;
                imuRoll  = atan2f(s.ay, -s.az) * RAD2DEG;
                imuValid = true;
            }
        }
    }

    // flush the logbook to flash if it's accumulated changes (debounced internally)
    if (logbookEnabled)
        logbook.MaybePersist();

    // Retire an expired claim confirmation and start the next queued one.
    UpdateClaimToast();

    // MEASUREMENT: edge-detect entry into an Aging picture (a "stale episode"),
    // then report the window. Stamped with UTC in ReportPerf so an episode can be
    // lined up against the relay's own log for the same minute -- the backstop
    // that catches the case the on-device numbers cannot see, namely NO DEVICE
    // TRAFFIC AT THE RELAY AT ALL. That signature is what would have identified a
    // wrong-image flash in minutes instead of hours.
    {
        const bool aging = CurrentStaleStage() >= StaleStage::Aging;
        if (aging && !perfInEpisode) perf.episodes++;
        perfInEpisode = aging;
    }
    if (now - lastPerfReportMs >= 60000UL) {
        lastPerfReportMs = now;
        ReportPerf();
    }

#ifdef FEATURE_CLOUD_FEED
    // Public leaderboard: submit the logbook tallies hourly (first submit ~30 s
    // after boot so the lifelist has loaded and the clock/feed have settled).
    //
    // ONCE DUE, THE SUBMIT TAKES PRIORITY over new enrichment. It used to merely
    // retry -- QueueLeaderboardSubmit returns false while enrichInFlight, and the
    // hourly retry would "just catch the next gap". Under a dense sky there is no
    // gap: the tracked set is pinned at MAX_AIRCRAFT and churns continuously, so
    // enrichment (queue depth 1, one outstanding at a time) is always in flight
    // and a request issued once an hour loses every race, permanently. Measured
    // at LAX with a 10 mi radius: zero submits landed. The device kept claiming,
    // the board kept showing nothing, and nothing anywhere reported an error --
    // the worst shape a bug can take.
    //
    // So `lbSubmitPending` latches when due and holds new enrichment off until
    // the submit is away (see RequestMetadata/Route/Photo/CloudEnrich). One small
    // request per hour delaying one photo by a second or two is the right trade;
    // the reverse -- a photo stream permanently starving the only report the
    // owner's collection ever makes -- is not.
    if (lbEnabled && useCloudSource && !cloudUrl.isEmpty()) {
        constexpr unsigned long LB_INTERVAL_MS = 60UL * 60UL * 1000UL; // hourly
        constexpr unsigned long LB_FIRST_DELAY_MS = 30UL * 1000UL;
        // lbRetryBackoffMs is 0 in the healthy case, so this is the plain hourly
        // schedule until something actually fails.
        const unsigned long wait = lbRetryBackoffMs > 0 ? lbRetryBackoffMs : LB_INTERVAL_MS;
        const bool due = lastLeaderboardSubmit == 0
            ? now >= LB_FIRST_DELAY_MS
            : now - lastLeaderboardSubmit >= wait;
        if (due && !lbSubmitPending) {
            lbSubmitPending = true;
            lbSubmitDueMs = now; // start the due -> away clock the soak gate reads
            lbStarvedReported = false;
        }
#ifdef LB_SUBMIT_GATE_MS
        // Dense-sky gate (blipscope-s3-128-densesky). Starvation is silent by
        // nature -- the device keeps working, the board just never changes -- so
        // the run has to say so out loud or a 24 h log proves nothing. Once per
        // episode, not per loop: a line every frame is a line nobody reads.
        if (lbSubmitPending && !lbStarvedReported && now - lbSubmitDueMs > LB_SUBMIT_GATE_MS) {
            lbStarvedReported = true;
            Serial.printf("[leaderboard] GATE BROKEN: due %lu ms ago, still not away "
                          "(enrichInFlight=%d)\n", now - lbSubmitDueMs, (int)enrichInFlight);
        }
#endif
        if (lbSubmitPending && QueueLeaderboardSubmit()) {
            const unsigned long waited = now - lbSubmitDueMs;
            if (waited > lbWorstSubmitWaitMs)
                lbWorstSubmitWaitMs = waited;
            lbSubmitPending = false;
            lastLeaderboardSubmit = now;
            Serial.printf("[leaderboard] submit away after %lu ms (worst %lu ms)\n",
                          waited, lbWorstSubmitWaitMs);
        }
    }
#endif

    // Home Assistant / MQTT: (re)publish the discovery configs + a fresh snapshot
    // on each connect, then a retained summary every few seconds. Runs regardless
    // of the detail view so the broker stays current; the publisher task does the
    // actual (non-blocking) socket work.
    if (mqttEnabled) {
        if (mqtt.ConsumeJustConnected()) {
            if (mqttDiscovery) PublishMqttDiscovery();
            PublishMqttState();
            lastMqttState = now;
        } else if (mqtt.Connected() && now - lastMqttState >= 5000) {
            lastMqttState = now;
            PublishMqttState();
        }
        // Fire one-shot events (watchlist / emergency / military / overhead) so
        // HA automations can trigger on the moment of appearance, not just poll
        // the retained binary sensors. Deduped per aircraft, independent of the
        // ntfy toggles above.
        if (mqtt.Connected())
            PublishMqttEvents();
    }

    // apply any completed background enrichment (metadata / route / photo) so the
    // detail card and radar labels pick it up the same frame it arrives. Done before
    // the inDetail early-return below so a card's lookups keep flowing while it's open.
    ConsumeEnrichResults();

    // fill in the selected aircraft's details first, so the detail card from the
    // prior frame's tap stays on screen during each brief lookup
    ProcessDetailLookups();

    // handle taps every loop so the UI stays responsive between fetches
    HandleTouch();

    // A card that nobody closes must not pause the pipeline forever: the inDetail
    // early-return below stops fetch consumption AND scheduling, which is fine for
    // the seconds-to-minutes a human actually reads a card, but a tap-and-walk-away
    // (or a ghost/synthetic tap) would otherwise freeze the picture indefinitely
    // while the card shows silently aging data. Auto-close after 3 idle minutes.
    // Signed comparison, NOT unsigned subtraction: HandleTouch() above just stamped
    // lastTouchActivityMs with a millis() that can be a tick NEWER than this frame's
    // `now`, and (unsigned)(now - newer) underflows to ~2^32 -- which fired this
    // auto-close on the first frame of every press while a card was open (closing
    // cards at press via the idle path, killing the photo-page flip and swipe-to-pin).
    // NOT an untouched auto card (#427): it opens only after a quiet spell, usually far longer than 3 min, so this
    // clock would shut it on its first frame. It closes by its own rule (UpdateAutoCard, below). Once touched it is
    // the owner's card, and this idle clock runs from that touch as for any card.
    constexpr unsigned long CARD_IDLE_CLOSE_MS = 3UL * 60UL * 1000UL;
    if (inDetail && !(autoCardOpen && !autoCard.touched) &&
        (long)(now - lastTouchActivityMs) >= (long)CARD_IDLE_CLOSE_MS) {
        Serial.println("[card] idle 3 min; auto-closing detail card");
        ExitDetail();
    }

    // ZOOM GOES HOME ON ITS OWN after ZOOM_IDLE_MS (10 min) with no touch anywhere.
    // The SAME clock as the card idle-close above (lastTouchActivityMs, stamped on
    // every touched sample, holds included) -- a second clock would be a second
    // rule free to disagree with this one.
    if (zoomIdx < zoomLadder.Top() &&
        radarzoom::IdleExpired(now, lastTouchActivityMs, ZOOM_IDLE_MS))
        ApplyZoom(zoomLadder.Top(), radarzoom::Edge::None, "idle");

    // THE AUTO CARD (#427), before the inDetail return below: an open auto card must be able to close itself, and that
    // return is exactly where every frame with a card up ends. Opening one also lands here, so a card it opens this
    // frame pauses the feed from this frame on, as a tapped card does.
    UpdateAutoCard(now);

    // While the detail card is open the radar isn't visible and the user is
    // interacting, so skip the radar's background network work below (metadata
    // enrichment, watchlist/overhead alerts, and the periodic feed fetch). The
    // enrichment and the fetch are non-blocking now (each runs on its own task),
    // but the ntfy alert POST still blocks the loop for up to a few seconds, and the
    // touch panel is only polled once per loop -- so a quick "tap to close" landing
    // during that POST was never sampled, which is what made it take two or three
    // taps. Bailing out here keeps the loop fast while a card is up, so a dismiss tap
    // registers the first time. The card's own lookups still flow via
    // ProcessDetailLookups()/ConsumeEnrichResults() above, and normal fetching
    // resumes the instant the card closes (lastFetch is already stale, so the next
    // Update() refreshes immediately).
    // THE PHONE ALERTS CARRY ON BEHIND A CARD THAT OPENED BY ITSELF (#427; the owner, 2026-12-10). It opens on "Look up!"'s own
    // trigger, so stopping here held the owner's alert back until it closed, or lost it. The alert is queued to the
    // enrichment task, so it costs this loop nothing. A card the owner tapped, or touched, still pauses them, as before.
    if (inDetail) {
        if (autoCardOpen && !autoCard.touched)
            ProcessAlerts();
        return;
    }

    // Merge a completed background fetch into trackedAircraft. The blocking GET +
    // JSON decode already ran on the fetch task; this is just a fast map merge.
    ConsumeFetchResult();

    // Hold off the radar enrichment + alerts while a feed fetch is in flight. The
    // metadata enrichment is queued to the enrich task now (non-blocking), but gating
    // it here keeps a second adsbdb request from queueing right behind the feed fetch
    // and spacing them keeps peak heap down on this tight board; the ntfy POST in
    // ProcessAlerts still blocks the loop, and RequestFetch's token refresh can still
    // block on the rare ~29-minute renewal.
    if (!fetchInFlight) {
        // enrich a tracked aircraft with metadata (queued, throttled internally)
        ProcessMetadataLookups();

        // alert on watchlisted / military / overhead aircraft (throttled internally)
        ProcessAlerts();

#ifdef FEATURE_CLOUD_FEED
        // Fleet config (/api/v1/blipscope/config): on boot, then daily; a failed fetch retries
        // in 15 min (ConsumeFetchResult shifts the timer). Runs on the shared
        // fetch task ahead of the next feed poll so cadence/enrich-level tunables
        // land before the picture builds up.
        if (useCloudSource && !cloudUrl.isEmpty()) {
            constexpr unsigned long CFG_REFRESH_MS = 24UL * 60UL * 60UL * 1000UL;
            if (lastCloudCfgFetch == 0 || now - lastCloudCfgFetch >= CFG_REFRESH_MS) {
                // STAMP ONLY ON SUCCESS. Committing the timestamp before the
                // request is known to be queued converts a dropped request into
                // a 24 h outage of this feed: the retry condition is already
                // satisfied-away, and nothing logs it. Leaving the timer at its
                // previous value means the next loop pass simply tries again.
                if (RequestCloudConfig()) {
                    lastCloudCfgFetch = now;
                    return; // the fetch task is busy now; the feed poll goes next cycle
                }
            }
        }

        // Airport overlay long tail (/api/v1/blipscope/airports): geography is static, so
        // once after boot and then daily is plenty. Gated on the display toggle
        // (no toggle, no traffic); Initialise() zeroes the timer on every
        // config save, so a location / range / toggle change re-fetches. A
        // failed fetch retries in 15 min (ConsumeFetchResult shifts the timer)
        // while DrawAirports serves the baked majors table.
        if (useCloudSource && displayAirports && !cloudUrl.isEmpty()) {
            constexpr unsigned long APT_REFRESH_MS = 24UL * 60UL * 60UL * 1000UL;
            // BOUND THE FAILURE. Daily is right once the overlay has landed, but
            // while it is EMPTY the same interval means any lost fetch costs a
            // customer 24 h of missing airports -- silently, and degrading to
            // the baked majors so it reads as "the small airports went away"
            // rather than as a fault. Retrying an empty overlay every 5 min
            // makes any cause -- including one we have not identified (#129) --
            // a five-minute blip instead. This is deliberately a bound on the
            // CLASS of failure, not a fix for a specific one.
            constexpr unsigned long APT_EMPTY_RETRY_MS = 5UL * 60UL * 1000UL;
            // A failed fetch sets its own backoff and that wins; otherwise an
            // empty overlay is due in 5 min and a populated one in 24 h.
            const unsigned long due = cloudAirportsRetryMs != 0
                                          ? cloudAirportsRetryMs
                                          : (cloudAirports.empty() ? APT_EMPTY_RETRY_MS : APT_REFRESH_MS);
            if (lastCloudAirportsFetch == 0 || now - lastCloudAirportsFetch >= due) {
                if (RequestCloudAirports()) {
                    lastCloudAirportsFetch = now;
                    return; // same single-fetch-task etiquette as the config fetch
                }
            }
        }
#endif

        // kick off the next fetch when due. Non-blocking: the loop keeps polling
        // touch and drawing while the request runs on the fetch task, so tapping a
        // plane during a refresh is no longer missed. The interval is the cadence
        // machine's current state (config-driven active/idle/night in cloud mode); when it gets slower, the next one
        // comes after the board's own share of it, so boards that restarted together part (docs/poll-share.md).
        if (pollcadence::RequestDue(pollPace, now - lastFetch, CurrentPollIntervalMs(), pollOwn)) {
            lastFetch = now;
            RequestFetch();
        }
#ifdef FEATURE_CLOUD_FEED
        // Weather (docs/wx-device.md, WD5) is queued BEHIND the feed: only on a pass where the feed is not due,
        // so it never preempts a poll. Off -- the default -- means WxPolicy answers no, ever (WD3 (a)).
        else if (wxpolicy::ShouldFetch(wxState, WxEnabled(), (uint32_t)now)) {
            RequestWeather(now);   // the pass's own clock: the attempt is the send (WD5 addendum 6)
        }
        // THE MAP FETCH BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
        // The map package, behind the feed and the weather: once per config per boot (F8), so it never competes
        // with either for long. MapPolicy decides; the pass's own clock is the send's, as for the weather.
        else if (mappolicy::ShouldFetch(mapState, MapEnabled(), (uint32_t)now)) {
            RequestBasemap(now);
        }
#endif
        // THE MAP FETCH END
#endif
    }
}

unsigned long AircraftManager::CurrentPollIntervalMs() const
{
#ifdef FEATURE_CLOUD_FEED
    if (useCloudSource) {
        // Active: the user touched the screen within the idle window -- they're present, poll fast (this outranks
        // night). Otherwise night (solar clock) outranks idle: night is 8-12 h of every fleet-day and cadence is the
        // main cost lever. The rule is include/PollCadence.h's, where the web build's kiosk is the one addition.
        const time_t utc = time(nullptr);
        return pollcadence::IntervalMs(cloudCfg.pollActiveMs, cloudCfg.pollIdleMs, cloudCfg.pollNightMs,
                                       cloudCfg.idleAfterMs, millis() - lastTouchActivityMs, utc > 1600000000, kioskOn,
                                       [&] { return isNightNow(lat, lon, utc); });
    }
#endif
    return fetchInterval;
}

// The amber "stale" tag. ageMs is the age of the PICTURE, not of our last request:
// dataLagAtMergeMs carries how old the server's snapshot already was when we merged
// it (see MergeSnapshot), so the server's tile TTL lands in here directly.
//
// THE THRESHOLD HAS A FLOOR, and the floor is the point of this function.
// staleFactor x interval alone measures the wrong thing -- it ties "is this data
// stale" to how often WE ASK, when the freshness actually available is set by the
// SERVER's tile TTL. Polling twice as fast does not make the data newer; it only
// makes the threshold half as forgiving. That is backwards, and it already bites:
//
//   SKU              active poll   3 x interval   server tile TTL
//   s3-128 (default)      5 s          15 s             8 s        ok, barely
//   s3-146 / s3-21        2 s           6 s             8 s        ALWAYS AMBER
//
// The 1.46" and 2.1" boards demand data fresher than the cloud has ever served, so
// they can sit on amber while someone is watching a perfectly healthy feed. The floor
// fixes that on its own, independently of any TTL change.
//
// It is also what lets the tile TTL rise to 30 s for the 50-board pilot (the adsb.fi
// per-IP budget needs it -- see relay/setup-relay.sh). Worst-case HEALTHY age at a
// 30 s TTL: 30 (tile TTL) + ~1 (relay fetch) + 3 (the Worker's fresh window) + up to
// one poll interval since our own merge ~= 39 s. minStaleMs defaults to 45 s, which
// clears that and is EXACTLY today's idle-tier threshold (3 x 15 s) -- so the floor
// introduces no new number anywhere: idle (45 s) and night (180 s) are unchanged,
// and only the fast tiers stop being stricter than the data can possibly be.
bool AircraftManager::IsDataStale() const
{
    if (lastGoodDataMs == 0)
        return NoPictureYet(); // nothing merged yet: that's "starting up", not "stale", for the first 75 s
    const unsigned long ageMs = (millis() - lastGoodDataMs) + dataLagAtMergeMs;
    unsigned long thresholdMs = 3UL * CurrentPollIntervalMs();
#ifdef FEATURE_CLOUD_FEED
    if (useCloudSource) {
        thresholdMs = (unsigned long)cloudCfg.staleFactor * CurrentPollIntervalMs();
        // Cloud only. A local dump1090/readsb feed is on the LAN with no tile cache in
        // front of it, so its data really is as fresh as the poll -- flooring that to
        // 45 s would hide a genuinely dead local feed for 45 s in exchange for nothing.
        if (thresholdMs < cloudCfg.minStaleMs) thresholdMs = cloudCfg.minStaleMs;
    }
#endif
    return ageMs > thresholdMs;
}

unsigned long AircraftManager::DataAgeMs() const
{
    if (lastGoodDataMs == 0)
        return 0; // nothing merged yet
    return (millis() - lastGoodDataMs) + dataLagAtMergeMs;
}

// Rule 7 of StaleLook.h (docs/no-first-picture.md): "starting up" has an end.
bool AircraftManager::NoPictureYet() const
{
    return stalelook::NoPictureYet(lastGoodDataMs != 0, hasLocation, pictureAskedMs, millis(), STALE_AGING_MS);
}

// Rule 8 of StaleLook.h (docs/no-first-picture.md, amendment 2). It holds only at 75 s or beyond, so StaleLineShows is true.
bool AircraftManager::NeedsVerifyLine() const
{
#ifdef FEATURE_CLOUD_FEED
    return NeedsReverify() || stalelook::NeedsFirstKey(useCloudSource, !cloudKey.isEmpty(), cloudRefusedLast,
                                                       SweepSuppressed());
#else
    return false;
#endif
}

AircraftManager::StaleStage AircraftManager::CurrentStaleStage() const
{
    if (lastGoodDataMs == 0)
        return NoPictureYet() ? StaleStage::NoData : StaleStage::Live; // starting up, not stale, until rule 7 ends it

    // Escalate once the picture is old enough that a passing glance must not read
    // it as live. 75 s is deliberately well past a few missed polls (which are
    // routine on every source) but well inside the span where someone would still
    // believe what they are looking at.
    // The number lives at class scope (STALE_AGING_MS) because the ghosts rule's alert gate reads it too.
    constexpr unsigned long AGING_MS = STALE_AGING_MS;
    // Derived from the dead-reckoning cap itself, not copied from it: that is the
    // moment the sky freezes in place, so it is exactly the moment the display has
    // to stop implying the picture means anything. Bound to the source of truth so
    // changing one cannot silently desync the other.
    constexpr unsigned long NODATA_MS =
        (unsigned long)(TrackedAircraft::MAX_DR_SECONDS * 1000.0f);
    static_assert(NODATA_MS > AGING_MS, "NoData must escalate after Aging");

    const unsigned long age = DataAgeMs();
    if (age >= NODATA_MS) return StaleStage::NoData;
    if (age >= AGING_MS)  return StaleStage::Aging;
    return IsDataStale() ? StaleStage::Stale : StaleStage::Live;
}

// WHETHER THE STALE LINE SHOWS, in any of its wordings: STALE DATA, STALE 2m, NO DATA, or NEEDS VERIFY, which takes the
// same place. One question with two askers: StaleBanner, which paints the line, and the auto card (#427), which does not
// open while it shows (the owner, 2026-12-10). The board's state, not the screen's: only the radar paints the line.
bool AircraftManager::StaleLineShows() const
{
    return NeedsReverify() || CurrentStaleStage() != StaleStage::Live;
}

// WHAT THE BANNER SHOWS, AND ITS BOX -- one computation (REG_STALEGLOW W5). DrawStaleIndicator paints exactly this, and
// whatever must stay out of the banner's space (the badge placement's keep-out) reads exactly this, so the box a tag is
// kept out of is the box that is painted. False when nothing shows. Leaves the canvas at the banner's text size.
// No String anywhere: a fixed stack buffer keeps the render path allocation-free (it runs every frame while degraded).
bool AircraftManager::StaleBanner(BandCanvas& c, char (&buf)[24], uint32_t& colour, stalelook::Rect& box) const
{
    if (!StaleLineShows())
        return false;
    stalelook::Family family = stalelook::Family::Verify;
#ifdef FEATURE_CLOUD_FEED
    // CREDENTIAL REJECTION OUTRANKS STALENESS, and shares this one banner slot
    // rather than adding a second.
    //
    // The reason is not screen space, it is accuracy. When the key is refused the
    // data IS stale -- as a CONSEQUENCE. Showing "STALE 2h" would be true and
    // useless: it points the owner at their network, their router, their wifi,
    // anywhere except the one thing that fixes it. The most specific true statement
    // available is the one to show.
    if (NeedsVerifyLine()) {
        colour = lgfx::color888(255, 64, 48);
        // Deliberately not "unauthorized", "rejected" or "invalid key": a fleet-wide
        // credential rotation lights this on every board at once, and the owner did
        // nothing wrong. It names the ACTION, not a fault.
        snprintf(buf, sizeof(buf), "NEEDS VERIFY");
    } else
#endif
    {
        const StaleStage stage = CurrentStaleStage();
        const unsigned long ageS = DataAgeMs() / 1000UL;
        // The wording and its box family live in StaleLook.h (rule 4); the colour is the rung's: amber while stale,
        // red at NO DATA.
        const stalelook::Rung rung = stage == StaleStage::Stale   ? stalelook::Rung::Stale
                                   : stage == StaleStage::Aging   ? stalelook::Rung::Aging
                                                                  : stalelook::Rung::NoData;
        colour = rung == stalelook::Rung::NoData ? lgfx::color888(255, 64, 48) : lgfx::color888(255, 176, 40);
        family = NoPictureYet() ? stalelook::NoPictureLine(buf) : stalelook::Wording(rung, ageS, buf);
    }

    // LARGER, ON ITS OWN BOX (the owner, 2026-12-08): Font0 at twice its size -- 14 px capitals on the 1.28, the zoom
    // overlay's size. The touch strip is painted after the banner, so while that strip shows the banner takes the
    // first rows below it.
    int belowY = 0;
    if constexpr (variant::TOUCH_WATCHDOG) {
        touchwedge::StripBox strip;
        if (touchCap.Box(c, DeviceIdentity::LeaderboardId().c_str(), SCREEN_SIZE, &strip))
            belowY = strip.y + strip.h + STALE_STRIP_GAP;
    }
    // THE BOX HOLDS ITS PLACE (the owner, 23:01Z, "STALE box: d"): as wide as the family's widest wording, whatever is
    // shown, so it moves only when the family does -- once per stale episode, at NO DATA.
    c.setTextSize(2);
    box = stalelook::BannerBox((int)c.textWidth(stalelook::Widest(family, buf)), (int)c.fontHeight(), STALE_PAD_X,
                               STALE_PAD_Y, belowY, SCREEN_SIZE);
    return true;
}

// Render the ladder's banner, painted last on the radar screen (Draw): StaleBanner's text on StaleBanner's box.
void AircraftManager::DrawStaleIndicator(BandCanvas& backbuffer) const
{
    char buf[24];
    uint32_t colour = 0;
    stalelook::Rect b{};
    if (!StaleBanner(backbuffer, buf, colour, b))
        return;
    backbuffer.fillRoundRect(b.x, b.y, b.w, b.h, STALE_BOX_RADIUS, lgfx::color888(0, 0, 0));
    backbuffer.drawRoundRect(b.x, b.y, b.w, b.h, STALE_BOX_RADIUS, colour);
    backbuffer.setTextColor(colour);
    // Centred in the fixed box: STALE DATA and every 13-character NO DATA line sit at b.x + STALE_PAD_X, as before.
    backbuffer.drawString(buf, b.x + (b.w - (int)backbuffer.textWidth(buf)) / 2, b.y + STALE_PAD_Y);
    backbuffer.setTextSize(1);

    // THE REMEDY GOES WITH THE ERROR, IN THE SAME GLANCE.
    //
    // The fix for this state is a button on the config page, and until now
    // this screen named the problem while the page's ADDRESS lived on a
    // different screen -- where it is space-guarded and evicted by any device
    // with a lifelist (see docs/stats-address-priority.md). So the product
    // told the owner something was wrong and put the way to fix it somewhere
    // they could not reliably reach. A red warning whose remedy is elsewhere
    // is half a message.
    //
    // The IP and not the .local name, deliberately: the owner is holding the
    // device, so the IP needs no disambiguation, and it resolves on Android
    // and the Windows setups where mDNS does not. The name is recoverable
    // from the quick-start card and from the setup hotspot's SSID; the IP is
    // recoverable from nowhere but the router.
    //
    // StaleRemedy says whether (NEEDS VERIFY only, with an address to show),
    // what and where; the badge keep-out reads the same answer (fe's ruling F-a).
    String url;
    stalelook::Remedy rr{};
    if (StaleRemedy(backbuffer, b, url, rr)) {
        // Painted last with the banner, so it takes the banner's dark ground.
        backbuffer.fillRect(rr.ground.x, rr.ground.y, rr.ground.w, rr.ground.h, lgfx::color888(0, 0, 0));
        backbuffer.drawString(url, rr.textX, rr.textY);
    }
}

// THE NEEDS VERIFY REMEDY ROW: whether DrawStaleIndicator paints it under `banner`, its text, and where. One
// computation, read by the draw and by the badge keep-out (fe's ruling F-a: the remedy is part of the message, so no
// tag sits under it). Leaves the canvas at text size 1.
bool AircraftManager::StaleRemedy(BandCanvas& c, const stalelook::Rect& banner, String& url,
                                  stalelook::Remedy& rr) const
{
#ifdef FEATURE_CLOUD_FEED
    if (!NeedsVerifyLine()) return false;
    const IPAddress ip = WiFi.localIP();
    if (ip != IPAddress((uint32_t)0)) {
        c.setTextSize(1);
        const int lineH = c.fontHeight() > 0 ? c.fontHeight() : 8;
        url = ip.toString();
        // The chord under the banner is narrow -- it is near the top of a round disc -- so the row goes through the
        // same width rule as everything else rather than trusting that an IP happens to be short.
        return stalelook::RemedyRow(banner, (int)c.textWidth(url), lineH, SCREEN_SIZE, &rr);
    }
    return false;
#else
    (void)c;
    (void)banner;
    (void)url;
    (void)rr;
    return false;
#endif
}

// THE BOXES PAINTED OVER THE RADAR'S BADGES THIS FRAME (REG_BADGES (H2), I6-I8), in chromebox::KeepOuts' order, each
// only while it is drawn and each from the computation that draws it: KB1 the STALE box (StaleBanner) and, under
// NEEDS VERIFY, its remedy row (StaleRemedy); KB2 the touch strip (touchCap.Box); KB3 the clock (ClockShown, and
// ClockBox for the widest the radar's clock can be, "88:88"); KB4 the page dots (DotsBox of the dots drawn). Leaves
// the canvas at text size 1: StaleBanner leaves it at the banner's, and BandCanvas has no getter to restore (I6).
int AircraftManager::BadgeKeepOuts(BandCanvas& c, chromebox::Rect* out) const
{
    char buf[24];
    uint32_t colour = 0;
    stalelook::Rect sb{};
    const bool staleShown = StaleBanner(c, buf, colour, sb);
    const chromebox::Rect stale{ sb.x, sb.y, sb.x + sb.w, sb.y + sb.h };
    String url;
    stalelook::Remedy rr{};
    const bool remedyShown = staleShown && StaleRemedy(c, sb, url, rr);
    const chromebox::Rect remedy{ rr.ground.x, rr.ground.y, rr.ground.x + rr.ground.w, rr.ground.y + rr.ground.h };
    bool stripShown = false;
    chromebox::Rect strip{ 0, 0, 0, 0 };
    if constexpr (variant::TOUCH_WATCHDOG) {
        touchwedge::StripBox sbox;
        if (touchCap.Box(c, DeviceIdentity::LeaderboardId().c_str(), SCREEN_SIZE, &sbox)) {
            strip = chromebox::Rect{ sbox.x, sbox.y, sbox.x + sbox.w, sbox.y + sbox.h };
            stripShown = true;
        }
    }
    c.setTextSize(1);
    const int clockH = c.fontHeight() > 0 ? c.fontHeight() : 8;
    return chromebox::KeepOuts(staleShown ? &stale : nullptr, remedyShown ? &remedy : nullptr,
                               stripShown ? &strip : nullptr, chromebox::ClockShown((long long)time(nullptr)),
                               (int)c.textWidth("88:88"), clockH, CarouselCount(), SCREEN_SIZE, out);
}

#ifdef WX_LOOK_AB
void AircraftManager::RecordSweepUs(uint32_t us, bool blended)
{
    const uint16_t capped = (uint16_t)std::min(us, (uint32_t)0x7FFF);
    sweepSampleBuf[sweepSampleCount % FRAME_SAMPLES] = (uint16_t)(capped | (blended ? 0x8000u : 0u));
    sweepSampleCount++;
}

void AircraftManager::ReportSweep()
{
    // The frame figure's own method: the last FRAME_SAMPLES calls, p95 at the same index of a sorted copy.
    const size_t n = std::min(sweepSampleCount, FRAME_SAMPLES);
    if (n == 0) return;
    uint16_t sorted[FRAME_SAMPLES];
    uint32_t sum = 0;
    unsigned blend = 0;
    for (size_t i = 0; i < n; ++i) {
        sorted[i] = sweepSampleBuf[i] & 0x7FFF;
        sum += sorted[i];
        if (sweepSampleBuf[i] & 0x8000) ++blend;
    }
    std::sort(sorted, sorted + n);
    Serial.printf("[health] sweep=%lu/%uus n=%u blend=%u\n", (unsigned long)(sum / n),
                  (unsigned)sorted[(size_t)((n - 1) * 0.95f)], (unsigned)n, blend);

    // Step C: the clear-or-push call, by the same method, and how many of those calls pushed the layer.
    const size_t nc = std::min(clearSampleCount, FRAME_SAMPLES);
    if (nc > 0) {
        uint32_t csum = 0;
        unsigned pushes = 0;
        for (size_t i = 0; i < nc; ++i) {
            sorted[i] = clearSampleBuf[i] & 0x7FFF;
            csum += sorted[i];
            if (clearSampleBuf[i] & 0x8000) ++pushes;
        }
        std::sort(sorted, sorted + nc);
        Serial.printf("[health] clear=%lu/%uus n=%u push=%u\n", (unsigned long)(csum / nc),
                      (unsigned)sorted[(size_t)((nc - 1) * 0.95f)], (unsigned)nc, pushes);
    }
    // Step C: the blend path's three parts, each an average over its last calls.
    const size_t np = std::min(partSampleCount, FRAME_SAMPLES);
    if (np > 0) {
        uint32_t ps[3] = {0, 0, 0};
        for (int k = 0; k < 3; ++k)
            for (size_t i = 0; i < np; ++i) ps[k] += partSampleBuf[k][i];
        Serial.printf("[health] sweepparts=%lu/%lu/%luus n=%u\n", (unsigned long)(ps[0] / np), (unsigned long)(ps[1] / np),
                      (unsigned long)(ps[2] / np), (unsigned)np);
    }
    // Step C's copy floor, measured once at boot and reprinted here so a trace opened after the boot still sees it.
    Serial.printf("[bench] memcpy=%luus memset=%luus (115200 B, PSRAM, median of 10, at boot)\n",
                  (unsigned long)copyFloorMemcpyUs, (unsigned long)copyFloorMemsetUs);
    // The B1 fix's run (docs/wx-device.md). F7: the look A outline per frame, by the frame figure's method.
    const size_t no = std::min(outlineSampleCount, FRAME_SAMPLES);
    if (no > 0) {
        uint32_t osum = 0;
        for (size_t i = 0; i < no; ++i) { sorted[i] = outlineSampleBuf[i]; osum += sorted[i]; }
        std::sort(sorted, sorted + no);
        Serial.printf("[health] outline=%lu/%uus n=%u\n", (unsigned long)(osum / no),
                      (unsigned)sorted[(size_t)((no - 1) * 0.95f)], (unsigned)no);
    }
    // F4: what the blend visited and blended, averaged over the calls since the last report.
    if (sweepScanCalls > 0)
        Serial.printf("[health] sweepscan=%lu/%lu n=%lu\n", (unsigned long)(sweepScanBytes / sweepScanCalls),
                      (unsigned long)(sweepScanPx / sweepScanCalls), (unsigned long)sweepScanCalls);
    sweepScanBytes = sweepScanPx = sweepScanCalls = 0;
    // F3's per-byte scan cost and F1's copy check, reprinted like the copy floor.
    Serial.printf("[bench] scan0=%luus (BlendRows over an all-zero 240-row slice, 57600 B, PSRAM, median of 10, at boot)\n",
                  (unsigned long)copyScan0Us);
    static const char* kCheck[] = { "no", "yes", "unchecked (no PSRAM for the copy)" };
    if (layerCopyCheck >= 0)
        Serial.printf("[bench] layer copy: memcpy equals pushSprite: %s\n", kCheck[layerCopyCheck]);
}

void AircraftManager::CheckLayerCopy(LGFX_Sprite& sp, uint8_t* dst)
{
    // F1, once: the canvas as the push leaves it, against the canvas as the memcpy leaves it. Each starts from a
    // different fill, so a push that skipped a pixel could not pass by leaving the other's byte behind.
    constexpr size_t kBytes = (size_t)SCREEN_SIZE * SCREEN_SIZE * 2;
    uint8_t* viaPush = (uint8_t*)heap_caps_malloc(kBytes, MALLOC_CAP_SPIRAM);
    if (viaPush == nullptr) { layerCopyCheck = 2; return; }
    memset(dst, 0xA5, kBytes);
    wxSprite.pushSprite(&sp, 0, 0);
    memcpy(viaPush, dst, kBytes);
    memset(dst, 0x5A, kBytes);
    memcpy(dst, wxLayer565, kBytes);
    layerCopyCheck = memcmp(dst, viaPush, kBytes) == 0 ? 1 : 0;
    heap_caps_free(viaPush);
    Serial.printf("[bench] layer copy: memcpy equals pushSprite: %s\n", layerCopyCheck == 1 ? "yes" : "no");
}

void AircraftManager::MeasureCopyFloor()
{
    constexpr size_t kBytes = (size_t)SCREEN_SIZE * SCREEN_SIZE * 2;
    uint8_t* a = (uint8_t*)heap_caps_malloc(kBytes, MALLOC_CAP_SPIRAM);
    uint8_t* b = (uint8_t*)heap_caps_malloc(kBytes, MALLOC_CAP_SPIRAM);
    if (a && b) {
        uint32_t cp[10], st[10];
        memset(a, 0x5A, kBytes);
        for (int i = 0; i < 10; ++i) { const uint32_t t = micros(); memcpy(b, a, kBytes); cp[i] = micros() - t; }
        for (int i = 0; i < 10; ++i) { const uint32_t t = micros(); memset(b, i, kBytes); st[i] = micros() - t; }
        std::sort(cp, cp + 10);
        std::sort(st, st + 10);
        copyFloorMemcpyUs = cp[5];
        copyFloorMemsetUs = st[5];
    }
    heap_caps_free(a);
    heap_caps_free(b);
    // F3's a: BlendRows over an all-zero 240-row slice, which visits every byte and blends none -- the cost of scanning
    // alone. The lambdas are never called; the count is checked so the loop cannot be dropped.
    constexpr size_t kSlice = (size_t)SCREEN_SIZE * SCREEN_SIZE;
    uint8_t* z = (uint8_t*)heap_caps_calloc(kSlice, 1, MALLOC_CAP_SPIRAM);
    if (z) {
        uint32_t sc[10];
        uint32_t blended = 0;
        for (int i = 0; i < 10; ++i) {
            const uint32_t t = micros();
            blended += wxsweep::BlendRows(wxs2::Percent(wxs2::Look::A), z, SCREEN_SIZE, 0, SCREEN_SIZE - 1,
                                          [](int, int, uint16_t) {}, [](int, int) { return (uint8_t)0; });
            sc[i] = micros() - t;
        }
        std::sort(sc, sc + 10);
        copyScan0Us = blended == 0 ? sc[5] : 0;
        heap_caps_free(z);
    }
}

void AircraftManager::RecordClearUs(uint32_t us, bool pushed)
{
    const uint16_t capped = (uint16_t)std::min(us, (uint32_t)0x7FFF);
    clearSampleBuf[clearSampleCount % FRAME_SAMPLES] = (uint16_t)(capped | (pushed ? 0x8000u : 0u));
    clearSampleCount++;
}

void AircraftManager::RecordSweepParts(uint32_t rasteriseUs, uint32_t blendUs, uint32_t beamUs)
{
    const uint32_t v[3] = {rasteriseUs, blendUs, beamUs};
    for (int k = 0; k < 3; ++k)
        partSampleBuf[k][partSampleCount % FRAME_SAMPLES] = (uint16_t)std::min(v[k], (uint32_t)0xFFFF);
    partSampleCount++;
}
#endif

void AircraftManager::RecordFrameUs(uint32_t frameUs)
{
    // Ring of the last N frames in 0.1 ms units (u16 caps at ~6.5 s -- ample).
    const uint32_t tenths = frameUs / 100;
    const uint16_t capped = (uint16_t)std::min(tenths, (uint32_t)UINT16_MAX);
    frameSampleBuf[frameSampleCount % FRAME_SAMPLES] = capped;
    frameSampleCount++;
#ifdef WX_LOOK_AB
    // F7: this frame's outline time (0 when no outline was drawn), on the frame ring's own index.
    outlineSampleBuf[outlineSampleCount % FRAME_SAMPLES] = (uint16_t)std::min(outlineFrameUs, (uint32_t)0xFFFF);
    outlineSampleCount++;
    outlineFrameUs = 0;
#endif
    // Interval-spanning worst frame (see the member comment): catches a stall
    // anywhere in the 30 s window, not just the last FRAME_SAMPLES frames.
    if (capped > frameMaxTenths) frameMaxTenths = capped;

    const unsigned long now = millis();
    if (now - lastHealthReportMs < 30000)
        return;
    lastHealthReportMs = now;
    const float maxMs = frameMaxTenths / 10.0f;
    frameMaxTenths = 0; // reset for the next interval

    const size_t n = std::min(frameSampleCount, FRAME_SAMPLES);
    if (n == 0)
        return;
    // p95 via a sorted copy -- 128 u16s every 30 s is nothing, even on the C3.
    uint16_t sorted[FRAME_SAMPLES];
    memcpy(sorted, frameSampleBuf, n * sizeof(uint16_t));
    std::sort(sorted, sorted + n);
    uint32_t sum = 0;
    for (size_t i = 0; i < n; ++i) sum += sorted[i];
    const float avgMs = sum / (float)n / 10.0f;
    const float p95Ms = sorted[(size_t)((n - 1) * 0.95f)] / 10.0f;

    const uint32_t heapFree = ESP.getFreeHeap();
    const uint32_t largest = ESP.getMaxAllocHeap();
    // KEPT DELIBERATELY, AND NO LONGER TRUSTED. `largest` is the plateaued figure
    // from #163 -- it is reported so the plateau can be watched in the field rather
    // than lost, and sits next to the two numbers that actually move: `free8` (free
    // 8-bit internal, which tracked continuously where largest did not) and `tlsOk`
    // (a real trial allocation of a handshake-sized block, i.e. the answer to the
    // only question the gates ever wanted). If largest is pinned while tlsOk flips
    // to 0, that is the bug reproducing itself in the field.
    const uint32_t free8 = heaphealth::FreeInternal8Bit();
    const int      tlsOk = heaphealth::CanHandshake() ? 1 : 0;
    // allocFail + hardFail every report (not just soak builds): their trend
    // leading into a LOOP STALL disambiguates the two slowdown hypotheses --
    // climbing allocFail points at heap fragmentation (a big contiguous alloc
    // can't be satisfied), climbing hardFail at TLS/DNS starvation. Cheap: two
    // counter reads.
    // tls=<handshakes>/<reuses>: a fresh https connection needs a large contiguous
    // block, so handshakes -- not sub-KB body parses -- are what actually costs heap
    // here. The ratio is the direct measure of whether detail lookups are staying on
    // one host (reuses climb) or ping-ponging between two (handshakes climb).
    // n=<tracked>: the aircraft count these frame times were measured AT. Without
    // it the health line reports a p95 with no load attached, so every "is this a
    // regression?" question can only be answered by inference -- which is exactly
    // how the BLIPS_LIMIT budget argument stalled. Frame cost is dominated by how
    // many contacts get drawn, so this is the x-axis for the p95 the line already
    // prints. One size_t read; it stays in shipping builds because it is just as
    // useful for "why is this customer's device slow?" as it is on the bench.
    // ap=<airports>: the overlay symbol count, added 2026-08-02 when it was the
    // leading suspect for what drives frame p95. IT IS NOT, and neither half of
    // that 2026-08-02 guess survived: the overlay costs -0.09 ms over 29 paired
    // ticks at ap=60, and `n` -- which this comment used to say was not the
    // lever -- turned out to be the whole story at 0.802 ms per contact
    // (R2=0.985, 5392 samples; see the budget note below). Kept on the line
    // (R2=0.985, 5392 samples; see the budget note below). Kept on the line
    // anyway: it is the control that lets a future overlay change be told apart
    // from a contact-count change, which is precisely what was missing in
    // August.
    // Whichever overlay is actually in force: the cloud long tail while it has
    // landed, else the baked majors table DrawAirports falls back to -- so the
    // number always means "symbols available to draw", on every build.
#ifdef FEATURE_CLOUD_FEED
    const unsigned apCount = cloudAirports.empty() ? (unsigned)AIRPORT_COUNT
                                                   : (unsigned)cloudAirports.size();
#else
    const unsigned apCount = (unsigned)AIRPORT_COUNT;
#endif
    // psram_free was ABSENT from this line until Follow stage 1, and §4.4 names
    // it as the primary acceptance signal: the track allocation should drop it by
    // ~12 KB at follow-enable and then hold flat for the whole soak. Without it
    // the only PSRAM evidence was the boot banner -- one sample, which cannot show
    // a trend, and a trend is the entire question. One cheap read.
    const uint32_t psramFree = ESP.getFreePsram();
    // The frame budget is a LINE, not a constant. Declared here rather than at
    // the gate because the health line reports the residual against it and the
    // gate below tests the same model -- one definition, two readers. The
    // measurement, the provenance and the condition on reusing these numbers are
    // all in the budget note further down; read that before changing either.
    constexpr float FRAME_P95_INTERCEPT_MS    = 35.80f;
    constexpr float FRAME_P95_PER_AIRCRAFT_MS = 0.802f;
    const float predictedP95Ms = FRAME_P95_INTERCEPT_MS +
                                 FRAME_P95_PER_AIRCRAFT_MS * (float)trackedAircraft.size();
    // resid=<observed - predicted>, and it is on the line for one specific
    // reason: these constants are fitted on a board that was heap-starved for
    // 85.0 % of its samples, so they WILL need re-fitting once #245 lands.
    // 85.0 % of its samples, so they WILL need re-fitting once #245 lands.
    // Printing the residual makes that re-fit a DATA question -- collect
    // residuals from a healthy board, read the bias straight off -- instead of a
    // redesign that has to re-derive the shape from nothing. A model with no
    // published error term is one nobody can correct.
    const float residualMs = p95Ms - predictedP95Ms;

    // DIE TEMPERATURE, for the enclosure-ventilation question.
    //
    // READ WHAT THIS IS BEFORE QUOTING IT. It is the SoC junction temperature,
    // not the air inside the case and not the surface anyone touches. The die
    // runs warmer than its surroundings by whatever the package and the board
    // are dissipating, so it is an UPPER BOUND on the enclosure and a lower
    // bound on nothing. A ventilation decision wants the delta between two
    // readings taken the same way -- case open vs case shut, same board, same
    // room -- rather than one absolute number compared against a datasheet.
    //
    // Accuracy is a couple of degrees at best, and Arduino-ESP32 configures the
    // sensor for a default range that does not cover the whole scale, so a
    // reading far outside normal room-plus-load is more likely to be the sensor
    // than the silicon. Printed to one decimal because that is the resolution
    // the comparison needs, NOT because it is accurate to 0.1 C.
    //
    // On the line rather than in a separate probe build so it lands in the same
    // soak captures as everything else: a thermal question is a long-run
    // equilibrium question, and a spot reading taken with the case open on a
    // bench answers nothing about a sealed enclosure.
    const float dieC = temperatureRead();
    Serial.printf("[health] frame avg=%.1fms p95=%.1fms max=%.1fms  n=%u ap=%u resid=%+.1fms  heap free=%u largest=%u free8=%u psram_free=%u tlsOk=%d rej=%lu ball=%d/%lu  allocFail=%lu hardFail=%lu  tls=%lu/%lu  tlsmem=%lu/%lu/%lu  die=%.1fC  edge=%lu/%lu/%lu  interval=%lums  bright=%u/%u%s%s\n",
                  avgMs, p95Ms, maxMs, (unsigned)trackedAircraft.size(), apCount, residualMs,
                  (unsigned)heapFree, (unsigned)largest, (unsigned)free8, (unsigned)psramFree, tlsOk,
                  (unsigned long)heaphealth::TrialRejectionCount(),
                  heaphealth::BallastHeld() ? 1 : 0,
                  (unsigned long)heaphealth::BallastReacquireFailures(),
                  (unsigned long)AllocFailureCount(), (unsigned long)FetchHardFailCount(),
                  (unsigned long)http.TlsHandshakes(), (unsigned long)http.TlsReuses(),
                  // tlsmem=psram/internal/fallback -- issue #245. The middle number
                  // stays non-zero by design (small allocations belong in internal
                  // RAM); the THIRD must stay 0. A rising fallback count means PSRAM
                  // refused and mbedTLS is back on the heap that fragments -- the fix
                  // installed but not working, which otherwise looks identical to it
                  // working.
                  (unsigned long)tlsalloc::PsramAllocs(),
                  (unsigned long)tlsalloc::InternalAllocs(),
                  (unsigned long)tlsalloc::PsramFallbacks(),
                  dieC,
                  // edge=<drawn>/<copies>/<full>: the black edge's kept shapes (docs/marker-shape.md). Since boot, mod 2^32.
                  (unsigned long)edgeDrawn, (unsigned long)edgeCopies, (unsigned long)edgeFull,
                  CurrentPollIntervalMs(),
                  // bright=<applied>/<configured>, and NIGHT when the auto-dim is
                  // what put it there. The [dim] line already reports every change,
                  // but it is EDGE-triggered: a board dimmed four hours ago prints
                  // nothing, so "is it dimmed right now?" could not be answered
                  // without scrolling back or waiting for a transition. That is
                  // exactly the question asked at the moment of a reboot, so it
                  // belongs on the line that prints periodically rather than on the
                  // one that prints on change.
                  (unsigned)currentBrightness, (unsigned)configuredBrightness,
                  (autoDim && nightNow) ? " NIGHT" : "",
                  IsDataStale() ? "  DATA STALE" : "");
#ifdef WX_LOOK_AB
    ReportSweep();   // W4': its own line, right after the frame line, bench image only
#endif

    // ---- Follow Mode stage 1: the §18.1 measurement -------------------------
    //
    // Its OWN line, and only while following, so the [health] line's shape does
    // not change for the boards not running this experiment: anything parsing it
    // keeps working, and a bench log stays diffable against one from before
    // Follow existed.
    //
    // trk=<size>/<capacity> is the x-axis. A draw cost quoted without the number
    // of points it was measured at is the same mistake as a frame p95 with no
    // contact count -- which is exactly why n= was added to the line above.
    if (!followTarget.isEmpty()) {
        const uint32_t meanUs = followDrawFrames ? (followDrawSumUs / followDrawFrames) : 0;
        Serial.printf("[follow] trk=%u/%u seg=%u cap=%d  draw mean=%.2fms max=%.2fms over %lu frames  "
                      "appends=%lu near-rejects=%lu  active=%d degraded=%d\n",
                      (unsigned)followTrack.Size(), (unsigned)follow::Track::CAPACITY,
                      (unsigned)followDrawSegments, (int)FOLLOW_DRAW_SEGMENT_CAP,
                      meanUs / 1000.0f, followDrawMaxUs / 1000.0f,
                      (unsigned long)followDrawFrames,
                      (unsigned long)followTrack.Appends(),
                      (unsigned long)followTrack.RejectedNear(),
                      (int)followTrack.Active(), (int)followTrack.Degraded());
        // The arc face (§8), on its own line and only once it has drawn. §7.2's
        // globe reference is 0.34 ms for 1,306 vertices; this is the number to
        // put beside it, and reporting it here means the soak logs carry it.
        if (followArcMaxUs) {
            Serial.printf("[follow] arc=%.2fms max=%.2fms strokes=%u route=%s->%s regime=%s\n",
                          followArcUs / 1000.0f, followArcMaxUs / 1000.0f,
                          (unsigned)followArcStrokes,
                          followRouteOrigin.isEmpty() ? "--" : followRouteOrigin.c_str(),
                          followRouteDest.isEmpty() ? "--" : followRouteDest.c_str(),
                          FollowRegime() == follow::Regime::Airline ? "airline" : "local");
            followArcMaxUs = 0;
        }
        // The STATE, on the same line. §19: "the feature is the states, not the
        // picture", and a soak log that carries the draw cost but not which
        // state the machine sat in cannot answer the one question a logged
        // training flight exists to answer (§18.3) -- whether the constants in
        // Tuning put the machine in the right state at the right moment. It is
        // one word and it is the difference between a log and evidence.
        //
        // The TARGET is deliberately NOT printed. §17 lists serial output among
        // the places the follow value must never appear, with the Wi-Fi password
        // incident as the precedent.
        Serial.printf("[follow] state=%s home=%s pos=%d elev=%d\n",
                      follow::Headline(followMachine.Current()),
                      followHomeCode.isEmpty() ? "-" : followHomeCode.c_str(),
                      (int)followHome.positionKnown, (int)followHome.elevationKnown);
        // THE RING SCALE, STATED RATHER THAN INFERRED FROM A PHOTOGRAPH.
        //
        // Read off the bench as 50/100/150 mi against the synthetic path, which
        // was the right answer and could only be checked by measuring a picture.
        // The number that matters later is the one a REAL circuit produces --
        // 1-5 mi rings -- and nobody will photograph that at the right moment.
        //
        // seg_px is the mean on-screen distance between CONSECUTIVE DRAWN points
        // and is the direct answer to "why does the trail look like dots": the
        // decimation is 150 m of FLOWN PATH, so how it reads is purely a function
        // of the current scale. At a 150 mi ring it is kilometres per pixel and
        // the laps separate; at a 2 mi circuit ring the same buffer draws as a
        // connected racetrack.
        {
            const follow::LocalView v = BuildLocalView();
            const size_t nn = followTrack.Size();
            const size_t stride = follow::Track::StrideFor(nn, FOLLOW_DRAW_SEGMENT_CAP);
            float pitchPx = 0.0f;
            if (nn > stride) {
                const float pxPerKm = (v.radiusKm > 0.0f)
                    ? ((float)FOLLOW_FACE_RADIUS_PX / v.radiusKm) : 0.0f;
                float sumKm = 0.0f; size_t pairs = 0;
                for (size_t i = stride; i < nn; i += stride) {
                    const follow::TrackPoint& a = followTrack.At(i - stride);
                    const follow::TrackPoint& b = followTrack.At(i);
                    sumKm += follow::SeparationKm(a.lat, a.lon, b.lat, b.lon);
                    ++pairs;
                }
                if (pairs) pitchPx = (sumKm / (float)pairs) * pxPerKm;
            }
            Serial.printf("[follow] rings=%d x %.2f%s outer=%.1fkm  stride=%u seg_px=%.1f\n",
                          v.rings, (double)v.stepDisplay, rangeUnit.c_str(),
                          (double)v.radiusKm, (unsigned)stride, (double)pitchPx);
        }
        // Reset the window with the report, like frameMaxTenths above, so each
        // line describes its own 30 s rather than all of history.
        followDrawMaxUs = 0;
        followDrawSumUs = 0;
        followDrawFrames = 0;
    }

#ifdef FOLLOW_BENCH
    // ---- SUBTRACTION HARNESS -----------------------------------------------
    //
    // Why this exists. Daniel's bench board reported frame avg 69 ms where two
    // s3-128s soaking beside it reported 46-48 ms, and the track accounts for
    // 4.3 ms of the difference. Something costs ~18 ms and there was no way to
    // ask which thing.
    //
    // WITHIN ONE BOOT, not across flashes. The obvious experiment -- flash the
    // shipping env, read the number, compare -- changes the board, the sky and
    // the aircraft count at the same time as the variable of interest. That is
    // precisely the mistake the frame-budget note above documents at length: a
    // measurement that "proved" 40 aircraft render cheaper than 25 was comparing
    // a full renderer against a gutted one, and it took a month to unpick. So
    // this rotates the render configuration every health interval and labels
    // what was measured. Same board, same boot, same sky, one variable.
    //
    // The overlay is in the rotation deliberately. That same note says the load
    // axis is UNTESTED and names the airport overlay as a live suspect that was
    // never separated -- "ap= is on the health line so the overlay hypothesis can
    // be tested properly". ap=41 symbols are drawn every frame. This is that test.
    //
    // Track OFF here means DRAW-off, not freed: the allocation stays, so this
    // measures draw cost and cannot be confused with an allocation effect.
    {
        static int benchPhase = 0;
        static bool announced = false;
        // ALTERNATE ONE VARIABLE, EVERY TICK. The first version rotated four
        // configurations and was worthless: a freshly booted board's frame cost
        // CLIMBS ~12 ms over its first six minutes (the soak control does the
        // same, 39.2 -> 51.6 ms at constant n=40), so 30 s between arms put more
        // drift between two readings than the effect being measured. Consecutive
        // ticks bracket the drift instead; average the pairs.
        //
        // The overlay is the variable because the frame-budget note says the load
        // axis is UNTESTED and names it as the never-separated suspect. This board
        // carries ap=60 against the soak pair's ap=41, which is a natural
        // experiment worth not wasting. The track stays ON throughout so its cost
        // stays visible on the [follow] line beside every reading.
        // VARIABLE: the per-aircraft info labels.
        //
        // The overlay arm ran first and came back -0.09 ms over 29 paired
        // ticks -- nothing, at ap=60. Reading the three boards config pages
        // then showed what actually differs between this fresh unit and the
        // soak pair: info-callsign, info-speed and info-baroalt are ON here
        // and OFF there. Those draw PER AIRCRAFT, every frame, and the label
        // box walks the same fields a second time for layout -- so at n=30
        // that is ~180 String builds a frame the soak boards never do.
        //
        // This is the shipping default against the legacy one, which makes it
        // a defaults decision rather than a curiosity.
        static const char* const PHASE[2] = {
            "infotext=1",
            "infotext=0",
        };
        if (!announced) {
            Serial.println("[bench] subtraction harness: rotating render config every health tick");
            announced = true;
        }
        Serial.printf("[bench] MEASURED %s  avg=%.1fms p95=%.1fms max=%.1fms  n=%u ap=%u\n",
                      PHASE[benchPhase], avgMs, p95Ms, maxMs,
                      (unsigned)trackedAircraft.size(), apCount);
        benchPhase = (benchPhase + 1) % 2;
        followDrawTrack = true;             // constant: its cost is already known
        displayAirports = true;             // settled: -0.09 ms, leave it on
        // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
        ++mapAirportsGen;   // CD6: every write of the airport switch
#endif
        // THE MAP DRAW END
        displayInfoText = (benchPhase == 0);
        Serial.printf("[bench] NEXT     %s\n", PHASE[benchPhase]);
    }
#endif

    // ---- issue #245: the enrichment-starvation watch ------------------------
    //
    // TWO JOBS, and the first one is why this exists at all: SAY SO. Before this,
    // a board whose ballast was gone reported ball=0/48 on a line that also
    // carried a healthy frame rate and a full sky, and nothing anywhere called
    // that a fault. It is the single number separating "mitigated" from "failed"
    // and it was being printed as trivia.
    {
        // ASK THE ALLOCATOR DIRECTLY, not tlsOk. tlsOk is CanHandshake(),
        // whose ballast arm short-circuits before it ever reaches the
        // allocator -- so while a block is held it reports 1 however bad the
        // heap is, which is exactly what blinded the first version of this
        // watch for the whole 2026-08-24 soak. See StarvationPolicy.h.
        //
        // A refusal here counts toward `rej` like any other gate refusal.
        // Intended rather than tolerated: on a starved board a climbing rej
        // IS the signal, and it costs one malloc/free per health tick.
        bool canAlloc = heaphealth::CanAllocate(heaphealth::TLS_HANDSHAKE_BYTES);
#ifdef BENCH_FORCE_STARVE_S
        // BENCH ONLY (docs/starved-seconds-counter.md, SC6): refuse for BENCH_FORCE_STARVE_S seconds from
        // 15 min after boot, so the starved-seconds counter can be checked against the watch's own
        // RECOVERED line. NEVER SHIPS: scripts/check-no-bench-hooks.sh refuses any image with this marker.
        {
            static bool announced = false;
            const unsigned long upS = millis() / 1000UL;
            if (upS >= 900UL && upS < 900UL + (unsigned long)(BENCH_FORCE_STARVE_S)) {
                if (!announced) { Serial.println("[bench-force-starve] refusing CanAllocate"); announced = true; }
                canAlloc = false;
            }
        }
#endif
        starveRun = starvation::NextRun(starveRun, canAlloc);
        const bool starved = starvation::IsStarved(starveRun, heaphealth::BallastHeld());
        const unsigned long nowMs = millis();
        // THE STARVED-SECONDS COUNTER: this tick's interval counts when the PREVIOUS tick was starved, so an
        // episode accrues exactly the span RECOVERED prints. Whole seconds out, the remainder carried.
        usageStore.AddStarvedSeconds(starveAccrual.Step(prevTickStarved, (uint32_t)lastStarveTickMs, (uint32_t)nowMs));
        prevTickStarved = starved;
        lastStarveTickMs = nowMs;

        if (!starved) {
            if (starvedSinceMs != 0) {
                Serial.printf("[health] ENRICHMENT RECOVERED after %lus (%u recovery attempt(s)); "
                              "cards will fill again\n",
                              (unsigned long)((nowMs - starvedSinceMs) / 1000), (unsigned)starveRecoveries);
                starvedSinceMs = 0;
                starveRecoveries = 0;
            }
        } else {
            if (starvedSinceMs == 0) {
                starvedSinceMs = nowMs;
                lastStarveLogMs = 0;
                starveRecoveries = 0;
                ++starveEpisodes;
            }
            const unsigned long forS = (nowMs - starvedSinceMs) / 1000;

            // Loud on the edge, then every STARVE_LOG_INTERVAL_MS, so a capture
            // attached an hour later still learns the board is in this state
            // rather than having to infer it from ball=0.
            if (lastStarveLogMs == 0 || nowMs - lastStarveLogMs >= STARVE_LOG_INTERVAL_MS) {
                lastStarveLogMs = nowMs;
                // Reports ball= rather than asserting ball=0. A board CAN be
                // starved while holding its ballast -- that is the finding this
                // watch was rewritten around, and hiding it would relearn it.
                // `largest` is deliberately absent: a max across regions that
                // latches onto reserves (HeapHealth.h), so printing it beside a
                // real verdict would invite reading it as the cause.
                Serial.printf("[health] ENRICHMENT STARVED for %lus (%u consecutive "
                              "refusals, ball=%d, reacq-fail=%lu): the heap cannot serve "
                              "%u B for a handshake. Type, operator and photos will NOT "
                              "fill until this clears. See issue #245.\n",
                              forS, (unsigned)starveRun,
                              heaphealth::BallastHeld() ? 1 : 0,
                              (unsigned long)heaphealth::BallastReacquireFailures(),
                              (unsigned)heaphealth::TLS_HANDSHAKE_BYTES);
            }

            // SECOND JOB: try to get out of it. A live mbedTLS session is holding
            // the largest contiguous allocation on the device -- its 16 KB record
            // buffer -- so tearing the session down frees exactly the block the
            // ballast needs. Re-take it BEFORE releasing the bus, or a background
            // fetch re-opens a session in the gap and takes the block back.
            //
            // Non-blocking on the bus by design: if a request is in flight we do
            // nothing and try again on the next health tick. A recovery that
            // blocked the loop task waiting on a network mutex would trade a
            // cosmetic fault for a frozen screen.
            if (forS * 1000UL >= STARVE_RECOVERY_AFTER_MS &&
                (lastStarveRecoveryMs == 0 || nowMs - lastStarveRecoveryMs >= STARVE_RECOVERY_AFTER_MS)) {
                lastStarveRecoveryMs = nowMs;
                if (http.TryAcquireBus()) {
                    ++starveRecoveries;
                    http.ReleaseTlsLocked();
                    heaphealth::ReserveHandshakeBallast();
                    const bool got = heaphealth::BallastHeld();
                    http.ReleaseBus();
                    Serial.printf("[health] STARVE RECOVERY #%u: dropped the TLS session to free "
                                  "its record buffer -> ballast %s (largest now %u)\n",
                                  (unsigned)starveRecoveries, got ? "RETAKEN" : "still lost",
                                  (unsigned)ESP.getMaxAllocHeap());
                } else {
                    Serial.println("[health] STARVE RECOVERY deferred: a request is in flight");
                }
            }
        }
    }

    // Opportunistic re-take of the handshake ballast (fix 4). Deliberately on the
    // health line's slow cadence rather than in the loop: while a TLS session is
    // live the block is legitimately gone, and hammering the allocator to be told
    // so is the exact waste fix 1 just removed from the gate. A failure here is
    // the normal state, not an error -- it is counted, not logged.
    heaphealth::ReserveHandshakeBallast();

#if defined(SOAK_TEST) || defined(FETCH_TRACE)
    // Fetch-pipeline state for the soak record. Added for the 2026-07-09 stall
    // (fetches silent 22 min, loop healthy, task never dequeued): these fields
    // adjudicate loop-side (inFlight/inDetail gate) vs task-side (taskState with
    // a non-empty reqQ = blocked despite queued work) on the next occurrence.
    // taskState: 0=Running 1=Ready 2=Blocked 3=Suspended 4=Deleted.
    //
    // ALSO REACHABLE VIA FETCH_TRACE, which is SOAK_TEST's instrumentation WITHOUT
    // its gesture harness. SOAK_TEST arms SoakHarness (synthetic taps, :3706), so
    // using it to investigate an IDLE board would inject the very variable under
    // test -- the 2026-08-17 fragmentation was first misattributed to tapping, and
    // the flag that would have "observed" it also taps. FETCH_TRACE changes no
    // behaviour: it only opens the three printfs here, at :1611 and at :1844.
    Serial.printf("[soak-state] inFlight=%d inDetail=%d screen=%d reqQ=%u resQ=%u fetchAge=%lus touchIdle=%lus enrich=%d task=%d allocFail=%lu hardFail=%lu\n",
                  (int)fetchInFlight, (int)inDetail, (int)screen,
                  fetchRequestQueue ? (unsigned)uxQueueMessagesWaiting(fetchRequestQueue) : 0,
                  fetchResultQueue ? (unsigned)uxQueueMessagesWaiting(fetchResultQueue) : 0,
                  (now - lastFetch) / 1000UL,
                  (now - lastTouchActivityMs) / 1000UL,
                  (int)enrichInFlight,
                  fetchTaskHandle ? (int)eTaskGetState(fetchTaskHandle) : -1,
                  (unsigned long)allocFailures, (unsigned long)fetchHardFailures);
#endif

    // Frame budget RECALIBRATED 2026-07-10 (was the Phase-0 bench-acceptance
    // 50 ms): the s3-128 ship-config overnight soak measured p95 = 51-53 ms
    // SUSTAINED under full load (25 aircraft, trails, sweep, in-enclosure),
    // grazing the old line 42x in 10 h with zero functional impact -- so 50
    // flagged the renderer's honest steady state, not a regression. 60 ms =
    // measured envelope + margin, per bench ruling. Heap floor unchanged.
    //
    // RE-EXAMINED 2026-08-02, and the re-examination was WRONG. Retracted and
    // rewritten 2026-08-03. The original note here concluded "aircraft count is
    // not the frame lever -- 40 contacts render cheaper than 25". That was an
    // artefact of the measurement, not a property of the renderer.
    //
    // WHAT HAPPENED. The measurement changed location by POSTing to /save from a
    // script. Every checkbox absent from a POST was written as false (correct for
    // a browser, which always submits the whole form), so that POST silently
    // turned OFF the airport overlay, trails, fade and scanline. Every sample
    // after it measured a STRIPPED renderer. The "40 aircraft are cheaper" result
    // compared a full renderer at n=25 against a gutted one at n=40.
    //
    // Once that is accounted for, the numbers agree and there is no mystery:
    //
    //   configuration                          render features   p95
    //   overnight soak at cefe95d, 11.6 h      all on            46.6-48.0 ms
    //   2026-08-02, first ~5 min               all on            41.4-44.7 ms
    //   2026-08-02, everything after           overlay/trails    27.5-31.1 ms
    //                                          /fade/scanline off
    //
    // The ~18 ms "unexplained gap" between the overnight run and the rest was
    // never a gap between two honest measurements. The two all-on windows agree
    // with each other. The lesson generalises: when two runs on one board in one
    // place disagree, establish that they measured the same thing before
    // theorising about what changed -- that is what finally resolved this.
    //
    // WHAT IS ACTUALLY KNOWN about frame cost: the all-on steady state on this
    // board is ~42-48 ms p95, and the difference between the two all-on windows
    // (~3 ms) is not attributed. The load axis is UNTESTED. Aircraft count,
    // airport-overlay size and trail rendering are all still candidates and were
    // never separated, because the one experiment that looked like it separated
    // them was the artefact above. `ap=` is on the health line so the overlay
    // hypothesis can be tested properly; nothing here should be cited as
    // evidence for or against it.
    //
    // RE-BASELINED 2026-08-26, 60 -> 85 ms. "ALL ON" WAS NEVER ALL ON.
    //
    // Everything above is still true and its conclusion was still wrong, for a
    // reason nobody could see from the numbers: every board those measurements
    // came from had the per-aircraft INFO LABELS TURNED OFF.
    //
    // The 2026-08-02 scripted POST is the cause, and it did more damage than the
    // retraction above records. It wrote `false` for every checkbox absent from
    // the body -- and `info-callsign`, `info-speed` and `info-baroalt` were among
    // them. They shipped ON then (they default off since the owner's type-only
    // ruling of 2026-11-25; see AIRCRAFT_INFO_FIELDS). The bench boards have been
    // carrying them OFF ever since, so "the honest all-on envelope is 48.0 ms" is
    // an envelope for a renderer missing its primary readout, and the 60 ms
    // budget derived from it inherits the same gap.
    //
    // MEASURED 2026-08-26, paired A/B on one board, one boot, alternating every
    // 30 s health tick so the warm-up drift brackets out (a fresh board climbs
    // ~12 ms over its first six minutes -- comparing arms 30 s apart without
    // pairing is how the 2026-08-02 result went wrong in the first place):
    //
    //     info labels ON vs OFF, 17 pairs, n=14-18:  +8.52 ms mean, +9.00 median
    //
    // They are drawn per aircraft and AircraftLabelBox walks the same fields a
    // second time for layout, so the cost scales with contact count: ~9 ms at
    // n=16 implies roughly double at the n=30-40 the fleet actually runs at.
    // Stock config therefore sits around 60-68 ms where the stripped bench boards
    // sit at 46-48, which was being read as a hardware difference between boards.
    //
    // Also measured, and worth recording because it closes a question this note
    // left open: the AIRPORT OVERLAY costs -0.09 ms over 29 paired ticks at
    // ap=60. It is not the frame lever. `ap=` can stop being a suspect.
    //
    // THE DEFAULTS KEEP THEIR COST. Callsign, ground speed and barometric
    // altitude are the radar's readout; a scope of unlabelled dots is not this
    // product, so the ~9-18 ms is bought deliberately. What changes is the
    // ASSERTION, because a budget calibrated against a stripped renderer flags
    // every stock unit as a regression -- and a warning that fires on every
    // healthy device is one nobody reads by week two. That is exactly how the
    // ntfy early-return survived as long as it did.
    //
    // 85 ms = a ~68 ms stock envelope + the same ~25 % margin the 60 ms figure
    // used. PROVISIONAL: no stock-config soak exists yet. The number that should
    // replace it is a multi-hour run on a board with the shipping defaults
    // intact, at n=30-40 -- not another reading from a bench board whose config
    // froze in August.
    // BLIPS_LIMIT=40 is unaffected by all of this -- it is bounded by heap, not
    // frame time, and that bound was measured on the cloud build with the feed
    // saturated (see the constant).
    //
    // ======================================================================
    // SUPERSEDED 2026-08-29 BY THE SOAK THIS NOTE ASKED FOR. The budget is not
    // a constant; it is a LINE. Frame cost is dominated by contact count, and
    // that is now measured rather than suspected.
    //
    // THE RUN: COM4, shipping env, stock defaults never touched, 48 h
    // continuous, 5137 health samples, zero reboots, touch watchdog clean.
    //
    //     p95 = 35.80 ms + 0.802 ms * aircraft       R2 = 0.985, n = 5137
    //           35.8 at n=0         67.9 at n=40 (BLIPS_LIMIT -- the worst case
    //                                             the firmware can reach)
    //           residuals: p99 +3.1 ms, max +9.4 ms
    // THE RUN: COM4, shipping env, stock defaults never touched, 44.9 h
    // continuous, 5392 health samples, zero reboots, touch watchdog clean
    // (0 wedges), hardFail=0.
    //
    // 44.9 h, not the 48 h an earlier draft of this note claimed. 48 was a round
    // number the capture was aimed at, never a derived threshold, and the board
    // was needed for the bench before it got there. The figure is written out
    // exactly because a doc that rounds 44.9 up to "48 h" is the small lie that
    // makes the next person trust the wrong number -- and this note exists to be
    // trusted by someone re-fitting it.
    //
    // The constants below were fitted mid-run at 42.8 h / 5392 samples and then
    // re-checked against the complete capture: 35.81 + 0.803, R2 unchanged at
    // 0.985, gate still 0 false fires. A +0.03 ms difference at the n=40 cap is
    // not worth churning a merged constant for, so they stand as fitted.
    //
    //     p95 = 35.80 ms + 0.802 ms * aircraft       R2 = 0.985, n = 5392
    //           35.8 at n=0         67.9 at n=40 (BLIPS_LIMIT -- the worst case
    //                                             the firmware can reach)
    //           residuals: p99 +3.2 ms, max +9.4 ms
    //
    // It confirms the projection above FROM THE OTHER DIRECTION. That note
    // predicted a 60-68 ms stock envelope by extrapolating a paired label A/B
    // taken at n=16; the soak measured 67.9 ms at the cap. Two methods that
    // share no measurement, one number. The 85 above was a good provisional
    // guess and is kept below as an absolute ceiling.
    //
    // The "n does not drive p95" claim that survived in the ap= comment further
    // up is now dead in both places: n is the lever, at 0.802 ms per contact.
    //
    // WHY A LINE AND NOT A BIGGER CONSTANT. A flat gate can only be set for the
    // worst case, so it is blind everywhere else. Measured against these 5137
    // samples:
    //
    //     gate                     false fires        what it catches
    //     flat 60 ms (pre-#264)    2512 (48.9 %)      unusable -- this is the
    // worst case, so it is blind everywhere else. Measured against all 5392
    // samples:
    //
    //     gate                     false fires        what it catches
    //     flat 60 ms (pre-#264)    2746 (50.9 %)      unusable -- this is the
    //                                                 BUDGET BROKEN noise
    //     flat 85 ms (#264)             0             >17 ms, and only at n=40;
    //                                                 at n=0 a 49 ms regression
    //                                                 passes in silence
    //     line + 10 ms                  0             >10 ms at ANY n
    //
    // PROVENANCE, AND THE CONDITION ON THESE CONSTANTS. Fitted 2026-08-29 on a
    // board STARVED FOR 84.9 % OF SAMPLES (largest block median 7668 B; a
    // board STARVED FOR 85.0 % OF SAMPLES (largest block median 7668 B; a
    // handshake needs 16717). Enrichment was consequently near-idle: 97.4 % of
    // samples sat at enrich <= 4 % busy. So THE ENRICHMENT AXIS IS UNMEASURED
    // and these numbers describe a board that was mostly not enriching.
    //
    // That starvation is not a fault on that board -- it is the experiment. The
    // soak ran the plain shipping env, which is the CONTROL ARM of the #245 A/B:
    // -DBLIPSCOPE_TLS_PSRAM lives only in env:blipscope-s3-128-tlspsram, so the
    // shipping image routes mbedTLS to the internal heap on purpose while the
    // comparison runs. `tlsmem=0/0/0` across all 5392 samples is the tell, and
    // comparison runs. `tlsmem=0/0/0` across all 5392 samples is the tell, and
    // it is the boring reading of it: the allocator was compiled out, not
    // installed-and-failing. Which board to re-fit on is therefore already
    // decided -- the treatment arm, or the shipping env once #245's fix lands
    // on it. Do not re-fit on another control-arm board and expect a different
    // answer.
    //
    // RE-FIT AFTER #245, AND THAT RE-FIT IS A REQUIRED STEP OF CLOSING #245 --
    // not a follow-up for somebody to remember. A gate calibrated on a sick
    // board starts crying wolf the day the board gets well, and "the warning
    // that fires on every healthy device is one nobody reads by week two" is
    // the exact failure the 60 ms gate above already demonstrated. The health
    // line prints resid= so that re-fit is a data question, not a redesign.
    // ======================================================================
    // SPENT, IN PART, 2026-08-30. The globe face's residual moved from -6.0 ms to
// +1.2 ms when the coastline density was raised (see DrawRouteGlobe). The margin
// below is now doing real work on that face rather than covering an unused gap.
    constexpr float FRAME_P95_MARGIN_MS  = 10.0f;   // > the p99 (+3.1) and max
                                                    // (+9.4) residuals observed
    constexpr float FRAME_P95_CEILING_MS = 85.0f;   // absolute, model-independent
    constexpr uint32_t LARGEST_BLOCK_BUDGET = 20000;
    if (p95Ms > predictedP95Ms + FRAME_P95_MARGIN_MS) {
        budgetBreaches++;
        Serial.printf("[health] BUDGET BROKEN: frame p95 %.1fms > %.1fms (model %.1f at n=%u + margin %.0f)\n",
                      p95Ms, predictedP95Ms + FRAME_P95_MARGIN_MS, predictedP95Ms,
                      (unsigned)trackedAircraft.size(), FRAME_P95_MARGIN_MS);
    }
    // The ceiling is not redundant with the line: the model is only fitted over
    // n=0-40, so anything that makes a frame expensive WITHOUT adding contacts
    // (a new overlay, a full-screen effect, a regression in the sweep) can ride
    // under the line at low n and still be far too slow to look at.
    if (p95Ms > FRAME_P95_CEILING_MS) {
        budgetBreaches++;
        Serial.printf("[health] BUDGET BROKEN: frame p95 %.1fms > absolute ceiling %.0fms\n",
                      p95Ms, FRAME_P95_CEILING_MS);
    }
    if (largest < LARGEST_BLOCK_BUDGET) {
        budgetBreaches++;
        Serial.printf("[health] BUDGET BROKEN: largest block %u < %u\n",
                      (unsigned)largest, (unsigned)LARGEST_BLOCK_BUDGET);
    }
    // A single loop pass over half a second means the loop was blocked -- the
    // overnight-slowdown symptom (touch polled once per pass, so a stalled loop
    // is exactly why taps and card-close went sluggish). Shout it, greppable,
    // with the concurrent heap state so a fragmentation/starvation cause is
    // visible at the moment it bit.
    constexpr float STALL_MS = 500.0f;
    if (maxMs > STALL_MS) {
        Serial.printf("[health] LOOP STALL: worst pass %.1fms (heap free=%u largest=%u)\n",
                      maxMs, (unsigned)heapFree, (unsigned)largest);
    }

    // Touch supervisor counters (the C3): "wedges=0" is the soak's headline number.
    if constexpr (variant::TOUCH_WATCHDOG) {
        const auto& wd = TouchWatchdog::GetStats();
        Serial.printf("[health] touch-wd wedges=%lu recovered=%lu/%lu (soft=%lu hard=%lu) wakes=%lu probes=%lu/%lu maxOutage=%lums rebootRec=%lu\n",
                      (unsigned long)wd.wedges, (unsigned long)wd.recoveries,
                      (unsigned long)wd.recoverAttempts, (unsigned long)wd.softRecoveries,
                      (unsigned long)wd.hardRecoveries, (unsigned long)wd.wakes,
                      (unsigned long)wd.probesOk, (unsigned long)wd.probesFailed,
                      (unsigned long)wd.maxOutageMs, (unsigned long)wd.rebootsRecommended);
    }
    // THE MAP BENCH BEGIN
#ifdef MAP_BENCH
    MapBenchTick();   // after every [health] line of this interval: the next phase starts on a clean tick
#endif
    // THE MAP BENCH END
}

uint32_t AircraftManager::AllocFailureCount() const { return allocFailures; }
uint32_t AircraftManager::FetchHardFailCount() const { return fetchHardFailures; }

void AircraftManager::StartFetchTask()
{
    if (fetchTaskHandle != nullptr)
        return; // already running; survive Initialise() being re-run on a config reload

    // Depth 1: only ever one fetch outstanding (gated by fetchInFlight), so a single
    // slot for the request and one for the result is enough.
    if (fetchRequestQueue == nullptr) {
        fetchRequestQueue = xQueueCreate(1, sizeof(FetchRequest*));
        fetchResultQueue  = xQueueCreate(1, sizeof(FetchResult*));
        // Outcome-criteria hook: count heap allocation failures device-wide. Fires in
        // the failing task's context; registered once alongside the queues.
        heap_caps_register_failed_alloc_callback(OnAllocFailed);
    }

    // 12 KB stack: the HTTPS handshake (mbedTLS) is the stack-hungry part, plus the
    // JSON decode. The Arduino loop task ran the same workload in 8 KB, so this has
    // headroom. Priority 1 (same as the loop); it spends almost all its life blocked
    // on the request queue.
    //
    // Pin to core 0 -- the WiFi core. On the dual-core S3 that keeps the TLS/JSON work off
    // core 1, where the Arduino loop drives the RGB panel: an unpinned task would otherwise
    // float onto the draw core and add to the frame-timing jitter. (Harmless on the single-core
    // C3, where core 0 is the only core.)
    xTaskCreatePinnedToCore(FetchTaskTrampoline, "osky_fetch", 12288, this, 1, &fetchTaskHandle, 0);
}

void AircraftManager::FetchTaskTrampoline(void* arg)
{
    static_cast<AircraftManager*>(arg)->RunFetchTask();
}

void AircraftManager::RunFetchTask()
{
    for (;;) {
        // block until the loop requests a fetch
        FetchRequest* req = nullptr;
        if (xQueueReceive(fetchRequestQueue, &req, portMAX_DELAY) != pdTRUE || req == nullptr)
            continue;

#if defined(SOAK_TEST) || defined(FETCH_TRACE)
        // Soak diagnostics: bracket every request so a silently-stuck task is
        // localizable from the log (took-the-request vs finished-the-request).
        const unsigned long soakReqStartMs = millis();
        Serial.printf("[fetch] task: req kind=%d @%lu\n", (int)req->kind, soakReqStartMs);
#endif

        FetchResult* res = new FetchResult();
        res->kind = req->kind;

#ifdef FEATURE_CLOUD_FEED
        res->place = req->place;
        // Fleet-config fetch: a one-off GET on this same task (same TLS client,
        // same keep-alive connection as the feed), handed back like a feed result.
        if (req->kind == FetchKind::CloudConfig) {
            JsonDocument cfgDoc;
            const HttpResult r = http.GetJson(CloudFeed::ConfigUrl(req->cloudBase), cfgDoc,
                                              std::vector<std::pair<String, String>>{},
                                              CloudFeed::Headers(req->cloudKey, req->otaMem, req->usage, req->bootReason));
            if (r.success && r.statusCode >= 200 && r.statusCode < 300 &&
                CloudFeed::ParseConfig(cfgDoc, res->config)) {
                res->ok = true;
            } else {
                Serial.printf("[cloud] config fetch failed: HTTP %d %s\n",
                              r.statusCode, r.errorMessage.c_str());
            }
            if (!r.success && r.statusCode <= 0)
                fetchHardFailures++;
            delete req;
            if (xQueueSend(fetchResultQueue, &res, 0) != pdTRUE)
                delete res;
            continue;
        }

        // Weather crop (docs/wx-device.md, WD5): a binary GET into the loop's landing buffer, on this same
        // task and keep-alive connection. One in flight at most, so the loop never reads the buffer mid-write.
        // kShips, not a stored key: with it false this branch is compiled out, and the image holds no /wx path at all.
        if (wxlayerswitch::kShips && req->kind == FetchKind::Weather) {
            std::vector<std::pair<String, String>> hdrs = CloudFeed::Headers(req->cloudKey);
            if (!req->wxIfNoneMatch.isEmpty()) hdrs.push_back({ "If-None-Match", req->wxIfNoneMatch });
            size_t len = 0;
            String etag, maxAge;
            const HttpResult r = http.GetBytes(
                CloudFeed::WeatherUrl(req->cloudBase, "cref"),
                { { "lat", wireloc::Center(req->lat) },   // 2 dp on the wire, as WxQuery() assumes
                  { "lon", wireloc::Center(req->lon) },
                  { "r", String((int)lround(req->rangeKm)) } },
                hdrs, req->wxBuf, wxcrop::kMaxBytes, len, etag, maxAge);
            res->ok = r.success;
            res->wxStatus = r.statusCode;
            res->wxLen = len;
            res->wxClaimed = r.bodyBytes;
            res->wxEtag = etag;
            res->wxMaxAge = maxAge;
            res->wxAsked = req->wxAsked;
            res->wxSeq = req->wxSeq;
            if (!r.success && r.statusCode <= 0)
                fetchHardFailures++;
            delete req;
            if (xQueueSend(fetchResultQueue, &res, 0) != pdTRUE)
                delete res;
            continue;
        }

        // THE MAP FETCH BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
        // The map package (step A): a binary GET into the loop's landing buffer, on this task and connection, like the
        // weather crop. lat/lon go through the wire's own 2-dp rounding and nothing else (CA13); the rest is
        // mapquery's string, sent as built. No If-None-Match: the package is held in RAM only, so there is no ETag to
        // revalidate. THE GATE RUNS HERE (maplayer::Load: the CRC and format section 8), so the loop never spends a
        // CRC over a package on a frame; any 200 that is not a whole body the gate accepts is Refused (CA8).
        if (req->kind == FetchKind::Basemap) {
            std::vector<std::pair<String, String>> params = { { "lat", wireloc::Center(req->lat) },
                                                              { "lon", wireloc::Center(req->lon) } };
            params.insert(params.end(), req->mapParams.begin(), req->mapParams.end());
            size_t len = 0;
            String etag, maxAge;   // GetBytes fills them; the map reads neither
            const HttpResult r = http.GetBytes(CloudFeed::BasemapUrl(req->cloudBase), params,
                                               CloudFeed::Headers(req->cloudKey), req->mapBuf, req->mapCap, len, etag,
                                               maxAge);
            res->ok = r.success;
            res->mapStatus = r.statusCode;
            res->mapLen = len;
            res->mapClaimed = r.bodyBytes;
            res->mapRetryAfter = r.retryAfter;
            res->mapSeq = req->mapSeq;
            if (r.statusCode == 200) {
                // Only a WHOLE body reaches the gate. One over the cap, short or stalled is refused unread, and its log
                // line says that (kMapWhyUnread) rather than a format reason the gate never gave.
                const bool whole = r.success && len > 0 && len == r.bodyBytes;
                if (whole) {
                    const maplayer::Verdict v = maplayer::Load(req->mapBuf, len, &res->mapPkg);
                    res->mapGate = v.accepted ? mappolicy::Gate::Passed : mappolicy::Gate::Refused;
                    res->mapWhy = (uint8_t)v.why;
                } else {
                    res->mapGate = mappolicy::Gate::Refused;
                    res->mapWhy = kMapWhyUnread;
                }
            }
            if (!r.success && r.statusCode <= 0)
                fetchHardFailures++;
            delete req;
            if (xQueueSend(fetchResultQueue, &res, 0) != pdTRUE)
                delete res;
            continue;
        }
#endif
        // THE MAP FETCH END

        // Airport-overlay fetch (/api/v1/blipscope/airports): same one-off GET pattern as the
        // config fetch above. The reply is server-capped (<= 60 rows, ~2 KB),
        // so the streaming decode stays trivial on the C3-class heap.
        if (req->kind == FetchKind::Airports) {
            JsonDocument aptDoc;
            const HttpResult r = http.GetJson(
                CloudFeed::AirportsUrl(req->cloudBase), aptDoc,
                { { "lat", wireloc::Center(req->lat) },   // 2 dp on the wire (WireLocation.h)
                  { "lon", wireloc::Center(req->lon) },
                  { "r", String((int)lround(req->rangeKm)) } },
                CloudFeed::Headers(req->cloudKey));
            if (r.success && r.statusCode >= 200 && r.statusCode < 300 &&
                CloudFeed::ParseAirports(aptDoc, res->airports)) {
                res->ok = true;
            } else {
                Serial.printf("[cloud] airports fetch failed: HTTP %d %s\n",
                              r.statusCode, r.errorMessage.c_str());
            }
            if (!r.success && r.statusCode <= 0)
                fetchHardFailures++;
            delete req;
            if (xQueueSend(fetchResultQueue, &res, 0) != pdTRUE)
                delete res;
            continue;
        }
#endif

        // GET + decode the feed straight from the socket (GetJson streams when possible
        // so the raw body and the parsed document aren't both held at once -- that peak
        // is what starved the heap). The user's local receiver (no params/auth), the
        // Blipscope Cloud proxy (tiny pre-clipped payload), or the OpenSky API bounded
        // to the scan box; all share the one HTTP client.
        JsonDocument doc;
        HttpResult result;
        if (req->local) {
            // Pull only the fields ParseLocalAircraft reads, so a large aircraft.json (many
            // aircraft, ~20 fields each) never fully materializes in the parsed document. The
            // [0] template applies to every element of the "aircraft" array; at the top level only
            // "now" is kept, the picture's own time (EmergencyCode.h), and the rest is dropped.
            JsonDocument filter;
            filter["now"] = true;
            for (const char* k : { "hex", "flight", "lat", "lon", "alt_baro", "alt_geom",
                                   "gs", "track", "true_heading", "mag_heading", "baro_rate",
                                   "geom_rate", "category", "squawk", "type", "seen_pos" })
                filter["aircraft"][0][k] = true;
            result = http.GetJson(req->url, doc, filter);
        }
#ifdef FEATURE_CLOUD_FEED
        else if (req->cloud) {
            // /api/v1/blipscope/blips: the proxy quantizes to its cache tile/bucket, clips,
            // sorts by distance, and caps server-side. Ask for 40 (up from 25) so a
            // wide radius over a busy area fills most of the scope instead of
            // clustering the nearest 25 in the centre. NOT the full MAX_AIRCRAFT
            // (60): each tracked contact carries a 60-point trail + enrichment, and
            // requesting 60 dropped the largest contiguous heap block toward the TLS
            // floor (~28 KB), starving handshakes (hardFail + DATA STALE observed).
            // 40 keeps a comfortable margin while covering the useful picture.
            //
            // CONFIRMED 2026-08-02 against a tile that actually saturates it (LA
            // basin, count pinned at 40 for 14 min): largest contiguous block held
            // at 52,212 B with allocFail=0 -- the heap headroom this bound exists
            // to protect is intact at 40 -- which is the bound that matters here,
            // since this limit exists for heap and not for frame time.
            // (An earlier version of this note also claimed 40 contacts render
            // cheaper than 25. That was a measurement artefact and is retracted;
            // see FRAME_P95_BUDGET_MS. The heap result above is unaffected -- it
            // was taken on the cloud build with the feed genuinely saturated.)
            constexpr int BLIPS_LIMIT = 40;
            static_assert(BLIPS_LIMIT <= (int)MAX_AIRCRAFT, "blips limit must fit the tracked cap");
            result = http.GetJson(
                CloudFeed::BlipsUrl(req->cloudBase), doc,
                { { "lat", wireloc::Center(req->lat) },   // 2 dp; same Worker tile (WireLocation.h)
                  { "lon", wireloc::Center(req->lon) },
                  { "r", String((int)lround(req->rangeKm)) },
                  { "limit", String(BLIPS_LIMIT) } },
                CloudFeed::Headers(req->cloudKey, req->otaMem, req->usage, req->bootReason),
                /*wantServedTime=*/true);   // the picture's age is judged by the server's time (PictureAge.h)
        }
#endif
        else {
            std::vector<std::pair<String, String>> headers = {};
            if (!req->token.isEmpty()) headers.push_back({ "Authorization", "Bearer " + req->token });

            // The box from the ROUNDED centre, widened one rounding step and rounded
            // outward to 2 dp (WireLocation.h); the reply is clipped back to the TRUE
            // box below, so the picture is what the 6-dp box used to return.
            const wireloc::Box bx = wireloc::OpenSkyBox(req->lat, req->lon, req->radLat, req->radLon);
            result = http.GetJson(
                "https://opensky-network.org/api/states/all",
                doc,
                {
                  {"lamin", wireloc::Fmt2(bx.lamin)},
                  {"lamax", wireloc::Fmt2(bx.lamax)},
                  {"lomin", wireloc::Fmt2(bx.lomin)},
                  {"lomax", wireloc::Fmt2(bx.lomax)},
                  // category (state vector index 17) is omitted from the default
                  // response; without extended=1 the array stops at index 16 and the
                  // Category info line is always blank
                  {"extended", "1"}
                },
                headers
            );
        }

        const char* sourceName = req->local ? "Local ADS-B" : "OpenSky";
        bool isOpenSky = !req->local;
#ifdef FEATURE_CLOUD_FEED
        if (req->cloud) { sourceName = "Blipscope Cloud"; isOpenSky = false; }
#endif
        if (!result.success) {
            Serial.printf("[WARN] %s request failed: %s\n", sourceName, result.errorMessage.c_str());
        } else if (result.statusCode < 200 || result.statusCode >= 300) {
            // A JSON-bodied error page (OpenSky 401/429/5xx, a proxy, a captive
            // portal) parses fine but is NOT "zero aircraft in the box": treating
            // it as data would wipe every tracked contact, then re-fire alerts and
            // inflate the logbook when the feed recovers. Keep the last picture.
            // The cloud proxy's fast 503s ("warming": it is filling its cache in
            // the background) land here too -- the next poll hits the warm tile.
            Serial.printf("[WARN] %s returned HTTP %d; keeping current picture\n", sourceName, result.statusCode);
            // 401/403 means the cached bearer token is bad (expired server-side);
            // flag it so the loop drops the cache and the next cycle re-auths.
            // (OpenSky only: a cloud 401 is a key mismatch -- retrying can't fix it,
            // and it must not invalidate the unrelated OpenSky token cache.)
            const bool rejected = (result.statusCode == 401 || result.statusCode == 403);
            res->authFailed = isOpenSky && rejected;
#ifdef FEATURE_CLOUD_FEED
            // The cloud counterpart, and it is a DIFFERENT KIND of problem: retrying
            // cannot fix it, so unlike every other failure in this branch it will not
            // clear on its own. Recorded here and debounced on the loop task.
            //
            // ONLY 401/403. Not !result.success (a network drop), not 5xx, not the
            // proxy's fast 503 "warming" -- all of those land in this same branch and
            // all of them recover by themselves. Latching on any of them would put a
            // "needs re-verifying" message on a board that needs nothing, which is
            // worse than saying nothing at all.
            if (req->cloud) res->cloudAuthRejected = rejected;
#endif
        }
#ifdef FEATURE_CLOUD_FEED
        else if (req->cloud) {
            res->servedEpoch = result.servedEpoch;
            res->servedAtMs = result.servedAtMs;
            const long pictureNow = pictureage::NowFor(result.servedEpoch, millis() - result.servedAtMs,
                                                       (long)time(nullptr));
            if (CloudFeed::ParseBlips(doc, res->aircraft, res->dataEpoch, pictureNow))
                res->ok = true;
            else // schema-version mismatch or malformed body: never wipe the picture over it
                Serial.println("[WARN] Blipscope Cloud: blips schema mismatch; keeping current picture");
            res->pictureMark = (uint32_t)res->dataEpoch;
        }
#endif
        else if (req->local) {
            // dump1090/readsb returns objects under "aircraft"; convert each and
            // clip to the scan box ourselves (OpenSky does this server-side, but a
            // local receiver reports everything it hears).
            for (JsonVariantConst entry : doc["aircraft"].as<JsonArrayConst>()) {
                Aircraft ac;
                if (!JsonParser::ParseLocalAircraft(entry, ac))
                    continue;
                if (!wireloc::InTrueBox(ac.latitude, ac.longitude, req->lat, req->lon, req->radLat, req->radLon))
                    continue;
                res->aircraft.push_back(ac);
            }
            res->ok = true;
            // Seconds with one decimal, and this source is polled once a second: tenths tell two answers apart.
            res->pictureMark = (uint32_t)(uint64_t)(doc["now"].as<double>() * 10.0);
        } else {
            res->aircraft = JsonParser::ParseArray<Aircraft>(doc["states"]);
            // The query box was widened by a rounding step (coarse on the wire); clip
            // back to the TRUE box, the same clip the local feed uses above.
            auto& v = res->aircraft;
            v.erase(std::remove_if(v.begin(), v.end(), [&](const Aircraft& ac) {
                        return !wireloc::InTrueBox(ac.latitude, ac.longitude, req->lat, req->lon,
                                                   req->radLat, req->radLon);
                    }), v.end());
            res->ok = true;
            res->pictureMark = doc["time"].as<uint32_t>();
            if (req->token.isEmpty()) res->emergencyNeeds = emergencycode::ANSWERS_NEEDED_OPENSKY_ANON;
        }

        // Cap to the nearest N to the device (BOTH sources) so a busy feed can't flood RAM or the
        // render loop. nth_element partitions in O(n) -- cheaper than a full sort, and we only need
        // "the closest N", not them ordered. Distance is a cheap planar metric (longitude scaled by
        // cos(lat)); exact great-circle isn't needed to rank neighbours.
        // Before the cut: what the feed actually sent us. See FetchResult.
        res->receivedCount = res->aircraft.size();
        res->bodyBytes = result.bodyBytes;
        res->parseMs = result.parseMs;
        res->requestMs = result.requestMs;
        res->cacheState = result.cacheState;
        res->upstream = result.upstream;

        if (res->ok && res->aircraft.size() > MAX_AIRCRAFT) {
            const double clat = cos(req->lat * DEG_TO_RAD);
            std::nth_element(res->aircraft.begin(), res->aircraft.begin() + MAX_AIRCRAFT,
                             res->aircraft.end(), [&](const Aircraft& a, const Aircraft& b) {
                const double ax = (a.longitude - req->lon) * clat, ay = a.latitude - req->lat;
                const double bx = (b.longitude - req->lon) * clat, by = b.latitude - req->lat;
                return (ax * ax + ay * ay) < (bx * bx + by * by);
            });
            res->aircraft.resize(MAX_AIRCRAFT);
        }

        // Heap health check right after the decode -- the cycle's low point, the same
        // pressure TLS handshakes and the config web server fight for. Stay silent when
        // healthy; warn only when a handshake-sized block can no longer be served --
        // the early sign we're sliding back toward the TLS / config-page failures this
        // all fixed. This used to test largest against a fixed floor, which on this
        // board never once became true in 54 h (#163); largest is still PRINTED so the
        // plateau stays visible, but it no longer decides anything.
        if (const uint32_t largest = ESP.getMaxAllocHeap(); !heaphealth::CanHandshake())
            Serial.printf("[fetch] LOW HEAP after %s: free=%u largest=%u aircraft=%u\n",
                          sourceName, (unsigned)ESP.getFreeHeap(), (unsigned)largest, (unsigned)res->aircraft.size());

        delete req;

        if (!result.success && result.statusCode <= 0)
            fetchHardFailures++; // hard network class; an upstream 503 is not counted

#if defined(SOAK_TEST) || defined(FETCH_TRACE)
        Serial.printf("[fetch] task: done ok=%d http=%d reuse=%d in %lums\n",
                      (int)res->ok, result.statusCode, (int)result.reusedConnection,
                      millis() - soakReqStartMs);
#endif

        // hand the result back; the loop consumed the previous one before requesting
        // again, so the depth-1 queue always has room
        if (xQueueSend(fetchResultQueue, &res, 0) != pdTRUE)
            delete res; // unreachable in practice; just don't leak if it ever happens
    }
}

void AircraftManager::RequestFetch()
{
    const unsigned long now = millis();
    if (pictureAskedMs == 0) pictureAskedMs = now ? now : 1;   // rule 7's clock (docs/no-first-picture.md)

    FetchRequest* req = new FetchRequest();
    req->lat = lat; req->lon = lon; req->radLat = radLat; req->radLon = radLon;
    req->local = useLocalSource;

#ifdef FEATURE_CLOUD_FEED
    if (useCloudSource) {
        // Proxy fetch: no token dance, just the snapshot of base/key/radius. Skip
        // if no base URL resolved (no build flag and no config value) -- an
        // unconfigured device must never open a socket.
        if (cloudUrl.isEmpty()) {
            delete req;
            return;
        }
        req->cloud = true;
        req->cloudBase = cloudUrl;
        req->cloudKey = cloudKey;
        req->rangeKm = rangeKmCfg;
        req->place = placeSeq;
        req->otaMem = TakeOtaMemReport(); // "" unless an OTA happened; clears on read
        req->bootReason = TakeBootReasonReport(); // one-shot per boot
        req->usage  = usageStore.Take(millis()); // "" unless an hour has passed
        // Digits and commas only (UsageReport.h), so it is safe on serial -- and the bench reads SC6 from it.
        if (req->usage.length()) Serial.printf("[usage] report %s\n", req->usage.c_str());
    } else
#endif
    if (useLocalSource) {
        // local receiver: no auth, no token lookup. Skip entirely if no URL is set
        // yet (local selected but the field left blank) rather than GET an empty URL.
        if (localUrl.isEmpty()) {
            delete req;
            return;
        }
        req->url = localUrl;
    } else {
        // Token lookup is normally instant (cached); it only blocks the loop on the rare
        // ~29-minute refresh, so it stays here rather than racing the fetch task's client.
        req->token = authHandler.GetValidToken(
            configServer.GetStoredString("opensky-id"),
            configServer.GetStoredString("opensky-secret")
        );
    }

    if (xQueueSend(fetchRequestQueue, &req, 0) == pdTRUE) {
        fetchInFlight = true;
    } else {
        // "Shouldn't happen: we only request when !fetchInFlight" was the old
        // comment here, and it may well be true -- but it was never observable.
        // The feed poll self-heals (the next interval retries), so this line is
        // for diagnosis, not recovery.
        Serial.println("[feed] fetch request DROPPED: queue full");
        delete req;
    }
}

#ifdef FEATURE_CLOUD_FEED
bool AircraftManager::RequestCloudConfig()
{
    if (cloudUrl.isEmpty())
        return false;
    FetchRequest* req = new FetchRequest();
    req->kind = FetchKind::CloudConfig;
    req->cloudBase = cloudUrl;
    req->cloudKey = cloudKey;
    // Whichever check-in is built first after an OTA carries the report; the
    // config fetch is normally it (boot runs it ahead of the first feed poll).
    req->otaMem = TakeOtaMemReport();
    req->bootReason = TakeBootReasonReport(); // one-shot; "" after the first check-in
    // NOT req->usage. The config fetch runs at boot and on every config reload,
    // which is exactly when a bench session reloads it repeatedly -- and the
    // usage take COMMITS its delta, so a report riding this request would be
    // taken (and its counts consumed) at a moment that has nothing to do with
    // the hourly cadence. The feed poll is the periodic carrier; this one is not.
    if (xQueueSend(fetchRequestQueue, &req, 0) == pdTRUE) {
        fetchInFlight = true;
        return true;
    }
    // A drop here used to be COMPLETELY SILENT, which is why the 2026-08-02
    // bench observation could not be diagnosed: config and airport refetches
    // both stopped landing for 10+ min after repeated config saves, with no
    // evidence of where they went. Everything else on this path logs.
    Serial.println("[cloud] config request DROPPED: fetch queue full");
    delete req;
    return false;
}

bool AircraftManager::RequestCloudAirports()
{
    if (cloudUrl.isEmpty())
        return false;
    FetchRequest* req = new FetchRequest();
    req->kind = FetchKind::Airports;
    req->cloudBase = cloudUrl;
    req->cloudKey = cloudKey;
    // The configured radar radius, not the current zoom: one fetch covers
    // every zoom level, and DrawAirports culls to the visible scan box.
    req->lat = lat;
    req->lon = lon;
    req->rangeKm = rangeKmCfg;
    if (xQueueSend(fetchRequestQueue, &req, 0) == pdTRUE) {
        fetchInFlight = true;
        return true;
    }
    Serial.println("[cloud] airports request DROPPED: fetch queue full");
    delete req;
    return false;
}

// ---- Weather under the planes (docs/wx-device.md, WD5) -------------------------------------------------

bool AircraftManager::WxEnabled() const
{
    return wxlayerswitch::kShips && wxLayerEnabled && wxBuffersOk && useCloudSource && !cloudUrl.isEmpty();
}

// The query exactly as the request carries it: lat/lon through the wire's own rounding (wireloc::Center ==
// Fmt2(Round2(v))) and r as lround of the CONFIGURED range, like the airports fetch -- one crop serves every
// zoom level (WD2 graded the layer at zoom x1, x0.6 and x0.3 of the crop's own r).
wxpolicy::Query AircraftManager::WxQuery() const
{
    wxpolicy::Query q;
    q.lat100 = (int32_t)lround(wireloc::Round2(lat) * 100.0);
    q.lon100 = (int32_t)lround(wireloc::Round2(lon) * 100.0);
    q.rKm = (int32_t)lround(rangeKmCfg);
    return q;
}

bool AircraftManager::AllocateWeatherBuffers()
{
#ifndef WX_LAYER_SHIPS
    return false;   // compiled out with the switch: its log strings would otherwise stay in the image
#else
    if (wxBuffersOk) return true;
    if (wxAllocTried) return false;   // a failed allocation leaves the layer off; not retried on every save
    wxAllocTried = true;
    const size_t px = (size_t)SCREEN_SIZE * (size_t)SCREEN_SIZE;
    struct Buf { const char* name; size_t bytes; uint8_t** p; };
    Buf bufs[] = { { "landing", wxcrop::kMaxBytes, &wxLanding }, { "held", wxcrop::kMaxBytes, &wxHeld },
                   { "cells", kWxCellsMax, &wxCells }, { "pixels", px, &wxPixels },
                   { "layer565", 2 * px, &wxLayer565 }, { "sweep", px, &wxSweepSlice },
                   { "spans", 4 * (size_t)SCREEN_SIZE, &wxSweepSpans } };   // the B1 fix: two int16 per row
    const uint32_t before = ESP.getFreePsram();
    size_t total = 0;
    for (Buf& b : bufs) {
        // PSRAM only: never a fallback to the internal heap, which the TLS handshake needs (CLAUDE.md).
        *b.p = (uint8_t*)heap_caps_malloc(b.bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        Serial.printf("[wx] alloc %s %u B: %s\n", b.name, (unsigned)b.bytes, *b.p ? "ok" : "FAILED");
        if (*b.p == nullptr) {
            for (Buf& f : bufs) { if (*f.p) { heap_caps_free(*f.p); *f.p = nullptr; } }   // all or none
            Serial.println("[wx] buffers FAILED: the layer stays off");
            return false;
        }
        total += b.bytes;
    }
    wxSprite.setBuffer(wxLayer565, SCREEN_SIZE, SCREEN_SIZE, 16);   // no allocation: the PSRAM buffer above
    memset(wxSweepSlice, 0, px);   // WD6: no pixel is in the wedge until Rasterise marks it
    wxBuffersOk = true;
    // WD5d reads this line: psram_free must fall by `total` within 1,024 B.
    Serial.printf("[wx] buffers: total %u B; psram_free %u -> %u\n", (unsigned)total, (unsigned)before,
                  (unsigned)ESP.getFreePsram());
#ifndef BLIPSCOPE_WEB_RENDERER
    // The kept marker shapes, after the layer's own buffers and not one of them: without them the layer is on and the
    // black edge is drawn as before. The website never has them: it records drawing calls and scales them up, where short
    // runs of pixels would look blocky.
    uint8_t* const kept = (uint8_t*)heap_caps_aligned_alloc(32, markershape::kTableBytes + markershape::kScratchBytes,
                                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    Serial.printf("[wx] kept markers %u B: %s\n", markershape::kTableBytes + markershape::kScratchBytes,
                  kept ? "ok" : "FAILED, the edge is drawn as before");
    if (kept) {
        memset(kept, 0, markershape::kTableBytes);   // every shape empty
        markerScratchPx = kept + markershape::kTableBytes;
        markershape::AttachScratch(markerScratch, markerScratchPx);   // the depth first: see MarkerShape.h
        markerShapes = (markershape::Shape*)kept;
    }
#endif
    return true;
#endif
}

bool AircraftManager::RequestWeather(unsigned long now)
{
    if (!WxEnabled()) return false;
    const wxpolicy::Query q = WxQuery();
    wxpolicy::OnQuery(wxState, q);    // (d) a location or range change drops the held crop and its ETag
    FetchRequest* req = new FetchRequest();
    req->kind = FetchKind::Weather;
    req->cloudBase = cloudUrl;
    req->cloudKey = cloudKey;
    req->lat = lat;
    req->lon = lon;
    req->rangeKm = rangeKmCfg;
    req->wxBuf = wxLanding;
    req->wxAsked = q;
    if (const char* inm = wxpolicy::IfNoneMatch(wxState, q)) req->wxIfNoneMatch = inm;
    // The attempt is recorded HERE, at the send, with the same `now` the loop just asked ShouldFetch with -- never
    // at the reply, whose later millis() underflowed against that `now` and fired 23 requests in 5 s on 2026-10-26
    // (docs/wx-device.md, WD5 addendum 6).
    const uint32_t seq = wxpolicy::OnSend(wxState, (uint32_t)now);
    req->wxSeq = seq;
    if (xQueueSend(fetchRequestQueue, &req, 0) == pdTRUE) {
        fetchInFlight = true;
        return true;
    }
    Serial.println("[wx] request DROPPED: fetch queue full");
    delete req;
    // Never sent: answered at once as a network failure, so it backs off rather than retrying every pass.
    wxpolicy::OnResponse(wxState, seq, q, -1, 0, false, 0, false, nullptr, nullptr, (uint32_t)millis());
    return false;
}

void AircraftManager::ConsumeWeather(int status, size_t len, size_t claimed, const String& etag, const String& maxAge,
                                     const wxpolicy::Query& asked, uint32_t seq)
{
    // Only a WHOLE body is a candidate: len == claimed. An over-cap reply arrives with len 0 and claimed > cap,
    // and is passed to the policy at its claimed size, so (b) refuses it for size rather than as an error.
    wxcrop::Header h;
    const bool whole = status == 200 && len > 0 && len == claimed;
    const bool valid = whole && wxcrop::Validate(wxLanding, len, &h) == wxcrop::Status::Ok;
    bool all14 = valid;
    if (valid)
        wxcrop::ForEachRun(wxLanding, len, [&](uint16_t, uint16_t, uint32_t, uint8_t code) {
            if (code != wxcrop::kCodeNoCoverage) all14 = false;
        });
    const uint32_t bytes = (uint32_t)(claimed > len ? claimed : len);
    const wxpolicy::Outcome o = wxpolicy::OnResponse(wxState, seq, asked, status, bytes, valid, valid ? h.frameEpoch : 0,
                                                     all14, etag.isEmpty() ? nullptr : etag.c_str(),
                                                     maxAge.isEmpty() ? nullptr : maxAge.c_str(),   // (h)
                                                     (uint32_t)millis());
    if (o == wxpolicy::Outcome::Replaced) {
        memcpy(wxHeld, wxLanding, len);
        wxHeldLen = len;
        wxNeedsRebuild = true;
    }
    // WD5t1: every 200's length and the first 6 bytes of its sha256, to match against the server's bytes for
    // the same query and frame.
    char sha[13] = "-";
    if (status == 200 && len > 0) {
        uint8_t d[32];
        mbedtls_sha256(wxLanding, len, d, 0);
        for (int i = 0; i < 6; ++i) snprintf(sha + i * 2, 3, "%02x", d[i]);
    }
    static const char* kOutcome[] = { "replaced", "not-modified", "kept", "error" };
    Serial.printf("[wx] status=%d len=%u claimed=%u sha=%s outcome=%s frame=%lu next=%lus\n", status, (unsigned)len,
                  (unsigned)claimed, sha, kOutcome[(int)o], (unsigned long)wxState.frameEpoch,
                  (unsigned long)(wxState.intervalMs / 1000));
}

// THE MAP FETCH BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
// ---- The map package (docs/blipscope-map-client-steps.md, step A) ---------------------------------------------------
// Held in RAM only (F8), so nothing here opens Preferences or writes anywhere (CA12), and no log line here prints a
// coordinate, an id, a hash or the boot's wait (CA13; test/host/check_map_fetch.py reads every print in these regions).

bool AircraftManager::MapEnabled() const
{
    // Step D (E3): the resolved map-layer setting is a term here, so the map off asks for nothing (ShouldFetch is passed
    // false) and draws nothing (DrawMapBase returns false: today's path, byte for byte).
    // The 480 gate: on a screen that is not the composite's size (blipscope-pro-s3-21) the map asks for nothing.
    return mapLayerOn && useCloudSource && !cloudUrl.isEmpty() && hasLocation && !mapAllocFailed && variant::MAP_LAYER;
}

// At every Initialise: the request for the stored config and its key. A key that differs from the last drops the held
// package and asks at once (CA10); the boot's first key is not a change. F6 is decided once, at the first call: a boot
// after the nightly reboot, the network watchdog's, or an update waits its spread before its first request (CA9).
void AircraftManager::MapConfigure(double distance, double kmPerUnit)
{
    mapquery::Build(distance, kmPerUnit, zoomLadder, zoomIdx, &mapReq);
    mappolicy::Key k;
    k.lat100 = (int32_t)lround(wireloc::Round2(lat) * 100.0);   // the wire's own rounding, as the request sends it
    k.lon100 = (int32_t)lround(wireloc::Round2(lon) * 100.0);
    static_assert(sizeof k.params == sizeof mapReq.params, "the key holds the whole parameter string");
    memcpy(k.params, mapReq.params, sizeof k.params);
    if (mappolicy::OnQuery(mapState, k)) {
        mapHeldLen = 0;               // the package belongs to the old view: dropped, not drawn (CA10)
        mapPkg = bmpk::Package();
        mapAllocFailed = false;       // a new config earns a new allocation attempt
        // THE MAP DRAW BEGIN
        mapcompose::Forget(mapDraw);  // ...and so do the draw's buffers: one reset, one flag (Q-MC14, Q-MW3)
        ++mapPkgSeq;
        // THE MAP DRAW END
    }
    if (!mapBegun) {
        mapBegun = true;
        // Both readers are cached for the boot; BootFollowsUpdate must run before the first check-in clears the
        // record it reads, and the first Initialise is before any request is built.
        const bool waits = mappolicy::Spreads(ConsumeDeferredRebootCause(), BootFollowsUpdate());
        mappolicy::Begin(mapState, waits, mappolicy::SpreadS(DeviceIdentity::LeaderboardId().c_str()),
                         (uint32_t)millis());
    }
}

// r=, eps=, layers=[, levels=] as name/value pairs, split from mapquery's string so the wire carries it byte for byte.
static std::vector<std::pair<String, String>> MapParamPairs(const char* params)
{
    std::vector<std::pair<String, String>> out;
    const String s(params);
    int at = 0;
    while (at < (int)s.length()) {
        int amp = s.indexOf('&', at);
        if (amp < 0) amp = (int)s.length();
        const int eq = s.indexOf('=', at);
        if (eq > at && eq < amp) out.push_back({ s.substring(at, eq), s.substring(eq + 1, amp) });
        at = amp + 1;
    }
    return out;
}

bool AircraftManager::RequestBasemap(unsigned long now)
{
    // THE MAP BENCH BEGIN
#ifdef MAP_BENCH
    (void)now;
    return false;   // the bench's packages are built in: nothing is ever fetched
#endif
    // THE MAP BENCH END
    if (!MapEnabled()) return false;
    // The landing buffer: PSRAM only, never the internal heap a TLS handshake needs (CLAUDE.md). Allocated at the cap
    // of the request about to go out, and again only when a later request needs more. Nothing is held and nothing is in
    // flight here (MapPolicy asks for nothing while a package is held; fetchInFlight gates this call), so the old
    // buffer has no reader. A failed allocation leaves the map off until the next config change.
    if (mapLandingCap < mapReq.capBytes) {
        if (mapLanding != nullptr) heap_caps_free(mapLanding);
        mapLandingCap = 0;
        mapLanding = (uint8_t*)heap_caps_malloc(mapReq.capBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        Serial.printf("[map] alloc %u B: %s\n", (unsigned)mapReq.capBytes, mapLanding != nullptr ? "ok" : "FAILED");
        if (mapLanding == nullptr) {
            mapAllocFailed = true;
            return false;
        }
        mapLandingCap = mapReq.capBytes;
    }
    FetchRequest* req = new FetchRequest();
    req->kind = FetchKind::Basemap;
    req->cloudBase = cloudUrl;
    req->cloudKey = cloudKey;
    req->lat = lat;
    req->lon = lon;
    req->mapBuf = mapLanding;
    req->mapCap = mapReq.capBytes;
    req->mapParams = MapParamPairs(mapReq.params);
    // The attempt is recorded at the send, with the pass's own `now` (as WD5 addendum 6 records the weather's).
    const uint32_t seq = mappolicy::OnSend(mapState, (uint32_t)now);
    req->mapSeq = seq;
    if (xQueueSend(fetchRequestQueue, &req, 0) == pdTRUE) {
        fetchInFlight = true;
        return true;
    }
    Serial.println("[map] request DROPPED: fetch queue full");
    delete req;
    // Never sent: answered at once as a network failure, so it backs off rather than retrying every pass (CA7).
    mappolicy::OnResponse(mapState, seq, -1, nullptr, mappolicy::Gate::NotRun, (uint32_t)millis());
    return false;
}

void AircraftManager::ConsumeBasemap(int status, size_t len, size_t claimed, const String& retryAfter,
                                     mappolicy::Gate gate, uint8_t why, const bmpk::Package& pk, uint32_t seq)
{
    const mappolicy::Outcome o = mappolicy::OnResponse(mapState, seq, status,
                                                       retryAfter.isEmpty() ? nullptr : retryAfter.c_str(), gate,
                                                       (uint32_t)millis());
    if (o == mappolicy::Outcome::Accepted) {
        mapPkg = pk;
        mapHeldLen = len;
        // THE MAP DRAW BEGIN
        ++mapPkgSeq;   // a new package: the names reload and the map rebuilds (CB4 package)
        // THE MAP DRAW END
    }
    // One line per answer: the status, the size, what the gate said and why, what the policy made of it, and the wait it
    // set. A wait is printed only for the outcomes that set one; the boot's spread is never one of them (CA13).
    static const char* kOutcome[] = { "ignored", "dropped", "accepted", "wait", "retry-after-refused", "no-package",
                                      "refused", "credential", "error" };
    static const char* kGate[] = { "-", "passed", "refused" };
    const bool waits = o == mappolicy::Outcome::Wait || o == mappolicy::Outcome::RetryAfterRefused ||
                       o == mappolicy::Outcome::Refused || o == mappolicy::Outcome::Credential ||
                       o == mappolicy::Outcome::Error;
    char whyText[8] = "-";
    if (gate == mappolicy::Gate::Refused) {
        if (why == kMapWhyUnread) snprintf(whyText, sizeof whyText, "%s", "unread");
        else snprintf(whyText, sizeof whyText, "%u", (unsigned)why);
    }
    Serial.printf("[map] status=%d len=%u claimed=%u gate=%s why=%s outcome=%s next=%lus\n", status, (unsigned)len,
                  (unsigned)claimed, kGate[(int)gate], whyText, kOutcome[(int)o],
                  waits ? (unsigned long)mapState.lastWaitS : 0UL);
}
#endif
// THE MAP FETCH END

// Rebuilt only when its inputs change -- a new crop, the home, the zoom's view radii, the rotation, the look (WD2's
// inputs) -- so a steady frame is one sprite copy instead of a fill (Part B, B1).
bool AircraftManager::RebuildWeatherLayer()
{
    wxcrop::Header h;
    if (wxcrop::DecodeInto(wxHeld, wxHeldLen, wxCells, kWxCellsMax, &h) != wxcrop::Status::Ok) {
        Serial.println("[wx] rebuild: the held crop did not decode; the layer stays off");
        return false;
    }
    const unsigned long t0 = millis();
    // ProjectAt's inputs, exactly: the planes and the weather are one projection (WD1, WD2).
    wxlayer::View v;
    v.homeLat = lat;
    v.homeLon = lon;
    v.rLat = viewRadLat;
    v.rLon = viewRadLon;
    v.rotSin = rotSin;
    v.rotCos = rotCos;
    v.size = SCREEN_SIZE;
    wxlayer::Build(h, wxCells, v, wxPixels);
    wxSprite.fillScreen(0);
    for (int y = 0; y < SCREEN_SIZE; ++y)
        for (int x = 0; x < SCREEN_SIZE; ++x) {
            const uint32_t c = wxs2::Pixel888(wxPixels[(size_t)y * SCREEN_SIZE + x], x, y, wxLook);
            if (c != 0) wxSprite.drawPixel(x, y, c);   // RGB888 in; the sprite stores its own 16-bit format
        }
    wxBuiltLat = lat;
    wxBuiltLon = lon;
    wxBuiltRadLat = viewRadLat;
    wxBuiltRadLon = viewRadLon;
    wxBuiltRotSin = rotSin;
    wxBuiltRotCos = rotCos;
    wxBuiltLook = wxLook;
    wxSpriteReady = true;
    wxNeedsRebuild = false;
    // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    ++mapWxGen;   // the map's composite recomposes over the new layer, without a Build (CB5)
#endif
    // THE MAP DRAW END
    // B1 reads this: a rebuild is a one-frame spike, barred at 40 ms on the s3-128.
    Serial.printf("[wx] layer rebuilt in %lu ms (look %c)\n", millis() - t0, wxLook == wxs2::Look::A ? 'A' : 'B');
    return true;
}

bool AircraftManager::DrawWeatherUnder(BandCanvas& canvas)
{
    wxShowing = wxpolicy::Show::Nothing;
    // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    mapFrameDrawn = false;   // step C: nothing of the map is on this frame until DrawMapBase copies it
    mapFrameWx = false;
#endif
    // THE MAP DRAW END
    // THE MAP BENCH BEGIN
#ifdef MAP_BENCH
    if (mapBench.wxOff) return DrawMapBase(canvas, nullptr);   // P1: the weather forced off; the map alone, or the clear
#endif
    // THE MAP BENCH END
    // Only the radar scope itself: not the List, Stats or Follow faces, not under a card, not the no-location or
    // night-clock faces, which own their whole screen.
    if (!WxEnabled() || !IsRadarView() || !hasLocation || NightClockActive()) {
        // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
        return DrawMapBase(canvas, nullptr);   // no weather this frame: the map alone, else today's clear
#endif
        // THE MAP DRAW END
        return false;
    }
    const time_t now = time(nullptr);
    wxShowing = wxpolicy::WhatToShow(wxState, true, now > 1600000000, (uint32_t)now);
    if (wxShowing != wxpolicy::Show::Crop) {
        // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
        return DrawMapBase(canvas, nullptr);   // the weather shows nothing: the map alone, else today's clear
#endif
        // THE MAP DRAW END
        return false;
    }
    const bool stale = wxNeedsRebuild || !wxSpriteReady || wxBuiltLat != lat || wxBuiltLon != lon ||
                       wxBuiltRadLat != viewRadLat || wxBuiltRadLon != viewRadLon || wxBuiltRotSin != rotSin ||
                       wxBuiltRotCos != rotCos || wxBuiltLook != wxLook;
    if (stale && !RebuildWeatherLayer()) {
        wxShowing = wxpolicy::Show::Nothing;
        // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
        return DrawMapBase(canvas, nullptr);   // the layer did not rebuild: the map alone, else today's clear
#endif
        // THE MAP DRAW END
        return false;
    }
    // The B1 fix (docs/wx-device.md): one memcpy of the whole layer when the canvas is one band of the whole frame in
    // the layer's own format -- the guard DrawSweepOverWeather uses. Step C timed the sprite push at 6.82 ms against a
    // 5.15 ms memcpy of the same 115,200 B. Anything else pushes the sprite, as before.
    // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    if (DrawMapBase(canvas, (const uint16_t*)(const void*)wxLayer565)) return true;   // this weather over the map
#endif
    // THE MAP DRAW END
    LGFX_Sprite& sp = canvas.sprite();
    uint8_t* const dst = (uint8_t*)sp.getBuffer();
    const bool flat = canvas.offsetY() == 0 && sp.width() == SCREEN_SIZE && sp.height() == SCREEN_SIZE &&
                      sp.getColorDepth() == 16 && dst != nullptr && wxLayer565 != nullptr;
#ifdef WX_LOOK_AB
    if (flat && layerCopyCheck < 0) CheckLayerCopy(sp, dst);   // F1, once: the memcpy against the push it replaces
#endif
    if (flat) memcpy(dst, wxLayer565, (size_t)SCREEN_SIZE * SCREEN_SIZE * 2);
    else wxSprite.pushSprite(&sp, 0, -canvas.offsetY());
    return true;
}

// P5 1b (REG-1b-main): ONE table of the wedge's colours for both sweep blends, DrawSweepOverWeather's and
// DrawSweepOverMap's. wxsweeplut::For rebuilds it only when the look's percent changes; each blend is byte-identical to
// its per-pixel reference (test/host/test_p5_blend.cpp: W5c for the weather's, W5d for the map's). Loop task only.
static wxsweeplut::Table sweepLut;

// THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
// The base draw with the map (docs/blipscope-map-client-steps.md, step B, the wiring). On the radar scope with a held
// package, the composer's buffer -- the map with its names, and `wx` over it when the weather shows -- replaces the
// clear in one memcpy. False leaves today's path to run, byte for byte. Rebuilds happen here on the loop task, at the
// next shown radar frame, as the weather layer's do, and never per frame (CB4).
bool AircraftManager::DrawMapBase(BandCanvas& canvas, const uint16_t* wx)
{
    // THE MAP BENCH BEGIN
#ifdef MAP_BENCH
    if (mapBench.mapOff) return false;   // P1 and P2: an "off" tick
    if (mapHeldLen == 0 && mapBench.which >= 0) MapBenchAccept(mapBench.which);   // built in, never fetched
#endif
    // THE MAP BENCH END
    // D4 FORM B: no map in a view over 100 mi (the ring and its label stay; the sweep then draws today's opaque wedge).
    if (!MapEnabled() || !IsRadarView() || !hasLocation || NightClockActive() || mapHeldLen == 0 ||
        !mapquery::MapDrawsInView(viewRadLat * 111.0)) return false;
    LGFX_Sprite& sp = canvas.sprite();
    uint8_t* const dst = (uint8_t*)sp.getBuffer();
    if (canvas.offsetY() != 0 || sp.width() != SCREEN_SIZE || sp.height() != SCREEN_SIZE || sp.getColorDepth() != 16 ||
        dst == nullptr)
        return false;   // DrawWeatherUnder's flat-canvas guard: one band of the whole frame, in the layer's format
    if (mapDraw.alloc == nullptr) mapcompose::Init(mapDraw, MapAlloc, MapFree);
    mapcompose::Key k;
    k.view.homeLat = lat;   // CD3: the weather layer's six fields, exactly (RebuildWeatherLayer)
    k.view.homeLon = lon;
    k.view.rLat = viewRadLat;
    k.view.rLon = viewRadLon;
    k.view.rotSin = rotSin;
    k.view.rotCos = rotCos;
    k.view.size = SCREEN_SIZE;
    // Q-MW4: Cap and Inner read the PHYSICAL radius in statute miles (1.609344 km each), whatever unit the rings print.
    k.radiusMi = (int)lround(viewRadLat * 111.0 / 1.609344);
    k.pkSeq = mapPkgSeq;
    k.airportsGen = mapAirportsGen;
    k.nFixed = mapplaces::RingLabels(viewRadiusDisplay, rangeUnit.c_str(), k.fixed);
    k.nFixed += mapplaces::Cardinals(radarUpDeg, k.fixed + k.nFixed);
    k.fixed[k.nFixed++] = mapplaces::IndicatorRow();
    // Step D: the two settings a rebuild reads; a change rebuilds exactly once (Same() compares them)
    k.names = mapNamesOn;
    k.terrainDrawn = mapShade.drawn;
    k.terrainGain = mapShade.gain;
    k.terrainMid = mapShade.mid;
    mapcompose::Inputs in;
    in.build = &maplayer::Build;
    in.airports = &AircraftManager::MapAirportBoxes;
    in.ctx = this;
    in.askedMm = mapReq.rvMm;
    // THE MAP BENCH BEGIN
#ifdef MAP_BENCH
    in.clock = []() -> uint32_t { return (uint32_t)micros(); };   // CF5: Build times its passes
    if (mapBench.phase == 0 && !mapDraw.allocated && !mapDraw.refused) {
        // CBF4: the first allocation, bracketed in this pass by the PSRAM and internal free sizes.
        const uint32_t ps0 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        const uint32_t in0 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        const bool got = mapcompose::Allocate(mapDraw, mapPkg.maxVertices);
        const uint32_t ps1 = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
        const uint32_t in1 = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        Serial.printf("[map-bench] alloc vertices=%u price=%u psram_free %u -> %u internal %u -> %u%s\n",
                      (unsigned)mapPkg.maxVertices, (unsigned)mapcompose::Price(mapPkg.maxVertices), (unsigned)ps0,
                      (unsigned)ps1, (unsigned)in0, (unsigned)in1, got ? "" : " REFUSED");
    }
#endif
    // THE MAP BENCH END
    const bool rebuild = mapcompose::Stale(mapDraw, k);
    const bool wasRefused = mapDraw.refused;
    const unsigned long t0 = millis();
    const uint16_t* b = mapcompose::Frame(mapDraw, &mapPkg, k, wx, mapWxGen, in);
    if (mapDraw.refused && !wasRefused) {
        mapAllocFailed = true;   // Q-MW3: one flag; the next config change clears it, and Forget the refusal
        Serial.println("[map] draw: buffers refused");
    } else if (rebuild && mapDraw.attempted) {
        Serial.printf("[map] draw: rebuilt in %lu ms, %d label(s)%s\n", millis() - t0, mapDraw.nPlaced,
                      mapDraw.ready ? "" : ", Build refused the package");
    }
    if (b == nullptr) return false;
    // The 480 gate's second guard: wherever the map is on, the screen IS the composite's size, so the copy below
    // never reads past it. The implication form: a plain static_assert here would fire on 480, where MapEnabled is off.
    static_assert(!variant::MAP_LAYER || SCREEN_SIZE == mapcompose::kSize,
                  "the map copies SCREEN_SIZE^2 pixels from a mapcompose::kSize composite");
    memcpy(dst, b, (size_t)SCREEN_SIZE * SCREEN_SIZE * 2);
    mapFrameDrawn = true;          // step C's gate: the background is the map's composite, copied this frame
    mapFrameWx = wx != nullptr;    // and it carries this frame's weather layer only when one was passed
    return true;
}

// The airports DrawAirports draws at this view, as the names' obstacles: its list, its filters and its cull, held
// equal to DrawAirports' own lines by CD7 (check_map_draw.py), then the one box rule (mapplaces::AirportObstacles,
// radarbox::Airport). Every airport is counted, so more than the buffer holds refuses the names (CB11).
int AircraftManager::MapAirportBoxes(void* ctx, mapplaces::Box* out, int maxAirports)
{
    const AircraftManager& self = *static_cast<const AircraftManager*>(ctx);
    if (!self.displayAirports) return 0;   // no airports drawn: none to avoid
    const double& lat = self.lat;          // DrawAirports' own names, so its lines can be held here as written
    const double& lon = self.lon;
    const double& viewRadLat = self.viewRadLat;
    const double& viewRadLon = self.viewRadLon;
    int n = 0;
    const auto add = [&](float apLat, float apLon, const char* code) {
        if (fabsf(apLat - (float)lat) > (float)viewRadLat ||   // CD7: DrawAirports' VIEW box
            fabsf(apLon - (float)lon) > (float)viewRadLon)
            return;
        if (n < maxAirports) {
            auto [x, y] = self.ProjectCoordinateToScreen(apLat, apLon);
            mapplaces::AirportObstacles(x, y, code, &out[2 * n]);
        }
        ++n;
    };
#ifdef FEATURE_CLOUD_FEED
    const AirportsMin& airportsMin = self.airportsMin;
    const std::vector<CloudFeed::CloudAirport>& cloudAirports = self.cloudAirports;
    if (!cloudAirports.empty()) {
        const bool wide = viewRadLat > 0.55f;   // CD7: DrawAirports' strip threshold
        for (const CloudFeed::CloudAirport& ap : cloudAirports) {
            if (airportsMin == AirportsMin::LargeOnly && ap.kind != 'L')
                continue;
            if (airportsMin == AirportsMin::MedLarge && ap.kind == 'S')
                continue;
            if (airportsMin == AirportsMin::All && wide && ap.kind == 'S')
                continue;
            add(ap.lat, ap.lon, ap.code);
        }
        return n;
    }
#endif
    for (size_t i = 0; i < AIRPORT_COUNT; ++i) {
        const Airport& ap = AIRPORTS[i];
        add(ap.lat, ap.lon, ap.code);
    }
    return n;
}

void* AircraftManager::MapAlloc(size_t bytes)
{
    return heap_caps_aligned_alloc(8, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);   // CD5: PSRAM, the price's premise
}

void AircraftManager::MapFree(void* p) { heap_caps_free(p); }

// Step C (docs/blipscope-map-client-steps.md, "Step C: the wedge's green added to the map"; S7): the sweep over a
// frame whose background DrawMapBase copied. A SECOND PATH beside DrawSweepOverWeather's, so it re-establishes the
// four things that gate establishes before it blends: the background is known (mapFrameDrawn, set only after the
// copy and cleared at every frame's clear); the codes match the pixels (wxPixels only when the composite was built
// from this frame's weather layer, mapFrameWx; 0 for the map alone, never a stale crop's); the slice is clean
// (zeroed when mapcompose allocates it, cleared by the blend); and the sprite's format (the same check). False
// draws today's opaque wedge.
bool AircraftManager::DrawSweepOverMap(BandCanvas& canvas, int cx, int cy, int radius, float angle)
{
    if (!mapDraw.allocated || mapDraw.slice == nullptr || mapDraw.spans == nullptr) return false;
    LGFX_Sprite& sp = canvas.sprite();
    if (canvas.offsetY() != 0 || sp.width() != SCREEN_SIZE || sp.height() != SCREEN_SIZE || sp.getColorDepth() != 16)
        return false;
    uint16_t* const px = (uint16_t*)sp.getBuffer();
    if (px == nullptr) return false;
    int y0 = 0, y1 = -1;
#ifdef WX_LOOK_AB
    const uint32_t tRaster = micros();   // the bench's three parts, as the weather's sweep times them
#endif
    int16_t* const rowLo = mapDraw.spans;
    int16_t* const rowHi = rowLo + SCREEN_SIZE;
    wxsweep::Rasterise(cx, cy, radius, angle, mapDraw.slice, SCREEN_SIZE, SCREEN_SIZE, &y0, &y1, rowLo, rowHi);
#ifdef WX_LOOK_AB
    const uint32_t tBlend = micros();
#endif
    const bool withWx = mapFrameWx && wxBuffersOk && wxPixels != nullptr;
    // The sprite stores LovyanGFX's swap565_t: logical RGB565 byte-swapped, so swap in and out. P5 1b: the colours
    // from the shared table (include/MapSweep.h, the Table overload).
    const uint32_t blended = mapsweep::Blend(
        wxsweeplut::For(sweepLut, wxs2::Percent(wxLook)), mapDraw.slice, SCREEN_SIZE, y0, y1, rowLo, rowHi,
        [&](int x, int y, uint16_t v) { px[(size_t)y * SCREEN_SIZE + x] = __builtin_bswap16(v); },
        [&](int x, int y) -> uint16_t { return __builtin_bswap16(px[(size_t)y * SCREEN_SIZE + x]); },
        [&](int x, int y) -> uint8_t { return withWx ? wxPixels[(size_t)y * SCREEN_SIZE + x] : 0; });
#ifdef WX_LOOK_AB
    const uint32_t tBeam = micros();
#endif
    DrawRadarSweepBeam(canvas, cx, cy, radius, angle);   // the beam and its head, as today
#ifdef WX_LOOK_AB
    RecordSweepParts(tBlend - tRaster, tBeam - tBlend, micros() - tBeam);
    for (int y = y0; y <= y1; ++y)
        if (rowHi[y] >= rowLo[y]) sweepScanBytes += (uint32_t)(rowHi[y] - rowLo[y] + 1);
    sweepScanPx += blended;
    sweepScanCalls++;
#else
    (void)blended;
#endif
    return true;
}
#endif
// THE MAP DRAW END

bool AircraftManager::DrawSweepOverWeather(BandCanvas& canvas, int cx, int cy, int radius, float angle)
{
    // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    if (mapFrameDrawn) return DrawSweepOverMap(canvas, cx, cy, radius, angle);   // step C: the map's frame (S7)
#endif
    // THE MAP DRAW END
    // Only over a layer DrawWeatherUnder pushed this frame; with the layer off, today's opaque wedge draws instead.
    if (wxShowing != wxpolicy::Show::Crop || !wxBuffersOk || wxSweepSlice == nullptr || wxSweepSpans == nullptr)
        return false;
    LGFX_Sprite& sp = canvas.sprite();
    // One band, the whole frame: BANDED_RENDER is false on every SKU. Anything else draws today's wedge.
    if (canvas.offsetY() != 0 || sp.width() != SCREEN_SIZE || sp.height() != SCREEN_SIZE || sp.getColorDepth() != 16)
        return false;
    uint16_t* const px = (uint16_t*)sp.getBuffer();
    if (px == nullptr) return false;
    int y0 = 0, y1 = -1;
#ifdef WX_LOOK_AB
    const uint32_t tRaster = micros();   // step C (docs/wx-device.md): the three parts, timed, bench image only
#endif
    // The B1 fix: Rasterise records each row's span, and Blend visits only that (docs/wx-device.md).
    int16_t* const rowLo = (int16_t*)wxSweepSpans;
    int16_t* const rowHi = rowLo + SCREEN_SIZE;
    wxsweep::Rasterise(cx, cy, radius, angle, wxSweepSlice, SCREEN_SIZE, SCREEN_SIZE, &y0, &y1, rowLo, rowHi);
#ifdef WX_LOOK_AB
    const uint32_t tBlend = micros();
#endif
    // The sprite stores LovyanGFX's swap565_t: logical RGB565 byte-swapped (colortype.hpp), so swap in and out.
    // P5 1b: each wedge pixel's colour from the shared table (include/WxSweepLut.h).
    const uint32_t blended = wxsweeplut::Blend(
        wxsweeplut::For(sweepLut, wxs2::Percent(wxLook)), wxSweepSlice, SCREEN_SIZE, y0, y1, rowLo, rowHi,
        [&](int x, int y, uint16_t v) { px[(size_t)y * SCREEN_SIZE + x] = __builtin_bswap16(v); },
        [&](int x, int y) { return wxPixels[(size_t)y * SCREEN_SIZE + x]; });
#ifdef WX_LOOK_AB
    const uint32_t tBeam = micros();
#endif
    DrawRadarSweepBeam(canvas, cx, cy, radius, angle);   // the beam and its head, as today
#ifdef WX_LOOK_AB
    RecordSweepParts(tBlend - tRaster, tBeam - tBlend, micros() - tBeam);
    // F4: the bytes the blend visited and the pixels it blended, counted after the timed parts.
    for (int y = y0; y <= y1; ++y)
        if (rowHi[y] >= rowLo[y]) sweepScanBytes += (uint32_t)(rowHi[y] - rowLo[y] + 1);
    sweepScanPx += blended;
    sweepScanCalls++;
#else
    (void)blended;
#endif
    return true;
}
#endif

void AircraftManager::ConsumeFetchResult()
{
    if (fetchResultQueue == nullptr)
        return;

    FetchResult* res = nullptr;
    if (xQueueReceive(fetchResultQueue, &res, 0) != pdTRUE)
        return; // nothing ready

    fetchInFlight = false;

    // Release (or clear) the boot-reason report. Called on EVERY result: on
    // success it retires the reason, on failure it only drops the in-flight
    // guard so the NEXT check-in may carry it again. A no-op when this request
    // was not the one carrying it.
    //
    // `res->ok` is the right predicate rather than "the socket opened":
    // recordBoot() is authenticated-only, so a 401 reaches the Worker and still
    // writes no row -- and `ok` is false for a cloud auth rejection.
    AckBootReasonReport(res->ok);

#ifdef FEATURE_CLOUD_FEED
    if (res->kind == FetchKind::Weather) {
        ConsumeWeather(res->wxStatus, res->wxLen, res->wxClaimed, res->wxEtag, res->wxMaxAge, res->wxAsked, res->wxSeq);
        delete res;
        return;
    }
    // THE MAP FETCH BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
    if (res->kind == FetchKind::Basemap) {
        ConsumeBasemap(res->mapStatus, res->mapLen, res->mapClaimed, res->mapRetryAfter, res->mapGate, res->mapWhy,
                       res->mapPkg, res->mapSeq);
        delete res;
        return;
    }
#endif
    // THE MAP FETCH END
    if (res->kind == FetchKind::CloudConfig) {
        if (res->ok) {
            cloudCfg = res->config;
            cloudCfgEverApplied = true;
            Serial.printf("[cloud] config rev=%d: poll %lu/%lu/%lu ms idleAfter=%lus stale=x%d enrich=%d minFw=%d\n",
                          cloudCfg.rev, cloudCfg.pollActiveMs, cloudCfg.pollIdleMs, cloudCfg.pollNightMs,
                          cloudCfg.idleAfterMs / 1000, cloudCfg.staleFactor, (int)cloudCfg.enrich, cloudCfg.minFw);
            // The fleet raised the firmware floor past this build: run the normal
            // OTA check now (main.cpp consumes the flag) instead of waiting for
            // the daily timer.
            if (cloudCfg.minFw > FW_VERSION)
                otaCheckRequested = true;
        } else {
            // Retry in 15 min rather than tomorrow; the defaults keep serving.
            lastCloudCfgFetch = millis() - (24UL * 60UL * 60UL * 1000UL) + (15UL * 60UL * 1000UL);
        }
        delete res;
        return;
    }

    if (res->kind == FetchKind::Airports) {
        if (res->ok) {
            cloudAirports = std::move(res->airports);
            // THE MAP DRAW BEGIN
#ifdef BLIPSCOPE_MAP_FETCH
            {
                // Step C's scope addition: a refetch whose content is identical changes nothing on screen, so it moves
                // no generation and causes no redraw (an empty list re-fetches every 5 min, APT_EMPTY_RETRY_MS).
                const uint32_t apHash = mapairports::ContentHash(cloudAirports.data(), cloudAirports.size());
                const uint32_t genBefore = mapAirportsGen;
                if (mapairports::Changed(mapAirportsHeld, apHash)) ++mapAirportsGen;   // CD6, CD6b: only on a change
                Serial.printf("[map] airports: rows=%u (%s), %s\n", (unsigned)cloudAirports.size(),
                              cloudAirports.empty() ? "empty" : "listed",
                              mapAirportsGen != genBefore ? "changed: rebuild" : "unchanged: no rebuild");
            }
#endif
            // THE MAP DRAW END
            cloudAirportsRetryMs = 0; // back to the default rule
            Serial.printf("[cloud] airports: %u within %d km\n",
                          (unsigned)cloudAirports.size(), (int)lround(rangeKmCfg));
        } else {
            // Retry in 15 min; the baked majors table keeps serving meanwhile.
            // An explicit interval, not a rewound timestamp: the old trick
            // assumed the due time was always a fixed 24 h, so it would have
            // collapsed to a per-loop retry against the 5 min empty-overlay rule.
            cloudAirportsRetryMs = 15UL * 60UL * 1000UL;
            Serial.println("[cloud] airports fetch failed; retry in 15 min (baked majors serving)");
        }
        delete res;
        return;
    }
#endif

    // OpenSky rejected the bearer token: drop the cache (on the loop task, which
    // owns the handler for the radar) so the next fetch cycle re-authenticates
    // instead of 401-ing until the local 29-min timer happens to lapse.
    if (res->authFailed)
        authHandler.Invalidate();

#ifdef FEATURE_CLOUD_FEED
    // DEBOUNCE for the credential-rejection latch, and BOTH thresholds are
    // load-bearing. Either one alone is wrong in a way that reaches a customer:
    //
    //   count alone -- at the 5 s active cadence five consecutive failures is
    //                  twenty-five seconds, which a redeploy or a brief edge blip
    //                  can produce. The board would announce it needs re-verifying
    //                  and then silently be fine, teaching the owner to ignore it.
    //   time alone  -- a single 401 that happens to straddle the window latches,
    //                  and a lone spurious rejection is exactly what a rolling
    //                  deploy looks like from the device.
    //
    // Requiring both means the key has been refused repeatedly AND for long enough
    // that no transient explains it. A single success clears everything: recovery
    // must be instant and unconditional, because the fix (a re-verify) is only
    // observable to the customer through this indicator going away.
    if (res->kind == FetchKind::Feed && useCloudSource) {
        cloudRefusedLast = res->cloudAuthRejected;
        constexpr uint8_t   REVERIFY_MIN_STREAK = 5;
        constexpr unsigned long REVERIFY_MIN_MS = 15UL * 60UL * 1000UL; // 15 min

        if (res->cloudAuthRejected) {
            const unsigned long now = millis();
            if (cloudAuthFailStreak == 0) cloudAuthFirstFailMs = now;
            if (cloudAuthFailStreak < 255) cloudAuthFailStreak++;
            const bool longEnough = (now - cloudAuthFirstFailMs) >= REVERIFY_MIN_MS;
            if (!cloudAuthLatched && cloudAuthFailStreak >= REVERIFY_MIN_STREAK && longEnough) {
                cloudAuthLatched = true;
                Serial.printf("[cloud] KEY REFUSED for %lus over %u fetches -- this board "
                              "needs re-verifying\n",
                              (now - cloudAuthFirstFailMs) / 1000UL, (unsigned)cloudAuthFailStreak);
            }
        } else if (res->ok) {
            // Any good fetch is proof the credential works. Clear unconditionally,
            // including the latch -- a re-verified board must return to normal
            // without a reboot, since "reboot it" is not an instruction we want to
            // be giving a customer who has just fixed the actual problem.
            if (cloudAuthLatched)
                Serial.println("[cloud] key accepted again -- clearing the re-verify state");
            cloudAuthFailStreak = 0;
            cloudAuthFirstFailMs = 0;
            cloudAuthLatched = false;
        }
        // NOTE the gap: a failure that is NOT a 401/403 (network drop, 503 warming,
        // parse failure) neither advances nor clears the streak. It is not evidence
        // either way, and treating it as a clear would let one lucky reconnect reset
        // a genuinely refused board back to silence.
    }

    // The two marks belong to one place. An answer from another one (the settings were saved in between) finds none.
    newestPictureT = pictureage::MarkFor(newestPictureT, mergedPlace, res->place);
    mergedEpoch = pictureage::MarkFor(mergedEpoch, mergedPlace, res->place);
    mergedPlace = res->place;

    // THE GHOSTS RULE, rule 1 (include/PictureAge.h): snapshot time only moves forward. A picture older than the
    // newest one already merged -- on 2026-12-07 one poll carried a 27-minute-old picture between two fresh ones, and
    // its contacts sat beside the current ones until the grace hold let them go -- is refused onto the KEEP path, the
    // same path as a 503: no merge, no eviction, lastGoodDataMs untouched, so the stale ladder keeps counting from the
    // picture actually on screen. Placed AFTER the credential block on purpose: the proxy did answer, so it still
    // proves the key works.
    if (res->ok && pictureage::RefuseOlder(newestPictureT, res->dataEpoch)) {
        Serial.printf("[feed] refused an older picture: %ld s older than the newest merged; keeping current picture\n",
                      newestPictureT - res->dataEpoch);
        res->ok = false;
    }
    // Rule 2: a picture older than the merge limit on arrival (120 s, the Worker's own limit) is refused the same way.
    // It matters most for the first picture after a boot, which has no newer one to lose to. Its age is measured by the
    // time in its own reply, not by this board's clock (H74). Neither known: the lag is 0, and it merges.
    const long pictureNow = pictureage::NowFor(res->servedEpoch, millis() - res->servedAtMs, (long)time(nullptr));
#ifdef CLOCK_BENCH
    if (res->ok)
        Serial.printf("[clock-bench] reply: Date %s, server minus board %ld s, picture %lu s old, %s\n",
                      res->servedEpoch != 0 ? "present" : "MISSING",
                      res->servedEpoch != 0 ? pictureNow - (long)time(nullptr) : 0L,
                      (unsigned long)(pictureage::LagMs(pictureNow, res->dataEpoch) / 1000UL),
                      pictureage::RefuseTooOld(pictureage::LagMs(pictureNow, res->dataEpoch)) ? "refused" : "merges");
#endif
    if (res->ok && pictureage::RefuseTooOld(pictureage::LagMs(pictureNow, res->dataEpoch))) {
        Serial.printf("[feed] refused a picture %lu s old (limit %lu s); keeping current picture\n",
                      (unsigned long)(pictureage::LagMs(pictureNow, res->dataEpoch) / 1000UL),
                      (unsigned long)pictureage::MAX_PICTURE_AGE_S);
        res->ok = false;
    }
#endif

    if (res->ok) {
        const unsigned long now = millis();

        // Staleness anchor for the indicator: when this merge happened, plus how
        // old the server said the snapshot already was (cloud tiles served
        // stale-while-revalidate keep their original t; other sources have no
        // server-side lag to account for).
        // MEASUREMENT: the gap since the last good merge is time WE were not
        // polling (contention); dataLagAtMergeMs below is age the snapshot already
        // carried (upstream drought). Captured here, before lastGoodDataMs moves.
        unsigned long ageMs = 0;   // the picture's age as this result finds it
        if (lastGoodDataMs != 0) {
            const unsigned long gap = now - lastGoodDataMs;
            if (gap > perf.gapMaxMs) perf.gapMaxMs = gap;
            ageMs = gap + dataLagAtMergeMs;
        }
        lastGoodDataMs = now;
        dataLagAtMergeMs = 0;
#ifdef FEATURE_CLOUD_FEED
        {
            // LagMs keeps the old test (a set clock, a t in the past) but SATURATES where the old
            // (unsigned long)(now - t) * 1000UL wrapped on a 32-bit long -- a wrapped lag can read as fresh. Then the
            // newest-merged mark moves, only for a t the clock can vouch for (pictureage::Advance).
            dataLagAtMergeMs = pictureage::LagMs(pictureNow, res->dataEpoch);
            newestPictureT = pictureage::Advance(newestPictureT, res->dataEpoch, pictureNow);
        }
        // A REPEATED TILE IS NOT A REPORT (StaleLook.h, rule 6a). The fetch worked, so the poll clock above is stamped;
        // the picture is the one already drawn, so its age runs on.
        const bool nothingNew = stalelook::NothingNew(TrackedAircraft::skyHold, res->dataEpoch, mergedEpoch);
        if (nothingNew) dataLagAtMergeMs = ageMs;
        else            mergedEpoch = res->dataEpoch;
#endif
        perf.polls++;
        perf.fetchBusyMs += res->requestMs;
        perf.parseMs += res->parseMs;
        perf.bodyBytes += res->bodyBytes;
        perf.acReceived += (uint32_t)res->receivedCount;
        perf.acKept += (uint32_t)res->aircraft.size();
        perf.lagSumMs += dataLagAtMergeMs;
        if (dataLagAtMergeMs > perf.lagMaxMs) perf.lagMaxMs = dataLagAtMergeMs;
        if (res->cacheState == "HIT")        perf.cacheHit++;
        else if (res->cacheState == "STALE") perf.cacheStale++;
        else if (res->cacheState == "MISS")  perf.cacheMiss++;

        // TODAY counters: roll over at local midnight, then attribute fresh
        // contacts to their local hour. NTP-gated (no clock = no attribution).
        int localHour = -1;
        {
            const time_t utcNow = time(nullptr);
            if (utcNow > 1600000000) {
                const time_t localT = utcNow + utcOffsetSec;
                const uint32_t localDay = (uint32_t)(localT / 86400);
                localHour = (int)((localT / 3600) % 24);
                if (localDay != statsDayLocal) {
                    statsDayLocal = localDay;
                    todayContacts = 0;
                    todayPeak = 0;
                    memset(todayHourCounts, 0, sizeof(todayHourCounts));
                    aotdScore = 0;
                    aotdCallsign = ""; aotdLabel = ""; aotdReason = "";
                }
            }
        }

#ifdef FEATURE_CLOUD_FEED
        // Rule 6a: no aircraft moves, appears, leaves or counts as seen.
        if (nothingNew) {
            delete res;
            return;
        }
#endif

        const bool newPicture = emergencycode::NewPicture(res->pictureMark, emergencyMark);
        emergencyMark = res->pictureMark;

        for (auto& ac : res->aircraft) {
            // Country of registration, when the feed did not supply one. OpenSky
            // sends it in state[2]; the cloud feed and a local dump1090/readsb do
            // not, which left the highest-scoring logbook category (25 pts each)
            // reading "0 of 0 countries" forever on the DEFAULT feed -- not merely
            // unpopulated but unwinnable. Derived from the ICAO address block that
            // is already on the wire, so it costs no extra bytes on a poll that is
            // near its payload ceiling.
            //
            // Fallback ONLY, and deliberately before the emplace so the detail
            // card, the logbook, and the claim all see the same value: a feed that
            // does send a country stays authoritative, so an existing OpenSky
            // lifelist keeps the exact strings it was built with rather than
            // gaining near-duplicates under our shorter names.
            if (ac.originCountry.isEmpty())
                ac.originCountry = IcaoCountry::Lookup(ac.icao24);

            auto it = trackedAircraft.find(ac.icao24);
            if (it == trackedAircraft.end()) {
                auto emplaced = trackedAircraft.emplace(ac.icao24, TrackedAircraft{ ac, now });
                emplaced.first->second.pictureLagMs = dataLagAtMergeMs;   // the ghosts rule's alert gate reads it
                emergencycode::Seen(emplaced.first->second.emergency, ac.squawk.c_str(), newPicture,
                                    res->emergencyNeeds, now);
                // a fresh contact entered range: bump the odometer and log its
                // origin country (now known on every feed -- see the fallback above).
                if (logbookEnabled) {
                    logbook.NoteContact();
                    logbook.NoteCountry(ac.originCountry);
                }
                if (localHour >= 0) {
                    ++todayContacts;
                    if (todayHourCounts[localHour] < 0xFFFF) ++todayHourCounts[localHour];
                }
                // tone on genuinely new arrivals (HAS_AUDIO boards), but not during the
                // initial bulk population -- that would be a burst of beeps on first sync.
                // Class-distinct patterns: military > watchlist > the generic chirp.
                // An emergency is skipped here -- UpdateVisualAlerts' per-contact edge fires the (stronger)
                // emergency pattern for it next frame. A FIRST answer with an emergency code is not one yet
                // (EmergencyCode.h), so it gets the ordinary chirp and never arrives in silence.
                if constexpr (variant::HAS_AUDIO) {
                    if (initialSyncDone && !emplaced.first->second.emergency.on) {
                        const WatchClass wc = ClassifyWatchlist(emplaced.first->second);
                        if (showMilitary && SpecialAircraft::IsMilitary(ac.icao24))
                            PlayTone(2, 70, 120);
                        else if (wc == WatchClass::Specific)
                            PlayTone(3, 55, 70);  // your specific aircraft: an urgent triple
                        else if (wc == WatchClass::Category)
                            PlayTone(2, 40, 80);  // a watched type: the double
                        else
                            PlayTone(1, 40, 0);   // any new contact: a single chirp
                    }
                }
            } else {
                it->second.Update(ac, now);
                it->second.pictureLagMs = dataLagAtMergeMs;               // the ghosts rule's alert gate reads it
                emergencycode::Seen(it->second.emergency, ac.squawk.c_str(), newPicture, res->emergencyNeeds, now);
            }
        }

        // Follow Mode: sample the followed aircraft's position into the track.
        // After the merge, so it sees this poll's fix; on the loop task, like
        // every other mutation of shared state.
        UpdateFollowTrack();

        // offer every airborne contact's measurements to the lifetime records
        // (highest / fastest / closest ever). Feed cadence, not frame cadence,
        // so it's a handful of compares per poll. Plausibility bounds keep a
        // feed glitch from becoming a permanent record (0 = "don't offer").
        if (logbookEnabled) {
            const float clat = cosf(radians((float)lat));
            for (auto& ac : res->aircraft) {
                if (ac.onGround) continue;
                const float altFt = ac.baroAltitude * METRES_TO_FEET;
                const float spdKt = ac.velocity * MS_TO_KNOTS;
                const float dLa = ac.latitude - (float)lat;
                const float dLo = (ac.longitude - (float)lon) * clat;
                const float distKm = sqrtf(dLa * dLa + dLo * dLo) * 111.0f;
                String cs = ac.callsign;
                cs.trim();
                if (cs.isEmpty()) { cs = ac.icao24; cs.toUpperCase(); }
                logbook.NoteBest(cs,
                                 (altFt > 0.0f && altFt <= 60000.0f) ? altFt : 0.0f,
                                 (spdKt > 0.0f && spdKt <= 1200.0f) ? spdKt : 0.0f,
                                 (distKm >= 0.05f) ? distKm : 0.0f);
            }
        }

        // the first successful fetch is the baseline; arrivals after it are "new"
        initialSyncDone = true;

        // Evict planes that have been ABSENT past a grace window, not on the first
        // fetch they're missing from. OpenSky routinely drops a state vector for a
        // poll (spotty community coverage), and the local feed's box-edge clip makes
        // fringe contacts flap at 1 Hz. Erasing on the first miss reconstructs a fresh
        // TrackedAircraft on re-appearance -- re-firing flyover/overhead ntfy alerts,
        // re-bumping the logbook odometer, re-chirping, and discarding the trail +
        // adsbdb enrichment. lastSeen (updated in TrackedAircraft::Update) survives a
        // miss, so keep the entry for ~2 poll intervals (bounded 5-30 s; the cadence
        // machine's current interval in cloud mode, so idle/night cadences don't
        // evict everything between polls -- the 30 s ceiling still applies).
        //
        // EXCEPT at the merge that ends the hold (StaleLook.h, rule 6b; the owner, 2026-12-09): the sky has stood still
        // for a while, so a plane this snapshot does not report is hidden until one does. If it reports again at the
        // next poll it comes back as a new contact, with the repeats listed above.
        const bool endsHold = TrackedAircraft::skyHold.on && !HoldsSky();
        const unsigned long graceMs = constrain(2UL * CurrentPollIntervalMs(), 5000UL, 30000UL);
        for (auto it = trackedAircraft.begin(); it != trackedAircraft.end(); ) {
            const bool present = std::any_of(res->aircraft.begin(), res->aircraft.end(),
                [&](const Aircraft& ac) { return ac.icao24 == it->first; });
            if (!present && stalelook::DropAbsent(endsHold, now - it->second.lastSeen, graceMs))
                it = trackedAircraft.erase(it);
            else
                ++it;
        }

        // TODAY peak: the most simultaneous airborne contacts seen since midnight
        if (localHour >= 0) {
            uint16_t airborne = 0;
            for (const auto& [icao, t] : trackedAircraft)
                if (!t.state.onGround) ++airborne;
            if (airborne > todayPeak) todayPeak = airborne;
        }
    }

    delete res;
}

void AircraftManager::Draw(BandCanvas& backbuffer, bool firstPass)
{
    // the detail card overlays whichever screen is active; fall back to it if the
    // selected aircraft has since dropped out of the feed
    if (inDetail) {
        auto it = trackedAircraft.find(selectedIcao);
        if (it != trackedAircraft.end()) {
            DrawDetailCard(backbuffer, it->second);
            // THE LATENCY INSTRUMENT (docs/v17-long-press-zoom.md, prediction (a)): the first frame
            // that draws a card after it opened. With the release line's t, release-to-card is
            // measured on the glass rather than assumed.
            if (cardOpenLogPending) {
                cardOpenLogPending = false;
                Serial.printf("[card] open t=%lu\n", millis());
            }
            DrawVisualAlert(backbuffer); // the edge ring stays visible around the card
            DrawRankToast(backbuffer);   // a rank-up toast shows over the card too
            DrawFollowDeclineToast(backbuffer);
            DrawTouchUnavailable(backbuffer);   // touch unavailable: over every screen
            return;
        }
        ExitDetail(); // selected aircraft left the feed (idempotent across band passes)
    }

    // The reset menu overlays everything, including the detail card check above
    // -- it is opened from Stats and nothing else may cover it. Drawn before the
    // screen switch so an early return keeps the menu the only thing on glass:
    // a destructive confirmation competing with a radar sweep for the customer's
    // attention is a confirmation they will misread.
    if (resetMenu != ResetMenu::Closed) {
        DrawResetMenu(backbuffer);
        return;
    }

    // A follow target cleared while the Follow screen was showing leaves the
    // customer on a screen that no longer exists. Snap back rather than draw an
    // empty face -- §13.3's "hidden entirely" has to mean hidden from every
    // route in, including the one they were already standing on.
    if (screen == Screen::Follow && !FollowScreenVisible())
        screen = Screen::Radar;   // NOT EnterScreen: the screen was taken away,
                                  // nobody navigated to Radar. See EnterScreen.

    bool radarDrawn = false;   // the stale banner is the radar's, and is painted after everything else (below)
    switch (screen) {
        case Screen::List:   DrawList(backbuffer);   break;
        case Screen::Stats:  DrawStats(backbuffer);  break;
        case Screen::Connect: DrawConnect(backbuffer); break;
        case Screen::Follow: DrawFollow(backbuffer); break;
        case Screen::Radar:
        default:
            // NO LOCATION -> say so, ahead of everything else. A radar centred on
            // nowhere draws an empty scope that looks exactly like "no aircraft
            // nearby", and a customer cannot tell the difference between a device
            // that is working and one that has never been told where it is.
            //
            // First thing in the chain deliberately: this state outranks the night
            // clock, because a clock on an unconfigured device is a device that
            // looks finished and is not.
            if (!hasLocation) DrawNoLocation(backbuffer);
            // at solar night with an empty sky, the radar face becomes a clock
            // (opt-in) -- the device stays useful instead of showing a dead scope
            else if (NightClockActive()) DrawNightClock(backbuffer);
            else {
                DrawRadar(backbuffer, firstPass);
                DrawZoomOverlay(backbuffer);   // "10 mi" for 1.5 s after a zoom step
                DrawHoldRing(backbuffer);      // the long-press ring, while a hold is filling
                radarDrawn = true;
            }
            break;
    }
    DrawScreenIndicator(backbuffer);
    // NO CLOCK ON CONNECT. DrawClock owns y=chromebox::ClockRowY, and Connect needs
    // that row for the reset control -- drawn over each other they produced
    // "[ R0s09 ]" on glass, which is two correct strings and one unreadable row.
    // A utility screen that exists to get an unreachable device back does not
    // need to tell the time; the other three faces still do.
    if (screen != Screen::Connect)
        DrawClock(backbuffer);
    DrawVisualAlert(backbuffer); // military/emergency ring pulse / flash, over any screen
    DrawRankToast(backbuffer);   // transient "RANK UP" banner after a leaderboard climb
    DrawClaimToast(backbuffer);  // transient "CLAIMED <type> #N" after a tap-to-claim
    DrawFollowDeclineToast(backbuffer);  // a swipe that had nothing to draw, said out loud
    // THE STALE BANNER, LAST ON THE RADAR: over the airports, contacts, labels, tags, clock and toasts, on its own
    // box, so nothing at the top of the screen can cover it (the owner, 2026-12-08). Only the touch strip comes after
    // it: a screen that cannot be touched outranks everything, and the banner places itself below that strip.
    if (radarDrawn)
        DrawStaleIndicator(backbuffer);
    DrawTouchUnavailable(backbuffer);    // touch unavailable: on every screen, last, undismissable
}

SpecialAircraft::Class AircraftManager::SpecialClassOf(const TrackedAircraft& tracked) const
{
    // priority order matches SpecialAircraft::Class: military first, then a
    // distinctive callsign, then a plain rotorcraft. Each gated by its toggle.
    if (showMilitary && SpecialAircraft::IsMilitary(tracked.state.icao24))
        return SpecialAircraft::Class::Military;
    if (showSpecial && SpecialAircraft::IsSpecialCallsign(tracked.state.callsign))
        return SpecialAircraft::Class::Special;
    if (showHelicopters && SpecialAircraft::IsHelicopter(tracked.state.category))
        return SpecialAircraft::Class::Helicopter;
    return SpecialAircraft::Class::None;
}

uint32_t AircraftManager::SpecialColor(SpecialAircraft::Class c)
{
    switch (c) {
        case SpecialAircraft::Class::Military:   return lgfx::color888(255, 120, 0);  // orange (redder than watchlist amber)
        case SpecialAircraft::Class::Special:    return lgfx::color888(80, 170, 255);  // blue
        case SpecialAircraft::Class::Helicopter: return lgfx::color888(190, 110, 255); // violet
        default:                                  return lgfx::color888(0, 200, 0);
    }
}

void AircraftManager::AdvanceSweep()
{
    // Always advance the beam (even off-radar) so it stays continuous when the
    // user returns to the radar screen.
    prevSweepAngle = sweepAngle;
    sweepAngle = std::fmod((float)millis() / SWEEP_PERIOD_MS * TWO_PI, TWO_PI);

    // Skip the per-contact crossing test unless paint-and-fade is active (blips
    // then glide live at full brightness, with or without the beam drawn).
    if (!PaintAndFadeActive())
        return;

    // The beam advanced from prevSweepAngle to sweepAngle this frame -- a small
    // positive arc (mod 2*PI). Any contact whose bearing from centre lies in that
    // arc was just swept: latch its position and reset its fade. Bearings use the
    // same centre and cos/sin convention as the drawn beam, so the paint lands
    // exactly under the beam.
    constexpr int CENTRE = SCREEN_SIZE_DIV_2 - 1;
    float arc = sweepAngle - prevSweepAngle;
    if (arc < 0.0f) arc += TWO_PI; // beam wrapped past 0 / 2*PI this frame

    for (auto& [icao, t] : trackedAircraft) {
        if (t.state.onGround) continue;

        auto [la, lo] = t.GetDisplayPosition();
        auto [x, y] = ProjectCoordinateToScreen(la, lo);

        float rel = std::atan2((float)(y - CENTRE), (float)(x - CENTRE)) - prevSweepAngle;
        while (rel < 0.0f) rel += TWO_PI;
        while (rel >= TWO_PI) rel -= TWO_PI;

        if (rel <= arc) {
            t.Paint();
            if (displayTrails)
                t.SampleTrail(); // trail samples a return per pass, not per frame
        }
    }
}

std::pair<float, float> AircraftManager::RadarBlipPosition(const TrackedAircraft& tracked) const
{
    if (PaintAndFadeActive() && tracked.everPainted)
        return { tracked.paintLat, tracked.paintLon };
    return tracked.GetDisplayPosition();
}

// sweepHidden is the frame's SweepSuppressed(), read once in DrawRadar: the test that hides the sweep is the test that
// stops the pulse, so a hidden beam can never light a contact up (the owner, 2026-12-08; include/StaleLook.h).
float AircraftManager::RadarBlipBrightness(const TrackedAircraft& tracked, bool sweepHidden) const
{
    return stalelook::Blip(sweepHidden, PaintAndFadeActive(), tracked.PaintBrightness(SWEEP_PERIOD_MS));
}

// THE BADGE STEP'S UNITS, in the radar's pixels (REG_BADGES (F3d), H1): one row of the highlight tag stack, which is
// also the distance one move of the step takes, and the margin an AWAY contact's home must clear before it goes back.
constexpr int BADGE_ROW_PX = 9;
constexpr int BADGE_HOLD_PX = 2;

// THE RADAR'S CONTACTS, ONE RECORD EACH PER FRAME (REG_BADGES I4). DrawRadar fills these on its first band, before it
// draws anything, and every band draws from them: the position (which reads millis(), so a second read is a second
// answer), the badges, their widths and the label box. `e` points into trackedAircraft, which nothing changes between
// the bands of one frame (main.cpp's band loop calls Draw and nothing else). gBadgeContacts[i] and gBadgeAt[i] are
// the step's view of record i and its answer.
//
// Vectors, reserved once, not arrays of MAX_AIRCRAFT: the map holds the payload's MAX_AIRCRAFT plus contacts still
// inside their eviction grace window, so MAX_AIRCRAFT is not a bound on it.
struct RadarContact {
    std::pair<const String, TrackedAircraft>* e;
    int x, y;
    SpecialAircraft::Class sc;
    bool claimFlag;
    const char* tags[3];   // the highlight tags, left of the aircraft
    int n;
    int fh, specialW, newW;
    int tagW[3];   // each highlight tag's width, measured once (the stack is right-aligned)
    bool hasLabel;
    int lbx, lby, lbw, lbh;   // AircraftLabelBox's
};
// IN PSRAM, NEVER IN FAST MEMORY: held for good, and as plain vectors six of the eight were under ALWAYSINTERNAL's
// 4,096 B, about 12.8 KB of fast memory (PsramAllocator.h).
template <typename T> using RadarList = std::vector<T, PsramAllocator<T>>;
static RadarList<RadarContact> gRadarContacts;
static RadarList<badgeplace::Contact> gBadgeContacts;
static RadarList<badgeplace::Avoided> gBadgeAt;
static RadarList<int> gBadgeOrder;                  // ResolveAll's scratch
static RadarList<badgeplace::Box> gBadgeObstacles;  // ResolveAll's scratch
static RadarList<badgeplace::Box> gBadgeLabels;     // ResolveAll's scratch

// THE HOLD (REG_BADGES I5): for each contact the radar placed last frame, its hex and whether its badges were AWAY
// from PlaceAll's answer -- the one bit the two-answer hold reads. Rebuilt from every radar frame's contacts, so a
// contact missing from a frame is dropped and comes back at home. Here, not on TrackedAircraft or AircraftManager
// ((F) C3).
struct BadgeHold {
    char hex[16];
    bool away;
};
static RadarList<BadgeHold> gBadgeHold, gBadgeHoldNext;

static bool BadgeWasHome(const String& hex)
{
    for (const BadgeHold& h : gBadgeHold)
        if (strcmp(h.hex, hex.c_str()) == 0) return !h.away;
    return true;   // not placed last frame: the step starts it at home
}

static void BadgeHoldRecord()
{
    gBadgeHoldNext.clear();
    for (size_t i = 0; i < gRadarContacts.size(); ++i) {
        const String& hex = gRadarContacts[i].e->first;
        if (hex.length() >= sizeof(BadgeHold::hex)) continue;   // longer than any address: it keeps no hold
        BadgeHold h{};
        memcpy(h.hex, hex.c_str(), hex.length() + 1);
        h.away = gBadgeAt[i].k != 0;
        gBadgeHoldNext.push_back(h);
    }
    gBadgeHold.swap(gBadgeHoldNext);
}

void AircraftManager::DrawRadar(BandCanvas& backbuffer, bool firstPass)
{
    // THE COLLISION FRAME CANNOT SATURATE, and this is the only place both
    // numbers are visible. Per airborne contact the radar draws at most three
    // rectangles with text on them -- the label box, the NEW flag, the
    // MIL/SPC/HELI tag -- and the NEAR/HIGH/FAST stack is at most three in the
    // whole frame, since each of those names a single contact. If MAX_AIRCRAFT
    // grows, this fails the build rather than quietly under-counting a busy sky.
    static_assert(OVERLAP_RECT_CAP >= 3 * (int)MAX_AIRCRAFT + 3,
                  "OVERLAP_RECT_CAP can saturate: raise it, or the counter "
                  "under-reports exactly when the sky is busiest");

    // One frame's worth of drawn rectangles. Reset on the first pass only: with
    // BANDED_RENDER false there is exactly one pass, but resetting per band
    // would undercount on any future SKU that brings banding back.
    if (firstPass) {
        overlapFrame.Reset();
        perf.labelFrames++;
        ++markerFrame;
    }
    DrawRadarCircles(backbuffer);
    // The escalating banner (STALE -> STALE <age> -> NO DATA <age>) is NOT drawn here any more: here it was under the
    // airports, the contacts, their labels and tags, so anything at the top of the screen covered it (the owner,
    // 2026-12-08: "I saw no word until it read 2m"). Draw() paints it last on the radar screen, on its own box.
    DrawWeatherNote(backbuffer);    // weather outside coverage: a note, not an empty overlay (WD3 f)

    // Hoisted out of the per-aircraft loop below: one cheap age comparison per
    // frame instead of one per contact (up to MAX_AIRCRAFT of them), so the ladder
    // costs the render path effectively nothing.
    const bool noData = CurrentStaleStage() == StaleStage::NoData;
    // Hoisted the same way, and once, so every contact in the frame takes the same answer: while the sweep is hidden
    // (old data) they hold one steady brightness instead of pulsing to an unseen beam (RadarBlipBrightness).
    const bool sweepHidden = SweepSuppressed();

    // fixed geography under the moving traffic: airports ground the picture
    // ("that blip is landing at OUR airport")
    if (displayAirports)
        DrawAirports(backbuffer);

    // Follow Mode: the flight track, drawn BENEATH the traffic and above the
    // fixed geography. §4.5 -- "draw the track beneath everything else, in one
    // dim distinct colour", and exempt from the sweep's phosphor fade, because a
    // radar return decays for a reason the track does not share: a return is a
    // return, the track is a record.
    DrawFollowTrack(backbuffer);
    // THE ROUTE STRIP IS NOT DRAWN HERE ANY MORE. It moved to DrawFollow.
    //
    // It was on the radar to serve 13.3 -- "Follow gets a screen, never THE
    // screen" -- so the flight stayed visible while the owner sat on the
    // collection view. Follow is a MODAL now: it is opened from a card and
    // closed with a tap, and there is no state in which a session follow is
    // running while the radar is showing. What the strip actually did on this
    // path was outlive the face, which is the opposite of what it was for.
    //
    // DrawFollowTrack above STAYS. The track is 4.5's record of where the
    // flight went, it is cleared by ClearSessionFollow (followTrack.
    // ResetFlight), and unlike the strip it draws nothing once the session
    // ends.

    // 1 deg of longitude is 111 km * cos(lat), so the longitude delta must be
    // scaled by cos(lat) before ranking -- otherwise a plane due east ranks
    // farther than a nearer one due north (matches IsOverhead/DrawDetailCard).
    // ONE distance for NEAR and for NEW, so the two can never disagree about who is nearest.
    const float clat = cosf(radians((float)lat));
    auto centreD2 = [&](const TrackedAircraft& t) {
        auto [la, lo] = t.GetDisplayPosition();
        const float dLat = la - (float)lat, dLon = (lo - (float)lon) * clat;
        return dLat * dLat + dLon * dLon;
    };

    // identify the "of interest" contacts to ring: nearest, highest, fastest
    String nearestIcao, highestIcao, fastestIcao;
    if (displayHighlight) {
        float minDist2 = 1e30f, maxAlt = -1e30f, maxVel = -1e30f;
        for (auto& [icao, t] : trackedAircraft) {
            if (t.state.onGround) continue;
            const float d2 = centreD2(t);
            if (d2 < minDist2)                 { minDist2 = d2; nearestIcao = icao; }
            if (t.state.baroAltitude > maxAlt) { maxAlt = t.state.baroAltitude; highestIcao = icao; }
            if (t.state.velocity > maxVel)     { maxVel = t.state.velocity; fastestIcao = icao; }
        }
    }

    // DRAWS AND RECORDS IN ONE CALL, so a badge cannot reach the glass without
    // entering the collision count. The shape this replaces -- draw in one
    // place, measure in another -- is the one this project keeps paying for: a
    // second path that does not go through the guard. Here there is no second
    // path, because there is only the one call, and it takes the same x/y the
    // string is printed at rather than a re-derivation of them.
    auto badge = [&](const char* text, int bx, int by, uint32_t colour) {
        backbuffer.setTextSize(1);
        backbuffer.setTextColor(colour);
        const int bw = (int)backbuffer.textWidth(text);
        const int bh = (int)backbuffer.fontHeight();
        backbuffer.drawString(text, bx, by);
        if (firstPass)
            overlapFrame.Add(overlapcount::Rect{ (int16_t)bx, (int16_t)by,
                                                 (int16_t)(bx + bw), (int16_t)(by + bh) });
    };

    // THE PRE-PASS (REG_BADGES I4): every contact this frame draws, measured and placed BEFORE any is drawn.
    //
    // TWO TAGS PRINTED OVER EACH OTHER (the owner, 2026-12-08): placed one aircraft at a time, HIGH on one contact and
    // NEAR on its neighbour went into the same pixels, and a tag near the bottom centre went under the clock. Where one
    // aircraft's badges may go depends on every other aircraft's badges and labels, and on the boxes painted over the
    // radar after it, so it is decided here for the whole frame (badgeplace::ResolveAll) and the loop below only draws.
    // On the first band only, and read by every band (the records above).
    const float discC = (float)(SCREEN_SIZE / 2), discR = (float)SCREEN_SIZE * 0.5f;
    const int discInset = discgeom::DISC_TEXT_INSET_PX / 2;   // the disc's text rule: 4 px off the bezel
    if (firstPass) {
        if (gRadarContacts.capacity() == 0) {   // once: a busy sky's worth, so a frame does not grow them
            gRadarContacts.reserve(2 * MAX_AIRCRAFT);
            gBadgeContacts.reserve(2 * MAX_AIRCRAFT);
            gBadgeAt.reserve(2 * MAX_AIRCRAFT);
            gBadgeOrder.reserve(2 * MAX_AIRCRAFT);
            gBadgeObstacles.reserve(chromebox::kMaxKeepOuts + 4 * MAX_AIRCRAFT);
            gBadgeLabels.reserve(2 * MAX_AIRCRAFT);
            gBadgeHold.reserve(2 * MAX_AIRCRAFT);
            gBadgeHoldNext.reserve(2 * MAX_AIRCRAFT);
        }
        gRadarContacts.clear();
        gBadgeContacts.clear();

        // NEW GOES ON THE THREE NEAREST ONLY (the owner, 2026-12-10; include/NewFlags.h): with an empty collection
        // every type is unclaimed, and a flag on each of 40 aircraft covered the screen. Chosen before the contacts are
        // placed, because a contact without the flag needs no room for it.
        newflags::Nearest nearestNew{};
        for (const auto& e : trackedAircraft) {
            const TrackedAircraft& t = e.second;
            if (newflags::Qualifies(logbookEnabled, t.claimable, t.state.onGround, [&] {
                    auto [la, lo] = RadarBlipPosition(t);
                    auto [bx, by] = ProjectCoordinateToScreen(la, lo);
                    return !ZoomCulled(bx, by) && badgeplace::MarkerOnGlass(bx, by, discC, discR);
                }))
                newflags::Offer(nearestNew, centreD2(t), e.first.c_str());
        }

        for (auto& e : trackedAircraft) {
            TrackedAircraft& tracked = e.second;
            if (tracked.state.onGround) continue;

            // Per-frame animation and trail state advances here, once per frame, so every band draws the same
            // positions (no seam tear).
            tracked.Tick();
            // With paint-and-fade on, the trail is sampled once per beam pass (in
            // AdvanceSweep); only sample per-frame when blips glide live.
            if (displayTrails && !PaintAndFadeActive())
                tracked.SampleTrail();

            auto [predLat, predLon] = RadarBlipPosition(tracked);
            auto [x, y] = ProjectCoordinateToScreen(predLat, predLon);
            // Zoomed in, a contact outside the view circle is not drawn (the default
            // view culls nothing, as before zoom). The tap hit-test uses the same
            // predicate, so nothing undrawn can be tapped.
            if (ZoomCulled(x, y)) continue;

            RadarContact rc{};
            rc.e = &e;
            rc.x = x;
            rc.y = y;
            // Past the edge it keeps no badge, or the badge would stand at the rim alone (BadgePlace.h). Who is highest,
            // fastest and nearest is still chosen over every aircraft, so the radar and the Stats face name the same one.
            const bool onGlass = badgeplace::MarkerOnGlass(x, y, discC, discR);
            rc.sc = onGlass ? SpecialClassOf(tracked) : SpecialAircraft::Class::None;
            rc.claimFlag = newflags::Has(nearestNew, e.first.c_str());
            if (displayHighlight && onGlass) {
                if (e.first == nearestIcao) rc.tags[rc.n++] = "NEAR";
                if (e.first == highestIcao) rc.tags[rc.n++] = "HIGH";
                if (e.first == fastestIcao) rc.tags[rc.n++] = "FAST";
            }
            const bool special = rc.sc != SpecialAircraft::Class::None;

            // EVERY BADGE STAYS INSIDE THE ROUND EDGE (include/BadgePlace.h; REG-BADGE-128). Each side's badges are
            // one group, so a stack stays a stack: the special tag and NEW on the right, the highlight tags on the
            // left. Both groups are placed AS ONE: where they always have wherever both fit -- everywhere but near the
            // edge -- otherwise both on the aircraft's other side (their mirror), moved toward the centre together if
            // that still leaves the disc. Placed one at a time, the group that moved landed on the one that stayed.
            badgeplace::Contact c{};
            c.key = (unsigned long)gBadgeContacts.size();   // a std::map: its order is the hex order, the step's
            c.ax = x;
            if (special || rc.claimFlag || rc.n > 0) {
                // setTextSize BEFORE textWidth: the width is measured in the font the badge is drawn in.
                backbuffer.setTextSize(1);
                rc.fh = (int)backbuffer.fontHeight();
                if (special) rc.specialW = (int)backbuffer.textWidth(SpecialAircraft::Tag(rc.sc));
                if (rc.claimFlag) rc.newW = (int)backbuffer.textWidth("NEW");
                int tagsW = 0;
                for (int i = 0; i < rc.n; ++i) {
                    const int tw = (int)backbuffer.textWidth(rc.tags[i]);
                    rc.tagW[i] = tw;
                    if (tw > tagsW) tagsW = tw;
                }
                if (special || rc.claimFlag)   // right: the special tag at (x + 11, y - 3), NEW at (x + 11, y + 6)
                    c.groups[c.n++] = badgeplace::Box{ x + 11, special ? y - 3 : y + 6,
                                                       x + 11 + (rc.specialW > rc.newW ? rc.specialW : rc.newW),
                                                       (rc.claimFlag ? y + 6 : y - 3) + rc.fh };
                if (rc.n > 0)                  // left: tag i right-aligned at x - 9, its top at y - 4 - BADGE_ROW_PX i
                    c.groups[c.n++] = badgeplace::Box{ x - tagsW - 9, y - 4 - BADGE_ROW_PX * (rc.n - 1), x - 9,
                                                       y - 4 + rc.fh };
            }
            // Other aircraft's labels: a move is refused if it puts a badge over more of them than PlaceAll's answer
            // does. AircraftLabelBox's box, from the layout the label is drawn with (false while labels are off).
            rc.hasLabel = AircraftLabelBox(tracked, x, y, rc.lbx, rc.lby, rc.lbw, rc.lbh);
            c.hasLabel = rc.hasLabel;
            if (rc.hasLabel) c.label = badgeplace::Box{ rc.lbx, rc.lby, rc.lbx + rc.lbw, rc.lby + rc.lbh };
            c.wasHome = BadgeWasHome(e.first);
            gRadarContacts.push_back(rc);
            gBadgeContacts.push_back(c);
        }

        // The boxes painted over the badges after this, each only while drawn, from the computation that draws it.
        chromebox::Rect kb[chromebox::kMaxKeepOuts];
        const int nFixed = BadgeKeepOuts(backbuffer, kb);   // I6: leaves the canvas at text size 1
        badgeplace::Box fixed[chromebox::kMaxKeepOuts];
        for (int i = 0; i < nFixed; ++i) fixed[i] = badgeplace::Box{ kb[i].x0, kb[i].y0, kb[i].x1, kb[i].y1 };

        const size_t nc = gBadgeContacts.size();
        gBadgeAt.resize(nc);
        gBadgeOrder.resize(nc);
        gBadgeObstacles.resize((size_t)nFixed + 2 * nc);
        gBadgeLabels.resize(nc);
        badgeplace::ResolveAll(gBadgeContacts.data(), (int)nc, fixed, nFixed, discC, discR, discInset, BADGE_ROW_PX,
                               BADGE_HOLD_PX, gBadgeAt.data(), gBadgeOrder.data(), gBadgeObstacles.data(),
                               gBadgeLabels.data());
        BadgeHoldRecord();   // next frame's hold: which contacts are away from PlaceAll's answer
    }

    for (size_t ci = 0; ci < gRadarContacts.size(); ++ci) {
        const RadarContact& rc = gRadarContacts[ci];
        const String& icao = rc.e->first;
        TrackedAircraft& tracked = rc.e->second;
        const int x = rc.x, y = rc.y;

        // The whole contact -- marker, trail, label -- fades together as its
        // radar return ages, so a dim blip doesn't sit under a bright trail/label.
        const float blip = RadarBlipBrightness(tracked, sweepHidden);
        // "Color these aircraft": read once per contact, used for the marker's base colour and the label below.
        const bool highlighted = MatchesHighlight(tracked);

        // draw the trail first so the marker and label sit on top of it
        if (displayTrails)
            DrawAircraftTrail(backbuffer, tracked, x, y, blip);

        if (displayInfoText) {
            DrawAircraftInfo(backbuffer, x, y, tracked, blip);
            // The box is the pre-pass's, from AircraftLabelBox, which since the three-line
            // cap shares LabelLayout with the draw path -- so this measures the
            // rectangles actually drawn, not a second opinion about them.
            if (firstPass && rc.hasLabel) {
                const int bx = rc.lbx, by = rc.lby, bw = rc.lbw, bh = rc.lbh;
                overlapFrame.Add(overlapcount::Rect{ (int16_t)bx, (int16_t)by,
                                                     (int16_t)(bx + bw), (int16_t)(by + bh) });
                // THE DENOMINATOR #310 NEEDS. An overlap of 300 px means nothing
                // until you know whether a label is 400 px or 1,200. Badge
                // rectangles are deliberately outside this average: the
                // threshold is about how much of the TEXT is covered.
                perf.labelBoxPxSum += (uint64_t)bw * (uint64_t)bh;
                perf.labelBoxes++;
            }
        }

        if (tracked.emergency.on) {
            DrawEmergencyAlert(backbuffer, x, y, tracked);
        } else {
            // base marker fades as its radar return ages between sweep passes
            // (full bright when the sweep is off). The annotation overlays below
            // -- highlight/watchlist/pin reticles, NEW flag -- stay full bright so
            // they remain legible regardless of the fade.
            // At NoData the contacts are no longer a picture of anything -- dead
            // reckoning has capped and they are frozen wherever they last were. Draw
            // them dim grey rather than live green (or an altitude colour, which
            // would imply data we do not have). Deliberately greyed, NOT cleared:
            // the trails and enrichment survive, so recovery is instant and the
            // scope visibly snaps back to colour the moment a merge lands.
            // While the weather layer is on (WxOutlineNow: the switch, its buffers and the cloud source -- never
            // whether a frame is present, so a plane does not change colour as data goes stale or comes back), the
            // avionics look draws planes cyan below 3,000 m and white above (include/WxAvionics.h), replacing both
            // the altitude colours and the plain green. NoData grey and the emergency styling are unchanged.
            // "Color these aircraft" replaces the base colour (and so fades with it); NoData grey and the emergency
            // branch above outrank it.
            const uint32_t baseColor =
                noData ? lgfx::color888(90, 90, 90)
                       : highlighted ? hlColor888()
                       : (WxOutlineNow() ? wxs2::Pack(wxavionics::Plane(tracked.state.baroAltitude))
                       : (displayAltColor ? altitudeColor(tracked.state.baroAltitude)
                                          : lgfx::color888(0, 255, 0)));
            const uint32_t markerColor = scaleColor(baseColor, blip);

            // While the layer is on, every plane gets a 1 px black edge in both looks (WD5; WD4 addendum 2; look B
            // too since the avionics ruling of 2026-11-06), so a faded plane is never the same colour as the cell
            // under it (WD4f). With the layer off, nothing here changes.
            // The outline is 8 black copies of the marker, one per 1 px offset, for BOTH kinds: a disc 1 px larger
            // misses 8 of the dot's 32 neighbours under LovyanGFX's raster (WD5 addendum 3; test_wx_outline.cpp).
            // The finished picture only changes when the aircraft turns, so it is kept and painted (include/MarkerShape.h);
            // the 8 copies are drawn where no shape may be kept. The same pixels either way (test_marker_shape.cpp).
            const bool outline = WxOutlineNow();
            const markershape::Shape* const kept =
                outline ? markershape::Find(markerShapes, markerFrame, markerScratch, markerScratchPx, x, y, tracked.state.category,
                                            displayTriangles, tracked.state.trueTrack, radarUpDeg, &edgeFull)
                        : nullptr;
            if (outline) { ++edgeDrawn; if (!kept) ++edgeCopies; }   // the [health] frame line's edge=
#ifdef WX_LOOK_AB
            const uint32_t outlineT0 = outline ? micros() : 0;   // F7 (docs/wx-device.md): the outline's own cost
#endif
            if (outline && !kept)
                for (int oy = -1; oy <= 1; ++oy)
                    for (int ox = -1; ox <= 1; ++ox) {
                        if (ox == 0 && oy == 0) continue;
                        if (displayTriangles) DrawAircraftTriangle(backbuffer, x + ox, y + oy, tracked, 0u);
                        else backbuffer.fillCircle(x + ox, y + oy, 3, 0u);
                    }
#ifdef WX_LOOK_AB
            if (outline) outlineFrameUs += micros() - outlineT0;
#endif
            if (kept) markershape::Paint(backbuffer, *kept, x, y, 0u, markerColor);
            else if (displayTriangles) DrawAircraftTriangle(backbuffer, x, y, tracked, markerColor);
            else backbuffer.fillCircle(x, y, 3, markerColor);
        }

        // special contact (military / special callsign / helicopter): a coloured
        // diamond reticle + tag. All detected offline from the live feed, so they
        // work on any data source. Drawn as an overlay (not a marker replacement)
        // so altitude colour, emergency styling, and the highlight/watchlist/pin
        // rings all still stack on top.
        //
        // Where every badge goes -- inside the round edge, off every other aircraft's badges and off the boxes painted
        // over the radar -- was decided in the pre-pass above, for the whole frame at once. Here it is applied.
        const SpecialAircraft::Class sc = rc.sc;
        const bool special = sc != SpecialAircraft::Class::None;
        const bool claimFlag = rc.claimFlag;
        const char* const* tags = rc.tags;   // the highlight tags, left of the aircraft
        const int n = rc.n;
        const badgeplace::Placement at = gBadgeAt[ci].p;
        const int fh = rc.fh, specialW = rc.specialW, newW = rc.newW;

        if (special) {
            const uint32_t col = SpecialColor(sc);
            backbuffer.drawLine(x,     y - 9, x + 9, y,     col);
            backbuffer.drawLine(x + 9, y,     x,     y + 9, col);
            backbuffer.drawLine(x,     y + 9, x - 9, y,     col);
            backbuffer.drawLine(x - 9, y,     x,     y - 9, col);
            const badgeplace::Box b = badgeplace::Apply(at, badgeplace::Box{ x + 11, y - 3, x + 11 + specialW, y - 3 + fh }, x);
            badge(SpecialAircraft::Tag(sc), b.x0, b.y0, col);
        }

        // Claimable: a gold NEW flag plus a ring, meaning "this TYPE is not in your
        // collection yet -- tap it". It clears the moment the card is opened, and
        // it comes back for the next unclaimed type rather than never again.
        // Only the three nearest such contacts carry it (include/NewFlags.h).
        //
        // Only ever shown for a contact whose type is already known, which is a
        // real limit rather than an oversight: the type arrives from enrichment,
        // so on a board where enrichment is heap-gated (the C3) most blips carry
        // no badge and the reveal-on-tap path is what makes the mechanic work.
        if (claimFlag) {
            const badgeplace::Box b = badgeplace::Apply(at, badgeplace::Box{ x + 11, y + 6, x + 11 + newW, y + 6 + fh }, x);
            badge("NEW", b.x0, b.y0, lgfx::color888(255, 215, 0));
            backbuffer.drawCircle(x, y, 7, lgfx::color888(255, 215, 0));
        }

        // overhead: pulsing "look up!" ring when a contact is passing near-overhead
        if (showOverhead && IsOverhead(tracked))
            DrawOverheadAlert(backbuffer, x, y);

        // ring the standout contacts; tags stack up-left to avoid the info text (up-right, with the other group, near
        // the left edge). The tags were chosen and measured above, where both groups were placed.
        if (n > 0) {
            const uint32_t HL = lgfx::color888(255, 0, 255); // magenta: not an altitude or emergency color
            for (int i = 0; i < n; ++i) {
                backbuffer.drawCircle(x, y, 7, HL);
                const int tw = rc.tagW[i];   // the pre-pass's measurement: the loop does not measure again (I4)
                const badgeplace::Box b = badgeplace::Apply(
                    at, badgeplace::Box{ x - tw - 9, y - 4 - BADGE_ROW_PX * i, x - 9, y - 4 - BADGE_ROW_PX * i + fh }, x);
                badge(tags[i], b.x0, b.y0, HL);
            }
        }

        // watchlisted contact: amber ring + always-on callsign. A highlighted contact gets the same always-on callsign,
        // full bright, in its highlight colour (which wins when both apply); the ring stays the watchlist's alone.
        const bool watched = MatchesWatchlist(tracked);
        if (watched || highlighted) {
            const uint32_t AMBER = lgfx::color888(255, 140, 0);
            if (watched) backbuffer.drawCircle(x, y, 8, AMBER);
            String cs = tracked.state.callsign;
            cs.trim();
            if (cs.isEmpty()) { cs = icao; cs.toUpperCase(); }
            backbuffer.setTextSize(1);
            backbuffer.setTextColor(highlighted ? hlColor888() : AMBER);
            backbuffer.drawString(cs, x - (int)backbuffer.textWidth(cs) / 2, y - 16);
        }

        // FOLLOWED contact: a distinct ring on the radar, so it is findable
        // without leaving the collection view (§13.3). Deliberately its own
        // colour and its own radius rather than reusing the watchlist amber:
        // "watchlisted" and "this is the aeroplane my son is flying" are not the
        // same statement, and a customer who uses both must be able to tell
        // which ring is which at a glance.
        // GUARDED ON THE EFFECTIVE TARGET, NOT THE CONFIGURED ONE. This read
        // `!followTarget.isEmpty()`, the config-page field, while MatchesFollow
        // just below answers about EffectiveFollowTarget() -- session first.
        // The two disagree for every swipe-initiated follow on a device with no
        // configured target, which is the entire modal flow: the guard was
        // false, so the contact the customer had just chosen to follow was the
        // one contact on the scope with no ring.
        //
        // The mismatch is easy to write because MatchesFollow shadows the member
        // with a local of the same name, so `followTarget` means "effective"
        // inside it and "configured" here, and the call site reads correct
        // either way. Same defect, same cause, at FollowedAircraft().
        //
        // Tied to the effective target it also CLEARS itself: ClearSessionFollow
        // empties followSessionTarget, so the ring is gone on the next frame
        // rather than needing anyone to remember it here.
        if (!EffectiveFollowTarget().isEmpty() && MatchesFollow(tracked)) {
            const uint32_t FOLLOW_RING = lgfx::color888(0, 170, 255); // the track's blue
            backbuffer.drawCircle(x, y, 12, FOLLOW_RING);
            backbuffer.drawCircle(x, y, 13, FOLLOW_RING);
        }

        // pinned ("tracked") contact: white reticle + always-on callsign
        if (icao == pinnedIcao) {
            const uint32_t PIN = lgfx::color888(255, 255, 255);
            backbuffer.drawCircle(x, y, 9, PIN);
            backbuffer.drawCircle(x, y, 11, PIN);
            String cs = tracked.state.callsign;
            cs.trim();
            if (cs.isEmpty()) { cs = icao; cs.toUpperCase(); }
            backbuffer.setTextSize(1);
            backbuffer.setTextColor(PIN);
            backbuffer.drawString(cs, x - (int)backbuffer.textWidth(cs) / 2, y + 13);
        }
    }

    // THE FRAME IS FINISHED BEING WRITTEN ON -- harvest it. Per frame rather
    // than incrementally, because a MAX needs a frame to be a unit: summing as
    // we go yields a window total and no way to ask which single frame was
    // worst, and "the worst frame in five minutes" is the number a declutter
    // threshold actually gets set from.
    if (firstPass) {
        const uint32_t pairs = overlapFrame.Pairs();
        const uint32_t px    = overlapFrame.Px();
        perf.labelOverlapSum   += pairs;
        perf.labelOverlapPxSum += px;
        if (pairs > perf.labelOverlapsMax)  perf.labelOverlapsMax  = pairs;
        if (px    > perf.labelOverlapPxMax) perf.labelOverlapPxMax = px;
        perf.labelRectDropped  += overlapFrame.Dropped();
    }

    // Follow Mode stage 1: the draw-cost readout, last so it sits on top of the
    // scene. Bench instrumentation, not product UI -- it exists so the §18.1
    // number can be read off a board without a serial console, and it disappears
    // entirely when no aircraft is being followed.
    DrawFollowHud(backbuffer);
}

void AircraftManager::DrawList(BandCanvas& backbuffer)
{
    constexpr int cx = SCREEN_SIZE_DIV_2;
    backbuffer.setTextSize(1);

    const std::vector<String> order = SortedAircraftByDistance();

    // clamp the scroll offset to the available rows
    const int maxScroll = std::max(0, (int)order.size() - LIST_ROWS);
    if (listScroll > maxScroll) listScroll = maxScroll;
    if (listScroll < 0) listScroll = 0;

    // Same one-funnel treatment as the detail card: every centred string on this
    // face passes through here, so fitting it here covers both headers and
    // anything added later without a second decision.
    const int lineH = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;
    auto centered = [&](const String& s, int y) {
        const String fit = FitToDisc(backbuffer, s, y, lineH);
        if (fit.isEmpty()) return;
        backbuffer.drawString(fit, cx - (int)backbuffer.textWidth(fit) / 2, y);
    };

    // centre the fixed-width column block so the rows sit mid-screen on any panel size
    const int lx = (SCREEN_SIZE - LIST_BLOCK_W) / 2;

    backbuffer.setTextColor(lgfx::color888(0, 255, 0));
    centered("AIRCRAFT", 8);
    backbuffer.setTextColor(lgfx::color888(0, 130, 0));
    centered(String(order.size()) + " tracked", 23);

    // rows: callsign / type / distance / altitude, in columns within the centred
    // block (see LIST_COL_*). The list is already sorted by distance, so the
    // distance column is the number the sort order begs the eye to ask for.
    backbuffer.setTextColor(lgfx::color888(0, 200, 0));
    const float clat = cosf(radians((float)lat)); // scale longitude delta (see IsOverhead)
    for (int r = 0; r < LIST_ROWS; ++r) {
        const int idx = listScroll + r;
        if (idx >= (int)order.size()) break;
        auto it = trackedAircraft.find(order[idx]);
        if (it == trackedAircraft.end()) continue;
        const TrackedAircraft& t = it->second;

        String cs = t.state.callsign;
        cs.trim();
        if (cs.isEmpty()) { cs = order[idx]; cs.toUpperCase(); }
        const String type = t.typeCode.isEmpty() ? "--" : t.typeCode;
        const String alt = String(lroundf(t.state.baroAltitude * METRES_TO_FEET)) + "ft";

        auto [la, lo] = t.GetDisplayPosition();
        const float dLa = la - (float)lat, dLo = (lo - (float)lon) * clat;
        float dist = sqrtf(dLa * dLa + dLo * dLo) * 111.0f; // degrees -> km
        const String distStr = units::FormatKm(dist, rangeUnit);

        const int y = LIST_ROW_TOP + r * LIST_ROW_H;
        uint32_t rowColor = lgfx::color888(0, 200, 0);
        if (const SpecialAircraft::Class sc = SpecialClassOf(t); sc != SpecialAircraft::Class::None)
            rowColor = SpecialColor(sc);              // military/special/heli
        if (MatchesWatchlist(t))         rowColor = lgfx::color888(255, 140, 0); // amber
        if (MatchesHighlight(t))         rowColor = hlColor888();                 // "Color these aircraft"
        if (order[idx] == pinnedIcao)    rowColor = lgfx::color888(255, 255, 255); // pin wins
        backbuffer.setTextColor(rowColor);

        // ---- the columns, bounded by the glass at THIS row ------------------
        //
        // NOT CURRENTLY CLIPPING, AND THAT IS WHY IT IS WORTH DOING NOW.
        // Measured on a 240: the tightest row is the first (y=40), where the
        // chord leaves x = 35..205 against a block of 40..200 -- five pixels of
        // margin on the altitude column. It fits by luck rather than by rule,
        // and the rule it lacks is the same one the card was missing this
        // afternoon and the bearing face the day before.
        //
        // A ROW IS NOT A CENTRED STRING, so FitToDisc is the wrong tool here:
        // these are four LEFT-ALIGNED columns at fixed offsets, and truncating
        // one with an ellipsis would leave "3800..." reading as an altitude.
        // The columns are already in priority order left to right -- who, what,
        // how far, how high -- so a column that will not fit is DROPPED, from
        // the right, and the ones that fit stay exact.
        //
        // Dropping beats truncating for the same reason the local face's readout
        // drops fields rather than ellipsising them: a cut number is a wrong
        // number, and an absent one is visibly absent.
        const int rowAvail = ChordWidthPx(y, lineH);
        const int xMin = cx - rowAvail / 2;
        const int xMax = cx + rowAvail / 2;
        const auto col = [&](const String& s, int x) {
            if (s.isEmpty() || x < xMin) return;
            if (x + (int)backbuffer.textWidth(s) > xMax) return;
            backbuffer.drawString(s, x, y);
        };
        col(cs,      lx + LIST_COL_CS);
        col(type,    lx + LIST_COL_TYPE);
        col(distStr, lx + LIST_COL_DIST);
        col(alt,     lx + LIST_COL_ALT);
    }
}

void AircraftManager::DrawStats(BandCanvas& backbuffer)
{
    constexpr int cx = SCREEN_SIZE_DIV_2;
    backbuffer.setTextSize(1);

    // Same one-funnel treatment as the detail card: every centred string on this
    // face passes through here, so fitting it here covers the two headers and
    // anything added later without a second decision.
    const int lineH = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;
    auto centered = [&](const String& s, int y) {
        const String fit = FitToDisc(backbuffer, s, y, lineH);
        if (fit.isEmpty()) return;
        backbuffer.drawString(fit, cx - (int)backbuffer.textWidth(fit) / 2, y);
    };

    // snapshot over the airborne contacts
    int count = 0;
    String highIcao, fastIcao, nearIcao;
    float maxAlt = -1e30f, maxVel = -1e30f, minD2 = 1e30f;
    const float clat = cosf(radians((float)lat)); // scale longitude delta (see IsOverhead)
    for (auto& [icao, t] : trackedAircraft) {
        if (t.state.onGround) continue;
        ++count;
        if (t.state.baroAltitude > maxAlt) { maxAlt = t.state.baroAltitude; highIcao = icao; }
        if (t.state.velocity > maxVel)     { maxVel = t.state.velocity; fastIcao = icao; }
        auto [la, lo] = t.GetDisplayPosition();
        const float dLa = la - (float)lat, dLo = (lo - (float)lon) * clat;
        const float d2 = dLa * dLa + dLo * dLo;
        if (d2 < minD2) { minD2 = d2; nearIcao = icao; }
    }

    auto label = [&](const String& icao) -> String {
        auto it = trackedAircraft.find(icao);
        if (it == trackedAircraft.end()) return "-";
        String cs = it->second.state.callsign;
        cs.trim();
        if (cs.isEmpty()) { cs = icao; cs.toUpperCase(); }
        return cs;
    };

    backbuffer.setTextColor(lgfx::color888(0, 255, 0));
    centered("STATS", 14);

    int y = 48;
    const int lh = backbuffer.fontHeight() + 10;
    const int clockRow = chromebox::ClockRowY(SCREEN_SIZE); // DrawClock's row, stated once in ChromeBox.h

    // RESERVED, not space-guarded: the "Reset WiFi" control gets its own row just
    // above the clock, and everything else stops short of it. It used to be drawn
    // last like any other line, which meant a busy scope silently deleted it --
    // HIGH/FAST/NEAR, the leaderboard and the feed block consumed the budget, `y`
    // passed the limit, and the row (and with it its tap target, which is derived
    // from the drawn bounds) simply never appeared. The one control a customer
    // needs when the device is off the network cannot be the first thing crowded
    // out by scoreboard rows.
    const int wifiRowTop = clockRow - lh - 2;

    // THE ADDRESS GETS THE SAME TREATMENT, for the same reason and after the same
    // failure. The paragraph above describes a bug that was fixed for the Reset
    // WiFi control and left in place for the line directly under it: the host name
    // was drawn last in the flow, so a busy scope silently deleted it, and it was
    // reported missing from a device whose only visible fault was that it had
    // things to show. "Drawn last, and only as far as it fits" is exactly the
    // policy that made the reset row vanish.
    //
    // It belongs next to the reset control on merit, not just for layout: both are
    // what a customer needs when something has gone wrong. The reset row is how you
    // get the device back on a network; this is how you reach it once it is on one.
    // Neither can be the first thing crowded out by scoreboard rows.
    //
    // The name is reserved and the IP is not, because the name is the thing you
    // type and the IP is the fallback for when mDNS does not resolve. That leaves
    // the IP sitting ABOVE the name when there is room for it, which reads slightly
    // out of order -- accepted deliberately, because the alternative is spending a
    // second guaranteed row on the less useful of the two on a 240 px panel.
    // THE CEILING COMES FROM THE PRIORITY TABLE, not from an arithmetic edit
    // here. statsrows::RESERVED_ROWS is the single statement of how many rows
    // are held back, so reserving another one is a one-line change in that
    // header rather than three numbers in the middle of a 300-line function --
    // which is how the ceiling and the reserved set drifted apart before.
    const int addrRowTop = wifiRowTop - lh;                         // the IP (reserved)
    const int clockTop   = statsrows::ClockTopFor(clockRow, lh);

    backbuffer.setTextColor(lgfx::color888(0, 200, 0));

    // ---- THE GAP BUG: whitespace was charged for content never drawn -------
    //
    // `line()` is guarded and will not advance y past the ceiling. The block
    // gaps were bare `y += 6` statements and were NOT, so a block whose heading
    // did not fit still consumed its gap -- spending budget on a row that was
    // never rendered, and pushing y past the ceiling using whitespace alone.
    //
    // The gap is now PENDING until something actually draws. Deferring it is the
    // fix rather than guarding it, because a guarded gap still has to guess
    // whether the next line will fit; a deferred one simply never applies unless
    // it does. Latent anywhere this pattern is used, not only here.
    // ONE implementation of the budget, in the header, host-tested. These are
    // thin wrappers so the existing call sites read unchanged; `y` is kept in
    // step because several blocks still test it directly.
    statsrows::Budget budget{ y, lh, clockTop, 0 };
    // RE-SYNC FROM `y` ON EVERY CALL. A few blocks still advance `y` directly
    // (the hourly sparkline), and a budget that assumed it owned `y` would drift
    // silently past them -- which is the same class of bug as the one being
    // fixed. The pending gap lives in the struct and survives the sync.
    auto gap = [&](int px) { budget.y = y; budget.Gap(px); };

    auto line = [&](const String& s) {
        budget.y = y;
        const int at = budget.Take();
        if (at < 0) return;          // no room even with the gap; gap stays queued
        centered(s, at);
        y = budget.y;
    };

    // Ellipsise a string that will not fit the round face at row `yTop`.
    //
    // Every other row here is bounded by construction -- callsigns, ICAO hexes, formatted
    // numbers -- so only user-supplied text needs this. A round screen has no margin to
    // absorb an overrun: there is no edge to clip against, the glyphs simply run off the
    // glass, and a 32-character SSID is both legal and not rare.
    //
    // Width is the chord, measured at whichever edge of the glyph band sits FARTHER from
    // the centre line: the text occupies yTop..yTop+lh, and the narrower end is the one
    // that decides whether it fits.
    // The geometry moved to Layout.h (ChordWidthPx) and the ellipsis to
    // FitToDisc, because the local face's bottom readout ran off both ends of
    // the curve for exactly this reason and a second copy would have drifted
    // from this one. Kept as a named lambda so the call sites below read the
    // same as they did.
    auto fitted = [&](const String& s, int yTop) -> String {
        return FitToDisc(backbuffer, s, yTop, lh);
    };

    line(String(count) + " aircraft");
    if (count > 0) {
        line("High " + label(highIcao) + " " + String(lroundf(maxAlt * METRES_TO_FEET)) + "ft");
        line("Fast " + label(fastIcao) + " " + String(lroundf(maxVel * MS_TO_KNOTS)) + "kt");
        float distance = sqrtf(minD2) * 111.0f;
        line("Near " + label(nearIcao) + " " + units::FormatKm(distance, rangeUnit));
    }

    // TODAY -- contacts since local midnight, peak simultaneous count, busiest
    // hour + an hourly sparkline. RAM-only session stats (see the members).
    // Heading + at least one content row, or not at all. See Budget::FitsRows.
    if (todayContacts > 0 && (budget.y = y, budget.FitsRows(2))) {
        gap(6);
        backbuffer.setTextColor(lgfx::color888(0, 255, 0));
        line("TODAY");
        backbuffer.setTextColor(lgfx::color888(0, 200, 0));
        line(String(todayContacts) + " contacts  peak " + String(todayPeak));

        int busiest = -1;
        uint16_t maxC = 0;
        for (int h = 0; h < 24; ++h)
            if (todayHourCounts[h] > maxC) { maxC = todayHourCounts[h]; busiest = h; }
        if (busiest >= 0)
            line("busiest " + String(busiest) + ":00 (" + String(maxC) + ")");

        // 24-hour sparkline: one thin bar per hour, busiest hour full-bright
        if (maxC > 0 && y + 12 <= clockTop) {
            constexpr int BW = 3, GAP = 1;
            const int W = 24 * (BW + GAP) - GAP;
            const int x0 = cx - W / 2;
            const int base = y + 10;
            for (int h = 0; h < 24; ++h) {
                const int bh = todayHourCounts[h] == 0
                    ? 1 : 1 + (todayHourCounts[h] * 9) / maxC;
                backbuffer.fillRect(x0 + h * (BW + GAP), base - bh, BW, bh,
                                    h == busiest ? lgfx::color888(0, 255, 0)
                                                 : lgfx::color888(0, 120, 0));
            }
            // NOT gap(). THIS IS A SPACE RESERVATION FOR CONTENT ALREADY DRAWN,
            // not a gap queued before the next row -- the bars occupy y..y+10
            // and this is what steps past them. Converting it to a deferred gap
            // (2026-09-15) made the next row draw straight THROUGH the
            // sparkline, seen on glass as a bar through "AIRCRAFT OF THE DAY".
            //
            // The distinction is the whole point of the gap mechanism and is
            // easy to miss: `y +=` appears identically in both roles. A gap is
            // deferred because it may buy nothing; a reservation is immediate
            // because the pixels are already on the screen.
            y += 16;
        }
    }

    // AIRCRAFT OF THE DAY -- the day's single most notable catch (see
    // ConsiderAircraftOfDay). Only shows once something's been logged today.
    if (!aotdCallsign.isEmpty() && (budget.y = y, budget.FitsRows(2))) {
        gap(6);
        backbuffer.setTextColor(lgfx::color888(255, 210, 0)); // gold: a highlight
        line("AIRCRAFT OF THE DAY");
        backbuffer.setTextColor(lgfx::color888(0, 200, 0));
        line(aotdCallsign + "  " + aotdReason);
        if (!aotdLabel.isEmpty())
            line(aotdLabel);
    }

    // spotting logbook totals (the persistent "lifelist")
    if (logbookEnabled && (budget.y = y, budget.FitsRows(2))) {
        gap(6);
        backbuffer.setTextColor(lgfx::color888(0, 255, 0));
        line("LIFELIST");
        backbuffer.setTextColor(lgfx::color888(0, 200, 0));
        // CLAIMED / SEEN, and it REPLACES the old counts rather than adding a row.
        // Every line here is space-guarded and silently dropped when the face
        // fills (that is how the Reset-WiFi row once vanished -- see the reserved
        // row above), so the gap has to earn its place from the existing budget.
        //
        // It lives here, not in the LEADERBOARD block below, because that block is
        // behind an opt-in AND a returned standing. The gap is local, always
        // available, and it is the number that makes somebody want to tap -- so it
        // must not be hidden behind a cloud feature the owner may never enable.
        // CLAIMED COUNTS ONLY, no denominator. "75/220" invited the reading that
        // 220 is how many types there are; it is how many this device has stored,
        // and once a store hits its cap it is the cap rather than a truth about
        // the sky. A number that changes meaning when a limit is reached should
        // not be shown as a total on a face with no room to explain it. The gap
        // worth closing still exists and is still shown -- on the Collection page,
        // where the unclaimed entries are visible as chips you can actually go
        // and get, and where there is room to label the second number "seen".
        line(String(logbook.ClaimedTypeCount()) + " types claimed");
        line(String(logbook.ClaimedOperatorCount()) + " operators  " +
             String(logbook.ClaimedCountryCount()) + " countries");
        line(String(logbook.Contacts()) + " contacts seen");

        // lifetime record holders, one compact line: highest / fastest / closest ever
        const Logbook::Record& rh = logbook.HighRecord();
        const Logbook::Record& rf = logbook.FastRecord();
        const Logbook::Record& rn = logbook.NearRecord();
        if (rh.set || rf.set || rn.set) {
            String best = "Best";
            if (rh.set) best += " " + String(lroundf(rh.value / 1000.0f)) + "kft";
            if (rf.set) best += " " + String(lroundf(rf.value)) + "kt";
            if (rn.set) {
                float d = rn.value;
                best += " " + units::FormatKm(d, rangeUnit);
            }
            line(best);
        }
    }

#ifdef FEATURE_CLOUD_FEED
    // LEADERBOARD -- this device's public standing, once a submit has returned
    // one. Opt-in; shown only when enabled and a rank has arrived.
    if (lbEnabled && lbHaveStanding && (budget.y = y, budget.FitsRows(2))) {
        gap(6);
        backbuffer.setTextColor(lgfx::color888(255, 210, 0)); // gold: a score
        line("LEADERBOARD");
        backbuffer.setTextColor(lgfx::color888(0, 200, 0));
        String rankLine = "#" + String(lbRank);
        if (lbTotal > 0) rankLine += "/" + String(lbTotal);
        rankLine += "  " + String(lbPoints) + " pts";
        line(rankLine);
        if (lbSeasonRank > 0)
            line("season #" + String(lbSeasonRank) + "  " + String(lbSeasonPoints) + " pts");
        if (!lbRarestType.isEmpty())
            line("rarest " + lbRarestType + " (" + String(lbRarestPct) + "%)");
    }
#endif

    // FEED health -- source, honest data age (device wait + server-side lag),
    // poll cadence, and hard-fail count. Most valuable to local-receiver users
    // (Blipscope doubles as a monitor for their dump1090/readsb), and it makes a
    // quietly failing feed diagnosable from the device itself. Space-guarded per
    // line like THIS DEVICE below so the small C3 panel never collides.
    {
        const char* src =
#ifdef FEATURE_CLOUD_FEED
            useCloudSource ? "cloud" :
#endif
            (useLocalSource ? "local" : "OpenSky");

        String ageStr = "--";
        if (lastGoodDataMs != 0) {
            const unsigned long ageS = (millis() - lastGoodDataMs + dataLagAtMergeMs) / 1000UL;
            ageStr = String(ageS) + "s";
        }
        const bool stale = IsDataStale();

        if (y + lh <= clockTop) {
            gap(6);
            backbuffer.setTextColor(stale ? lgfx::color888(255, 176, 0)   // amber: worth a look
                                          : lgfx::color888(0, 255, 0));
            line(String("FEED ") + src + " " + ageStr + (stale ? " STALE" : ""));
        }
        if (y + lh <= clockTop) {
            backbuffer.setTextColor(lgfx::color888(0, 200, 0));
            line("poll " + String(CurrentPollIntervalMs() / 1000UL) + "s  fails " +
                 String(FetchHardFailCount()));
        }
    }

    // live tilt from the on-board IMU (HAS_IMU boards) -- proves the sensor is alive and gives
    // the Stats screen something board-specific. Signed degrees: P = pitch, R = roll.
    if constexpr (variant::HAS_IMU) {
        if (imuValid) {
            gap(6);
            backbuffer.setTextColor(lgfx::color888(0, 200, 0));
            char buf[24];
            snprintf(buf, sizeof(buf), "Tilt P%+d R%+d", (int)lroundf(imuPitch), (int)lroundf(imuRoll));
            line(String(buf));
        }
    }

    // NETWORK -- the first thing a customer looks for when "it stopped working",
    // and the answer to the question they actually have ("is it even on my WiFi?").
    // The reset row directly beneath it is the recovery path that does NOT require
    // the network, unlike the /reset-wifi button on the config page. Its bounds are
    // recorded for HandleTap; -1 means it wasn't drawn this frame (no room), and
    // then it cannot be tapped either -- the hit test and the pixels agree by
    // construction.
    {
        const bool up = WiFi.status() == WL_CONNECTED;

        // The SSID line is a nicety and stays space-guarded -- it answers "is it
        // even on my WiFi?", but it is not the thing that must survive.
        if (y + lh <= clockTop) {
            gap(6);
            backbuffer.setTextColor(up ? lgfx::color888(0, 255, 0) : lgfx::color888(255, 176, 0));
            String ssid = up ? WiFi.SSID() : String();
            if (up && ssid.isEmpty()) ssid = "(unnamed)";
            // The SSID is the only string on this screen the customer chose, so it is the
            // only one that can be any length at all -- fit it to the chord at its row.
            line(up ? fitted("Wi-Fi " + ssid, y) : String("Wi-Fi NOT CONNECTED"));
        }

        // The control itself is drawn UNCONDITIONALLY in its reserved row.
        //
        // Counting down OUT LOUD is not decoration. Silent detection would be
        // worse than none: the customer has to know both that it is working and
        // that letting go cancels, and a destructive action they cannot see
        // progressing is one they cannot abort. Same wording as the boot-time
        // reset, because it is the same gesture doing the same thing.
        // A TAP, and it opens a menu rather than doing anything. Nothing
        // destructive happens on this screen at all now -- which is what makes a
        // single stray contact here harmless (#165's accident lands on a menu
        // with a large Cancel, not on a wipe).
        // MOVED TO CONNECT (2026-09-15). The reset control and the address are
        // the same job -- "my device is unreachable, get me back in" -- and they
        // were on different screens. Connect now carries both, which is also
        // what lets Stats reserve NOTHING and stop evicting its own content.
    }

    // THIS DEVICE -- the name only. The IP moved to the Connect screen, which
    // has room for it, a QR of it, and the device id beside it. Keeping a second
    // copy here was how the two drifted in the first place.
    gap(6);
    backbuffer.setTextColor(lgfx::color888(0, 200, 0));
    line(DeviceIdentity::Name() + ".local");
}


/**
 * CONNECT -- how to reach this device, on the device.
 *
 * THE FAILURE THIS ANSWERS. A customer whose board says NEEDS VERIFY has to open
 * the config page to fix it, and until now the address for that page lived on
 * the Stats face where it was space-guarded and evicted by any device with a
 * lifelist. The error and its remedy were on different screens, and the remedy's
 * location was the first thing crowded out. See docs/stats-address-priority.md.
 *
 * PRIORITY ORDER, the same one declared in StatsRowPriority.h so the drop order
 * is stated once rather than emerging from the order these lines happen to be
 * written: the QR, then the address as text, then the name, then the device id.
 *
 * THE DEVICE ID EARNS ITS PLACE INDEPENDENTLY of the QR. It is a salted hash and
 * it appears nowhere else on the device -- only on the config page. So a
 * customer who cannot reach that page cannot tell us which unit they hold. That
 * happened this week, and it cost an afternoon of reading enrolment dates to
 * work out which board was which.
 */
void AircraftManager::DrawConnect(BandCanvas& backbuffer)
{
    constexpr int cx = SCREEN_SIZE_DIV_2;
    backbuffer.fillScreen(lgfx::color888(0, 0, 0));
    backbuffer.setTextSize(1);
    const int lineH = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;

    auto centred = [&](const String& s, int y, uint32_t colour) {
        const String fit = FitToDisc(backbuffer, s, y, lineH);
        if (fit.isEmpty()) return;
        backbuffer.setTextColor(colour);
        backbuffer.drawString(fit, cx - (int)backbuffer.textWidth(fit) / 2, y);
    };

    // AP MODE IS A FIRST-CLASS STATE, not an empty screen. With no link the
    // device is serving its portal at 192.168.4.1, which is a real address the
    // owner can reach right now. A blank face would say nothing, and a stale LAN
    // IP that no longer routes would be worse than nothing.
    const bool joined = (WiFi.status() == WL_CONNECTED)
                        && (WiFi.localIP() != IPAddress((uint32_t)0));
    const String addr = joined ? WiFi.localIP().toString() : String("192.168.4.1");
    const String url  = "http://" + addr;

    // FIVE PIXELS PER MODULE, AND THE FIRST ATTEMPT AT FOUR IS WHY.
    //
    // At 4 px a phone LOCKED ON to the symbol -- it drew a box around it -- and
    // then offered nothing. That is the signature of the finder patterns
    // resolving while the data grid does not: a finder is 7 modules (28 px at
    // that size) and easy, while the data modules were 4 px and below what the
    // camera could separate. A QR that is detected but not decoded is worse than
    // none, because it looks like it ought to work.
    //
    // The arithmetic bounds the fix. A v2 symbol is 25 modules plus the
    // mandatory 4-module quiet zone each side = 33. The largest square inside a
    // 240 px circle is 169 px, so 5 px (165) is the LARGEST that fits the disc
    // -- 6 px (198) would put the corners, and with them the finder patterns,
    // off the glass.
    //
    // WHAT THAT COSTS, stated rather than quietly dropped: the symbol now spans
    // y 37..202, so only one text row fits below it and one above. The device
    // name loses its place here; the address and the device id keep theirs,
    // which is the priority order in StatsRowPriority.h. The name is on the
    // Stats face and is the setup hotspot's SSID; the id is on neither.
    // FOUR PIXELS PER MODULE. The earlier failure here was NOT size -- it was a
    // version-1 symbol carrying an overflowed payload, which no amount of pixels
    // could have fixed (see QrRender.h). With the encoding correct, 132 px scans,
    // and the smaller symbol buys back the rows that make this screen useful
    // when a camera will not cooperate at all.
    // THE HEADLINE, AND ONLY WHEN IT IS THE ANSWER. With no location set this is
    // now the BOOT screen, so it has to say what the device wants rather than
    // only how to reach the page. With a location set, Connect is the "my device
    // is unreachable" utility screen it has always been and needs no headline.
    //
    // y=14 IS MEASURED, NOT CHOSEN. The row is 8 px tall, the disc leaves 108 px
    // of chord there, "SET YOUR LOCATION" is 102 px at text size 1, and the QR
    // below starts at y=24. Six pixels of margin is thin enough to be worth a
    // fallback: FitToDisc returns empty rather than truncating, so a string that
    // does not fit is not drawn AT ALL -- and an invisible headline on the one
    // screen whose whole job is to ask for something is the defect this change
    // exists to fix, reintroduced one layer down.
    if (!hasLocation) {
        const int titleY = connectlayout::TITLE_Y;
        String title = "SET YOUR LOCATION";
        if (FitToDisc(backbuffer, title, titleY, lineH).isEmpty())
            title = "SET LOCATION";           // 72 px, fits from y=8
        centred(title, titleY, lgfx::color888(255, 176, 0));
    }

    const bool drew = qr::Draw(backbuffer, url.c_str(), cx, connectlayout::QR_CY, connectlayout::QR_PX);

    // TOUCH UNAVAILABLE ON CONNECT: the strip's three lines take the rows under the URL
    // (ConnectRowsFor), never the QR or the URL -- this is the screen a customer scans, and
    // an unconfigured unit lands here by itself. DrawTouchUnavailable stays off Connect.
    const bool strip = touchCap.Shown();

    if (!drew) {
        // No half-drawn symbol. The text becomes the whole screen.
        centred("CONNECT", 70, lgfx::color888(0, 255, 0));
        centred(url, 100, lgfx::color888(0, 255, 0));
        centred(DeviceIdentity::LeaderboardId(), 120, lgfx::color888(0, 140, 0));
    } else {
        // THE ADDRESS AS TEXT, ALWAYS -- never only as a code. Some phones are
        // locked down, some people would rather type, and a code that will not
        // scan with no visible fallback is the same dead end one layer in.
        centred(url, connectlayout::URL_Y, lgfx::color888(0, 255, 0));

        // The device id appears NOWHERE else on the device -- only on the config
        // page, which is the page an unreachable customer cannot open. That is
        // why it earns a row here on its own merits, QR or no QR.
        if (!strip)
            centred(DeviceIdentity::LeaderboardId(), connectlayout::ID_Y, lgfx::color888(0, 140, 0));

        // THE AP TRAP. A phone still joined to the device's own setup hotspot is
        // on 192.168.4.x and cannot reach a 192.168.1.x address. It scans the
        // code perfectly and fails to load it, and the owner concludes the code
        // is broken -- or the product is.
        if (joined && !strip)
            centred("phone on home wifi?", connectlayout::HINT_Y, lgfx::color888(150, 150, 0));
    }

    if (strip) {
        // Drawn directly, not through FitToDisc: each row is host-tested to fit its chord
        // (test_touch_wedge.cpp), and a support address or id quietly shortened to fit would
        // be worse than one that visibly ran off the glass.
        const touchwedge::Strip st = touchwedge::StripFor(DeviceIdentity::LeaderboardId().c_str());
        const touchwedge::ConnectRows rows = touchwedge::ConnectRowsFor(st);
        for (const touchwedge::ConnectRow& r : rows.row) {
            backbuffer.setTextColor(r.headline ? lgfx::color888(255, 176, 0) : lgfx::color888(255, 255, 255));
            backbuffer.drawString(r.text, cx - (int)backbuffer.textWidth(r.text) / 2, r.y);
        }
        resetRowY0 = resetRowY1 = -1;   // no Reset row drawn, so no Reset tap target
        return;
    }

    // THE RESET CONTROL, moved here from Stats. It belongs with the address:
    // both answer "my device is unreachable". A TAP opens a menu rather than
    // doing anything -- nothing destructive happens on this screen, so a stray
    // contact lands on a menu with a large Cancel rather than on a wipe.
    const int resetY = connectlayout::RESET_Y;
    backbuffer.setTextColor(lgfx::color888(0, 200, 0));
    centred("[ Reset ]", resetY, lgfx::color888(0, 200, 0));
    // Tap target = the drawn row, padded to a fingertip, derived from the same
    // constant the text uses so the hit box cannot drift from the pixels.
    resetRowY0 = resetY - connectlayout::RESET_HIT_ABOVE;
    resetRowY1 = resetY + lineH;
}

void AircraftManager::DrawScreenIndicator(BandCanvas& backbuffer) const
{
    // Where each dot sits is ChromeBox.h's: the badge step keeps tags out of the same rect (REG_BADGES I8).
    const int y = chromebox::DotsRowY(SCREEN_SIZE);
    // Dots for the screens a swipe can REACH, not for the enum. Follow is a
    // modal and is never in the carousel, so it never gets a dot: a dot for a
    // screen no swipe can select is a promise the device does not keep, which
    // is the same reason AdvanceScreen skips it rather than counting to four.
    //
    // From the one rule (InCarousel), never a state test. While a session follow was
    // running the old test said "visible" and drew a FOURTH dot -- on a face
    // the customer had reached by tapping a card -- advertising a swipe target
    // that AdvanceScreen refuses to walk to.
    const int shown = CarouselCount();
    int slot = 0;
    for (int i = 0; i < SCREEN_COUNT; ++i) {
        if (!InCarousel((Screen)i))
            continue;
        const bool active = (i == (int)screen);
        backbuffer.fillCircle(chromebox::DotX(shown, slot, SCREEN_SIZE), y,
                              active ? chromebox::DOT_R_ACTIVE : chromebox::DOT_R_IDLE,
                              active ? lgfx::color888(0, 255, 0) : lgfx::color888(0, 80, 0));
        ++slot;
    }
}

void AircraftManager::DrawClock(BandCanvas& backbuffer) const
{
    const time_t utc = time(nullptr);
    if (!chromebox::ClockShown((long long)utc)) return; // NTP not synced yet

    const time_t local = utc + utcOffsetSec;
    struct tm t;
    gmtime_r(&local, &t);
    char buf[6];
    snprintf(buf, sizeof(buf), "%02d:%02d", t.tm_hour, t.tm_min);

    // ON THE FOLLOW SCREEN THIS SLOT CARRIES ARRIVAL, NOT NOW.
    //
    // Every other screen already shows the current time, and on a face whose
    // hero slot is counting DOWN ("43m TO ARRIVAL") the useful companion is the
    // clock time that countdown lands on -- not a second copy of now.
    //
    // ALWAYS LABELLED "ARR", never a bare number. A clock that means something
    // different on one screen is a clock that lies: 18:45 on Radar is the time,
    // and an unlabelled 18:45 here would read as the time while meaning
    // something else entirely. The label is what makes the reuse honest, so it
    // is not optional and there is no branch that omits it.
    //
    // Falls back to the wall clock whenever an arrival cannot be computed --
    // MinutesToArrival declines rather than guess at an unknown groundspeed --
    // because the alternative is an empty slot on every screen but this one.
    String out = buf;
    uint32_t ink = lgfx::color888(0, 170, 0);
    if (screen == Screen::Follow) {
        const RouteView v = FollowRouteView();
        const int mins = FollowMinutesToArrival(v);
        if (mins >= 0) {
            const time_t arrive = local + (time_t)mins * 60;
            struct tm a;
            gmtime_r(&arrive, &a);
            char ab[16];
            snprintf(ab, sizeof(ab), "ARR %02d:%02d", a.tm_hour, a.tm_min);
            out = ab;
            // THE CONFIDENCE TREATMENT IS ONE TREATMENT, NOT FOUR.
            //
            // This was a hardcoded green and it STAYED green in NO COVERAGE,
            // while the hero dimmed, the band ahead went dashed, the bearing
            // wedge faded to 40% and everything else turned amber. A slot
            // holding full-confidence styling while the rest of the face says
            // "inferred" is not a fifth signal, it contradicts the other four --
            // and this is the most inferred number on the screen there, resting
            // on a dead-reckoned position AND an assumed groundspeed.
            //
            // So it takes the state's colour and the same 0.55 fade 8 gives the
            // estimated readout, from the two functions the face already uses.
            ink = FollowStateColour(v.st, /*benignApproach=*/true);
            // THE SAME CONDITION THE HERO USES, not a similar one. The first
            // version faded on IsAbsent, which is a SUPERSET: ApproachLost is
            // absent, so the arrival time dimmed while the hero above it stayed
            // full green -- reintroducing the split treatment one state over
            // from where it was fixed. 8 fades the estimated readout in
            // NO COVERAGE specifically, because that is where the position is
            // dead-reckoned rather than last-known.
            if (v.st == follow::State::NoCoverage)
                ink = FollowFade(ink, 0.55f);
        }
    }

    backbuffer.setTextSize(1);
    const int cw = (int)backbuffer.textWidth(out);
    // The clock's box is ChromeBox.h's: the badge step keeps tags out of the same rect (REG_BADGES I7).
    const int lineH = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;
    const chromebox::Rect cbox = chromebox::ClockBox(cw, lineH, SCREEN_SIZE);
    const int cy = cbox.y0;
    // A PLATE ON THE FOLLOW SCREEN, AND ONLY THERE. Every other screen puts this
    // row over the dark background it was designed against. Follow's globe is
    // full-bleed, so at y=210 this row sits over ocean, coastline, terminator or
    // night side depending entirely on which route is loaded -- the same
    // condition the face's own rows are plated for. It was the one row on that
    // face without the treatment, because it is drawn by a function that does
    // not know it is over a planet.
    if (screen == Screen::Follow) {
        const int pw = cw + 8;
        backbuffer.fillRect(SCREEN_SIZE_DIV_2 - pw / 2, cy - 2, pw, lineH + 4,
                            lgfx::color888(0, 0, 0));
    }
    backbuffer.setTextColor(ink);
    backbuffer.drawString(out, cbox.x0, cy);
}

// Minutes to arrival for the followed flight, or -1 when it cannot be known.
//
// Deliberately a thin wrapper over the same call the arc face makes, rather
// than a second derivation: two places computing "when does he land" from the
// same inputs is two places to drift, and the clock slot disagreeing with the
// countdown above it would be worse than showing neither.
int AircraftManager::FollowMinutesToArrival() const
{
    return FollowMinutesToArrival(FollowRouteView());
}

int AircraftManager::FollowMinutesToArrival(const RouteView& v) const
{
    // EN ROUTE FIRST, INPUTS SECOND. A jet at a gate has an origin, a
    // destination and a position -- every input this function needs -- and
    // "arrives 23:19" is still false. Availability of data is not applicability
    // of the conclusion; see follow::Machine::IsEnRoute.
    if (!follow::Machine::IsEnRoute(v.st)) return -1;
    if (!v.org.known || !v.dst.known || !v.havePos) return -1;
    const float totalKm = follow::GreatCircleKm(v.org.lat, v.org.lon, v.dst.lat, v.dst.lon);
    const float progress = follow::ProgressAlong(v.org, v.dst, v.acLat, v.acLon);
    return follow::MinutesToArrival(totalKm * (1.0f - progress), v.gsKt);
}

bool AircraftManager::NightClockActive() const
{
    if (!nightClockEnabled || !nightNow || inDetail || screen != Screen::Radar)
        return false;
    if (time(nullptr) < 1600000000)
        return false; // no NTP yet -- nothing honest to show
    for (const auto& [icao, t] : trackedAircraft)
        if (!t.state.onGround)
            return false; // traffic in range: the radar always wins
    return true;
}

// The unconfigured state, made legible.
//
// WHAT A CUSTOMER SEES WITHOUT THIS: a correct, empty radar. The sweep turns,
// the rings are drawn, nothing ever appears -- which is indistinguishable from a
// quiet sky, and stays that way forever. This is the state a factory-fresh unit
// and a just-factory-reset unit are both in, so it is the first screen a
// customer meets and the one that has to tell them what to do next.
//
// It gives the ADDRESS rather than an instruction to "open the config page",
// because the address is the part they cannot guess. Both forms are shown: the
// .local name for anything that resolves mDNS, and the raw IP for Android and
// the Windows setups that do not.
void AircraftManager::DrawNoLocation(BandCanvas& backbuffer) const
{
    constexpr int cx = SCREEN_SIZE_DIV_2;
    const int lh = SCREEN_SIZE / 16;

    backbuffer.setTextSize(1);
    auto centered = [&](const String& t, int y, uint32_t colour) {
        backbuffer.setTextColor(colour);
        backbuffer.drawString(t, cx - (int)backbuffer.textWidth(t) / 2, y);
    };

    const uint32_t amber = lgfx::color888(255, 176, 0);
    const uint32_t green = lgfx::color888(0, 200, 0);
    const uint32_t dim   = lgfx::color888(140, 140, 140);

    // A ring, so the screen still reads as a scope rather than as an error page.
    // The device is not broken and should not look it.
    backbuffer.drawCircle(cx, cx, SCREEN_SIZE_DIV_2 - 6, lgfx::color888(0, 60, 0));
    backbuffer.drawCircle(cx, cx, SCREEN_SIZE_DIV_2 / 2, lgfx::color888(0, 40, 0));

    int y = SCREEN_SIZE / 2 - lh * 2;
    centered("SET YOUR LOCATION", y, amber);
    y += lh + lh / 2;
    centered("Open the config page:", y, dim);
    y += lh;

    // The name is the stable address and comes first. The IP is the fallback and
    // is only shown once there is one -- printing "0.0.0.0" would be worse than
    // printing nothing, because it looks like an address and is not.
    centered(DeviceIdentity::Name() + ".local", y, green);
    const IPAddress ip = WiFi.localIP();
    if (WiFi.status() == WL_CONNECTED && ip[0] != 0) {
        y += lh;
        centered(ip.toString(), y, green);
    }
}

void AircraftManager::DrawNightClock(BandCanvas& backbuffer) const
{
    const time_t local = time(nullptr) + utcOffsetSec;
    struct tm t;
    gmtime_r(&local, &t);

    // HH : MM in four seven-segment cells + a blinking colon, centred. All
    // geometry scales from SCREEN_SIZE so every panel gets the same face.
    const int cellW  = SCREEN_SIZE * 3 / 20;
    const int cellH  = SCREEN_SIZE / 4;
    const int gap    = SCREEN_SIZE / 40;
    const int colonW = cellW / 2;
    const int total  = 4 * cellW + colonW + 4 * gap;
    int x = (SCREEN_SIZE - total) / 2;
    const int y = (SCREEN_SIZE - cellH) / 2;

    // dim green LED look, matching the radar palette at night
    const uint32_t LIT   = lgfx::color888(0, 190, 0);
    const uint32_t GHOST = lgfx::color888(0, 22, 0);
    const uint32_t BLOOM = lgfx::color888(0, 64, 0);

    sevenseg::DrawSevenSeg(backbuffer, x, y, cellW, cellH, t.tm_hour / 10, LIT, GHOST, BLOOM);
    x += cellW + gap;
    sevenseg::DrawSevenSeg(backbuffer, x, y, cellW, cellH, t.tm_hour % 10, LIT, GHOST, BLOOM);
    x += cellW + gap;
    sevenseg::DrawColon(backbuffer, x, y, colonW, cellH, (t.tm_sec & 1) == 0, LIT, GHOST);
    x += colonW + gap;
    sevenseg::DrawSevenSeg(backbuffer, x, y, cellW, cellH, t.tm_min / 10, LIT, GHOST, BLOOM);
    x += cellW + gap;
    sevenseg::DrawSevenSeg(backbuffer, x, y, cellW, cellH, t.tm_min % 10, LIT, GHOST, BLOOM);
}

void AircraftManager::UpdateBrightness()
{
    const unsigned long now = millis();
    // `lastBrightnessCheck = 0` means DUE NOW, and two call sites already set it
    // meaning exactly that ("re-evaluate dimming promptly after a reload"). The
    // old guard did not honour it: at boot, millis() is a few thousand and
    // `now - 0 < 20000` is true, so the first evaluation was delayed until 20 s
    // uptime. That delay is the width of the flash.
    if (lastBrightnessCheck != 0 && now - lastBrightnessCheck < 20000)
        return; // otherwise re-evaluate every 20s
    lastBrightnessCheck = now;

    uint8_t target = configuredBrightness;

    const time_t utc = time(nullptr);
    const bool synced = utc > 1600000000; // NTP has set the clock (>~2020)

    // AN UNSYNCED CLOCK IS NOT EVIDENCE OF DAYTIME.
    //
    // This used to read `synced && isNightNow(...)`, so before NTP lands the
    // verdict was "day" and the target became full brightness -- the second
    // cause of the reboot flash, and the one that would have survived fixing
    // Initialise alone. It is the shape CLAUDE.md calls out at ProgressAlong's
    // clamp: converting "I do not know" into a plausible, reassuring value.
    //
    // With no clock there is no verdict, so make no change. Whatever first light
    // put on the panel -- the carried level, or the base level on a fresh unit --
    // stays until the clock can actually answer the question.
    if (!synced && !nightoverride::FORCE_NIGHT) return;
    // The override supplies the CONDITION only; the `autoDim && night` rule
    // below is untouched production logic, so a board with auto-dim off still
    // does not dim and the bench run is invalid for the same reason a real
    // night would be. See include/NightOverride.h.
    const bool night = nightoverride::Resolve(
        dimnight::IsNight(synced, hasLocation, [&] { return isNightNow(lat, lon, utc); }));
    nightNow = night; // cached for NightClockActive (same 20 s cadence)
    if (autoDim && night) {
        target = configuredBrightness / 5; // ~20% of day level at night
        if (target < 10) target = 10;
    }

    // An active visual alert may punch through the night dim (config
    // "visual-night") so the ring/flash is actually visible across a dark room.
    // UpdateVisualAlerts resets the 20 s throttle on state changes, so the
    // override engages -- and releases -- the frame the alert starts/ends.
    if (visualAlertActive && visualNightOverride)
        target = configuredBrightness;

    if (target != currentBrightness) {
        brightlog::Applied(target < configuredBrightness ? "dim/night" : "dim/day", target);
        tft.setBrightness(target);
        currentBrightness = target;
        // Carried across a reboot so the next boot's FIRST light matches this,
        // instead of flashing full-bright at 03:00. Written here rather than at
        // the reboot because this is where the value is known, and because then
        // every reboot benefits -- quiet hour, watchdog, crash, power cut --
        // without each one having to remember to participate. ~2 writes/day.
        brightcarry::Remember(target);
        Serial.printf("[dim] brightness -> %u (%s)\n",
                      target, target < configuredBrightness ? "night" : "day");
    }
}

std::vector<String> AircraftManager::SortedAircraftByDistance()
{
    std::vector<std::pair<float, String>> v;
    const float clat = cosf(radians((float)lat)); // scale longitude delta (see IsOverhead)
    for (auto& [icao, t] : trackedAircraft) {
        if (t.state.onGround) continue;
        auto [la, lo] = t.GetDisplayPosition();
        const float dLa = la - (float)lat, dLo = (lo - (float)lon) * clat;
        v.push_back({ dLa * dLa + dLo * dLo, icao });
    }
    std::sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    std::vector<String> out;
    out.reserve(v.size());
    for (auto& p : v) out.push_back(p.second);
    return out;
}

void AircraftManager::DrawRadarCircles(BandCanvas& backbuffer) const
{
    constexpr int CENTRE = SCREEN_SIZE_DIV_2 - 1;
    constexpr int OUTER = SCREEN_SIZE_DIV_2 - 1;

    backbuffer.drawCircle(CENTRE, CENTRE, OUTER, lgfx::color888(0, 200, 0));
    backbuffer.drawCircle(CENTRE, CENTRE, (OUTER / 3) * 2, lgfx::color888(0, 64, 0));
    backbuffer.drawCircle(CENTRE, CENTRE, OUTER / 3, lgfx::color888(0, 32, 0));

    backbuffer.setTextSize(1);

    // range-ring distance labels, stacked just right of the vertical centre line
    backbuffer.setTextColor(lgfx::color888(0, 110, 0));
    const int ringPx[3] = { OUTER, (OUTER / 3) * 2, OUTER / 3 };
    const float ringFrac[3] = { 1.0f, 2.0f / 3.0f, 1.0f / 3.0f };
    const int inset[3] = { RING_LABEL_OUTER_INSET, 3, 3 }; // push the outer label down off the bezel/N
    for (int i = 0; i < 3; ++i) {
        // rangeRadiusDisplay is ALREADY in display units (converted at setup),
        // so this formats the number without re-converting.
        const float value = viewRadiusDisplay * ringFrac[i];   // the VIEW radius (zoom)
        String label = String(value, value < 10.0f ? 1 : 0);
        if (i == 0) label += rangeUnit; // unit on the outer ring only
        backbuffer.drawString(label, CENTRE + 4, CENTRE - ringPx[i] + inset[i]);
    }

    // compass rose at the bezel, rotated for window-up: each cardinal sits at
    // its bearing relative to the screen-top bearing (radarUpDeg; 0 = north-up)
    backbuffer.setTextColor(lgfx::color888(0, 150, 0));
    const struct { const char* c; int bearing; } cardinals[4] =
        { {"N", 0}, {"E", 90}, {"S", 180}, {"W", 270} };
    const int labelR = CENTRE - 7;
    for (const auto& p : cardinals) {
        const float a = radians((float)(p.bearing - radarUpDeg) - 90.0f);
        const int px = CENTRE + (int)lroundf(labelR * cosf(a));
        const int py = CENTRE + (int)lroundf(labelR * sinf(a));
        backbuffer.drawString(p.c, px - (int)backbuffer.textWidth(p.c) / 2, py - 4);
    }
}

void AircraftManager::DrawAirports(BandCanvas& backbuffer) const
{
    // Dim, neutral ink: geography is context, not signal, so it must never
    // compete with a blip. Cull on the scan box first -- the whole table is a
    // few hundred float compares, cheap even per band on the C3.
    const uint32_t MARK  = lgfx::color888(130, 130, 130);
    const uint32_t LABEL = lgfx::color888(100, 100, 100);
    backbuffer.setTextSize(1);
    backbuffer.setTextColor(LABEL);

    // Cull + draw one entry; shared between the two sources below.
    const auto draw = [&](float apLat, float apLon, const char* code) {
        if (fabsf(apLat - (float)lat) > (float)viewRadLat ||   // the VIEW box (zoom)
            fabsf(apLon - (float)lon) > (float)viewRadLon)
            return;
        auto [x, y] = ProjectCoordinateToScreen(apLat, apLon);
        // ONE RULE for the two boxes (include/AirportBoxes.h, CB8): the map's place names avoid exactly these,
        // so a name cannot drift onto a code. The same pixels as before: drawRect(x - 2, y - 2, 5, 5), the code at
        // (x + 5, y - 3).
        radarbox::Box mark, codeBox;
        radarbox::Airport(x, y, (int)strlen(code), &mark, &codeBox);
        backbuffer.drawRect(mark.x0, mark.y0, mark.x1 - mark.x0 + 1, mark.y1 - mark.y0 + 1, MARK);
        backbuffer.drawString(code, codeBox.x0, codeBox.y0);
    };

#ifdef FEATURE_CLOUD_FEED
    // The /api/v1/blipscope/airports long tail supersedes the baked majors once loaded. At
    // wide zooms only large/medium fields draw -- ~60 grass strips would
    // confetti a 240 px face; zoom in past ~60 km half-width and they appear.
    // The airportsMin config filter is a hard floor on top of that: a user in a
    // busy-GA area can hide the strips entirely and keep just the fields with
    // scheduled service.
    if (!cloudAirports.empty()) {
        const bool wide = viewRadLat > 0.55f; // ~60 km of half-box in degrees; zooming in reveals strips
        for (const CloudFeed::CloudAirport& ap : cloudAirports) {
            if (airportsMin == AirportsMin::LargeOnly && ap.kind != 'L')
                continue;
            if (airportsMin == AirportsMin::MedLarge && ap.kind == 'S')
                continue;
            if (airportsMin == AirportsMin::All && wide && ap.kind == 'S')
                continue; // default: only the zoom rule hides strips
            draw(ap.lat, ap.lon, ap.code);
        }
        return;
    }
#endif

    for (size_t i = 0; i < AIRPORT_COUNT; ++i) {
        const Airport& ap = AIRPORTS[i];
        draw(ap.lat, ap.lon, ap.code);
    }
}

std::pair<int, int> AircraftManager::ProjectCoordinateToScreen(float predLat, float predLon) const
{
    return ProjectAt(predLat, predLon, viewRadLat, viewRadLon);   // the VIEW radius (zoom)
}

std::pair<int, int> AircraftManager::ProjectAt(float predLat, float predLon, double rLat, double rLon) const
{
    // The projection lives in include/RadarProjection.h, ONCE: the weather layer inverts the same function
    // (docs/wx-device.md, WD1; held bit-identical to this function's old body by test_radar_projection.cpp).
    return radarproj::Project(predLat, predLon, lat, lon, rLat, rLon, rotSin, rotCos, SCREEN_SIZE);
}

bool AircraftManager::WxOutlineNow() const
{
#ifdef FEATURE_CLOUD_FEED
    // The layer is ON (the avionics ruling, 2026-11-06, Q1 and Q4): in both looks, and whatever frame is showing.
    return WxEnabled();
#else
    return false;
#endif
}

void AircraftManager::DrawWeatherNote(BandCanvas& backbuffer) const
{
#ifdef FEATURE_CLOUD_FEED
    if (wxShowing != wxpolicy::Show::OutsideCoverage) return;
    static const char kNote[] = "No weather coverage";   // WD3 (f): said, never shown as an empty (dry) overlay
    backbuffer.setTextSize(1);
    backbuffer.setTextColor(lgfx::color888(140, 140, 140));
    backbuffer.drawString(kNote, SCREEN_SIZE_DIV_2 - (int)backbuffer.textWidth(kNote) / 2, SCREEN_SIZE - 44);
#else
    (void)backbuffer;
#endif
}

bool AircraftManager::ZoomCulled(int x, int y) const
{
    if (zoomIdx >= zoomLadder.Top())
        return false;                                  // the default view culls nothing, as before zoom
    constexpr int64_t C = SCREEN_SIZE_DIV_2 - 1, R = SCREEN_SIZE_DIV_2 - 1;
    const int64_t dx = (int64_t)x - C, dy = (int64_t)y - C;   // 64-bit: a far ghost at 5 mi is huge
    return dx * dx + dy * dy > R * R;
}

void AircraftManager::DrawTouchUnavailable(BandCanvas& backbuffer) const
{
    if constexpr (!variant::TOUCH_WATCHDOG) return;
    if (screen == Screen::Connect && !inDetail) return;   // DrawConnect draws it under the URL
    // The shared strip (TouchWedgeCap.h), in the radar's own colours.
    touchCap.Draw(backbuffer, DeviceIdentity::LeaderboardId().c_str(), touchwedge::RADAR_INK, SCREEN_SIZE);
}

#ifdef TOUCH_WEDGE_BENCH
// BENCH ONLY (env:blipscope-s3-128-touchbench). The chip is dead from boot; `w` toggles it,
// `r` prints the cap's state (both shared with Weatherscope's bench, TouchBench.h), `n` steps
// the screen. Every line carries the [touch-bench] marker that check-no-bench-hooks.sh refuses
// in shipping images.
void AircraftManager::PollTouchBench()
{
    touchbench::Announce(" n=next screen");
    touchbench::Summary(touchCap, ResetReasonName());
    while (Serial.available()) {
        const int ch = Serial.read();
        if (touchbench::OnKey(ch, touchCap)) {
            continue;
        } else if (ch == 'n') {
            // With touch dead there is no swipe, so the strip's every-screen check needs a
            // way round: Radar -> List -> Stats -> Connect, through the one switch point.
            static const Screen order[] = { Screen::Radar, Screen::List, Screen::Stats, Screen::Connect };
            int at = 0;
            for (int i = 0; i < 4; ++i) if (order[i] == screen) at = i;
            EnterScreen(order[(at + 1) % 4]);
            Serial.printf("[touch-bench] t=%lu screen -> %d\n", millis(), (int)screen);
        }
    }
}
#endif

void AircraftManager::StepZoom(int dir, const char* why)
{
    radarzoom::Edge edge;
    const int idx = radarzoom::Step(zoomIdx, dir, zoomLadder, edge);
    ApplyZoom(idx, edge, why);
}

void AircraftManager::ApplyZoom(int idx, radarzoom::Edge edge, const char* why)
{
    if (zoomLadder.n == 0)
        zoomLadder = radarzoom::BuildLadder((float)rangeRadiusDisplay);
    zoomIdx = std::max(0, std::min(idx, zoomLadder.Top()));
    // EXACTLY 1.0 at the top, not step/top: the default view must be the configured
    // box bit for bit, whatever rounding the ladder's top went through.
    const double top = zoomLadder.step[zoomLadder.Top()];
    const double f = (zoomIdx == zoomLadder.Top() || top <= 0.0) ? 1.0 : zoomLadder.step[zoomIdx] / top;
    viewRadLat = radLat * f;
    viewRadLon = radLon * f;
    viewRadiusDisplay = rangeRadiusDisplay * f;
    const String value = String((long)lround(zoomLadder.step[zoomIdx])) + " " + rangeUnit;
    // Boot and a config save reset silently; every other change shows the radius.
    if (strcmp(why, "reset") != 0) {
        zoomOverlayText = value;
        if (edge == radarzoom::Edge::Max) zoomOverlayText += " max";
        if (edge == radarzoom::Edge::Min) zoomOverlayText += " min";
        zoomOverlayUntilMs = millis() + 1500UL;
    }
    Serial.printf("[zoom] %s -> %s (step %d of %d)%s\n", why, value.c_str(), zoomIdx + 1, zoomLadder.n,
                  edge == radarzoom::Edge::Max ? " at max" :
                  edge == radarzoom::Edge::Min ? " at min" : "");
}

// LONG PRESS: where a hold may toggle zoom (docs/v17-long-press-zoom.md). The Radar face itself, with
// nothing on top. Anywhere else a hold is exactly what it is today: a slow tap, classified on release.
bool AircraftManager::LongPressEligible() const
{
    return screen == Screen::Radar && !inDetail && resetMenu == ResetMenu::Closed
        && hasLocation && !NightClockActive() && !tookScreenForSetup;
}

// The ring that fills around the finger from the ring start to the threshold. Radar chrome green,
// like the ZOOM tag, so it reads as the radar's own control, not traffic. Its progress freezes at an
// early release, so it never completes and then does nothing.
// HOLD RING (v17 follow-up; docs/v17-long-press-zoom.md, "Ring visibility"). The 10 Oct ring was ~5 mm across at the
// press point, and a thumb (15-20 mm) hid it completely. Daniel's pick, 2026-10-13, from three candidates shown on
// the panel: a progress band just inside the screen's rim, where no finger is. DRAWING ONLY -- when it shows and how
// far it has filled are LongPressPolicy's, unchanged. Sizes are set on the 240 px panel and scale with the screen.
void AircraftManager::DrawHoldRing(BandCanvas& backbuffer) const
{
    // FIRED (the zoom has toggled; the finger is still down): the band is drawn COMPLETE. The fire lands on the first
    // touch frame at or past the threshold and the ring phase ends there, so without this the last band anyone saw was
    // the frame before -- 93-98 % -- and it seemed to stop short (Daniel, 2026-10-13). Reads the phase; changes nothing.
    const bool fired = longPress.phase == longpress::Phase::Fired;
    if (!fired && !longpress::RingVisible(longPress)) return;
    const float k = SCREEN_SIZE / 240.0f;
    const int c = SCREEN_SIZE_DIV_2;
    const int R1 = SCREEN_SIZE_DIV_2 - (int)(2 * k), R0 = R1 - (int)(7 * k);
    backbuffer.drawCircle(c, c, R1 + 1, lgfx::color888(0, 90, 0));          // the dim track
    const uint32_t p = fired ? 1000 : longpress::RingPermille(longPress, millis());
    if (p == 0) return;
    // LovyanGFX angles: 0 = 3 o'clock, clockwise. Start at 12 o'clock and never pass 360 in one call.
    const float a1 = 270.0f + 360.0f * (float)p / 1000.0f;
    const uint32_t green = lgfx::color888(0, 200, 0);
    if (a1 <= 360.0f) {
        backbuffer.fillArc(c, c, R0, R1, 270.0f, a1, green);
    } else {
        backbuffer.fillArc(c, c, R0, R1, 270.0f, 360.0f, green);
        backbuffer.fillArc(c, c, R0, R1, 0.0f, a1 - 360.0f, green);
    }
}

void AircraftManager::DrawZoomOverlay(BandCanvas& backbuffer) const
{
    // THE ZOOM TAG, for as long as the view is not the default (Daniel, 2026-10-07).
    // A zoomed radar must never be mistaken for the configured one: an empty 5-mi
    // sky reads as "nothing flying". Styled like the radius pill below -- white on
    // black, ring-green outline -- so it reads as the radar's chrome, not traffic:
    // amber and orange are taken (watchlist, military, the Follow track). Mirrored
    // across the centre line from the outer ring label, so the top reads
    // "ZOOM | 5.0mi".
    if (zoomIdx < zoomLadder.Top()) {
        constexpr int C = SCREEN_SIZE_DIV_2 - 1;
        static const char* const TAG = "ZOOM";
        backbuffer.setTextSize(1);
        const int tw = (int)backbuffer.textWidth(TAG);
        const int th = (int)backbuffer.fontHeight();
        const int x = C - 4 - tw - 3;                          // the ring label starts at C + 4
        const int y = C - (SCREEN_SIZE_DIV_2 - 1) + RING_LABEL_OUTER_INSET;
        backbuffer.fillRoundRect(x - 3, y - 2, tw + 6, th + 3, 3, lgfx::color888(0, 0, 0));
        backbuffer.drawRoundRect(x - 3, y - 2, tw + 6, th + 3, 3, lgfx::color888(0, 200, 0));
        backbuffer.setTextColor(lgfx::color888(255, 255, 255));
        backbuffer.drawString(TAG, x, y);
    }
    if (zoomOverlayText.isEmpty() || (long)(millis() - zoomOverlayUntilMs) >= 0)
        return;
    // The 5x7 font at size 2: digits and "mi"/"km" have no c/o lookalike hazard.
    backbuffer.setTextSize(2);
    const int tw = (int)backbuffer.textWidth(zoomOverlayText);
    const int th = (int)backbuffer.fontHeight();
    constexpr int C = SCREEN_SIZE_DIV_2 - 1;
    const int x = C - tw / 2, y = C - th / 2;
    backbuffer.fillRoundRect(x - 8, y - 5, tw + 16, th + 10, 5, lgfx::color888(0, 0, 0));
    backbuffer.drawRect(x - 8, y - 5, tw + 16, th + 10, lgfx::color888(0, 200, 0));
    backbuffer.setTextColor(lgfx::color888(255, 255, 255));
    backbuffer.drawString(zoomOverlayText, x, y);
    backbuffer.setTextSize(1);
}

// Scratch size for the per-field arrays. AIRCRAFT_INFO_FIELD_COUNT is
// `extern const size_t`, so it is not a compile-time constant and cannot size a
// stack array. The table is 15 entries; 32 is headroom with the bound stated
// rather than assumed.
static constexpr size_t LABEL_MAX_FIELDS = 32;
static_assert(LABEL_MAX_FIELDS == (size_t)labelcache::kMaxFields, "the label cache's field bound is this one");

// The rules this function carried (ENABLED **AND** NON-EMPTY; the disc's chord per row, which the radar label was
// once never a caller of, so a contact near the rim read "ates", "/min", "000 ft"; DROP, NEVER TRUNCATE, because a cut
// number is a wrong number; the clamp) now live ONCE, in labelcache::LayoutToday (include/LabelCache.h), unchanged.
// The cache's placement repeats that loop on cached widths, every frame (P6, docs/speed-p5p6.md section 2).
int AircraftManager::LabelLayout(const TrackedAircraft& tracked, int x, int y,
                                 int* idxOut, int* xOut, int* yOut, int* wOut,
                                 int* slotOut, const labelcache::Entry** entryOut) const
{
    tft.setTextSize(1);
    struct Fields {   // the info fields as LabelCache.h reads them
        const AircraftManager& m;
        const TrackedAircraft& t;
        int Count() const { return (int)AIRCRAFT_INFO_FIELD_COUNT; }
        const char* FieldKey(int i) const { return AIRCRAFT_INFO_FIELDS[i].key; }
        bool On(int i) const { return (size_t)i < m.infoFieldEnabled.size() && m.infoFieldEnabled[(size_t)i]; }
        String Format(int i) const { return AIRCRAFT_INFO_FIELDS[i].format(t); }
        int Width(const String& s) const { return (int)m.tft.textWidth(s); }
        int LineHeight() const { return m.tft.fontHeight() + 1; }
        int Chord(int rowY, int lineH) const { return ChordWidthPx(rowY, lineH); }
        int Half() const { return SCREEN_SIZE_DIV_2; }
        void MakeKey(labelcache::KeyBuf& k) const { LabelKey(t, k); }
    } const f{*this, tracked};
    if (entryOut) *entryOut = nullptr;
    labelcache::Entry* e = tracked.labelCache.Get();
    if (e && labelcache::Refresh(f, *e)) {
        int slot[labelcache::kLines];
        int* s = slotOut ? slotOut : slot;
        const int n = labelcache::PlaceCached(f, *e, x, y, idxOut, xOut, yOut, wOut, s);
        if (entryOut) *entryOut = e;
        return n;
    }
    return labelcache::LayoutToday(f, x, y, idxOut, xOut, yOut, wOut);   // not cacheable: exactly as before
}

void AircraftManager::DrawAircraftInfo(BandCanvas& backbuffer, int x, int y, const TrackedAircraft& tracked, float brightness) const
{
    backbuffer.setTextSize(1);
    // fades with the rest of the contact; scaleColor's brightness floor keeps it legible
    backbuffer.setTextColor(scaleColor(lgfx::color888(0, 128, 0), brightness));

    int idx[labellines::MAX_LINES], lx[labellines::MAX_LINES];
    int ly[labellines::MAX_LINES], lw[labellines::MAX_LINES], slot[labellines::MAX_LINES];
    const labelcache::Entry* e = nullptr;
    const int n = LabelLayout(tracked, x, y, idx, lx, ly, lw, slot, &e);
    for (int k = 0; k < n; ++k) {
        if (e) backbuffer.drawString(e->text[slot[k]], lx[k], ly[k]);   // P6: the cached string, as drawn before
        else backbuffer.drawString(AIRCRAFT_INFO_FIELDS[idx[k]].format(tracked), lx[k], ly[k]);
    }
}

bool AircraftManager::AircraftLabelBox(const TrackedAircraft& tracked, int x, int y,
                                       int& bx, int& by, int& bw, int& bh) const
{
    if (!displayInfoText) return false;

    int idx[labellines::MAX_LINES], lx[labellines::MAX_LINES];
    int ly[labellines::MAX_LINES], lw[labellines::MAX_LINES];
    const int n = LabelLayout(tracked, x, y, idx, lx, ly, lw);
    if (n == 0) return false;

    // Built from the SAME placements the draw loop will use, including the clamp
    // -- so a label pushed right by the curve takes its collision box with it.
    tft.setTextSize(1);
    const int lineHeight = tft.fontHeight() + 1;
    int x0 = lx[0], x1 = lx[0] + lw[0];
    for (int k = 1; k < n; ++k) {
        if (lx[k] < x0) x0 = lx[k];
        if (lx[k] + lw[k] > x1) x1 = lx[k] + lw[k];
    }
    bx = x0;
    by = ly[0];
    bw = x1 - x0;
    // Rows can be SKIPPED, so the span is measured from the rows that survived
    // rather than counted as n * lineHeight.
    bh = ly[n - 1] + lineHeight - ly[0];
    return true;
}

void AircraftManager::DrawAircraftTriangle(BandCanvas& backbuffer, int x, int y, const TrackedAircraft& tracked, uint32_t color) const
{
    // Type-aware marker, keyed off the ADS-B emitter category (normalised to
    // OpenSky's numbering for both the cloud and local feeds). Heading-less types
    // (rotorcraft, balloons) get a fixed glyph; everything else is a heading dart
    // whose size grows with the aircraft's weight class so a heavy reads
    // differently from a light single at a glance.
    const int cat = tracked.state.category;

    // rotorcraft: a hub with two crossed rotor blades. Non-directional, since
    // helicopters routinely hover and yaw independently of their ground track.
    if (cat == 8) {
        backbuffer.drawLine(x - 5, y - 5, x + 5, y + 5, color);
        backbuffer.drawLine(x - 5, y + 5, x + 5, y - 5, color);
        backbuffer.fillCircle(x, y, 2, color);
        return;
    }

    // lighter-than-air (balloon / airship): a simple ring, also non-directional.
    if (cat == 10) {
        backbuffer.drawCircle(x, y, 4, color);
        return;
    }

    // heading unit vector (forward) and its perpendicular (right "wing").
    // Window-up subtracts the screen-top bearing so darts stay aligned with the
    // rotated picture (positions rotate inside ProjectCoordinateToScreen).
    const float headingScreen = radians(tracked.state.trueTrack - (float)radarUpDeg);
    const float dx = std::sin(headingScreen);
    const float dy = -std::cos(headingScreen);
    const float px = -dy;
    const float py = dx;

    // a dart pointing along the heading: tip ahead of the point, base behind it
    auto dart = [&](float tip, float base, float halfWidth) {
        const float tipX  = x + dx * tip,                 tipY  = y + dy * tip;
        const float leftX = x - dx * base + px * halfWidth, leftY = y - dy * base + py * halfWidth;
        const float rightX= x - dx * base - px * halfWidth, rightY= y - dy * base - py * halfWidth;
        backbuffer.fillTriangle(tipX, tipY, leftX, leftY, rightX, rightY, color);
    };

    // glider: a long, slender dart.
    if (cat == 9) {
        dart(9.0f, 2.0f, 1.0f);
        return;
    }

    // heavy / large jets (Large, High-vortex large, Heavy): a bigger dart with a
    // stub cross-wing so the airliners stand out from light traffic.
    const bool heavy = (cat == 4 || cat == 5 || cat == 6);
    if (heavy) {
        dart(8.0f, 4.0f, 2.5f);
        backbuffer.drawLine(x + px * 4.0f, y + py * 4.0f, x - px * 4.0f, y - py * 4.0f, color);
        return;
    }

    // everything else (light, small, high-performance, unknown): the standard dart
    dart(6.0f, 3.0f, 1.5f);
}

void AircraftManager::DrawEmergencyAlert(BandCanvas& backbuffer, int x, int y, const TrackedAircraft& tracked) const
{
    // expanding, fading "ping" ring to draw the eye to the emergency
    const float phase = (millis() % 900) / 900.0f;   // 0..1, ~0.9s period
    const int ringRadius = 4 + static_cast<int>(phase * 16.0f);
    const uint8_t ringBrightness = static_cast<uint8_t>((1.0f - phase) * 255.0f);
    backbuffer.drawCircle(x, y, ringRadius, lgfx::color888(ringBrightness, 0, 0));

    // steady red marker
    backbuffer.fillCircle(x, y, 3, lgfx::color888(255, 0, 0));

    // always-visible red label: squawk code + what it means
    // (from the kept kind: the newest answer may carry no code)
    const uint8_t kind = tracked.emergency.kind;
    const char* descriptor = "EMERG";
    if (kind == emergencycode::Hijack)     descriptor = "HIJACK";
    else if (kind == emergencycode::Radio) descriptor = "NORDO";

    backbuffer.setTextSize(1);
    backbuffer.setTextColor(lgfx::color888(255, 0, 0));
    backbuffer.drawString(String(emergencycode::CodeText(kind)) + " " + descriptor, x + 6, y - 10);
}

void AircraftManager::DrawOverheadAlert(BandCanvas& backbuffer, int x, int y) const
{
    // expanding, fading cyan "ping" plus a steady "LOOK UP" label, to pull your
    // eye to the sky as the contact passes near-overhead
    const float phase = (millis() % 1200) / 1200.0f;            // 0..1, ~1.2s period
    const int ringRadius = 6 + static_cast<int>(phase * 18.0f);
    const uint8_t b = static_cast<uint8_t>((1.0f - phase) * 255.0f);
    backbuffer.drawCircle(x, y, ringRadius, lgfx::color888(0, b, b));

    backbuffer.setTextSize(1);
    backbuffer.setTextColor(lgfx::color888(0, 255, 255));
    const char* label = "LOOK UP";
    backbuffer.drawString(label, x - (int)backbuffer.textWidth(label) / 2, y - 18);
}

// Visual-alert flash burst timing: three ~160 ms pulses on a 500 ms period
// (2 flashes/sec -- deliberately under the WCAG 2.3.1 "three flashes per
// second" photosensitivity threshold), then the layer settles to the edge ring.
namespace {
constexpr unsigned long FLASH_BURST_MS  = 1500; // total burst length (3 pulses)
constexpr unsigned long FLASH_PERIOD_MS = 500;  // one pulse cycle
constexpr unsigned long FLASH_ON_MS     = 160;  // lit portion of each cycle
}

void AircraftManager::UpdateVisualAlerts()
{
    const uint32_t EMG_RED = lgfx::color888(255, 0, 0);
    const uint32_t MIL_ORANGE = SpecialColor(SpecialAircraft::Class::Military);
    const unsigned long now = millis();

    // Scan the live picture for alerting classes. Class membership is noted (the
    // *FlashFired flags) even while a mode is Off, so enabling Flash in the config
    // later never fires a burst for every contact already on screen -- the same
    // reason the buzzer stays silent through the initial bulk sync.
    // Is the contact inside the visible radar circle? The scan box is square but the
    // display is round, so a contact can be tracked (and still fetched) while sitting
    // in an off-screen corner or just past the outer ring. The ring/flash only make
    // sense for something you can actually see, so gate them on this -- otherwise the
    // ring keeps pulsing at an aircraft that has already left the picture.
    constexpr int SCR_C = SCREEN_SIZE_DIV_2 - 1;
    constexpr int SCR_OUTER = SCREEN_SIZE_DIV_2 - 1;
    // ON THE CONFIGURED CIRCLE, NOT THE ZOOMED VIEW. The flash and the ring are
    // screen-level (they do not draw at the aircraft), so "visible" means inside
    // the radar the owner configured. Projecting at the view radius here would let
    // a zoom-in spend an emergency's one flash on a contact 30 mi out, unseen, and
    // never flash it on zoom-out -- the rule is that an alert is never consumed
    // unseen, and zoom must not change which alerts fire or when.
    auto onScreen = [&](const TrackedAircraft& t) {
        auto [la, lo] = RadarBlipPosition(t);
        auto [x, y] = ProjectAt(la, lo, radLat, radLon);
        const int dx = x - SCR_C, dy = y - SCR_C;
        return dx * dx + dy * dy <= SCR_OUTER * SCR_OUTER;
    };

    bool milActive = false, emgActive = false;
    for (auto& [icao, t] : trackedAircraft) {
        emergencycode::Expire(t.emergency, now);   // before anything this frame reads it, answers arriving or not
        if (t.state.onGround) continue;

        // squawks can turn emergency mid-track, so the edge is per-contact and
        // fires at most once (a cleared-then-reset squawk doesn't re-burst)
        if (t.emergency.on) {
            const bool vis = onScreen(t);
            if (vis && emgVisual != VisualAlertMode::Off) emgActive = true;
            // the emergency tone fires even for a contact already squawking at
            // boot, and even off-screen -- an active emergency is worth hearing
            // about (unlike a flash, which is tied to something you can see)
            if (!t.emgToneFired) {
                t.emgToneFired = true;
                PlayTone(4, 80, 100);
            }
            // THE FLASH WAITS UNTIL IT CAN BE SEEN -- the same rule as military,
            // through the same helper. This used to spend the edge on first sight,
            // so a 7700 first seen outside the circle burned its flash unseen and
            // never flashed when it crossed in (AlertEdge.h).
            if (alertedge::TakeVisibleEdge(t.emgFlashFired, vis)) {
                if (emgVisual == VisualAlertMode::Flash && initialSyncDone) {
                    flashBurstUntilMs = now + FLASH_BURST_MS;
                    flashBurstColor = EMG_RED;
                    Serial.printf("[alert] emg flash t=%lu\n", now);
                }
            }
        }

        // overhead alert tone: one-shot per contact, same "look up" condition as
        // the ring/ntfy. IsOverhead is only evaluated when the feature is on.
        if constexpr (variant::HAS_AUDIO) {
            if ((showOverhead || alertOverhead) && !t.overheadToneFired && IsOverhead(t)) {
                t.overheadToneFired = true;
                if (initialSyncDone)
                    PlayTone(3, 40, 70);
            }
        }

        if (SpecialAircraft::IsMilitary(t.state.icao24)) {
            // Gate on visibility, and mark the edge only once visible, so a jet that
            // first shows up in an off-screen corner still flashes when it crosses in.
            const bool vis = onScreen(t);
            if (vis && milVisual != VisualAlertMode::Off) milActive = true;
            if (alertedge::TakeVisibleEdge(t.milFlashFired, vis)) {
                // an in-progress emergency burst outranks a new military one
                const bool emgBurstActive = now < flashBurstUntilMs && flashBurstColor == EMG_RED;
                if (milVisual == VisualAlertMode::Flash && initialSyncDone && !emgBurstActive) {
                    flashBurstUntilMs = now + FLASH_BURST_MS;
                    flashBurstColor = MIL_ORANGE;
                    Serial.printf("[alert] mil flash t=%lu\n", now);
                }
            }
        }
    }

    // Manual dismiss (tap): suppress the current episode until the screen is clear of
    // alerting contacts, then re-arm. With the on-screen gate above, a contact leaving
    // the picture clears milActive/emgActive on its own, so this re-arms naturally.
    if (!milActive && !emgActive)
        visualAlertDismissed = false;
    else if (visualAlertDismissed) {
        milActive = emgActive = false;
        flashBurstUntilMs = 0; // kill any burst still in flight
    }

    visualRingColor = emgActive ? EMG_RED : (milActive ? MIL_ORANGE : 0);

    const bool active = visualRingColor != 0 || now < flashBurstUntilMs;
    if (active != visualAlertActive) {
        visualAlertActive = active;
        lastBrightnessCheck = 0; // let UpdateBrightness apply/release the night override now
    }
}

void AircraftManager::PlayTone(uint8_t count, uint16_t onMs, uint16_t gapMs)
{
    if constexpr (!variant::HAS_AUDIO)
        return;
    if (!tonesEnabled || count == 0)
        return;
    if (toneRemaining > 0)
        return; // never interrupt a pattern in progress -- the first signal wins
    toneRemaining = count;
    toneOnMs = onMs;
    toneGapMs = gapMs;
    nextToneAtMs = millis(); // first chirp on the next UpdateTones() pass
}

void AircraftManager::UpdateTones()
{
    if constexpr (!variant::HAS_AUDIO)
        return;
    if (toneRemaining == 0)
        return;
    const unsigned long now = millis();
    if ((long)(now - nextToneAtMs) < 0)
        return;
    board::BuzzerChirp(toneOnMs);
    --toneRemaining;
    nextToneAtMs = now + toneOnMs + toneGapMs;
}

void AircraftManager::DrawVisualAlert(BandCanvas& backbuffer) const
{
    const unsigned long now = millis();

    // Full-screen flash burst: overwrite the frame with the class colour during
    // each pulse's lit window. The screen is fully redrawn every frame, so the
    // dark part of the cycle is just the normal picture -- no state to restore.
    if (now < flashBurstUntilMs && (now % FLASH_PERIOD_MS) < FLASH_ON_MS) {
        backbuffer.fillScreen(flashBurstColor);
        return; // nothing else would be legible this frame anyway
    }

    if (visualRingColor == 0) return;

    // Edge ring pulse: a ~1 Hz breathing band at the outermost edge, where it
    // reads across a room without covering the radar picture (or the detail
    // card, which it stays visible around).
    constexpr int CENTRE = SCREEN_SIZE_DIV_2 - 1;
    constexpr int OUTER = SCREEN_SIZE_DIV_2 - 1;
    const float breathe = 0.5f + 0.5f * sinf((float)(now % 1000) / 1000.0f * TWO_PI);
    const float level = 0.35f + 0.65f * breathe; // floor keeps the ring visible at the dim end
    backbuffer.fillArc(CENTRE, CENTRE, OUTER - 5, OUTER, 0.0f, 360.0f,
                       scaleColor(visualRingColor, level));
}

bool AircraftManager::TapDismissesAlert(int tx, int ty) const
{
    // During a full-screen flash burst the whole display is the alert, so any tap
    // (lit window or dark) is a dismiss.
    if ((long)(millis() - flashBurstUntilMs) < 0)
        return true;
    if (visualRingColor == 0)
        return false; // no ring showing -> nothing to dismiss
    // Ring mode: only a tap that lands in the outer edge band counts, so taps aimed
    // at blips near the centre still open cards. The band is finger-generous.
    constexpr int CENTRE = SCREEN_SIZE_DIV_2 - 1;
    constexpr int OUTER = SCREEN_SIZE_DIV_2 - 1;
    constexpr int BAND = 26;
    const int dx = tx - CENTRE, dy = ty - CENTRE;
    const int inner = OUTER - BAND;
    return dx * dx + dy * dy >= inner * inner;
}

void AircraftManager::DismissVisualAlert()
{
    visualAlertDismissed = true;
    visualRingColor = 0;
    flashBurstUntilMs = 0;
    if (visualAlertActive) {
        visualAlertActive = false;
        lastBrightnessCheck = 0; // release any night-brightness override now
    }
    Serial.printf("[alert] %lu visual alert dismissed by tap\n", millis());
}

constexpr unsigned long RANK_TOAST_MS = 6000; // how long the rank-up banner stays up

void AircraftManager::PushClaimToast(const String& text)
{
    if (claimToastCount >= CLAIM_TOAST_QUEUE)
        return; // full: drop the newest rather than evict one already promised
    claimToastText[claimToastCount++] = text;
    if (claimToastUntilMs == 0)
        claimToastUntilMs = millis() + CLAIM_TOAST_MS; // start the front entry's dwell
}

void AircraftManager::UpdateClaimToast()
{
    if (claimToastCount == 0)
        return;

    // HOLD THE DWELL WHILE THE CARD IS UP. The claim fires when the detail card
    // OPENS, but Draw() returns straight after drawing the card and never reaches
    // DrawClaimToast -- so the dwell was counting down behind a screen that
    // covers the toast's seat. Anyone who read the card for more than ~2.2 s
    // closed it to nothing, which is every normal use: the confirmation was
    // invisible in the exact flow that produces it. Re-arming here starts the
    // dwell when the toast can actually be seen. Nothing is left unconfirmed in
    // the meantime -- the card draws its own "* CLAIMED #n *" line.
    if (inDetail) {
        claimToastUntilMs = millis() + CLAIM_TOAST_MS;
        return;
    }

    if ((long)(millis() - claimToastUntilMs) < 0)
        return; // front entry still showing
    // Retire the front entry and start the next one, if any.
    for (size_t i = 1; i < claimToastCount; ++i)
        claimToastText[i - 1] = claimToastText[i];
    --claimToastCount;
    claimToastUntilMs = claimToastCount > 0 ? millis() + CLAIM_TOAST_MS : 0;
}

void AircraftManager::DrawClaimToast(BandCanvas& backbuffer) const
{
    if (claimToastCount == 0)
        return;

    // Same gold pill as the rank toast, but seated BELOW centre so a claim landing
    // during a rank-up doesn't collide with it. Deliberately the same visual
    // language: both mean "you gained something".
    const String& text = claimToastText[0];
    backbuffer.setTextSize(1);
    const int tw = (int)backbuffer.textWidth(text);
    const int th = backbuffer.fontHeight();
    const int padX = 10, padY = 6;
    const int w = tw + 2 * padX;
    const int h = th + 2 * padY;
    const int cx = SCREEN_SIZE_DIV_2;
    const int cy = SCREEN_SIZE_DIV_2 + SCREEN_SIZE / 5;
    const int x = cx - w / 2, y = cy - h / 2;

    backbuffer.fillRoundRect(x, y, w, h, 5, lgfx::color888(40, 30, 0));
    backbuffer.drawRoundRect(x, y, w, h, 5, lgfx::color888(255, 210, 0));
    backbuffer.setTextColor(lgfx::color888(255, 210, 0));
    backbuffer.drawString(text, cx - tw / 2, cy - th / 2);

    // More than one waiting: a small tally so three fast claims read as three.
    if (claimToastCount > 1) {
        const String more = "+" + String((int)claimToastCount - 1);
        backbuffer.drawString(more, x + w + 4, cy - th / 2);
    }
}

void AircraftManager::ClaimTappedAircraft(TrackedAircraft& tracked)
{
    // THE CLAIM. Deliberately NOT bound to the tap itself: the type code arrives
    // from enrichment, not from the position feed, so a tap on an un-enriched
    // blip has nothing to claim yet. Binding it to "card open AND type known"
    // instead means the claim lands with the REVEAL -- tap an anonymous contact,
    // it resolves to a C-5 nobody has claimed, and it is yours in that moment.
    // Binding it to the tap would silently drop every claim on a cold contact.
    if (!logbookEnabled || tracked.typeCode.isEmpty() || tracked.claimFired)
        return;
#ifdef CARD_BENCH
    if (tracked.state.icao24.startsWith(CARD_BENCH_PREFIX))
        return;   // a bench card claims nothing: its type and operator are EXAMPLE values
#endif
    if (!logbook.ClaimType(tracked.typeCode))
        return; // already claimed (or never seen): nothing to celebrate

    tracked.claimFired = true;
    tracked.claimable = false;
    usageStore.LogbookClaim();

    // A tap claims EVERYTHING the aircraft carries. One deliberate action credits
    // the whole card, which keeps airlines/countries/airports meaningful as
    // collection categories without inventing a second mechanic for each -- and
    // without letting them accrue passively, which is what made a busy sky win.
    logbook.ClaimOperator(tracked.operatorName);
    logbook.ClaimCountry(tracked.state.originCountry);
    logbook.ClaimAirport(tracked.routeOrigin);
    logbook.ClaimAirport(tracked.routeDest);

    // Claiming is per TYPE, so every other contact of this type on screen stops
    // being claimable in the same instant. Without this sweep their badges would
    // sit there until each one happened to be re-enriched -- inviting taps that
    // silently earn nothing, which is exactly the "did that do anything?" feeling
    // the confirmation exists to avoid. One pass over at most a few dozen
    // contacts, on an event that happens a handful of times a day.
    const String& claimedType = tracked.typeCode;
    for (auto& [icao, other] : trackedAircraft)
        if (other.claimable && other.typeCode == claimedType)
            other.claimable = false;

    const String label = !tracked.typeCode.isEmpty() ? tracked.typeCode : String("TYPE");
    PushClaimToast("CLAIMED " + label + "  #" + String((int)logbook.ClaimedTypeCount()));
    Serial.printf("[claim] %s claimed (%u/%u types)\n", label.c_str(),
                  (unsigned)logbook.ClaimedTypeCount(), (unsigned)logbook.TypeCount());
    // SAVE NOW, not at the next 10-minute write. The Collection page is served from NVS, and
    // the save a page load requests lands after that load's own response (at most once per
    // 30 s), so in v15-v17 a new owner's first view after a claim was missing it -- and the
    // next one too, if the claim fell inside that 30 s (v16's fresh-boot acceptance,
    // 2026-10-08). A claim is a rare, deliberate act that happens once per type for the life
    // of the device, so one write per claiming tap is cheap (worst case in
    // docs/v17-logbook-save-on-claim.md). No debounce: any window here is a window in which
    // the page is wrong, and the acceptance's step-4 probe fetches right after the claim.
    logbook.PersistNow();
}

// One [perf] line a minute: the whole feed-vs-contention question in a form that
// can be read straight off a serial capture, with no post-processing and no join.
//
// HOW TO READ IT. `busy` is the share of the window the shared HTTP client spent
// working, split fetch/enrich -- that is the contention term, and it is the ONLY
// thing device-side scheduling can improve. `lag` is how old the data already was
// when it arrived, which no amount of device scheduling can fix. `gapMax` is the
// longest we went without a good merge.
//
//   lag high, busy low     -> upstream drought. Feed workstream. Build nothing here.
//   busy high, lag low     -> contention. The capacity plan is justified.
//   both low, episodes > 0 -> neither: look at the relay log for the window.
//
// `ac` is received/kept: a large gap is parse and bandwidth spent on aircraft
// thrown away by the MAX_AIRCRAFT cut, and is the case for Worker-side
// truncation. `cache` is the proxy's own attribution (HIT/STALE/MISS).
void AircraftManager::ReportPerf()
{
    // NON-ICAO NEEDS NO REQUEST, so a window can be entirely non-ICAO with
    // enrichReqs == 0 -- exactly the case these counters were added for.
    // Guarding on requests alone would suppress the line carrying the answer.
    if (perf.polls == 0 && perf.enrichReqs == 0 && perf.enrichNonIcao == 0 &&
        perf.enrichCached == 0)
        return; // nothing happened; a line of zeros is noise

    const unsigned long windowMs = 60000UL;
    const unsigned long busyMs = perf.fetchBusyMs + perf.enrichBusyMs;
    const uint32_t n = perf.polls ? perf.polls : 1;

    // UTC so an episode lines up with the relay log. Falls back to uptime before NTP.
    char stamp[24];
    const time_t utc = time(nullptr);
    if (utc > 1600000000) {
        struct tm t;
        gmtime_r(&utc, &t);
        snprintf(stamp, sizeof(stamp), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                 t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
    } else {
        snprintf(stamp, sizeof(stamp), "up+%lus", millis() / 1000UL);
    }

    Serial.printf("[perf] %s polls=%lu busy=%lu%%(fetch=%lu%% enrich=%lu%%) "
                  "parse=%lums/poll bytes=%lu/poll ac=%lu/%lu "
                  "lag=avg%lums,max%lums gapMax=%lums episodes=%lu "
                  "cache=H%lu/S%lu/M%lu enrichReqs=%lu "
                  "enrichOk=%lu enrichEmpty=%lu enrichNonIcao=%lu/%lu enrichCached=%lu "
                  "labelOverlaps=%lu labelOverlapsMax=%lu "
                  "labelOverlapPx=%lu labelOverlapPxMax=%lu "
                  "labelAreaPx=%lu labelRectDrop=%lu view=%ld%s\n",
                  stamp,
                  (unsigned long)perf.polls,
                  busyMs * 100UL / windowMs,
                  perf.fetchBusyMs * 100UL / windowMs,
                  perf.enrichBusyMs * 100UL / windowMs,
                  perf.parseMs / n,
                  (unsigned long)(perf.bodyBytes / n),
                  (unsigned long)(perf.acReceived / n),
                  (unsigned long)(perf.acKept / n),
                  perf.lagSumMs / n, perf.lagMaxMs,
                  perf.gapMaxMs,
                  (unsigned long)perf.episodes,
                  (unsigned long)perf.cacheHit, (unsigned long)perf.cacheStale,
                  (unsigned long)perf.cacheMiss,
                  (unsigned long)perf.enrichReqs,
                  (unsigned long)perf.enrichOk,
                  (unsigned long)perf.enrichEmpty,
                  (unsigned long)perf.enrichNonIcaoTail,
                  (unsigned long)perf.enrichNonIcao,
                  (unsigned long)perf.enrichCached,
                  // means per frame; 0 frames means labels were off all window
                  perf.labelFrames ? (unsigned long)(perf.labelOverlapSum / perf.labelFrames)
                                   : 0UL,
                  (unsigned long)perf.labelOverlapsMax,
                  perf.labelFrames ? (unsigned long)(perf.labelOverlapPxSum / perf.labelFrames)
                                   : 0UL,
                  (unsigned long)perf.labelOverlapPxMax,
                  perf.labelBoxes ? (unsigned long)(perf.labelBoxPxSum / perf.labelBoxes)
                                  : 0UL,
                  // Printed even when it is 0, which the static_assert above
                  // guarantees it is. Silence is not a reading -- a field that
                  // only appears when something is wrong is a field nobody
                  // learns to look for.
                  (unsigned long)perf.labelRectDropped,
                  // zoomed frames draw fewer, larger labels: say which view this was
                  (long)lround(viewRadiusDisplay), rangeUnit.c_str());

    perf = PerfWindow{}; // windows are independent; a running total hides the episode
}

void AircraftManager::DrawRankToast(BandCanvas& backbuffer) const
{

#ifdef FEATURE_CLOUD_FEED
    if ((long)(millis() - rankToastUntilMs) >= 0)
        return; // expired (or never armed)

    // A gold pill centred on the face, above the middle so it doesn't bury the
    // clock/rank block. Transient (~6 s) and celebratory; the picture underneath
    // is redrawn every frame, so nothing needs restoring when it clears.
    char buf[32];
    snprintf(buf, sizeof(buf), "RANK UP  #%d  +%d", rankToastRank, rankToastDelta);

    backbuffer.setTextSize(1);
    const int tw = (int)backbuffer.textWidth(buf);
    const int th = backbuffer.fontHeight();
    const int padX = 10, padY = 6;
    const int w = tw + 2 * padX;
    const int h = th + 2 * padY;
    const int cx = SCREEN_SIZE_DIV_2;
    const int cy = SCREEN_SIZE_DIV_2 - SCREEN_SIZE / 6; // a touch above centre
    const int x = cx - w / 2, y = cy - h / 2;

    backbuffer.fillRoundRect(x, y, w, h, 5, lgfx::color888(40, 30, 0)); // dim gold ground
    backbuffer.drawRoundRect(x, y, w, h, 5, lgfx::color888(255, 210, 0));
    backbuffer.setTextColor(lgfx::color888(255, 210, 0));               // gold: a score
    backbuffer.drawString(buf, cx - tw / 2, cy - th / 2);
#else
    (void)backbuffer;
#endif
}

// A SWIPE THAT COULD NOT PRODUCE A FACE, SAID OUT LOUD.
//
// Every card is swipeable now -- the old "no route, no affordance" rule is
// reversed, because withholding the gesture from route-less contacts meant the
// commonest aircraft on a domestic scope silently refused the feature. Exactly
// one combination is left with nothing to draw:
//
//     no route          -> no arc (it needs codes) and no globe (coordinates)
//     no home position  -> no local face either; its rings, its HOME marker and
//                          its whole auto-scale are built around a point the
//                          device has not been told
//
// A follow set in that state renders an empty disc, which is indistinguishable
// from a broken one -- the same failure DrawNoLocation exists to prevent on the
// radar, and the reason it is first in that chain.
//
// SO IT DECLINES, VISIBLY. The alternative considered and rejected was to keep
// the swipe silent here; that is the old rule in miniature, and its cost is that
// the customer learns the gesture does nothing rather than learning what to do.
//
// THE COPY NAMES THE FIX, NOT THE MECHANISM. "This flight has no route so Follow
// needs a home position" is true and useless: the customer cannot give it a
// route, and can give it a location in about thirty seconds. The second line is
// scoped to THIS FLIGHT on purpose -- a routed flight follows perfectly well
// without a location, so "you cannot follow anything" would be a lie.
void AircraftManager::DrawFollowDeclineToast(BandCanvas& backbuffer) const
{
    if (followDeclineUntilMs == 0) return;
    if ((long)(millis() - followDeclineUntilMs) >= 0) return;   // expired

    const char* l1 = "NO LOCATION SET";
    const char* l2 = "Set one to follow this flight.";

    backbuffer.setTextSize(1);
    const int th = backbuffer.fontHeight();
    const int w1 = (int)backbuffer.textWidth(l1);
    const int w2 = (int)backbuffer.textWidth(l2);
    const int tw = (w1 > w2) ? w1 : w2;

    const int padX = 10, padY = 6, gap = 4;
    const int w = tw + 2 * padX;
    const int h = 2 * th + gap + 2 * padY;
    const int cx = SCREEN_SIZE_DIV_2;
    const int cy = SCREEN_SIZE_DIV_2 - SCREEN_SIZE / 6;   // above centre, clear of the clock
    const int x = cx - w / 2, y = cy - h / 2;

    // Amber, not red. 6's argument in one word: this is an explained state, not
    // a fault, and the palette has to say so here for the same reason it says so
    // on the faces.
    backbuffer.fillRoundRect(x, y, w, h, 5, lgfx::color888(38, 26, 0));
    backbuffer.drawRoundRect(x, y, w, h, 5, FOLLOW_AMBER);
    backbuffer.setTextColor(FOLLOW_AMBER);
    backbuffer.drawString(l1, cx - w1 / 2, y + padY);
    backbuffer.setTextColor(FOLLOW_DIM);
    backbuffer.drawString(l2, cx - w2 / 2, y + padY + th + gap);
}

// ---------------------------------------------------------------------------
// Follow Mode stage 1 (docs/follow-mode-consolidated.md §4)
// ---------------------------------------------------------------------------

// Identity match against the single follow field. Deliberately the same
// semantics as ClassifyWatchlist's WatchClass::Specific arm -- callsign, ICAO
// address or registration prefix -- because §14 says to reuse that path and
// because a second, subtly different notion of "this exact aircraft" is how the
// two end up disagreeing. TYPE is NOT matched here: "follow every C172" is a
// category, and following a category is not a thing this feature means.
bool AircraftManager::MatchesFollow(const TrackedAircraft& tracked) const
{
    // The SESSION target wins while it is set (docs/tap-to-peek.md). One
    // accessor rather than a branch at every call site: a second place that
    // decided which target was in force is a second place to get it wrong.
    const String followTarget = EffectiveFollowTarget();
    if (followTarget.isEmpty())
        return false;

    String callsign = tracked.state.callsign; callsign.trim(); callsign.toLowerCase();
    if (!callsign.isEmpty() && callsign.startsWith(followTarget)) return true;
    String icao = tracked.state.icao24; icao.toLowerCase();
    if (!icao.isEmpty() && icao.startsWith(followTarget)) return true;
    String reg = tracked.registration; reg.toLowerCase();
    if (!reg.isEmpty() && reg.startsWith(followTarget)) return true;
    return false;
}

// Feed the track from whatever the contact table currently holds.
//
// Called once per merge, on the loop task, like everything else that touches
// shared state. The track deliberately does NOT live on the TrackedAircraft: a
// contact absent past the grace window is evicted and rebuilt from scratch
// (§3), which for a trainer at pattern altitude is the normal case rather than
// an edge case. Losing the aircraft loses nothing here -- the buffer is the
// manager's and simply stops being appended to until it comes back.
void AircraftManager::UpdateFollowTrack()
{
    // The state machine runs whenever a target is set -- it is the feature
    // (§19), and it does not depend on the track buffer existing. A board that
    // degraded to notification-only still needs to know whether he is airborne.
    const bool following = !EffectiveFollowTarget().isEmpty();
    followMachine.SetTarget(following);
    if (!following)
        return;

    followHome.lat = (float)lat;
    followHome.lon = (float)lon;
    // WHERE home is: known whenever the device has a location. This is the same
    // point the radar is centred on, so it is exactly as good as everything else
    // on the screen.
    followHome.positionKnown = hasLocation;
    // HOW HIGH the field is: C5's delivery half is not built (the CC0 corpus
    // carries AltitudeFeet for 34,128 fields and no running code writes it to
    // KV), so AGL reasoning is unavailable and the machine declines the two
    // arguments that need it rather than substituting MSL.
    //
    // These were ONE flag until the local face was built, and gating the first
    // on the second is what made every circuit dropout read SIGNAL LOST -- the
    // failure §10 names in bold. See follow::HomeContext.
    followHome.elevationKnown = false;

    ResolveHomeField();


    const unsigned long nowMs = millis();
    bool seen = false;
    for (auto& [hex, tracked] : trackedAircraft) {
        if (!MatchesFollow(tracked))
            continue;
        auto [aLat, aLon] = tracked.GetDisplayPosition();

        follow::Fix f;
        f.onGround        = tracked.state.onGround;
        f.baroAltFt       = tracked.state.baroAltitude * 3.28084f;
        f.geoAltFt        = tracked.state.geoAltitude * 3.28084f;
        f.velocityKt      = tracked.state.velocity * 1.94384f;
        f.verticalRateFpm = tracked.state.verticalRate * 196.850f;
        f.lat = aLat; f.lon = aLon;
        followMachine.OnFix(f, (uint32_t)nowMs, followHome);
        followStats.OnFix(f, (uint32_t)nowMs, followHome);

        // §8: the route is captured HERE, from the live contact, and held for
        // the flight. It has to be -- the arc's whole job is to keep drawing
        // through the states in which this loop finds nothing, and the codes
        // arrive on the aircraft that has just vanished from the table.
        //
        // §17/C2: this is a READ off an enrich result the radar already fetched
        // for a contact that is overhead. Nothing is requested because of the
        // follow, which is the line C2 draws: a route fetched FOR the follow
        // target would be an outbound request whose existence names it.
        if (!tracked.routeOrigin.isEmpty() && !tracked.routeDest.isEmpty()) {
            followRouteOrigin = tracked.routeOrigin;
            followRouteDest   = tracked.routeDest;
        }
        // C4: the aircraft exists, so the stale-follow nudge must never fire.
        followLog.Disarm();

        // A taxiing aeroplane is not a flight path: the state machine wants
        // the on-ground fix, the TRACK does not.
        if (!tracked.state.onGround && followTrack.Active())
            followTrack.Append(aLat, aLon);
        seen = true;
        break; // one followed aircraft; first identity match wins
    }
    if (!seen) {
        // Not in the contact table this pass. Absence is a state, not a gap --
        // the machine decides which KIND after trackLostMs (§5.1).
        // The destination, when the route is known -- so ApproachLost asks
        // about where the flight is GOING rather than where the owner lives.
        // Empty codes leave it unknown and the machine falls back to home,
        // which is the correct destination in the local regime.
        follow::DestContext dctx;
        {
            const follow::Endpoint d = follow::LookupAirport(followRouteDest.c_str());
            if (d.known) {
                dctx.lat = d.lat; dctx.lon = d.lon;
                dctx.radiusKm = follow::APPROACH_RADIUS_KM;
                dctx.known = true;
            }
        }
        followMachine.OnNoFix((uint32_t)nowMs, followHome, dctx);
        // C4: start the stale clock the first time we are waiting on an
        // aircraft we have never seen. Arm() is a no-op once armed and a no-op
        // without a synced clock, so this is one NVS write per follow target.
        if (followMachine.Current() == follow::State::Waiting) {
            const time_t nowUtc = time(nullptr);
            if (nowUtc > 1600000000) followLog.Arm((uint32_t)nowUtc);
        }
    }
    // ONE call, on both paths. It used to sit only under OnNoFix, behind an
    // early return from the loop -- which meant the two transitions §13.3
    // actually names, takeoff and landing, were the only two it could never
    // see: both are reached from OnFix.
    HandleFollowTransition();
}

// The home field's CODE, from the airport data the device already has.
//
// §10 says the local face adds no dataset, and this adds none: the cloud
// airports overlay is already fetched and cached for the radar, and
// include/Airports.h is the baked fallback that ships on every board. What is
// missing is elevation -- neither source carries it -- which is C5's delivery
// half and is why followHome.elevationKnown stays false.
//
// THE CODE, NEVER A NAME. §10 is explicit: it is "Local flight: EGYD", never
// "Local flight: Cranwell". The device has identifiers and coordinates; names
// would be a new table and a flash cost for something nothing in Follow needs.
//
// Resolved ONCE. The airport tables do not move and neither does the configured
// location, so re-walking a few hundred entries every merge would be work done
// to reach the same answer. Cleared when the location changes (Initialise).
void AircraftManager::ResolveHomeField()
{
    if (followHomeCodeResolved || !hasLocation)
        return;
    followHomeCodeResolved = true;
    followHomeCode = "";

    // A field further than this is not "the home field" in any sense a pilot
    // would recognise, and claiming one would put a wrong code under the marker
    // the whole face is built around. Better to draw HOME.
    constexpr float CLAIM_KM = 12.0f;
    float bestKm = CLAIM_KM;

    const auto consider = [&](float apLat, float apLon, const char* code) {
        const float d = follow::SeparationKm(apLat, apLon, (float)lat, (float)lon);
        if (d < bestKm) { bestKm = d; followHomeCode = code; }
    };

#ifdef FEATURE_CLOUD_FEED
    for (const CloudFeed::CloudAirport& ap : cloudAirports)
        consider(ap.lat, ap.lon, ap.code);
#endif
    if (followHomeCode.isEmpty())
        for (size_t i = 0; i < AIRPORT_COUNT; ++i)
            consider(AIRPORTS[i].lat, AIRPORTS[i].lon, AIRPORTS[i].code);

    followHomeCode.toUpperCase();
    Serial.printf("[follow] home field: %s (%.1f km)\n",
                  followHomeCode.isEmpty() ? "(none within 12 km -- drawing HOME)"
                                           : followHomeCode.c_str(),
                  (double)bestKm);
}

// Everything that happens when the state CHANGES: the flight is frozen (§11), a
// new one is started, and the screen surfaces for a dwell (§13.3).
//
// One function because the three are one event and splitting them is how the
// record ends up written on a transition the screen does not surface on, or
// vice versa. It already happened once in miniature: the auto-surface lived
// under OnNoFix, behind an early return, so takeoff and landing -- the only two
// transitions §13.3 names -- were the two it could never see.
//
// §13.3's restraint is the design. Follow gets a screen; it never gets THE
// screen. A followed aircraft airborne while something rare flies over must not
// steal the display: the rare aircraft keeps its NEW highlight, the followed
// aircraft keeps its ring, and neither wins. The only thing that ever takes the
// screen is a transition, twice a flight.
void AircraftManager::HandleFollowTransition()
{
    const follow::State now = followMachine.Current();
    const follow::State was = followLastState;
    followLastState = now;

    // Return first, so a dwell that expired this pass frees the screen even if
    // nothing transitioned.
    if (followAutoUntilMs && millis() >= followAutoUntilMs) {
        followAutoUntilMs = 0;
        if (screen == Screen::Follow)
            screen = followAutoReturnTo;
    }

    if (now == was || !FollowScreenVisible())
        return;

    // ---- LANDED: freeze the flight (§11) ------------------------------------
    //
    // Written HERE and nowhere else, on the transition, so it is one write per
    // flight by construction rather than by a debounce that has to be trusted.
    // The state machine's rail is what makes this safe to write at all: Landed
    // fires only on confident evidence, so a card can never appear for a flight
    // that merely stopped being heard (§5.4).
    if (now == follow::State::Landed && !FollowSessionActive()) {
        // AND NOT FOR A SESSION FOLLOW. "Never written to NVS" is the promise the
        // swipe is built on, and a souvenir is an NVS write. Two separate wrongs
        // it avoids: overwriting the configured target's flight with a stranger's,
        // and persisting a record produced by a gesture whose whole design is that
        // the device forgets it at the next boot.
        follow::FlightRecord summary;
        summary.durationSec   = followStats.DurationSec();
        summary.maxAltMslFt   = (int32_t)lroundf(followStats.maxAltMslFt);
        // Clamped, not wrapped. A garbage velocity in one fix must cost a wrong
        // top speed, never a top speed that reads 12 kt because it overflowed.
        summary.topSpeedKt    = (uint16_t)std::min(65535.0f, std::max(0.0f, followStats.topSpeedKt));
        summary.furthestKmX10 = (uint16_t)std::min(65535.0f, std::max(0.0f, followStats.furthestKm * 10.0f));
        // 0 means the clock was never synced. Recorded as 0 and rendered as
        // "time unknown" rather than as 1970, which would be a date the card
        // states confidently and is wrong.
        const time_t nowUtc = time(nullptr);
        summary.landedEpoch = (nowUtc > 1600000000) ? (uint32_t)nowUtc : 0u;
        followLog.Save(followTrack, summary);
    }

    // ---- AIRBORNE after a landing: a NEW flight ------------------------------
    //
    // The buffer's write index moves; the ALLOCATION is untouched. §4.3 keeps
    // those two as separate calls for exactly this moment -- freeing and
    // re-allocating 12 KB twice a flight is the fragmentation behaviour the
    // whole discipline exists to avoid.
    //
    // Ordering matters and is the reason this sits after the block above: the
    // card is written from the track, so resetting the track before saving
    // would leave a flight with no shape.
    if (now == follow::State::Airborne &&
        (was == follow::State::Landed || was == follow::State::Ground ||
         was == follow::State::Waiting)) {
        followTrack.ResetFlight();
        followStats.Reset();
        // The route belongs to the FLIGHT, not the aircraft. Yesterday's
        // LHR->JFK on today's departure would draw a confident arc to the wrong
        // continent, and the regime -- which is read off followStats -- has
        // just been reset with it, so the two stay consistent.
        followRouteOrigin = "";
        followRouteDest   = "";
    }

    SendFollowAlert(was, now);

    // Takeoff and landing. Not the absence states: a dropout is the NORMAL
    // operating condition at pattern altitude (§3), and a screen that jumped on
    // every one of them would be the device looking broken every circuit in a
    // second, louder way than the copy could ever fix.
    const bool worthShowing = (now == follow::State::Airborne) ||
                              (now == follow::State::Landed);
    if (!worthShowing)
        return;
    // Never over a card or a destructive confirmation.
    if (inDetail || resetMenu != ResetMenu::Closed)
        return;

    if (screen != Screen::Follow) {
        followAutoReturnTo = screen;
        screen = Screen::Follow;   // NOT EnterScreen: the device surfaced this,
                                   // the customer did not. See EnterScreen.

        // ARM THE DWELL ONLY WHEN THIS CALL ACTUALLY RAISED THE FACE.
        //
        // This sat OUTSIDE the if, so a state transition arriving while the
        // face was ALREADY up re-armed the timer -- including when the customer
        // had swiped there, granting a dwell nobody asked for and dismissing a
        // face they opened deliberately.
        //
        // THAT IS WHY THE AUTO-CLOSE FIX LOOKED LIKE IT DID NOT TAKE. The swipe
        // path correctly sets followAutoUntilMs = 0 and this overwrote it -- but
        // only when a transition landed inside the window being watched, so it
        // reproduced intermittently and read as the same unfixed bug rather than
        // as a second one. Two writers, one variable, second writer silently
        // outranking the first.
        //
        // The rule: WHOEVER RAISED THE FACE OWNS ITS LIFETIME. A transition
        // arriving mid-view changes what the face SAYS, never how long it lives.
        followAutoUntilMs = millis() + FOLLOW_AUTO_DWELL_MS;
        Serial.printf("[follow] auto-surfaced on %s\n", follow::Headline(now));
    }
}

#ifdef ALERT_BENCH
#ifdef FOLLOW_BENCH
#error "ALERT_BENCH and FOLLOW_BENCH both read the serial console: build them separately"
#endif
// BENCH ONLY -- compiled into env:blipscope-s3-128-alertbench and nothing else.
// scripts/check-no-bench-hooks.sh fails CI if the "[alert-bench]" marker below is
// ever found in a shipping image.
//
// Injects ONE synthetic emergency contact, so "an alert is never consumed unseen"
// can be exercised on the glass without waiting for a real 7700:
//   f  force emergency visuals to Flash for this session (RAM only, no config write)
//   o  inject a 7700 at 1.3 x the configured radius, bearing 090 (OUTSIDE the circle)
//   i  move it to 0.5 x the configured radius (INSIDE)
//   n  inject a fresh 7700 already inside (0.5 x)
//   m  inject a military-range contact outside; i then moves it in (military parity)
//   x  remove the bench contact
// The hex is not hexadecimal, so no feed can ever produce or update it; its
// lastSeen is refreshed every loop so the absence prune never evicts it.
static const char* const ALERT_BENCH_HEX = "zzbench";

void AircraftManager::PollAlertBench()
{
    static bool announced = false;
    static String benchIcao;          // the injected contact's key ("" = none)
    if (!announced) {
        announced = true;
        Serial.println("[alert-bench] keys: f=force Flash o=7700 outside i=move inside "
                       "n=7700 inside m=military outside x=remove +=zoom in -=zoom out "
                       "k=touch stamp");
    }
    const unsigned long now = millis();
    auto place = [&](float frac) -> Aircraft {
        Aircraft ac{};
        const float cosLat = std::max(0.01f, cosf(radians((float)lat)));
        ac.latitude  = (float)lat;
        ac.longitude = (float)lon + (float)(rangeKmCfg * frac) / (111.0f * cosLat);   // bearing 090
        ac.baroAltitude = ac.geoAltitude = 3000.0f;
        ac.onGround = false;
        ac.velocity = 0.0f;
        return ac;
    };
    auto inject = [&](const char* icao, const char* squawk, float frac, const char* what) {
        trackedAircraft.erase(benchIcao);
        Aircraft ac = place(frac);
        ac.icao24 = icao;
        ac.callsign = "BENCH";
        ac.squawk = squawk;
        benchIcao = icao;
        TrackedAircraft t{ ac, now };
        emergencycode::Seen(t.emergency, squawk, true, 1, now); // it bypasses the merge: its one report is enough
        // ... and it is the only one, so the bench emergency ends by itself after 5 minutes (HOLD_MS). Inject again for more.
        // A FAKE MUST NEVER LEAVE THE BOARD. Every outbound path is pre-marked as
        // already sent, so the bench contact cannot push an ntfy alert to a real
        // phone or fire a Home Assistant automation. (It bypasses the fetch merge,
        // so it is never noted in the logbook either -- do not tap it: a card open
        // would claim its type/operator.)
        t.emgNotified = t.watchNotified = t.overheadNotified = true;
        t.mqttEventFlags = 0xFF;
        trackedAircraft.emplace(benchIcao, t);
        Serial.printf("[alert-bench] t=%lu %s at %.1f x radius\n", now, what, (double)frac);
    };
    while (Serial.available()) {
        const int ch = Serial.read();
        if (ch == 'f') {
            emgVisual = VisualAlertMode::Flash;
            milVisual = VisualAlertMode::Flash;
            Serial.printf("[alert-bench] t=%lu visuals forced to Flash (RAM only)\n", now);
        } else if (ch == 'o') {
            inject(ALERT_BENCH_HEX, "7700", 1.3f, "7700 injected OUTSIDE");
        } else if (ch == 'n') {
            inject(ALERT_BENCH_HEX, "7700", 0.5f, "7700 injected INSIDE");
        } else if (ch == 'm') {
            inject("ae7777", "1200", 1.3f, "military-range contact injected OUTSIDE");
        } else if (ch == 'i' && !benchIcao.isEmpty()) {
            auto it = trackedAircraft.find(benchIcao);
            if (it != trackedAircraft.end()) {
                Aircraft ac = it->second.state;
                const Aircraft in = place(0.5f);
                ac.latitude = in.latitude;
                ac.longitude = in.longitude;
                it->second.state = ac;                          // jump, no blend: the test is
                it->second.blendFromLat = ac.latitude;          // about the edge, not the glide
                it->second.blendFromLon = ac.longitude;
                it->second.blendAlpha = 1.0f;
                it->second.everPainted = false;                 // no latched paint position either
                Serial.printf("[alert-bench] t=%lu moved INSIDE (0.5 x radius)\n", now);
            }
        } else if (ch == 'x' && !benchIcao.isEmpty()) {
            trackedAircraft.erase(benchIcao);
            Serial.printf("[alert-bench] t=%lu removed\n", now);
            benchIcao = "";
        } else if (ch == '+' || ch == '-') {
            // The swipe's own path (StepZoom), from a key, so zoom can be driven on
            // the bench without a finger on the glass.
            Serial.printf("[alert-bench] t=%lu zoom %s\n", now, ch == '+' ? "in" : "out");
            StepZoom(ch == '+' ? -1 : +1, ch == '+' ? "bench in" : "bench out");
        } else if (ch == 'k') {
            // Exactly what a touched sample does to the idle clock (HandleTouch).
            NoteTouch(millis());
            Serial.printf("[alert-bench] t=%lu touch stamped\n", now);
        }
    }
    auto it = benchIcao.isEmpty() ? trackedAircraft.end() : trackedAircraft.find(benchIcao);
    if (it != trackedAircraft.end()) it->second.lastSeen = now;   // never pruned as absent
}
#endif

#ifdef CARD_BENCH
// BENCH ONLY -- compiled into env:blipscope-s3-128-cardbench and nothing else (docs/card-nophoto-fix.md, section 5).
// scripts/check-no-bench-hooks.sh fails CI if the "[card-bench]" marker below is ever in a shipping image, and CI's
// --expect on THIS env proves the marker is real.
//
// Shows a chosen detail card on the glass with no hands, for /diag/fb captures:
//   n  a contact with a route, type and operator, enriched, no photo: the no-photo card
//   l  the same, its photo never resolving: the photo-loading card
//   p  the same text, with a live contact's LIBRARY PHOTO, fetched as usual: the card with a photo. It prints the
//      P line that recreates exactly this card, so a later session (after a flash) shows the same photo
//   P <0|1> </api/v1/blipscope/photo/...>   that card, from its representative flag and photo path
//   o  tap the bench contact at its drawn marker, through HandleTouch (the touch poll's own path)
//   d  tap the open card's centre (on a photo card, to its data page)
//   x  remove the bench contact
//   F <url>  M4: the traffic from a local aircraft.json (the frame bench's fixed_traffic.py) for FT1/FT2, RAM ONLY:
//      the local source with its details Off, so the fixed contacts are never enriched. No config is written, the
//      URL (it carries a LAN address) is never printed, and any reboot undoes it. Local mode with details Off skips
//      the card's photo step, so a photo card is opened (and its photo decoded) in cloud mode first.
// The text is EXAMPLE values on every card (XAAA -> XBBB, XTYP, Example Airways), so the before and after pictures
// differ only by the code between them. One bench contact at a time. Its key is not hexadecimal, so no feed can
// produce or update it, and its lastSeen is refreshed every loop so the absence prune never evicts it.
// A FAKE MUST NEVER LEAVE THE BOARD: its alert and MQTT paths are pre-marked as sent; no enrich lookup is ever made
// for it (its metadata is already Fetched, or held at Fetching for l); and a tap on it claims nothing.
void AircraftManager::PollCardBench()
{
    static bool announced = false;
    static String benchIcao;          // the injected contact's key ("" = none)
    if (!announced) {
        announced = true;
        Serial.println("[card-bench] keys: n=no-photo card l=photo-loading card p=card with a photo "
                       "P <0|1> <path>=that photo card again o=tap it d=tap the card x=remove "
                       "F <url>=local traffic, RAM only Z <us>=planted card delay");
    }
    const unsigned long now = millis();
    auto inject = [&](char kind, const String& photoPath, bool representative) {
        if (inDetail) {
            Serial.printf("[card-bench] t=%lu a card is open: close it first, then inject\n", now);
            return;
        }
        if (!benchIcao.isEmpty()) trackedAircraft.erase(benchIcao);
        Aircraft ac{};
        const float cosLat = std::max(0.01f, cosf(radians((float)lat)));
        const float offDeg = (float)rangeKmCfg * 0.5f / 111.0f;          // 0.5 x the radius, bearing 045
        ac.latitude  = (float)lat + offDeg * 0.7071f;
        ac.longitude = (float)lon + offDeg * 0.7071f / cosLat;
        ac.baroAltitude = ac.geoAltitude = 10668.0f;                      // 35,000 ft
        ac.velocity = 231.5f;                                             // 450 kt
        ac.trueTrack = 270.0f;
        ac.onGround = false;
        ac.category = 4;
        ac.callsign = "EXA123";
        benchIcao = String(CARD_BENCH_PREFIX) + kind;
        ac.icao24 = benchIcao;
        TrackedAircraft t{ ac, now };
        t.emgNotified = t.watchNotified = t.overheadNotified = true;
        t.mqttEventFlags = 0xFF;
        t.claimable = false;
        t.typeCode = "XTYP";
        t.typeName = "Example Aircraft 100";
        t.operatorName = "Example Airways";
        t.routeOrigin = "XAAA";
        t.routeDest = "XBBB";
        t.photoUrl = photoPath.isEmpty() ? String("") : cloudUrl + photoPath;
        t.photoRepresentative = !photoPath.isEmpty() && representative;
        t.metadataState = kind == 'l' ? TrackedAircraft::MetadataState::Fetching   // held: the photo step never runs
                                      : TrackedAircraft::MetadataState::Fetched;
        trackedAircraft.emplace(benchIcao, t);
        Serial.printf("[card-bench] t=%lu injected %s (%s)\n", now, benchIcao.c_str(),
                      kind == 'n' ? "no photo" : kind == 'l' ? "photo loading" : "with a library photo");
    };
    auto tap = [&](int x, int y, const char* what) {
        g_cardBenchTap = { x, y, 4 };   // three pressed polls, then the release: a tap, never a hold
        Serial.printf("[card-bench] t=%lu tap %s at %d,%d\n", now, what, x, y);
    };
    while (Serial.available()) {
        const int ch = Serial.read();
        if (ch == 'n' || ch == 'l') {
            inject((char)ch, "", false);
        } else if (ch == 'p') {
            const TrackedAircraft* donor = nullptr;
            for (const auto& [icao, t] : trackedAircraft)
                if (!icao.startsWith(CARD_BENCH_PREFIX) && !t.photoUrl.isEmpty() &&
                    t.photoUrl.startsWith(cloudUrl) && t.metadataState == TrackedAircraft::MetadataState::Fetched) {
                    donor = &t;
                    break;
                }
            if (donor == nullptr) {
                Serial.printf("[card-bench] t=%lu p: no live contact has a library photo yet; nothing injected\n", now);
                continue;
            }
            const String path = donor->photoUrl.substring(cloudUrl.length());
            const bool rep = donor->photoRepresentative;
            inject('p', path, rep);
            Serial.printf("[card-bench] repeat with: P %d %s\n", rep ? 1 : 0, path.c_str());
        } else if (ch == 'P') {
            String rest = Serial.readStringUntil('\n');
            rest.trim();
            const int sp = rest.indexOf(' ');
            const String flag = sp > 0 ? rest.substring(0, sp) : String("");
            String path = sp > 0 ? rest.substring(sp + 1) : String("");
            path.trim();
            if ((flag != "0" && flag != "1") || !path.startsWith("/api/v1/blipscope/photo/") || path.indexOf(' ') >= 0) {
                Serial.printf("[card-bench] t=%lu P: want 'P <0|1> /api/v1/blipscope/photo/<key>'; nothing injected\n", now);
                continue;
            }
            inject('p', path, flag == "1");
        } else if (ch == 'F') {
            String url = Serial.readStringUntil('\n');
            url.trim();
            if (!url.startsWith("http://") || url.indexOf(' ') >= 0) {
                Serial.printf("[card-bench] t=%lu F: want 'F http://<host>:<port>/aircraft.json?...'; nothing changed\n", now);
                continue;
            }
            // RAM only, the same three fields Initialise sets from the stored config; nothing is written.
            useLocalSource = true;
            localUrl = normalizeLocalUrl(url);
            localDetails = LocalDetails::Off;   // the fixed contacts are never enriched: nothing about them leaves
#ifdef FEATURE_CLOUD_FEED
            useCloudSource = false;
#endif
            Serial.printf("[card-bench] t=%lu traffic: the local source, details off, RAM only (no config write)\n", now);
        } else if (ch == 'o') {
            auto it = benchIcao.isEmpty() ? trackedAircraft.end() : trackedAircraft.find(benchIcao);
            if (it == trackedAircraft.end() || inDetail || screen != Screen::Radar) {
                Serial.printf("[card-bench] t=%lu o: needs a bench contact, the Radar screen and no card open\n", now);
                continue;
            }
            // Where the hit test looks: the drawn (latched) position, projected the same way (HandleTap).
            auto [la, lo] = RadarBlipPosition(it->second);
            auto [x, y] = ProjectCoordinateToScreen(la, lo);
            // M5 (1): a scripted tap is always a FIRST tap. The hit test cycles to the next stacked candidate when a
            // tap lands within 18 px of the last one, and every o lands on the same marker: in the window of
            // 2026-11-12 the second o opened a live contact instead of the bench card. This is the same reset a tap on
            // empty radar makes, so the nearest marker -- the bench contact, at distance 0 -- is the one opened.
            lastTapX = lastTapY = -1000;
            tap(x, y, "the bench contact's marker");
        } else if (ch == 'd') {
            if (!inDetail) {
                Serial.printf("[card-bench] t=%lu d: no card is open\n", now);
                continue;
            }
            tap(SCREEN_SIZE_DIV_2, SCREEN_SIZE_DIV_2, "the card's centre");
        } else if (ch == 'x' && !benchIcao.isEmpty()) {
            trackedAircraft.erase(benchIcao);
            Serial.printf("[card-bench] t=%lu removed %s\n", now, benchIcao.c_str());
            benchIcao = "";
        } else if (ch == 'Z') {
            // M7, FT's control: a planted busy-wait inside DrawDetailCard, 0 .. 20,000 us; 0 removes it.
            String arg = Serial.readStringUntil('\n');
            arg.trim();
            const long us = arg.toInt();
            if (arg.isEmpty() || us < 0 || us > 20000 || (us == 0 && arg != "0")) {
                Serial.printf("[card-bench] t=%lu Z: want 'Z <0..20000>' (microseconds); nothing changed\n", now);
                continue;
            }
            g_cardBenchDelayUs = (uint32_t)us;
            Serial.printf("[card-bench] t=%lu planted card delay %lu us\n", now, (unsigned long)g_cardBenchDelayUs);
        }
    }
    // M5 (2): name the card that opened, so the window's driver can refuse any card that is not a bench card (CN0's
    // precondition, on the bench). Only a bench key is printed; any other contact is "a live contact".
    static bool wasInDetail = false;
    if (inDetail && !wasInDetail) {
        Serial.printf("[card-bench] t=%lu card open on %s\n", now,
                      selectedIcao.startsWith(CARD_BENCH_PREFIX) ? selectedIcao.c_str() : "a live contact (not a bench key)");
        // M7 (2): under fixed traffic (local, details Off) a bench PHOTO card gets Cloud details for its lifetime, so
        // its own lookup fetches the library photo (URL + device key only). While a card is open Update() returns
        // before the radar enrichment, and ExitDetail turns this off on every close, before the next enrichment.
        if (selectedIcao == String(CARD_BENCH_PREFIX) + "p" && useLocalSource && localDetails == LocalDetails::Off) {
            localDetails = LocalDetails::Cloud;
            g_cardBenchCloudDetails = true;
            Serial.printf("[card-bench] t=%lu details: Cloud while the bench photo card is open\n", now);
        }
    }
    if (!inDetail && g_cardBenchCloudDetails) {   // a backstop: ExitDetail already does this on every close
        localDetails = LocalDetails::Off;
        g_cardBenchCloudDetails = false;
    }
    wasInDetail = inDetail;
    auto it = benchIcao.isEmpty() ? trackedAircraft.end() : trackedAircraft.find(benchIcao);
    if (it != trackedAircraft.end()) it->second.lastSeen = now;   // never pruned as absent
}
#endif

#ifdef FOLLOW_BENCH
// Set a session follow from the bench, with a canned route.
//
// The real entry point takes a TrackedAircraft off the contact table, and a
// bench has no aeroplanes. This forges the same END STATE -- session target,
// route, reset track and stats -- so what Saturday judges is the real face
// reading real members, not a mock.
void AircraftManager::BenchSessionFollow(const char* label, const char* org, const char* dst)
{
    followSessionTarget = label;
    followSessionTarget.toLowerCase();
    followRouteOrigin = org;
    followRouteDest = dst;
    followTrack.ResetFlight();
    followStats.Reset();
    // Push the extent past the home radius so §7.1's inference lands on the
    // airline regime -- the same input a real departure moves, rather than a
    // flag that bypasses the routing being judged.
    followStats.furthestKm = 4000.0f;
    followMachine.SetTarget(true);
    followForce = true;
    followForced = follow::State::Airborne;
    followBenchLongHaul = true;
    screen = Screen::Follow;   // NOT EnterScreen: synthetic. A bench key must not
                               // move a shipping counter. See EnterScreen.
    followAutoUntilMs = 0;   // no dwell: the bench wants it to STAY
    // Length computed first: the token must not appear in the printf
    // statement even when only its LENGTH is used. I made this exact
    // mistake twice in one session, which is the argument for the check
    // having no allow list.
    const unsigned n = (unsigned)followSessionTarget.length();
    Serial.printf("[bench] session follow: %s->%s (%u chars)\n",
                  org, dst, n);
}

// Force the display state from serial, so §6's copy can be judged on glass.
//
// THE ABSENCE COPY IS THE EMOTIONAL CORE OF THE FEATURE (§6) and it is the one
// part that cannot be graded anywhere but on the panel. The host suite asserts
// that the strings differ and that the machine picks the right one; neither
// tells you whether "BELOW COVERAGE / Ground receivers do not reach where he is
// now." reads as reassuring at 240 px in a dim room. That needs eyes.
//
// Reaching those states honestly means cutting the network and waiting three
// minutes per state, on a bench where the router is not ours to pull. So the
// state is forced FOR DISPLAY ONLY: followMachine is untouched, the transitions
// stay exactly as graded, and nothing here exists outside FOLLOW_BENCH.
//
// Keys, one character, no newline needed:
//   1  AIRBORNE          4  ON APPROACH - SIGNAL LOST
//   2  ON THE GROUND     5  SIGNAL LOST
//   3  BELOW COVERAGE    0  release, back to the real machine
//   n  next state (cycles) -- one key, so it can be driven blind
void AircraftManager::PollBenchSerial()
{
    static bool announced = false;
    if (!announced) {
        announced = true;
        Serial.println("[bench] follow state override: 1=AIRBORNE 2=GROUND 3=BELOW-COVERAGE "
                       "4=APPROACH-LOST 5=SIGNAL-LOST 0=release n=next");
        Serial.println("[bench] arc face: l=synthetic DEN->DEL long-haul (toggle) "
                       "p=step progress 15/45/80% w=WAITING (C4 face)");
        Serial.println("[bench] session follow: s=LHR->JFK (globe) a=LHR->BCN (arc) "
                       "u=unresolvable codes (code-only arc) r=resolving x=clear");
    }
    while (Serial.available()) {
        const int ch = Serial.read();
        follow::State want = followForced;
        bool set = true;
        switch (ch) {
            case '1': want = follow::State::Airborne;     break;
            case '2': want = follow::State::Ground;       break;
            case '3': want = follow::State::NoCoverage;   break;
            case '4': want = follow::State::ApproachLost; break;
            case '5': want = follow::State::SignalLost;   break;
            case '0':
                followForce = false;
                Serial.println("[bench] follow state override RELEASED -- showing the real machine");
                continue;
            case 'n': case 'N': {
                static const follow::State CYCLE[5] = {
                    follow::State::Airborne, follow::State::Ground,
                    follow::State::NoCoverage, follow::State::ApproachLost,
                    follow::State::SignalLost };
                int i = 0;
                for (; i < 5; ++i) if (CYCLE[i] == followForced) break;
                want = CYCLE[(i + 1) % 5];
                break;
            }
            // ---- stage 2: the synthetic long-haul -------------------------
            //
            // The bench cannot produce an airliner over the pole, and the two
            // things the arc face needs are exactly the two a bench cannot
            // supply: a ROUTE (which only ever arrives on a live enriched
            // contact) and a POSITION along it. Both are forged here and
            // nowhere else -- followMachine is untouched, and none of this
            // exists outside FOLLOW_BENCH.
            //
            // DEN->DEL is §9's worked example on purpose: 12,406 km over the
            // pole is the case that justifies the globe, so the same key
            // exercises both faces and the scale threshold between them.
            case 'l': case 'L':
                followBenchLongHaul = !followBenchLongHaul;
                if (followBenchLongHaul) {
                    followRouteOrigin = "DEN";
                    followRouteDest   = "DEL";
                    // Push the flight's extent past the home radius so §7.1's
                    // inference lands on the airline regime -- the same input
                    // a real departure would move, rather than a flag that
                    // bypasses the routing being tested.
                    followStats.furthestKm = 4000.0f;
                } else {
                    followRouteOrigin = ""; followRouteDest = "";
                    followStats.furthestKm = 0.0f;
                }
                Serial.printf("[bench] synthetic long-haul %s (DEN->DEL, %.0f%%)\n",
                              followBenchLongHaul ? "ON" : "OFF",
                              (double)(followBenchProgress * 100.0f));
                continue;
            case 'p': case 'P': {
                // 15% (near the origin), 45% (mid-ocean -- the NO_COVERAGE
                // case), 80% (nearly there -- the APPROACH_LOST case).
                followBenchProgress = followBenchProgress < 0.2f ? 0.45f
                                    : (followBenchProgress < 0.6f ? 0.80f : 0.15f);
                float pLat = 0.0f, pLon = 0.0f;
                const follow::Endpoint o = follow::LookupAirport(followRouteOrigin.c_str());
                const follow::Endpoint d = follow::LookupAirport(followRouteDest.c_str());
                if (o.known && d.known)
                    follow::InterpolateGreatCircle(o, d, followBenchProgress, pLat, pLon);
                Serial.printf("[bench] synthetic progress %.0f%% -> %.2f, %.2f\n",
                              (double)(followBenchProgress * 100.0f),
                              (double)pLat, (double)pLon);
                continue;
            }
            case 'w': case 'W':
                want = follow::State::Waiting;
                break;
            // ---- session follow, the three route cases (docs/tap-to-peek.md) --
            //
            // Saturday needs all THREE on glass, not just the happy path: a
            // resolvable long haul, a resolvable short hop, and codes the baked
            // table cannot place. The third is the one that would otherwise
            // never be seen until a customer met it.
            case 's': case 'S':   // long haul -> globe (5,540 km >= 4,000)
                BenchSessionFollow("bench-lhr-jfk", "LHR", "JFK");
                continue;
            case 'a': case 'A':   // short hop -> arc (1,147 km < 4,000)
                BenchSessionFollow("bench-lhr-bcn", "LHR", "BCN");
                continue;
            case 'u': case 'U':   // codes the table cannot resolve -> code-only arc
                BenchSessionFollow("bench-unknown", "ZQX", "QZY");
                continue;
            case 'r': case 'R':
                followBenchResolving = !followBenchResolving;
                Serial.printf("[bench] resolving state %s\n",
                              followBenchResolving ? "FORCED" : "off");
                continue;
            case 'x': case 'X':
                followBenchResolving = false;
                followBenchLongHaul = false;
                ClearSessionFollow();
                continue;
            default: set = false; break;
        }
        if (!set) continue;
        followForced = want;
        followForce = true;
        Serial.printf("[bench] follow state FORCED: %s | %s\n",
                      follow::Headline(want, FollowRegime()),
                      follow::Explanation(want, FollowRegime()));
    }
}
#endif

// The measurement this whole build exists to take (§18.1).
//
// The frame budget note above records 27.5-31.1 ms under full load with overlay
// and trails. Projecting and drawing up to 1024 extra segments per frame could
// blow that outright, so the cap is a DRAW-TIME cap with adaptive stride: the
// buffer keeps all 1024 points, and the draw walks it in steps sized to land at
// or under FOLLOW_DRAW_SEGMENT_CAP however full it is. Decimating the STORAGE
// instead would be cheaper here and would throw away the shape the feature is
// about.
//
// Timed around the track alone. The existing [health] frame figure cannot answer
// "what did the track cost" -- it is one number for everything -- and that is
// precisely the question that decides whether Follow is a track product or a
// notification product.
void AircraftManager::DrawFollowTrack(BandCanvas& backbuffer)
{
    followDrawSegments = 0;
    if (!followDrawTrack || !followTrack.Active())
        return;
    const size_t n = followTrack.Size();
    if (n < 2)
        return;

    const int64_t t0 = esp_timer_get_time();

    const size_t stride = follow::Track::StrideFor(n, FOLLOW_DRAW_SEGMENT_CAP);

    // §4.5: one dim distinct colour, drawn BENEATH everything else, and exempt
    // from the sweep's phosphor fade. A radar return decays because it is a
    // RETURN; the track is a RECORD. Holding it steady while returns pulse around
    // it is what tells you at a glance which marks are live and which are
    // history -- so no brightness argument is taken here, deliberately.
    constexpr uint32_t TRACK_COLOR = 0x0060A0u; // dim cyan-blue: not the green of a return
    int prevX = 0, prevY = 0;
    bool havePrev = false;
    size_t segments = 0;

    for (size_t i = 0; i < n; i += stride) {
        auto [x, y] = ProjectCoordinateToScreen(followTrack.At(i).lat, followTrack.At(i).lon);
        if (havePrev) {
            backbuffer.drawLine(prevX, prevY, x, y, TRACK_COLOR);
            ++segments;
        }
        prevX = x; prevY = y; havePrev = true;
    }
    // The newest point always gets drawn even when the stride skipped it -- the
    // head of the track is the one segment a viewer is actually looking at.
    if (havePrev && ((n - 1) % stride) != 0) {
        auto [x, y] = ProjectCoordinateToScreen(followTrack.At(n - 1).lat, followTrack.At(n - 1).lon);
        backbuffer.drawLine(prevX, prevY, x, y, TRACK_COLOR);
        ++segments;
    }

    const uint32_t us = (uint32_t)(esp_timer_get_time() - t0);
    followDrawUs = us;
    followDrawSegments = segments;
    if (us > followDrawMaxUs) followDrawMaxUs = us;
    followDrawSumUs += us;
    ++followDrawFrames;
}

// The on-screen half of the measurement, so the number can be read off the bench
// without a serial console attached. Serial carries the same figures in the
// [health] line; this exists because the person measuring is looking at a board.
void AircraftManager::DrawFollowHud(BandCanvas& backbuffer) const
{
    if (followTarget.isEmpty())
        return;

    char buf[64];
    if (followTrack.Active()) {
        const uint32_t meanUs = followDrawFrames ? (followDrawSumUs / followDrawFrames) : 0;
        snprintf(buf, sizeof(buf), "trk %u/%u s%u  %.1f/%.1fms",
                 (unsigned)followTrack.Size(), (unsigned)follow::Track::CAPACITY,
                 (unsigned)followDrawSegments, meanUs / 1000.0f, followDrawMaxUs / 1000.0f);
    } else if (followTrack.Degraded()) {
        // Say the real state. A blank track that looks like a bug is worse than
        // a line admitting the allocation failed (§4.3).
        snprintf(buf, sizeof(buf), "trk OFF: no PSRAM (notify only)");
    } else {
        snprintf(buf, sizeof(buf), "trk off");
    }

    // Plain top-left draw, x centred by hand from the 6 px default-font advance.
    // BandCanvas forwards a deliberately small surface (drawString/drawLine/
    // setTextColor/setTextSize and little else) and does NOT forward
    // setTextDatum, so a datum call here would not compile -- and adding one to
    // the wrapper for a bench HUD would widen a shared type for a temporary
    // readout.
    constexpr int CHAR_W = 6;
    const int w = (int)strlen(buf) * CHAR_W;
    backbuffer.setTextSize(1);
    backbuffer.setTextColor(lgfx::color888(0, 150, 200));
    backbuffer.drawString(buf, SCREEN_SIZE_DIV_2 - w / 2, SCREEN_SIZE - 12);
}

// ===========================================================================
// THE LOCAL FACE (§10) -- the flight-school regime, which ships first (§1.1)
// ===========================================================================
//
// A radar scope, which is what the product already is. What it deliberately is
// NOT is a map:
//
//   "A circuit is roughly 2-5 km across. Fitting 5 km to 120 px needs a radius
//    around 153,000 px, at which one pixel is about 20 m. Coastlines are
//    meaningless at that scale; the reference you would actually want is runways
//    and taxiways, which the device does not carry and should not. So the local
//    face draws no map at all. THE TRAIL IS THE PICTURE."
//
// That is the good news in this whole feature: no dataset, no Worker delivery,
// no zoom dilemma, no licence question. Everything below is generated from
// positions the device already receives.

// Fit a string to the chord of the round panel at row `yTop`.
//
// The geometry is in Layout.h (ChordWidthPx) and is graded on the workstation;
// only the ellipsis needs a display object, because only the display knows how
// wide a glyph is. Same helper the Stats screen uses for the SSID -- there is
// one implementation, because the bench found the second surface with the same
// defect and a third would have found a third.
String AircraftManager::FitToDisc(BandCanvas& backbuffer, const String& t,
                                  int yTop, int lineH, int availOverride) const
{
    // availOverride < 0 means "the chord is the only constraint". A caller that
    // has already worked out a NARROWER span -- because something is reserved
    // beside this row -- passes it here rather than fitting to the chord and
    // then discovering the collision on glass.
    const int avail = (availOverride >= 0) ? availOverride : ChordWidthPx(yTop, lineH);
    if (avail <= 0) return String();
    if ((int)backbuffer.textWidth(t) <= avail) return t;
    String out = t;
    while (out.length() > 1 && (int)backbuffer.textWidth(out + "...") > avail)
        out.remove(out.length() - 1);
    return out + "...";
}

// THE GUARD READS THE EFFECTIVE TARGET, NOT THE CONFIGURED ONE.
//
// This tested `followTarget` -- the config-page field -- while the loop below
// asks MatchesFollow, which answers about EffectiveFollowTarget() (session
// first). On a device with NO configured target the two disagree completely,
// and that is not a corner: it is EVERY swipe-initiated follow, which is now
// the only way the feature is normally entered. The function returned nullptr
// with the followed aircraft sitting in `trackedAircraft`.
//
// It reads as correct because MatchesFollow shadows this member with a local of
// the same name, so `followTarget` means "effective" inside that function and
// "configured" in this one, and both call sites look right.
//
// What it cost, all of it silent -- a null here is a LEGITIMATE state (the
// contact is not in the table this pass), so every caller degrades quietly
// instead of failing:
//   * the local face never drew the aeroplane, so the centre marker was
//     always HOME -- the reported symptom;
//   * BuildLocalView left the live position out of the ring auto-fit;
//   * the route strip's progress marker always took the last-fix fallback;
//   * FollowRouteView took its absence branch while the aircraft was live,
//     so the globe and arc ran on a stale fix and never upgraded the label
//     to the live callsign.
const TrackedAircraft* AircraftManager::FollowedAircraft() const
{
    if (EffectiveFollowTarget().isEmpty())
        return nullptr;
    for (const auto& [hex, tracked] : trackedAircraft) {
        (void)hex;
        if (MatchesFollow(tracked))
            return &tracked;
    }
    return nullptr; // the normal case at pattern altitude, not an error (§3)
}

// Auto-fit, and §9's no-continuous-zoom rule does not apply here: that rule is
// about SAMPLED geography, where zooming past the decimation exposes it. The
// reference here is GENERATED -- rings drawn at whatever radius the data needs
// and labelled with it -- so there is nothing to expose. "Auto-scaling is
// correct here, and only here."
follow::LocalView AircraftManager::BuildLocalView() const
{
    follow::LocalView v;
    v.centreLat = followHome.lat;
    v.centreLon = followHome.lon;
    v.rings = 3;

    // The extent the rings have to contain: every stored track point, plus where
    // he is right now. Including the live position matters -- fitting the track
    // alone would let the aeroplane sit outside the outermost ring on the one
    // frame it flies beyond everything it has already flown, which is every
    // frame of an outbound leg.
    // WHERE HE IS, RESOLVED ONCE, HERE. The live contact when there is one and
    // the machine's last fix when there is not -- see the note on LocalView's
    // subject fields for why the second branch is the whole point. This runs
    // BEFORE the extent loop below so the fit sees the same position the face
    // will draw.
    const size_t n = followTrack.Size();
    if (const TrackedAircraft* t = FollowedAircraft()) {
        auto [aLat, aLon] = t->GetDisplayPosition();
        v.acLat = aLat; v.acLon = aLon; v.havePos = true;
        v.gsKt = t->state.velocity * 1.94384f;
        v.headingDeg = t->state.trueTrack; v.haveHeading = true;
    } else if (followMachine.LastFixMs() != 0) {
        const follow::Fix& f = followMachine.LastFix();
        v.acLat = f.lat; v.acLon = f.lon; v.havePos = true;
        v.gsKt = f.velocityKt;
        // A Fix has no heading field, so the last leg of the track is the only
        // heading there is. Two points that decimation kept are >=150 m apart
        // (FollowTrack.h), which is far enough for the bearing between them to
        // be a course rather than GPS noise.
        if (n >= 2) {
            const follow::TrackPoint& a = followTrack.At(n - 2);
            const follow::TrackPoint& b = followTrack.At(n - 1);
            v.headingDeg = follow::BearingDeg(a.lat, a.lon, b.lat, b.lon);
            v.haveHeading = true;
        }
    }

    float maxKm = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        const follow::TrackPoint& p = followTrack.At(i);
        const float d = follow::SeparationKm(p.lat, p.lon, v.centreLat, v.centreLon);
        if (d > maxKm) maxKm = d;
    }
    if (v.havePos) {
        const float d = follow::SeparationKm(v.acLat, v.acLon, v.centreLat, v.centreLon);
        if (d > maxKm) maxKm = d;
    }

    // THE LADDER IS WALKED IN THE CUSTOMER'S UNIT, not in kilometres. A step
    // that is round in km is 0.62 / 1.24 / 3.11 in miles, and a ring labelled
    // 3.11 is a ring nobody reads. One conversion out, one back, both through
    // include/DisplayUnits.h -- see FollowGeometry.h.
    const float maxDisplay = units::FromKm(maxKm, rangeUnit);
    v.stepDisplay = follow::NiceStep(maxDisplay, v.rings);
    v.radiusKm = (float)units::ToKm(v.stepDisplay * v.rings, rangeUnit);
    return v;
}

std::pair<int, int> AircraftManager::ProjectLocal(float pLat, float pLon,
                                                  const follow::LocalView& v) const
{
    float x = 0.0f, y = 0.0f;
    follow::ProjectLocal(pLat, pLon, v, rotSin, rotCos,
                         (float)SCREEN_SIZE, (float)FOLLOW_FACE_RADIUS_PX, x, y);
    return { (int)lroundf(x), (int)lroundf(y) };
}

// The router (C6). One screen slot, several faces, chosen by THE ROUTE and the
// state -- never picked by the customer, and, since the routing change, never
// picked by the regime either. All four faces are built now. See DrawFollow for
// the three-case rule and for what the regime was demoted to.
bool AircraftManager::ShowPostFlightCard() const
{
    if (!followLog.Has())
        return false;
    // NOT UNDER A SESSION FOLLOW. The record carries no identity -- it is a
    // summary of a flight, not of an aeroplane -- so the only thing keeping the
    // card honest is that the subject has not changed underneath it. Initialise
    // enforces that for the CONFIGURED target by clearing the log on an identity
    // change; a swipe changes the subject without going near that path, and the
    // reversed affordance rule means any card can now do it.
    //
    // SUPPRESSED RATHER THAN CLEARED, deliberately. Clearing would let a casual
    // gesture permanently destroy the owner's Saturday flight, which is the one
    // part of Follow that survives a power cycle and the reason it is allowed to.
    // A session follow is transient by design; the souvenir outlives it and comes
    // back when it ends.
    if (FollowSessionActive())
        return false;
    // 7.1: LANDED until the next takeoff. WAITING is in the list because it
    // is the state a device boots into -- and the card is the one part of
    // Follow that survives a power cycle precisely so that a reboot on a
    // Tuesday still shows Saturday's flight rather than an empty scope.
    //
    // The three ABSENCE states are deliberately NOT here. They have words
    // that matter (6) and a live picture behind them; a souvenir on top of
    // 'BELOW COVERAGE' would bury the thing the customer needs to read.
    const follow::State st = followMachine.Current();
    return st == follow::State::Landed || st == follow::State::Waiting ||
           st == follow::State::Ground  || st == follow::State::Idle;
}


// ===========================================================================
// THE SESSION FOLLOW TARGET, AND THE RADAR ROUTE STRIP
// docs/tap-to-peek.md
// ===========================================================================

// Swipe down on a detail card: follow that flight for this session.
//
// SESSION ONLY, AND THE ABSENCE OF A WRITE IS THE FEATURE. Nothing here touches
// NVS. The config page stays the only path by which this device STORES an
// aircraft somebody cares about, which is what keeps C2's line intact -- a
// gesture that persisted a target would quietly make the device remember a
// preference it was never explicitly given.
//
// The configured target is not overwritten, so dismissing this restores it.
void AircraftManager::SetSessionFollow(const TrackedAircraft& tracked)
{
    // Prefer the callsign, since that is what the route mirror is keyed on and
    // therefore what gives this flight an arc to draw. Fall back to the hex,
    // which always exists.
    String id = tracked.state.callsign; id.trim();
    if (id.isEmpty()) id = tracked.state.icao24;
    id.toLowerCase();
    if (id.isEmpty()) return;

    followSessionTarget = id;

    // A new subject means the previous flight's track, stats and route belong to
    // somebody else. Reset them here rather than letting HandleFollowTransition
    // discover it later: the first frame after the gesture would otherwise draw
    // the OLD aeroplane's arc under the NEW one's callsign.
    followTrack.ResetFlight();
    followStats.Reset();
    followRouteOrigin = tracked.routeOrigin;
    followRouteDest   = tracked.routeDest;
    followMachine.SetTarget(true);

    // #275: SEED THE MACHINE FROM THE CONTACT THAT WAS SWIPED, rather than
    // opening at WAITING FOR DEPARTURE and spending 10-30 s of feed polls
    // getting to a state the card underneath already showed. The argument for
    // bypassing airborneConfirmFixes is written at follow::Machine::
    // SeedFromContact; the short form is that the gate filters ONE UNATTESTED
    // FIX, and a carded aircraft is not one.
    //
    // STAMPED WITH THE CONTACT'S OWN lastSeen, NOT millis(). The gesture is not
    // evidence of freshness -- a card can be open on an aircraft heard 90 s ago
    // -- and stamping the seed 'now' would restart the trackLostMs clock on
    // nothing, delaying the absence states by exactly the age of the contact.
    {
        auto [sLat, sLon] = tracked.GetDisplayPosition();
        follow::Fix f;
        f.onGround        = tracked.state.onGround;
        f.baroAltFt       = tracked.state.baroAltitude * 3.28084f;
        f.geoAltFt        = tracked.state.geoAltitude * 3.28084f;
        f.velocityKt      = tracked.state.velocity * 1.94384f;
        f.verticalRateFpm = tracked.state.verticalRate * 196.850f;
        f.lat = sLat; f.lon = sLon;
        followMachine.SeedFromContact(f, (uint32_t)tracked.lastSeen);
        // AND THE STATS, for the same reason one level along. The regime is
        // read off followStats.furthestKm, and since the routing change the
        // regime's only remaining job is choosing COPY -- so a freshly reset
        // stats block would put the local regime's words ("Ground receivers do
        // not reach that far.") under a jet in the middle of the Atlantic.
        followStats.OnFix(f, (uint32_t)tracked.lastSeen, followHome);
    }

    // A SWIPED FOLLOW STAYS UP. NO DWELL.
    //
    // This armed FOLLOW_AUTO_DWELL_MS and handed the screen back to the rotation,
    // citing §13.3 -- "Follow gets a screen, never THE screen". That rule is real
    // and it is about the DEVICE raising the face on a state transition: a
    // followed aircraft going quiet must not steal the display from a rare
    // contact overhead. It was never about the customer CHOOSING the face.
    //
    // Applied here it inverted the defining requirement of the feature:
    //
    //     "I don't want the card to auto close, I want it to stay open and the
    //      aircraft followed the entire way on screen"
    //
    // Twenty seconds later the face was gone, which makes every absence state
    // unobservable -- you cannot watch a flight leave coverage on a screen that
    // closes first -- and made the glass gate itself unrunnable.
    //
    // The auto-surface path keeps its dwell (HandleFollowTransition): the device
    // raised that one and nobody asked for it, which is exactly §13.3's case.
    // Dismissal here is the swipe down ClearSessionFollow already handles.
    followAutoReturnTo = screen;
    EnterScreen(Screen::Follow);   // customer-initiated: the swipe asked for this
    followAutoUntilMs = 0;         // stays until dismissed

    // ARM THE REOPEN REFRACTORY, WHICH THIS PATH NEVER NEEDED BEFORE.
    //
    // A tap on this face now DISMISSES it, so the gesture that opens it and the
    // gesture that closes it are one stroke apart. ProcessTouchSample classifies
    // a stroke once at release, so a clean swipe cannot also be a tap -- but a
    // swipe the controller splits (the CST816 dropping contact mid-stroke, which
    // is why TouchWatchdog exists on this SKU) arrives as two strokes, and the
    // trailing fragment is short enough to classify as a TAP. That tap would
    // land on a face that opened microseconds earlier and close it again, and
    // what the customer sees is a swipe that did nothing.
    //
    // ExitDetail arms this for exactly the same failure on the card, and this
    // path deliberately does not call ExitDetail (it would undo the screen
    // choice above), so it arms the timer itself. Same 400 ms.
    tapSuppressUntilMs = millis() + 400;

    // §17: the target is NOT printed. The count, the route and the SEEDED
    // STATE are -- the last of those so #275 is verifiable from the cable
    // rather than from the glass: "state=AIRBORNE" on the same line as the
    // gesture is the whole fix, and its absence is the regression.
    Serial.printf("[follow] session target set (%u chars) route=%s->%s state=%s\n",
                  (unsigned)id.length(),
                  followRouteOrigin.isEmpty() ? "--" : followRouteOrigin.c_str(),
                  followRouteDest.isEmpty() ? "--" : followRouteDest.c_str(),
                  follow::Headline(followMachine.Current(), FollowRegime()));
}

// Swipe down on the follow face: stop following, and let a configured target
// resume if there is one.
void AircraftManager::ClearSessionFollow()
{
    if (followSessionTarget.isEmpty()) return;
    followSessionTarget = "";
    followTrack.ResetFlight();
    followStats.Reset();
    followRouteOrigin = "";
    followRouteDest = "";
    // RESET, THEN RE-ARM. SetTarget(false) alone leaves `last` and `lastFixMs`
    // holding the dismissed flight -- see Machine::Reset -- so a configured
    // target resuming here would inherit the session aircraft's last known
    // position and report it as its own. Reset() first makes the resume start
    // from WAITING and re-acquire from the feed, which is the truth: nothing
    // has been heard from the configured target since before the session began.
    followMachine.Reset();
    followMachine.SetTarget(!followTarget.isEmpty());
    // NO FREE HERE ANY MORE (#273). This used to be the second half of an
    // ownership rule that had two owners and therefore two free sites; the
    // buffer now belongs to the trail toggle, which this gesture does not
    // touch. Freeing on dismissal would also mean the next swipe re-allocates
    // inside the gesture -- the exact behaviour the issue removed.
    followAutoUntilMs = 0;
    // BACK WHERE THE CUSTOMER CAME FROM, not a hardcoded Radar. Follow is a
    // MODAL now: it is opened from a detail card -- and a card is opened from
    // the Radar face OR the List face -- so the screen underneath the modal is
    // whichever one the card was raised over. Sending everybody to Radar put a
    // follow started from the List back somewhere they never navigated to.
    //
    // Always set before the face goes up, on BOTH entry paths: the swipe in
    // SetSessionFollow and the auto-surface in HandleFollowTransition. So this
    // is the screen that was actually showing, never a default standing in for
    // one.
    EnterScreen(followAutoReturnTo);   // customer-initiated: the tap asked for this
    // The BOOLEAN is computed first and the token never enters the printf
    // statement. §17's per-statement check has no allow list, and it is right
    // not to: "only the emptiness is printed" is exactly what the author of the
    // next leak will also believe.
    const bool configuredResumes = !followTarget.isEmpty();
    Serial.printf("[follow] session target cleared; configured target %s\n",
                  configuredResumes ? "resumes" : "absent");
}

// The route strip on the RADAR face.
//
// This is the answer to "the flight should be on screen the entire way" that
// does not cost the radar. §13.3 keeps Follow in the rotation; the strip and the
// existing followed-contact ring together mean the flight IS continuously
// visible -- on the screen the owner is already looking at -- for the price of
// one line rather than the whole display.
//
// DRAWN ONLY WHEN THERE IS SOMETHING TRUE TO SAY: a followed flight, with both
// route codes. No codes, no strip; the ring alone carries it. Same rule as the
// faces -- the strip draws from the STRINGS, so an unresolved code still shows
// its route, and only the progress marker needs coordinates.
//
// Its cost is added to the SAME counters as the faces (§18), because unlike them
// it lands on the radar path, where the 85 ms budget is provisional (#264) and
// the globe's cost is still unmeasured. A strip that quietly costs 4 ms on every
// radar frame is exactly the kind of thing that shows up as "the soak got
// slower" three weeks later.
void AircraftManager::DrawFollowRouteStrip(BandCanvas& backbuffer)
{
    if (!FollowScreenVisible() || followRouteOrigin.isEmpty() || followRouteDest.isEmpty())
        return;

    const uint32_t t0 = micros();
    const float k = (float)SCREEN_SIZE / 240.0f;
    const auto Si = [k](float v) { return (int)lroundf(v * k); };
    const int cx = SCREEN_SIZE_DIV_2;

    // ONE ROW ABOVE THE CLOCK, not on top of it. This drew at Si(214) when it
    // lived on the radar, where DrawClock's row is bare text and the overlap
    // went unnoticed. On the Follow face that row is PLATED -- DrawClock fills
    // a black rectangle behind "ARR 18:45" because the globe is full-bleed --
    // and the plate is painted AFTER the face, so at 214 the strip was drawn
    // and then erased through the middle.
    //
    // The clock sits at chromebox::ClockRowY and its plate starts 2 px above that, so
    // this row ends where the plate begins. Scaled like everything else here,
    // so it holds on the 412 and 480 panels rather than only on the 240.
    const int y = Si(198.0f);
    backbuffer.setTextSize(1);
    const int lineH = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;
    const int avail = ChordWidthPx(y, lineH);
    if (avail < Si(70.0f)) return;   // no room on this panel: draw nothing

    String o = followRouteOrigin, d = followRouteDest;
    o.toUpperCase(); d.toUpperCase();

    const follow::Endpoint org = follow::LookupAirport(o.c_str());
    const follow::Endpoint dst = follow::LookupAirport(d.c_str());

    // Progress needs coordinates AND a position. Without either the strip still
    // draws the pair, just without a marker -- honest rather than absent.
    float progress = -1.0f;
    if (org.known && dst.known) {
        if (const TrackedAircraft* live = FollowedAircraft()) {
            auto [aLat, aLon] = live->GetDisplayPosition();
            progress = follow::ProgressAlong(org, dst, aLat, aLon);
        } else if (followMachine.LastFixMs() != 0) {
            const follow::Fix& f = followMachine.LastFix();
            progress = follow::ProgressAlong(org, dst, f.lat, f.lon);
        }
    }

    const int codeW = (int)backbuffer.textWidth("XXXX");
    const int barX0 = cx - avail / 2 + codeW + Si(4.0f);
    const int barX1 = cx + avail / 2 - codeW - Si(4.0f);
    if (barX1 <= barX0) return;

    const uint32_t colour = FollowStateColour(followMachine.Current(), true);
    backbuffer.setTextColor(FOLLOW_DIM);
    backbuffer.drawString(o, cx - avail / 2, y);
    backbuffer.drawString(d, barX1 + Si(4.0f), y);

    const int barY = y + lineH / 2;
    backbuffer.drawLine(barX0, barY, barX1, barY, FOLLOW_NEUTRAL);
    if (progress >= 0.0f) {
        const int mx = barX0 + (int)lroundf((barX1 - barX0) * progress);
        backbuffer.drawLine(barX0, barY, mx, barY, colour);
        backbuffer.fillCircle(mx, barY, Si(2.5f), colour);
    }

    // ASSIGN, DO NOT ACCUMULATE. This was `+=`, which made every strip number
    // reported today meaningless: the faces assign per draw and only
    // followArcMaxUs is reset after a report, so on the radar face -- where the
    // strip draws and the faces do not -- followArcUs summed EVERY FRAME across
    // the whole report window. It read 260.88 ms for a draw that costs well
    // under a millisecond, and the "max" was just that total climbing.
    //
    // It hid because the strip is the one thing here that draws on a screen
    // whose counter nobody was watching. The faces and the strip never draw in
    // the same frame, so one counter is fine -- as long as both write it the
    // same way.
    const uint32_t us = micros() - t0;
    followArcUs = us;
    if (followArcUs > followArcMaxUs) followArcMaxUs = followArcUs;
}

// §7.1's routing table, in order. The face is CHOSEN, never picked -- there is
// no config key for this and there must not be, because the customer following
// a trainer and the customer following a son's airliner both just typed a tail
// number into the same box.
//
// The globe (§9) is not in this list yet; when it lands it takes the long-haul
// half of the arc branch, gated on great-circle distance, and nothing else here
// changes.
void AircraftManager::DrawFollow(BandCanvas& backbuffer)
{
#ifdef FOLLOW_BENCH
    const follow::State st = followForce ? followForced : followMachine.Current();
#else
    const follow::State st = followMachine.Current();
#endif
    // C4 comes FIRST, and only when there is no souvenir to show instead. A
    // device that has flown before shows Saturday's flight; a device that never
    // has shows the pre-departure face, which is the one the owner meets
    // seconds after configuring a follow.
    if (st == follow::State::Waiting && !followLog.Has()) {
        DrawFollowWaitingFace(backbuffer);
        return;
    }
    if (ShowPostFlightCard()) { DrawFollowPostFlightCard(backbuffer); return; }

    // THREE CASES, THREE FACES, AND THE ROUTE DECIDES ALL OF THEM.
    //
    //   both codes PLACEABLE   -> globe.  It is built from coordinates.
    //   codes present, one or
    //     both UNPLACEABLE     -> arc.    It is built from strings, and is the
    //                                     only face that can be.
    //   NO DESTINATION at all  -> local.  Rings around home, and a track.
    //
    // The rule underneath: THE GLOBE REQUIRES COORDINATES, THE ARC REQUIRES ONLY
    // STRINGS, THE LOCAL FACE REQUIRES NEITHER. Each case gets the most
    // informative face its inputs can actually fill.
    //
    // THE REGIME NO LONGER SELECTS A FACE, and that is a demotion rather than an
    // omission. 7.1 used to route on it, which put a decision about WHICH PICTURE
    // TO DRAW behind an inference about HOW FAR FROM HOME THE FLIGHT GOT -- so an
    // airliner still inside the home radius on climb-out got the local face
    // despite having a route, and the face changed under the customer when the
    // aircraft crossed an invisible circle. The regime survives, and its
    // remaining job is real: it chooses the COPY (Headline/Explanation), where
    // "how far from home" is exactly the right question, because "Ground
    // receivers do not reach that far" and "Expected out here" differ in nothing
    // else. Face from the route; words from the regime.
    //
    // THE ARC IS NOT THE UNROUTED FACE -- it is the CODE-ONLY face. That was the
    // correction to an earlier binary reading of this rule, and it preserves
    // something already built and judged on glass: ZQX -> QZY with ROUTE ONLY
    // beneath it reads as deliberate rather than broken. Sending an unplaceable
    // pair to the local face would throw that away AND lose the codes, which are
    // the most informative true thing the device holds about that flight.
    {
        // A GLOBE FOR EVERY AIRLINER, AT WHATEVER SCALE THE ROUTE NEEDS (#274).
        //
        // The 4,000 km threshold is gone. It was two things at once -- a
        // legibility argument, and (within 7 %) the radius past which the coarse
        // coastline set draws visible straight edges -- and route framing plus
        // the dense LOD set removes both. A 900 km hop now zooms to a close-up
        // of curved terrain instead of falling back to the arc.
        //
        // Both codes must still RESOLVE, and that is not a distance rule: the
        // arc draws a route from its STRINGS, the globe cannot place a single
        // pixel without coordinates. That is the code-only degradation.
        const follow::Endpoint o = follow::LookupAirport(followRouteOrigin.c_str());
        const follow::Endpoint d = follow::LookupAirport(followRouteDest.c_str());

        // REFUSE A ROUTE THAT CANNOT BE THIS AIRCRAFT'S (see
        // AircraftOutOfFittedView).
        //
        // Falls all the way through to the LOCAL face rather than to the arc:
        // the arc is built from the STRINGS, so it would go on asserting
        // "MCO -> BWI" without the coordinates that exposed the lie. If the
        // route is disowned, every face built on it is disowned with it.
        //
        // Needs both endpoints placed to test at all, which is the same
        // condition the globe needs -- an unplaceable pair cannot be checked and
        // is left alone rather than refused on suspicion.
        if (o.known && d.known) {
            const follow::LocalView cv = BuildLocalView();
            if (cv.havePos &&
                follow::AircraftOutOfFittedView(o, d, cv.acLat, cv.acLon,
                                                ContradictionFitRadius(o, d),
                                                SCREEN_SIZE)) {
                // Named in the log, because a face silently choosing a different
                // picture is the hardest kind of behaviour to diagnose later.
                // The CODES are printed, not the target -- they are ours, and
                // §17 is about the aircraft's identity, not the airports'.
                Serial.printf("[follow] route refused: %s->%s is not this "
                              "aircraft's; falling back to the bearing face\n",
                              followRouteOrigin.c_str(), followRouteDest.c_str());
                DrawFollowLocalFace(backbuffer);
                DrawFollowRouteStrip(backbuffer);
                return;
            }
        }
        // The decision itself lives in FollowRouting.h so it can be graded on
        // the host. Its SIGNATURE is the assertion: it takes no regime and no
        // distance, so neither can creep back in as a condition here.
        switch (follow::FaceForRoute(FollowRouteKnown(), o.known, d.known)) {
            case follow::Face::Globe:
                DrawRouteGlobe(backbuffer, FollowRouteView());
                DrawFollowRouteStrip(backbuffer);
                return;
            case follow::Face::Arc:
                DrawRouteArc(backbuffer, FollowRouteView());
                DrawFollowRouteStrip(backbuffer);
                return;
            case follow::Face::Local: break;
        }
    }
    DrawFollowLocalFace(backbuffer);
    // Harmless on this face and called anyway, rather than being the one branch
    // that has to remember: the LOCAL face is selected precisely BECAUSE there
    // is no destination, and the strip's own first line declines without two
    // codes. A guard here would be a second copy of that rule.
    DrawFollowRouteStrip(backbuffer);
}

void AircraftManager::DrawFollowLocalFace(BandCanvas& backbuffer)
{
    constexpr int cx = SCREEN_SIZE_DIV_2;
#ifdef FOLLOW_BENCH
    // 6's copy can be forced from serial so it can be judged on glass without
    // cutting the network. The DRAWING is what needs a human; the transitions
    // are graded in the host suite.
    const follow::State st = followForce ? followForced : followMachine.Current();
#else
    const follow::State st = followMachine.Current();
#endif

    backbuffer.setTextSize(1);
    const auto centred = [&](const String& s, int y, uint32_t colour) {
        backbuffer.setTextColor(colour);
        backbuffer.drawString(s, cx - (int)backbuffer.textWidth(s) / 2, y);
    };

    // §6: expected absence must not look like a fault. Amber explains, red
    // alarms, and the whole state machine exists so the two are never confused.
    // ONE palette for both faces -- that argument is worth nothing if the arc
    // face and this one disagree about which colour means which.
    const uint32_t AMBER = FOLLOW_AMBER;
    const uint32_t DIM   = FOLLOW_DIM;
    // FOLLOW_TRACK is gone with the track polyline -- the bearing face has no
    // scaled projection to draw one through.
    const uint32_t HOME  = FOLLOW_HOME;

    // benignApproach FALSE here: this face keeps amber for APPROACH_LOST until
    // the bench judges §8's green beside it. See FollowStateColour.
    const uint32_t stateColour = FollowStateColour(st, /*benignApproach=*/false);

    // No location means no home, and the local face is built entirely around
    // home -- it would draw rings around a point in the Gulf of Guinea. Same
    // reasoning as the radar's DrawNoLocation, and it outranks everything below
    // for the same reason: a face that looks finished and is not is worse than
    // one that says what is missing.
    if (!hasLocation) {
        backbuffer.drawCircle(cx, cx, FOLLOW_FACE_RADIUS_PX, lgfx::color888(0, 60, 0));
        centred("SET YOUR LOCATION", cx - 14, AMBER);
        centred("Follow needs a home field", cx + 2, DIM);
        return;
    }

    // ==== THE BEARING INDICATOR =============================================
    //
    // RINGS ARE FOR A FIELD OF CONTACTS; THIS FACE HAS ONE TARGET. The rings
    // and the track polyline that used to fill this disc were a scaled scope
    // borrowed from the radar, and a scope spends its whole area answering
    // "which of these, and where" -- a question that does not arise when the
    // answer is always the same aeroplane. What the owner of one aeroplane
    // actually asks is WHICH WAY DO I LOOK, and a scope answers that worst at
    // the moment it matters most: at circuit distance the dart sits a few
    // pixels from home, inside the innermost ring, indistinguishable from it.
    //
    // So the picture is a bearing, not a position: ONE ray from home at his
    // true bearing, full length whatever the range, with the distance carried
    // as a NUMBER beside the aeroplane rather than as the length of the ray.
    // Bearing is the graphic; distance is the text. That is also why the track
    // is gone -- it can only be drawn through the auto-fit scale this face no
    // longer has, and two scales in one picture is not a picture.
    //
    // NORTH-UP, AND DELIBERATELY NOT WINDOW-UP. The radar rotates by
    // radarUpDeg so the picture matches the window the panel sits in; a compass
    // rose whose N is not at the top is not a compass rose. This is the one
    // face that ignores radarUpDeg, which is why neither ProjectLocal nor
    // DrawAircraftTriangle is reused below -- both apply the rotation.
    //
    // Every radius and row below is the 240 px figure times SCREEN_SIZE/240,
    // the same rule the arc face follows. No bare 240s.
    const float k = (float)SCREEN_SIZE / 240.0f;
    const auto Si = [k](float value) { return (int)lroundf(value * k); };

    const follow::LocalView v = BuildLocalView();
    const int lineH = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;

    // A row placed by its vertical CENTRE, so the stacking arithmetic stays
    // obvious across the two text sizes. Same helper shape as the arc face.
    const auto row = [&](const String& s, float y240, uint32_t colour, int size) {
        if (s.isEmpty()) return;
        backbuffer.setTextSize(size);
        const int h = lineH * size;
        const int top = Si(y240) - h / 2;
        const String fit = FitToDisc(backbuffer, s, top, h);
        backbuffer.setTextColor(colour);
        backbuffer.drawString(fit, cx - (int)backbuffer.textWidth(fit) / 2, top);
        backbuffer.setTextSize(1);
    };

    // North-up polar: bearing 0 is straight UP, and up is -y. This is the only
    // angle convention on this face; the arc face's `at()` is screen-polar
    // (0 = east), and mixing the two is the reliable way to draw a marker
    // beside the thing it belongs on.
    const auto polar = [&](float bearingDeg, float r, int& outX, int& outY) {
        const float rad = bearingDeg * 0.01745329252f;
        outX = cx + (int)lroundf(sinf(rad) * r);
        outY = cx - (int)lroundf(cosf(rad) * r);
    };

    constexpr float RING_R = 66.0f;  // the compass ring
    constexpr float TIP_R  = 56.0f;  // the arrowhead's POINT
    constexpr float DIST_R = 70.0f;  // the distance number, in a gap it cuts in the ring
    constexpr float N_R    = 84.0f;  // the N letter, clear of the top text stack

    // ---- who, large, at the top ---------------------------------------------
    //
    // The identity is the first thing read and it is now the only thing in the
    // top third. It used to share that space with the state headline and the
    // home code at one size, which is how a face with three rows of small green
    // text ends up with no first thing to read at all.
    String label;
    {
        char lbl[follow::LABEL_COST_BOUND + 4];
        follow::SanitiseLabel(EffectiveFollowTarget().c_str(), lbl, sizeof(lbl));
        label = lbl;
    }
    if (const TrackedAircraft* t = FollowedAircraft()) {
        String cs = t->state.callsign; cs.trim();
        if (!cs.isEmpty()) label = cs;
    }
    label.toUpperCase();
    row(label, 22.0f, stateColour, 2);

    // ---- the compass ring ----------------------------------------------------
    backbuffer.drawCircle(cx, cx, Si(RING_R), lgfx::color888(0, 70, 0));
    for (int b = 0; b < 360; b += 30) {
        const bool cardinal = (b % 90) == 0;
        const float len = cardinal ? 6.0f : 3.0f;
        int x0, y0, x1, y1;
        polar((float)b, (float)Si(RING_R - len), x0, y0);
        polar((float)b, (float)Si(RING_R + (cardinal ? len : 0.0f)), x1, y1);
        backbuffer.drawLine(x0, y0, x1, y1,
                            b == 0 ? lgfx::color888(0, 150, 0) : lgfx::color888(0, 70, 0));
    }
    // N is the only cardinal lettered. Three more letters is three times the ink
    // to say what the first one has already established.
    backbuffer.setTextColor(lgfx::color888(0, 150, 0));
    backbuffer.drawString("N", cx - (int)backbuffer.textWidth("N") / 2,
                          cx - Si(N_R) - lineH / 2);

    // ---- home, at the centre -------------------------------------------------
    backbuffer.drawLine(cx - Si(4.0f), cx, cx + Si(4.0f), cx, HOME);
    backbuffer.drawLine(cx, cx - Si(4.0f), cx, cx + Si(4.0f), HOME);
    backbuffer.drawCircle(cx, cx, Si(3.0f), HOME);

    // ---- the ray, the aeroplane, and the distance ----------------------------
    //
    // READ FROM `v`, NOT FROM FollowedAircraft(). The rings always read from the
    // view and the marker never did, and since FollowedAircraft() is null in
    // precisely the absence states this face is FOR, the aeroplane was drawn on
    // none of the frames anybody needed it on. See LocalView's subject fields.
    if (v.havePos) {
        const float bearing = follow::BearingDeg(v.centreLat, v.centreLon,
                                                 v.acLat, v.acLon);
        const float rangeKm = follow::SeparationKm(v.acLat, v.acLon,
                                                   v.centreLat, v.centreLon);

        // ONE ARROW, ONE DIRECTION -- and the direction is the BEARING.
        //
        // This drew a five-pixel bar with an aeroplane on the end rotated to the
        // aircraft's HEADING, so a single graphic asserted two different angles
        // at once: a shaft running west with a dart on its tip pointing 358.
        // The intent was "where he is, and which way he is going". What it
        // produced was a picture whose subject the reader has to work out first
        // -- and a bar has two ends and no direction to begin with.
        //
        // Heading is still a fact and it is still on the face, as HDG in the
        // readout below, where it is labelled and cannot be mistaken for the
        // bearing. Bearing is what this graphic is FOR, so it is the only thing
        // the graphic says.
        const float rad = bearing * 0.01745329252f;
        const float ux = sinf(rad), uy = -cosf(rad);   // along the bearing
        const float perpX = -uy,    perpY = ux;        // its perpendicular

        const float headL = (float)Si(12.0f);          // arrowhead, along the shaft
        const float headW = (float)Si(6.0f);           // arrowhead, half-width
        const float tipR  = (float)Si(TIP_R);
        const float baseR = tipR - headL;              // where the head begins

        // The shaft: THIN, and it stops where the head starts rather than
        // running through it. Three pixels on a 240 where it was five -- at five
        // the parallel offsets close up into a filled rectangle, which is the
        // shape that was reading as a bar.
        const int half = Si(2.0f) / 2;
        for (int o = -half; o <= half; ++o) {
            const float ox = perpX * (float)o, oy = perpY * (float)o;
            backbuffer.drawLine(
                (int)lroundf((float)cx + ux * (float)Si(12.0f) + ox),
                (int)lroundf((float)cx + uy * (float)Si(12.0f) + oy),
                (int)lroundf((float)cx + ux * baseR + ox),
                (int)lroundf((float)cx + uy * baseR + oy),
                stateColour);
        }

        // The head. This is the element that carries the meaning and it was
        // simply not there: filled, pointing OUTWARD along the shaft, and long
        // enough to read as a head rather than as a widening of the line.
        backbuffer.fillTriangle(
            (int)lroundf((float)cx + ux * tipR),
            (int)lroundf((float)cx + uy * tipR),
            (int)lroundf((float)cx + ux * baseR + perpX * headW),
            (int)lroundf((float)cx + uy * baseR + perpY * headW),
            (int)lroundf((float)cx + ux * baseR - perpX * headW),
            (int)lroundf((float)cx + uy * baseR - perpY * headW),
            stateColour);

        // Distance, past the head, IN A GAP IT CUTS IN THE COMPASS RING.
        //
        // The plate was two pixels of padding around text at radius 72 with the
        // ring at 66, so the ring passed four pixels outside the plate, hard
        // against the glyphs -- the number was legible only where the ring
        // happened not to run through a stroke.
        //
        // Widening the plate until it COVERS the ring is the fix, rather than
        // nudging the label somewhere the ring is not: the label follows the
        // bearing, so there is nowhere on the circle it does not eventually go.
        // Outside the ring is not available either -- due north is the N letter
        // and due south is the altitude row, and it visits both.
        //
        // At 70 with 5 px of padding the plate spans radius 61-79, so the ring
        // at 66 falls inside it across the whole width of the number (at the
        // plate corner the ring is at 63.8, still covered). The ring reads as
        // interrupted for the width of the label, which is what a scale does.
        const String dist = units::FormatKm(rangeKm, rangeUnit);
        int dx, dy; polar(bearing, (float)Si(DIST_R), dx, dy);
        const int dw = (int)backbuffer.textWidth(dist);
        const int dpad = Si(5.0f);
        backbuffer.fillRect(dx - dw / 2 - dpad, dy - lineH / 2 - dpad,
                            dw + 2 * dpad, lineH + 2 * dpad, lgfx::color888(0, 0, 0));
        backbuffer.setTextColor(stateColour);
        backbuffer.drawString(dist, dx - dw / 2, dy - lineH / 2);
    }

    // ---- the secondary block, small, at the bottom ---------------------------
    //
    // ALTITUDE IS LABELLED FOR WHAT IT IS. Spec 10 asks for AGL, and C5's
    // delivery half does not exist, so without a field elevation the honest
    // render is the MSL figure the feed carries with "MSL" beside it -- not an
    // AGL-shaped number that is wrong by the field elevation. At Bend that error
    // is 3,460 ft, and a readout saying a trainer is at 4,400 ft AGL in the
    // circuit is worse than one that declines to say.
    //
    // THESE READ FROM THE LAST FIX AND ARE NO LONGER GATED ON A LIVE CONTACT.
    // They always came from followMachine.LastFix() -- which is exactly the
    // thing that survives an absence -- but sat behind an `if (live)`, so the
    // one source that still had something to say was silenced by a test that is
    // false whenever it matters. Same defect as the marker's, one screen down.
    {
        const follow::Fix& f = followMachine.LastFix();
        const bool airborne = (st == follow::State::Airborne);
        String alt;
        if (followHome.elevationKnown) {
            const float agl = follow::AglFt(f, followHome);
            if (follow::PlausibleAltFt(agl)) alt = String((int)lroundf(agl)) + " ft AGL";
        } else {
            const float msl = follow::AltitudeMslFt(f);
            alt = follow::ReportableAltFt(msl, airborne)
                      ? String((int)lroundf(msl)) + " ft MSL"
                      : String("-- ft MSL");
        }
        // 192, NOT 196. THE CLOCK OWNS THE BOTTOM OF THIS FACE and these three
        // rows were stacked into it: DrawClock draws at chromebox::ClockRowY with a
        // PLATE from 208 to 220, and the screen dots sit at 224. The old
        // 196/208/220 put one row under the plate and one under the dots, which
        // is the "rows overlapping each other" on glass -- not a wrapping bug,
        // a stacking one, and invisible from inside this function because the
        // clock is drawn by a different function afterwards.
        //
        // The usable band here is between the compass ring's bottom (120+66=186)
        // and the clock plate's top (208): 22 px, which is exactly two rows.
        // The third row -- the state headline -- moved to the TOP of the face.
        if (followMachine.LastFixMs() != 0)
            row(alt, 192.0f, DIM, 1);

        String line2;
        if (follow::PlausibleSpeedKt(v.gsKt))
            line2 = String((int)lroundf(v.gsKt)) + " kt";
        if (v.haveHeading) {
            // Three digits, the way a heading is always written.
            char hdg[16];
            snprintf(hdg, sizeof(hdg), "HDG %03d",
                     ((int)lroundf(v.headingDeg) % 360 + 360) % 360);
            line2 = line2.isEmpty() ? String(hdg) : line2 + "   " + hdg;
        }
        row(line2, 202.0f, DIM, 1);
    }

    // ---- the state -----------------------------------------------------------
    //
    // AT THE TOP, under the callsign, because the bottom is spoken for: 220 put
    // this row underneath the clock's plate and against the screen dots. Above
    // the compass ring there is a clear band between the N letter (32..40) and
    // the ring's top (120-66=54), and 46 sits in it.
    //
    // It also reads better here -- identity, then state, then the picture --
    // and spec 19 only asks that the state be ON the face, not that it be last.
    row(follow::Headline(st), 46.0f, stateColour, 1);

    // ---- the reassurance, ONLY when there is nothing to draw -----------------
    //
    // Spec 6: "Name the mechanism. 'No receivers here' is calming because it
    // explains." That still holds -- but it is a box across the middle of the
    // disc, and the middle of the disc is now the bearing. The box was
    // unconditional when an absence state meant an empty face; it does not any
    // more, because the last fix draws. So it appears in the one case that is
    // still genuinely empty: no position at all, ever.
    const char* why = follow::Explanation(st);
    if (!v.havePos && why[0] != '\0') {
        // Width from SCREEN_SIZE, not a literal: 22 characters fills the 240
        // round and leaves two thirds of a 480 square empty. The 11 is the
        // 6 px glyph advance plus margin, solved for "the box spans a bit over
        // half the disc" -- which is the widest a centred sentence can be while
        // still sitting inside the round panel's chord at that height.
        constexpr int CHAR_W = 6, LINE_H = 11;
        constexpr int MAX_CHARS = SCREEN_SIZE / 11;
        // Wrap on words, into at most three lines.
        String lines[3]; int nLines = 0;
        String word, cur;
        for (const char* p = why; ; ++p) {
            if (*p && *p != ' ') { word += *p; continue; }
            if (word.length()) {
                if (cur.isEmpty()) cur = word;
                else if ((int)(cur.length() + 1 + word.length()) <= MAX_CHARS) cur += " " + word;
                else { if (nLines < 3) lines[nLines++] = cur; cur = word; }
                word = "";
            }
            if (!*p) break;
        }
        if (!cur.isEmpty() && nLines < 3) lines[nLines++] = cur;

        const int boxH = nLines * LINE_H + 8;
        const int boxW = MAX_CHARS * CHAR_W + 10;
        const int top = cx - boxH / 2 + 6;
        backbuffer.fillRoundRect(cx - boxW / 2, top, boxW, boxH, 4, lgfx::color888(0, 0, 0));
        backbuffer.drawRoundRect(cx - boxW / 2, top, boxW, boxH, 4, stateColour);
        for (int i = 0; i < nLines; ++i)
            centred(lines[i], top + 5 + i * LINE_H, DIM);
    }
}

// ===========================================================================
// THE ARC FACE (§8) -- the airline default
// ===========================================================================
//
// "A round panel affords two independent circular readings. Spend both, and
// keep the centre clear." The ROUTE is the inner arc; the BEARING is the bezel;
// the centre holds the one number the customer came for.
//
// ---------------------------------------------------------------------------
// EVERY NUMBER BELOW IS THE SPEC'S 240 px FIGURE TIMES SCREEN_SIZE/240
//
// §8's geometry is written for the 1.28" disc. Hardcoding those figures is the
// mistake CLAUDE.md names by hand ("Don't reintroduce hardcoded 240/pins"), and
// on the 412 px SPD2010 it would draw the whole face inside the middle half of
// the glass with a bezel ring floating in the centre. Si() is the only way a
// radius or a text row gets into this file.
//
// ---------------------------------------------------------------------------
// ONE ANGLE CONVENTION, AND IT IS FollowArc.h's
//
// LovyanGFX has fillArc and it would be cheaper than stepping. It is not used,
// because then the BAND would be placed by LovyanGFX's convention while the
// marker, the codes and the wedge are placed by follow::ArcAngleDeg -- two
// implementations of one fact, which is this repo's most reliable way to ship a
// bug. If the two disagreed by even a few degrees the marker would sit beside
// the arc rather than on it, and in a photograph that reads as a PROGRESS
// error, not a geometry error: you would go looking at ProgressAlong, which is
// correct and graded.
//
// The dashes need per-step control anyway (§8's NO_COVERAGE projection), so the
// stepped form is not a detour. Its cost is measured, not assumed -- see the
// [follow] arc= line.
// ===========================================================================

// A thick arc as radial strokes, one per pixel of arc length, optionally
// dashed. `dashPx` 0 draws solid. Returns the number of strokes drawn, which is
// what the cost line reports.
static int DrawArcBand(BandCanvas& bb, int cx, int cy, float r, float stroke,
                       float a0Deg, float a1Deg, uint32_t colour, float dashPx)
{
    if (!(r > 1.0f) || a1Deg <= a0Deg) return 0;
    const float half = stroke * 0.5f;
    const float stepDeg = follow::ARC_RAD2DEG / r;   // ~1 px of arc per step
    int drawn = 0;
    float travelled = 0.0f;
    for (float a = a0Deg; a <= a1Deg; a += stepDeg, travelled += 1.0f) {
        if (dashPx > 0.0f && fmodf(travelled / dashPx, 2.0f) >= 1.0f)
            continue;
        const float rad = a * follow::ARC_DEG2RAD;
        const float c = cosf(rad), s = sinf(rad);
        bb.drawLine((int)lroundf(cx + c * (r - half)), (int)lroundf(cy + s * (r - half)),
                    (int)lroundf(cx + c * (r + half)), (int)lroundf(cy + s * (r + half)),
                    colour);
        ++drawn;
    }
    return drawn;
}

// §7.1's inference. The arithmetic, and the reason its input is the flight's
// MAXIMUM extent rather than the live separation, is in FollowState.h.
follow::Regime AircraftManager::FollowRegime() const
{
    return follow::RegimeFor(followStats.furthestKm, followHome.radiusKm,
                             followHome.positionKnown);
}

// Everything the route faces need, gathered in ONE place from Follow's members.
//
// This is the seam the signature refactor exists to create: the faces below take
// a RouteView and know nothing about `followTarget` or the follow machine, so a
// second caller supplies its own view rather than having to mutate Follow's
// state to borrow its renderer.
AircraftManager::RouteView AircraftManager::FollowRouteView() const
{
    RouteView v;
#ifdef FOLLOW_BENCH
    v.st = followForce ? followForced : followMachine.Current();
#else
    v.st = followMachine.Current();
#endif
    v.origCode = followRouteOrigin;
    v.destCode = followRouteDest;
    v.org = follow::LookupAirport(followRouteOrigin.c_str());
    v.dst = follow::LookupAirport(followRouteDest.c_str());

    // The fallback: charset-filtered, because the live-callsign path below
    // overwrites it with a string the feed already constrained. NOT length-
    // capped here -- FitToDisc truncates for the panel, visibly and by measured
    // width, and a second cap in front of it was silent and cruder. See
    // include/FollowLabel.h for why the hyphen is in the charset.
    {
        char lbl[follow::LABEL_COST_BOUND + 4];
        follow::SanitiseLabel(EffectiveFollowTarget().c_str(), lbl, sizeof(lbl));
        v.label = lbl;
    }
    const TrackedAircraft* live = FollowedAircraft();
    if (live) {
        auto [a, b] = live->GetDisplayPosition();
        v.acLat = a; v.acLon = b; v.havePos = true;
        v.gsKt = live->state.velocity * 1.94384f;
        String cs = live->state.callsign; cs.trim();
        if (!cs.isEmpty()) { cs.toUpperCase(); v.label = cs; }
    } else if (followMachine.LastFixMs() != 0) {
        // THE ABSENCE STATES ARE WHY THIS BRANCH EXISTS. The aeroplane is not in
        // the contact table -- that is what NO_COVERAGE and SIGNAL_LOST MEAN --
        // so the last fix the machine holds is the only position there is.
        const follow::Fix& f = followMachine.LastFix();
        v.acLat = f.lat; v.acLon = f.lon; v.havePos = true;
        v.gsKt = f.velocityKt;
    }
    v.sinceSec = followMachine.LastFixMs()
        ? (uint32_t)((millis() - followMachine.LastFixMs()) / 1000UL) : 0u;

    const float msl = follow::AltitudeMslFt(followMachine.LastFix());
    v.altMslFt = follow::ReportableAltFt(msl, v.st == follow::State::Airborne) ? msl : NAN;

#ifdef FOLLOW_BENCH
    v.resolving = followBenchResolving;
    if (followBenchLongHaul && v.org.known && v.dst.known) {
        follow::InterpolateGreatCircle(v.org, v.dst, followBenchProgress, v.acLat, v.acLon);
        v.havePos = true;
        v.gsKt = 480.0f;
    }
#endif
    return v;
}

void AircraftManager::DrawRouteArc(BandCanvas& backbuffer, const RouteView& view)
{
    const uint32_t t0 = micros();
    constexpr int cx = SCREEN_SIZE_DIV_2;
    constexpr int cy = SCREEN_SIZE_DIV_2;
    const float k = (float)SCREEN_SIZE / 240.0f;
    const auto S  = [k](float v) { return v * k; };
    const auto Si = [k](float v) { return (int)lroundf(v * k); };

    const follow::State st = view.st;
    const uint32_t colour = FollowStateColour(st, /*benignApproach=*/true);
    const bool degraded = follow::Machine::IsAbsent(st);

    backbuffer.setTextSize(1);
    const int lineH = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;
    // EVERY ROW IS PLACED BY ITS VERTICAL CENTRE, including the big one. §8's
    // stack has the primary readout at y=124 and its label at y=139; at
    // 34-point-equivalent type the primary is 24 px tall, so read as a TOP it
    // would run through the label. Centres make the slot-sharing arithmetic
    // (altitude and the state chip both at y=158) obvious instead of arithmetic
    // nobody re-derives.
    const auto row = [&](const String& s, float y240, uint32_t c, int size) {
        backbuffer.setTextSize(size);
        backbuffer.setTextColor(c);
        const String fit = FitToDisc(backbuffer, s, Si(y240) - (lineH * size) / 2, lineH * size);
        backbuffer.drawString(fit, cx - (int)backbuffer.textWidth(fit) / 2,
                              Si(y240) - (lineH * size) / 2);
        backbuffer.setTextSize(1);
    };
    const auto at = [&](float deg, float r, int& x, int& y) {
        const float rad = deg * follow::ARC_DEG2RAD;
        x = cx + (int)lroundf(cosf(rad) * r);
        y = cy + (int)lroundf(sinf(rad) * r);
    };

    // ---- what we actually know ---------------------------------------------
    //
    // The codes are STRINGS first and coordinates second, and that split is the
    // whole degradation story: an unresolved code still draws at the end of the
    // arc, it just cannot place a marker. "Honest rather than wrong."
    const follow::Endpoint& org = view.org;
    const follow::Endpoint& dst = view.dst;
    const bool placed = org.known && dst.known;

    const float acLat = view.acLat, acLon = view.acLon;
    const bool  havePos = view.havePos;
    const float gsKt = view.gsKt;
    const uint32_t sinceSec = view.sinceSec;
    const TrackedAircraft* live = FollowedAircraft();

    const float totalKm = placed
        ? follow::GreatCircleKm(org.lat, org.lon, dst.lat, dst.lon) : 0.0f;
    const float fixProgress = (placed && havePos)
        ? follow::ProgressAlong(org, dst, acLat, acLon) : 0.0f;

    // §8, state by state. NO_COVERAGE carries the marker forward; SIGNAL_LOST
    // freezes it, because "we do not know, so we do not draw."
    float shown = fixProgress;
    if (st == follow::State::NoCoverage)
        shown = follow::ProgressDeadReckoned(fixProgress, totalKm, gsKt, (float)sinceSec);

    // ---- the bezel: panel ring, cardinal ticks, bearing wedge ---------------
    backbuffer.drawCircle(cx, cy, Si(118.5f), FOLLOW_NEUTRAL);
    backbuffer.drawCircle(cx, cy, Si(117.0f), FOLLOW_NEUTRAL);

    // A TRUE bearing becomes a screen angle through the SAME window-up rotation
    // the radar uses: screen-up is the compass bearing `radarUpDeg`, and this
    // face's 0 degrees is 3 o'clock. Getting this wrong points the wedge at a
    // plausible but wrong quadrant, which is unfalsifiable from a photograph.
    const auto screenAngle = [this](float trueBearingDeg) {
        return trueBearingDeg - (float)radarUpDeg - 90.0f;
    };

    // §8: "The cardinal ticks are not decoration. A pointer with no reference
    // frame is meaningless; if the ticks are cut, cut the wedge too." They are
    // therefore drawn together or not at all -- both need a home position.
    if (hasLocation) {
        for (int b = 0; b < 360; b += 90) {
            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            at(screenAngle((float)b), S(107.0f), x0, y0);
            at(screenAngle((float)b), S(112.0f), x1, y1);
            backbuffer.drawLine(x0, y0, x1, y1, FOLLOW_DIM);
        }
        int nx = 0, ny = 0;
        at(screenAngle(0.0f), S(97.0f), nx, ny);
        backbuffer.setTextColor(FOLLOW_DIM);
        backbuffer.drawString("N", nx - (int)backbuffer.textWidth("N") / 2, ny - lineH / 2);

        if (havePos) {
            // A filled triangle pointing outward, ~4.6 degrees of half-width.
            const float b = follow::BearingDeg((float)lat, (float)lon, acLat, acLon);
            const float a = screenAngle(b);
            int tipX = 0, tipY = 0, lX = 0, lY = 0, rX = 0, rY = 0;
            at(a, S(115.0f), tipX, tipY);
            at(a - 4.6f, S(105.0f), lX, lY);
            at(a + 4.6f, S(105.0f), rX, rY);
            // §8: dimmed to ~40% in NO_COVERAGE -- one of the three simultaneous
            // signals that the position is inferred rather than measured.
            const uint32_t wedge = (st == follow::State::NoCoverage)
                ? FollowFade(colour, 0.4f) : colour;
            backbuffer.fillTriangle(tipX, tipY, lX, lY, rX, rY, wedge);
        }
    }

    // ---- the route arc -------------------------------------------------------
    const float a0 = follow::ARC_START_DEG;
    const float a1 = follow::ARC_START_DEG + follow::ARC_SWEEP_DEG;
    const float aNow = follow::ArcAngleDeg(shown);
    int strokes = 0;

    // The unflown remainder, in the dim neutral. Drawn only where the accent
    // will NOT cover it: overdrawing the whole sweep first is a stroke-for-
    // stroke waste on the one face where the arc is the most expensive thing on
    // the screen, and this face is measured (below), so the waste would show.
    strokes += DrawArcBand(backbuffer, cx, cy, S(100.0f), S(5.0f),
                           (placed && havePos) ? aNow : a0, a1, FOLLOW_NEUTRAL, 0.0f);

    if (placed && havePos) {
        // Flown, in the state's colour. SIGNAL_LOST freezes here and draws
        // nothing ahead: §8, "No dashed projection. We do not know, so we do
        // not draw."
        strokes += DrawArcBand(backbuffer, cx, cy, S(100.0f), S(5.0f), a0, aNow, colour, 0.0f);
        if (st == follow::State::NoCoverage)
            strokes += DrawArcBand(backbuffer, cx, cy, S(100.0f), S(5.0f), aNow, a1,
                                   colour, S(4.0f));
    }

    // ---- the codes, at each end of the arc ----------------------------------
    //
    // Drawn from the STRINGS, so they appear even when the table cannot place
    // them -- that is the code-only degradation, and it is the reason widening
    // coverage later (C1's ap:<CODE>) touches no drawing code at all.
    const auto code = [&](const String& s, float deg, uint32_t c) {
        if (s.isEmpty()) return;
        String up = s; up.toUpperCase();
        int x = 0, y = 0;
        at(deg, S(84.0f), x, y);
        backbuffer.setTextColor(c);
        backbuffer.drawString(up, x - (int)backbuffer.textWidth(up) / 2, y - lineH / 2);
    };
    // §8: APPROACH_LOST highlights the destination -- he is nearly there, and
    // that is the reassuring half of the picture.
    const bool nearlyThere = (st == follow::State::ApproachLost);
    code(view.origCode, a0, nearlyThere ? FOLLOW_DIM : FOLLOW_DIM);
    code(view.destCode, a1, nearlyThere ? colour : FOLLOW_DIM);

    // ---- the marker ---------------------------------------------------------
    if (placed && havePos) {
        int mx = 0, my = 0;
        at(aNow, S(100.0f), mx, my);
        backbuffer.drawCircle(mx, my, Si(9.5f), FollowFade(colour, 0.35f));
        // Hollow whenever the position is not a live measurement (§8). Three
        // of the four states draw it hollow; only IN_CONTACT is solid.
        if (degraded) backbuffer.drawCircle(mx, my, Si(5.0f), colour);
        else          backbuffer.fillCircle(mx, my, Si(5.0f), colour);
    }

    // ---- the centre stack ----------------------------------------------------
    const String& who = view.label;
    row(who, 86.0f, FOLLOW_DIM, 1);

    // THE PRIMARY SLOT ALWAYS HOLDS A MAGNITUDE AND THE LABEL ALWAYS NAMES IT.
    //
    // §8 words APPROACH_LOST's readout as "ON APPROACH with distance out",
    // which would put a phrase in a slot that holds a number in the other three
    // states. At this type size a phrase either overflows the chord or forces
    // the number smaller, and a stack whose type size changes with state is the
    // jump §8 designed the shared altitude/chip slot to avoid. So the state's
    // word goes to the label line, which exists to name the magnitude, and the
    // distance goes in the slot. Recorded as a deviation in the spec.
    // NEVER AN EMPTY NUMERIC SLOT (glass, 2026-08-29). This started as
    // `primary = "--"`, and on the code-only face that rendered two dashes in
    // the hero slot with nothing under them -- which reads as a screen that
    // FAILED TO LOAD rather than one reporting a lesser state. The absence
    // states got careful copy precisely so degradation would look deliberate;
    // an empty value slot throws that away in the one case where the face has
    // least else to say.
    //
    // So: a field with no number is not drawn, and the hero carries the most
    // informative TRUE thing available. The ladder is at the bottom of this
    // block -- every branch here now either produces a number or leaves
    // `primary` empty and lets the ladder speak.
    String primary = "", label = "";
    int psize = 3;
    if (!placed) {
        // RESOLVING IS NOT UNRESOLVABLE, and this is where that distinction has
        // to be drawn -- "one clears in a second, the other never will".
        //
        // It used to be tested further down, in the `placed` chain, where it was
        // UNREACHABLE IN EVERY CASE IT WAS WRITTEN FOR: `placed` means both ends
        // are already resolved, so there is nothing left to locate, and the
        // branch's own `org.known ? destCode : origCode` only makes sense when
        // one end is missing -- which forces `placed` false and skipped it.
        // Found on glass 2026-08-29 by pressing the bench's resolving key and
        // watching the screen not change.
        if (view.resolving) {
            // The label names what is happening to the thing in the hero slot,
            // which the ladder below fills with the route pair. A distance would
            // be a magnitude this label does not name -- see the primary-slot
            // rule further down.
            label = "LOCATING " + (view.org.known ? view.destCode : view.origCode);
        } else if (havePos && hasLocation) {
            // No route, or a code the baked table does not carry. The honest
            // readout is the one thing we do know: how far away he is.
            primary = units::FormatKm(
                follow::SeparationKm(acLat, acLon, (float)lat, (float)lon), rangeUnit, true);
            label = "AWAY";
        }
    } else if (st == follow::State::SignalLost) {
        char b[16];
        follow::FormatElapsed(sinceSec, b, sizeof(b));
        primary = b;
        label = "SINCE CONTACT";
    } else if (st == follow::State::ApproachLost) {
        primary = units::FormatKm(
            follow::GreatCircleKm(acLat, acLon, dst.lat, dst.lon), rangeUnit, true);
        label = "ON APPROACH";
    } else if (follow::Machine::IsEnRoute(st)) {
        // Same rule as the ARR slot above: Ground, Landed and Waiting reach
        // here with every input satisfied and no arrival to claim. They fall
        // through to the ladder, which states the route rather than inventing
        // a landing time for a parked aeroplane.
        const int mins = follow::MinutesToArrival(totalKm * (1.0f - shown), gsKt);
        if (mins >= 0) {
            char b[16];
            follow::FormatElapsed((uint32_t)mins * 60u, b, sizeof(b));
            primary = b;
            // The label is set INSIDE the guard on purpose: MinutesToArrival
            // returns -1 rather than guess at an unknown groundspeed, and a
            // label left behind by a declined number names nothing.
            label = (st == follow::State::NoCoverage) ? "EST. ARRIVAL" : "TO ARRIVAL";
        }
    }

    // ---- the ladder: the most informative TRUE thing, or nothing ------------
    //
    // Reached whenever nothing above produced a number. In descending order of
    // what it means to the person watching:
    //   1. the route LENGTH, if both ends are placed -- a real measured number;
    //   2. the route itself, if the codes exist but cannot be placed. This is
    //      the code-only state, and the route is exactly what it knows;
    //   3. nothing at all. An empty hero slot is better than a filled one that
    //      says nothing, and the state chip below still names the situation.
    if (primary.isEmpty()) {
        if (placed && totalKm > 0.0f) {
            primary = units::FormatKm(totalKm, rangeUnit, true);
            if (label.isEmpty()) label = "ROUTE LENGTH";
        } else if (!view.origCode.isEmpty() && !view.destCode.isEmpty()) {
            String o = view.origCode, d = view.destCode;
            o.toUpperCase(); d.toUpperCase();
            primary = o + " -> " + d;
            psize = 2;                       // a 10-char pair cannot be size 3
            if (label.isEmpty()) label = "ROUTE ONLY";
        }
    }
    // §8 dims the readout in NO_COVERAGE: the number is an estimate and must
    // not carry the same weight as a measured one.
    if (!primary.isEmpty())
        row(primary, 124.0f,
            (st == follow::State::NoCoverage) ? FollowFade(colour, 0.55f) : colour, psize);
    if (!label.isEmpty()) row(label, 139.0f, FOLLOW_DIM, 1);

    // The shared slot. §8: "Altitude and the state chip occupy the same slot
    // deliberately: when anything degrades, altitude is what gets displaced,
    // and the layout does not jump."
    // THE CHIP DREW ONLY FOR ABSENT STATES, so ON THE GROUND could not appear
    // on this face at all -- Ground is not absent, so the altitude branch ran
    // instead and a parked aircraft was described entirely by "0 ft MSL".
    // Ground and Landed have headlines; they should use them. Airborne keeps
    // the altitude, which is the §8 arrangement: the chip displaces altitude
    // exactly when there is something more important to say than a number.
    const bool chipState = degraded || st == follow::State::Ground
                                    || st == follow::State::Landed;
    if (chipState) {
        const String chip = follow::Headline(st, follow::Regime::Airline);
        const int w = (int)backbuffer.textWidth(chip) + Si(14.0f);
        const int h = Si(17.0f);
        const int top = Si(158.0f) - h / 2;
        backbuffer.drawRoundRect(cx - w / 2, top, w, h, h / 2, colour);
        backbuffer.setTextColor(colour);
        backbuffer.drawString(chip, cx - (int)backbuffer.textWidth(chip) / 2,
                              top + (h - lineH) / 2);
        const String why = follow::Explanation(st, follow::Regime::Airline);
        // MOVED OFF THE LABEL ROW, 2026-08-29, and bounded so it cannot drift
        // back. At y=176 this line's band (176..184) overlapped BOTH airport
        // code boxes (y 175..183), and the widest centred span clearing the
        // destination label there is 100 px against a 195 px chord -- narrower
        // than the shortest explanation we have. Fitting to the chord therefore
        // ran every one of them through the code. y=186 clears the labels
        // entirely and keeps ~180 px.
        //
        // The boxes are passed rather than assumed: if the codes ever move, the
        // width follows them instead of silently overlapping again.
        if (!why.isEmpty()) {
            const int ey = Si(follow::ARC_EXPLAIN_Y);
            int ox = 0, oy = 0, dx = 0, dy = 0;
            at(a0, S(84.0f), ox, oy);
            at(a1, S(84.0f), dx, dy);
            const int ow = (int)backbuffer.textWidth(view.origCode) / 2 + Si(2.0f);
            const int dw = (int)backbuffer.textWidth(view.destCode) / 2 + Si(2.0f);
            const discgeom::Box boxes[2] = {
                { ox - ow, oy - lineH / 2, ox + ow, oy + lineH / 2 },
                { dx - dw, dy - lineH / 2, dx + dw, dy + lineH / 2 },
            };
            const int avail = discgeom::ClearCentredWidthPx(ey, lineH, SCREEN_SIZE,
                                                            boxes, 2);
            // TWO LINES, WHOLE, OR NOTHING IS CUT. The clamp that used to live
            // here turned "Out of receiver range, not off the radar." into
            // "Out of receiver range, not" -- a different sentence that reads as
            // a finished one. Right-truncation always removes the end, and the
            // reassurance is at the end of every one of these strings.
            //
            // WrapBreaks refuses rather than shortening, so a string that does
            // not fit is a fact about the STRING and the copy changes
            // deliberately. The host test asserts the drawn text EQUALS the
            // source, which is the only assertion that can catch this.
            const int ey2 = ey + lineH + 1;
            const int avail2 = discgeom::ClearCentredWidthPx(ey2, lineH, SCREEN_SIZE,
                                                             boxes, 2);
            const int widths[2] = { avail, avail2 };
            int st_[2] = {0,0}, ln_[2] = {0,0};
            const int used = follow::WrapBreaks(why.c_str(), widths, 2,
                                                (int)backbuffer.textWidth("M"), st_, ln_);
            backbuffer.setTextColor(FOLLOW_DIM);
            for (int i = 0; i < used; ++i) {
                const String part = why.substring(st_[i], st_[i] + ln_[i]);
                const int ly = (i == 0) ? ey : ey2;
                backbuffer.drawString(part, cx - (int)backbuffer.textWidth(part) / 2, ly);
            }
        }
    } else if (havePos) {
        // Same discipline as the local face: state the MSL figure with "MSL"
        // beside it, or decline. C5's elevation delivery is what would make an
        // AGL figure honest, and it is not built.
        if (!std::isnan(view.altMslFt))
            row(String((int)lroundf(view.altMslFt)) + " ft MSL", 158.0f, FOLLOW_DIM, 1);
    }

    // §18: the draw cost is INSTRUMENTED, not assumed -- and reported against
    // the stroke count, because a cost quoted without the geometry it was
    // measured at is the same mistake as a frame p95 with no contact count.
    followArcUs = micros() - t0;
    followArcStrokes = (size_t)strokes;
    if (followArcUs > followArcMaxUs) followArcMaxUs = followArcUs;
}

// ===========================================================================
// C4 -- THE PRE-DEPARTURE FACE. The state the owner sees FIRST.
// ===========================================================================
//
// You set up a follow the night before and then look at the device. If WAITING
// renders as an empty face -- or worse, as one of the loss states -- the
// feature looks broken at exactly the moment someone has finished configuring
// it. It must (1) prove the device understood them, (2) prove it is working,
// and (3) tell them to do nothing.
//
// ---------------------------------------------------------------------------
// C4 PROPOSES TWO FACES CHOSEN BY REGIME, AND THE REGIME IS UNKNOWABLE HERE
//
// This is a finding, not a shortcut. C4 asks for the arc face's not-started
// state in the airline regime and the local face's rings in the local one. But
// §7.1 infers the regime from how far the aircraft got FROM HOME -- and in
// WAITING it has never been seen. There is no flight, so there is no extent, so
// there is no regime. Picking one anyway means picking a face that is confidently
// wrong half the time, on the screen whose entire job is honest nothing-yet.
//
// So the pre-departure face is regime-AGNOSTIC: a dim ring, the target, and the
// copy. It cannot preview a route it has not been told (the route arrives on a
// tracked contact, and asking a server for one BY CALLSIGN would name the follow
// target in an outbound request -- C2's resolution forbids exactly that), so it
// previews the disc rather than the arc.
//
// If a route survives from a previous flight the codes are drawn, which is the
// preview C4 wanted, obtained without a single new request.
void AircraftManager::DrawFollowWaitingFace(BandCanvas& backbuffer)
{
    constexpr int cx = SCREEN_SIZE_DIV_2;
    const float k = (float)SCREEN_SIZE / 240.0f;
    const auto Si = [k](float v) { return (int)lroundf(v * k); };
    backbuffer.setTextSize(1);
    const int lineH = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;
    const auto centred = [&](const String& s, int y, uint32_t c) {
        backbuffer.setTextColor(c);
        const String fit = FitToDisc(backbuffer, s, y, lineH);
        backbuffer.drawString(fit, cx - (int)backbuffer.textWidth(fit) / 2, y);
    };

    backbuffer.drawCircle(cx, cx, Si(118.5f), FOLLOW_NEUTRAL);
    backbuffer.drawCircle(cx, cx, Si(100.0f), FOLLOW_NEUTRAL);

    centred(follow::Headline(follow::State::Waiting), Si(86.0f), FOLLOW_DIM);

    String who = followTarget; who.toUpperCase();
    if (FollowRouteKnown()) {
        String o = followRouteOrigin, d = followRouteDest;
        o.toUpperCase(); d.toUpperCase();
        who += "   " + o + " -> " + d;     // ASCII arrow: see RouteLabel.h
    } else if (!followHomeCode.isEmpty()) {
        who += "   at " + followHomeCode;
    }
    centred(who, Si(104.0f), FOLLOW_HOME);

    // THE THIRD LINE IS THE LOAD-BEARING ONE. It answers the question the owner
    // actually has -- "is it broken, or is he just not flying?" -- and tells
    // them there is no action to take.
    //
    // After seven days with no fix EVER seen it is replaced by the nudge: a tail
    // that is sold, re-registered or mistyped would otherwise be promised
    // "changes on its own" every day for a year. Only when a fix has never been
    // seen: an aeroplane parked for a fortnight after a real flight is a
    // different situation and already gets the post-flight card.
    const time_t nowUtc = time(nullptr);
    const uint32_t armed = followLog.ArmedEpoch();
    const bool stale = armed != 0 && nowUtc > 1600000000 &&
                       (uint32_t)nowUtc > armed + FOLLOW_STALE_NUDGE_SEC;

    String body = stale
        ? ("Nothing heard from " + followTarget + " in " +
           String((unsigned)((((uint32_t)nowUtc - armed)) / 86400u)) +
           " days. Check the tail number on the config page.")
        : String(follow::Explanation(follow::State::Waiting));

    // Wrapped on words into at most four lines, same rule as the local face's
    // explanation box: the chord, not the bounding box.
    constexpr int MAX_CHARS = SCREEN_SIZE / 11;
    String lines[4]; int nLines = 0;
    String word, cur;
    for (const char* p = body.c_str(); ; ++p) {
        if (*p && *p != ' ') { word += *p; continue; }
        if (word.length()) {
            if (cur.isEmpty()) cur = word;
            else if ((int)(cur.length() + 1 + word.length()) <= MAX_CHARS) cur += " " + word;
            else { if (nLines < 4) lines[nLines++] = cur; cur = word; }
            word = "";
        }
        if (!*p) break;
    }
    if (!cur.isEmpty() && nLines < 4) lines[nLines++] = cur;
    const int top = Si(132.0f);
    for (int i = 0; i < nLines; ++i)
        centred(lines[i], top + i * (lineH + 3), stale ? FOLLOW_AMBER : FOLLOW_DIM);
}

// ===========================================================================
// THE GLOBE FACE (§9) -- long-haul only
// ===========================================================================
//
// "An orthographic projection of a sphere IS a circle, so on a round panel it
// fills the glass with nothing cropped. No rectangular display can claim that.
// This is the one place where the hardware's shape is an advantage."
//
// Chosen over the arc face at 4,000 km (see the findings box at §9): below that
// the globe's route spans under ~58 px and a 270 degree arc is strictly more
// legible; above it the arc face can only say "42%" while the globe can say
// "over the pole, north of Siberia."
//
// THE PROJECTION AND THE COASTLINES ARE THE ANIMATION'S, not a second copy --
// include/GlobeProjection.h, extracted from src/anim/ so both products call one
// implementation. Nothing is cached into a sprite: the module measured a 240x240
// PSRAM blit at 6.24 ms against 0.34 ms to draw the whole globe live, so
// redrawing is ~18x cheaper than remembering.
//
// TILT IS ZERO HERE, AND THAT IS A DEPARTURE FROM THE MODULE'S 30 DEGREES. The
// animation tilts so a near-meridional missile arc bows across the disc instead
// of running down its spine. §9 asks for something incompatible with that:
// "centre the globe on the great-circle midpoint so both endpoints are visible."
// A tilt moves the midpoint off centre by construction. The composition rule
// wins, and the route reads as a straight line through the centre -- which is
// what a great circle through the view centre actually is.

/// Subsolar point, for the terminator. Low-precision declination (Cooper), good
/// to about half a degree.
///
/// THE EQUATION OF TIME IS OMITTED, and that is a measured decision rather than
/// an oversight: it reaches +/-16 minutes, i.e. +/-4 degrees of longitude, which
/// at r = 94 is under 1.7 px at the equator and less everywhere else. The
/// terminator is a soft edge on a 240 px disc; a correction smaller than the
/// line drawing it is not a correction.
static void FollowSubsolar(time_t utc, float& outLat, float& outLon)
{
    struct tm t;
    gmtime_r(&utc, &t);
    const int doy = t.tm_yday + 1;
    outLat = 23.44f * sinf(2.0f * 3.14159265f * (float)(doy - 81) / 365.0f);
    const float hours = (float)t.tm_hour + (float)t.tm_min / 60.0f +
                        (float)t.tm_sec / 3600.0f;
    outLon = -15.0f * (hours - 12.0f);
}

// COASTLINE DENSITY: 0.15 deg, ADOPTED 2026-08-30 -- AND THIS FACE NOW HAS NO
// CUSHION UNDER THE FRAME MODEL. Read this before adding anything to it.
//
// Two candidates were built and judged on glass at panel size (R = 119). 0.15
// won on the question that was actually asked: Greenland and the arctic
// archipelago read as real coastline rather than as chords. The 4,000 km
// threshold that used to hide this (#274) is gone, so every route is drawn at a
// scale where the data's resolution is visible.
//
// WHAT IT COST, measured, not estimated:
//
//     vertices        1,306  ->  5,286      (105 rings, was 84)
//     flash                    +23.5 KB
//     globe draw               +6.7 ms
//     residual         -6.0 ms ->  +1.2 ms
//
// THE LAST ROW IS THE ONE THAT MATTERS TO WHOEVER READS THIS NEXT. The frame
// gate is a fitted model (FRAME_P95_INTERCEPT_MS / _PER_AIRCRAFT_MS) plus a
// 10 ms margin. This face used to sit 6 ms BELOW what the model predicts, and
// that gap was not headroom anybody allocated -- it was slack, and it has been
// spent. At +1.2 ms the face is now marginally above the model and living on the
// margin itself.
//
// So: anything added here is spending MARGIN, not slack. Roughly 8 ms of it is
// left before the gate starts firing, and the gate's constants were fitted on a
// heap-starved board with enrichment nearly idle (#271) -- meaning the true
// remaining margin is smaller than 8 ms, not larger. Measure before and after,
// and read `resid=` off the health line rather than reasoning about it.
void AircraftManager::DrawRouteGlobe(BandCanvas& backbuffer, const RouteView& view)
{
    const uint32_t t0 = micros();
    const float k = (float)SCREEN_SIZE / 240.0f;
    const auto Si = [k](float v) { return (int)lroundf(v * k); };
    const int cx = Si(120.0f);
    // FULL-BLEED, 2026-08-29. §9 originally pulled the disc up to cy=102 and shrank
    // it to R=94 so the readout got a clear band underneath. That reserved a fifth
    // of the panel to avoid drawing text on a sphere -- and this function already
    // had the answer to that problem for its top row: a backing plate. So the disc
    // takes the whole screen the way Missileer's does (kGlobeR=119, and 120 would
    // touch x=240 and run off a 0..239 buffer), and every text row gets the plate
    // the top row already had.
    const int cy = Si(120.0f);
    // Panel size: the radius at which the limb sits exactly on the bezel. It is
    // the FLOOR of the zoom below, and the radius the disc is painted at.
    const float panelR  = k * 119.0f;
    const int   panelRi = (int)lroundf(panelR);

    const follow::State st = view.st;
    const uint32_t colour = FollowStateColour(st, /*benignApproach=*/true);

    backbuffer.setTextSize(1);
    const int lineH = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;

    const follow::Endpoint& org = view.org;
    const follow::Endpoint& dst = view.dst;

    const float acLat = view.acLat, acLon = view.acLon;
    const bool  havePos = view.havePos;

    // ---- FIT TO ROUTE -------------------------------------------------------
    //
    // LAX->SEA rendered as a 29 px stub at the fixed radius: 12 % of the disc,
    // for a route that is the whole subject of the face.
    //
    // A point theta/2 from the view centre projects to R*sin(theta/2), so the
    // radius that puts both ends exactly on the usable circle is
    //
    //     R_fit = usable / sin(theta / 2)
    //
    // and that is EXACT rather than a fit in the least-squares sense, and it is
    // exact IN ANY BASIS. Both endpoints sit theta/2 from the view centre, which
    // is the great-circle midpoint; orthographic projection turns that angle
    // into a screen RADIUS, and no rotation of the camera about its own view
    // axis can change a radius. So both ends land on the usable circle whatever
    // the roll -- only the ANGLE at which they fall varies.
    //
    // This paragraph previously claimed the opposite, and that error is what a
    // route-up basis was built to satisfy. See the note in GlobeProjection.h.
    //
    // usable = FOLLOW_FACE_RADIUS_PX - margin = 96 - 10 = 86 on a 240. Note this
    // is the FACE radius, not the full-bleed panel radius of 119: the route is
    // fitted inside the ring the text rows leave clear, so a zoomed arc cannot
    // run underneath a readout.
    //
    //   route          km    R_fit   clamped   field
    //   150 km hop    150    7,306      1146   957 km
    //   LAX->SEA    1,540      713       713   1,540 km
    //   ONT->PDX    1,270      864       864   1,270 km   (see note)
    //
    // NOTE ON THE ONT->PDX ROW. Its arithmetic reconciles at usable = 86 like
    // every other row, but its DISTANCE is not what this device will compute:
    // include/Airports.h holds ONT at 34.06,-117.60 and PDX at 45.59,-122.60,
    // which are 1,351 km apart, giving R_fit = 813 rather than 864. The formula
    // is not in question -- the km input is. Checked against the baked table
    // rather than against a map, because the baked table is what ships.
    //   LAX->JFK    3,970      281       281   3,970 km
    //   LHR->JFK    5,540      204       204   5,540 km
    //
    // THE CEILING COMES FROM THE COASTLINE DATA, NOT FROM TASTE. The rings are
    // simplified to 0.15 degrees, so a stored segment is a straight chord across
    // that much sphere and its on-screen length is R * 0.15 * pi/180. Holding
    // that to SEGMENT_PX_TOLERANCE gives
    //
    //     R_MAX = (segment_px * 180) / (pi * 0.15) = 1146 px at 3 px
    //
    // SEGMENT_PX_TOLERANCE IS 3 AND IS WRITTEN HERE RATHER THAN INLINED. 3 px was
    // acceptable at the old coastline density and nothing about the denser set
    // makes a straight segment more visible. Writing 1 would tighten a shipped
    // tolerance threefold as a side effect of a zoom change, which is not a thing
    // a zoom change gets to do quietly.
    //
    // The floor is panel size. Below it the globe would shrink inside the bezel
    // and leave dead corners; a route long enough to want that (beyond ~10,300
    // km) simply reaches closer to the rim than `usable`, which is a cosmetic
    // cost on the rarest routes rather than a correctness one.
    // THE DRAWING FIT, which includes the aircraft -- and is NOT the fit the
    // contradiction check ran on. That check used ContradictionFitRadius (route
    // only) and has already passed by the time we are here. See the header of
    // FitRadiusForHalfAngle for why merging the two would disarm it permanently.
    const float R = DrawnFitRadius(org, dst, acLat, acLon, havePos);
    const int Ri = (int)lroundf(R);

    // §9: centred on the great-circle MIDPOINT so both ends are on the visible
    // hemisphere. MakeBasis does exactly that at tilt 0.
    //
    // NORTH IS UP, AND THAT IS NOT NEGOTIABLE ON THIS FACE. A route-up roll was
    // tried and removed: it framed well and made the geography unrecognisable,
    // which loses the thing the map is for. A map is a map. See the note in
    // GlobeProjection.h for the full reasoning and for the false premise that
    // made the roll look necessary.
    const globeproj::Basis basis =
        globeproj::MakeBasis(org.lon, org.lat, dst.lon, dst.lat, 0.0f);

    // GREEN, taken from Missileer's globe rather than invented alongside it --
    // src/anim/FlightAnimation.cpp Ocean()/Coast(), whose palette note reads
    // "green = the world (coastlines, graticule)". Two products drawing the same
    // sphere in two different colours is a difference that means nothing, and the
    // one that already shipped a globe is the one to match.
    const uint32_t OCEAN = lgfx::color888(0x06, 0x18, 0x14);
    const uint32_t NIGHT = lgfx::color888(0x03, 0x0C, 0x0A);  // the same hue, darker
    const uint32_t COAST = lgfx::color888(0x2A, 0x9E, 0x62);
    const uint32_t TERM  = lgfx::color888(150, 96, 40);   // a thin WARM line

    // ---- the disc, and the night side --------------------------------------
    //
    // PAINTED AT PANEL SIZE, NOT AT R. Once R exceeds panel size the whole panel
    // is inside the sphere, so the ocean is the panel; filling a circle of radius
    // 713 would ask the rasteriser to clip half a million pixels to find the same
    // disc. R is the PROJECTION scale from here on and nothing paints at it.
    backbuffer.fillCircle(cx, cy, panelRi, OCEAN);

    // The sun in CAMERA coordinates, so the day/night test is three multiplies
    // per sample instead of a rotation. A screen point (px, py) on the near
    // hemisphere is px*r + py*u + pz*v with pz = sqrt(1 - px^2 - py^2), so its
    // illumination is px*sr + py*su + pz*sv.
    float sunLat = 0.0f, sunLon = 0.0f, sun[3] = { 0.0f, 0.0f, 0.0f };
    const time_t nowUtc = time(nullptr);
    const bool clockSynced = nowUtc > 1600000000;
    if (clockSynced) {
        FollowSubsolar(nowUtc, sunLat, sunLon);
        globeproj::UnitVec(sunLon, sunLat, sun);
        const float sr = globeproj::Dot3(sun, basis.r);
        const float su = globeproj::Dot3(sun, basis.u);
        const float sv = globeproj::Dot3(sun, basis.v);

        // Scanline fill at 2 px. The night region is bounded by one great circle
        // and the limb, so a per-scanline sign scan finds it exactly to the step
        // size -- and 2 px is invisible against a terminator that is itself a
        // soft edge. Sampling per pixel would double the cost to resolve
        // something the atmosphere does not resolve either.
        // BOUNDED BY THE PANEL, NOT THE SPHERE (#274 step 1).
        //
        // This used to run `y` from cy-Ri to cy+Ri and scan the full chord at
        // each row. At the fixed R=119 that is nearly the panel and costs
        // nothing to ignore. Under route framing R reaches ~1350 for a short
        // hop, and the loop then scans 1,348 rows of which 120 are on screen --
        // 91 % of the work thrown away -- with the inner scan crossing the whole
        // sphere each time. Measured cost went as R^1.46, extrapolating to
        // ~770 ms per frame. That is the entire reason zooming looked impossible.
        //
        // Clipped, the fill is bounded by the PANEL at any zoom: the row count
        // is at most SCREEN_SIZE/STEP and each row spans at most SCREEN_SIZE.
        // The sphere may be enormous; the work is not.
        constexpr int STEP = 2;
        const int yLo = (cy - Ri) > 0 ? (cy - Ri) : 0;
        const int yHi = (cy + Ri) < (SCREEN_SIZE - 1) ? (cy + Ri) : (SCREEN_SIZE - 1);
        for (int y = yLo; y <= yHi; y += STEP) {
            const float py = (float)(cy - y) / R;
            const float halfSq = 1.0f - py * py;
            if (halfSq <= 0.0f) continue;
            const float half = sqrtf(halfSq);
            // Clip the span to the panel in x as well, in the same units the
            // scan already uses. Without this the row is cheap but still walks
            // the sphere's whole chord to find the two pixels that are visible.
            const float pxLoPanel = ((float)(0 - cx)) / R;
            const float pxHiPanel = ((float)(SCREEN_SIZE - 1 - cx)) / R;
            const float pxLo = (-half > pxLoPanel) ? -half : pxLoPanel;
            const float pxHi = ( half < pxHiPanel) ?  half : pxHiPanel;
            if (pxHi <= pxLo) continue;
            int runStart = 0;
            bool inRun = false;
            for (int i = 0; ; ++i) {
                const float px = pxLo + (float)i * (float)STEP / R;
                const bool past = px > pxHi;
                bool night = false;
                if (!past) {
                    const float pz2 = 1.0f - px * px - py * py;
                    const float pz = pz2 > 0.0f ? sqrtf(pz2) : 0.0f;
                    night = (px * sr + py * su + pz * sv) < 0.0f;
                }
                const int sx = cx + (int)lroundf(px * R);
                if (night && !inRun) { runStart = sx; inRun = true; }
                else if ((!night || past) && inRun) {
                    backbuffer.fillRect(runStart, y, sx - runStart, STEP, NIGHT);
                    inRun = false;
                }
                if (past) break;
            }
        }
    }

    // ---- coastlines ---------------------------------------------------------
    // A segment is drawn only when BOTH ends are on the near hemisphere, which is
    // the module's own rule: clipping to the limb buys at most half a pixel,
    // because the data is decimated to ~1 px and everything near the limb is
    // foreshortened below that.
    const globeproj::Coastline* rings = globeproj::Coastlines();
    const int ringCount = globeproj::CoastlineCount();

    // ---- the cull ------------------------------------------------------------
    //
    // The view's angular radius, taken to the panel's CORNER rather than its
    // edge: a pixel at the corner of the square is half-width * sqrt(2) from the
    // centre, and culling to the half-width would drop rings that are visible
    // there. See globeproj::CapMayBeVisible for the full argument, including why
    // a cap that misses the panel cannot produce a segment that hits it.
    //
    // A degree of slack on top. It costs a few rings that get projected and then
    // rejected as before; the other direction costs a coastline that vanishes at
    // one particular view angle, months from now, on somebody's desk.
    const float halfDiag = (float)SCREEN_SIZE_DIV_2 * 1.41421356f;
    const float viewSinC = fminf(1.0f, halfDiag / R);
    const float viewRad  = asinf(viewSinC) + 0.0175f;      // +1 deg of slack
    const float cosViewC = cosf(viewRad), sinViewC = sinf(viewRad);

    int chunkCount = 0;
    const globeproj::ChunkCap* chunks = globeproj::CoastlineChunks(chunkCount);

    int vertices = 0;
    if (chunkCount > 0) {
        for (int c = 0; c < chunkCount; ++c) {
            if (!globeproj::CapMayBeVisible(chunks[c].cap, basis.v,
                                            cosViewC, sinViewC))
                continue;
            const globeproj::GeoVec* v = rings[chunks[c].ring].v;
            const int n = rings[chunks[c].ring].n;
            float px = 0.0f, py = 0.0f;
            bool pv = false;   // reset per chunk: no segment is ever drawn
                               // across a gap left by a culled neighbour
            for (int s = 0; s <= chunks[c].count; ++s) {
                int idx = chunks[c].first + s;
                if (idx >= n) idx -= n;              // the closing segment wraps
                const globeproj::GeoVec& p = v[idx];
                float x = 0.0f, y = 0.0f;
                const bool vis = globeproj::Project(basis,
                    p.x * globeproj::VEC_INV, p.y * globeproj::VEC_INV,
                    p.z * globeproj::VEC_INV, (float)cx, (float)cy, R, x, y);
                if (vis && pv &&
                    !globeproj::SegmentOffPanel(px, py, x, y, SCREEN_SIZE, SCREEN_SIZE))
                    backbuffer.drawLine((int)px, (int)py, (int)x, (int)y, COAST);
                px = x; py = y; pv = vis;
                ++vertices;
            }
        }
    } else {
        // The chunk table could not be built (more rings than it holds). Draw
        // everything, exactly as before -- slower and correct, which is the only
        // acceptable direction for a fallback.
        for (int i = 0; i < ringCount; ++i) {
            const globeproj::GeoVec* v = rings[i].v;
            const int n = rings[i].n;
            float px = 0.0f, py = 0.0f;
            bool pv = false;
            for (int a = 0; a <= n; ++a) {
                const globeproj::GeoVec& p = v[a == n ? 0 : a];
                float x = 0.0f, y = 0.0f;
                const bool vis = globeproj::Project(basis,
                    p.x * globeproj::VEC_INV, p.y * globeproj::VEC_INV,
                    p.z * globeproj::VEC_INV, (float)cx, (float)cy, R, x, y);
                if (vis && pv &&
                    !globeproj::SegmentOffPanel(px, py, x, y, SCREEN_SIZE, SCREEN_SIZE))
                    backbuffer.drawLine((int)px, (int)py, (int)x, (int)y, COAST);
                px = x; py = y; pv = vis;
                ++vertices;
            }
        }
    }

    // ---- the graticule ------------------------------------------------------
    //
    // MERIDIANS AND PARALLELS CURVE AT ANY ZOOM, which is the whole reason they
    // are here. The limb is what says "sphere", and the limb leaves the panel
    // the moment R exceeds panel size -- at R=1068 the view is a 6.5 degree cap
    // with no edge in it, and the result reads as a flat map with a line on it.
    // A parallel is a circle seen obliquely and a meridian converges toward the
    // poles, so both carry curvature when there is no edge to carry it.
    //
    // ONLY THE LINES THAT CROSS THE VIEW, and the spacing follows the zoom, so
    // this gets CHEAPER as it zooms in: fewer lines intersect a smaller cap.
    // Measured budget at 2.80 us per projection: ~3.1 ms at R=119 falling to
    // ~1.3 ms at R=1068.
    // WILL THE BORDERS DRAW? Only the zoom decides it now.
    //
    // This used to be two gates: the zoom, then one cap test asking "is North
    // America anywhere near the view", so a route over the Atlantic paid a single
    // dot product for the whole block. That second gate came from the hand table,
    // whose 26 rows had no structure to cull -- it was all or nothing, so the
    // continent-sized cap was the only granularity available.
    //
    // The generated set has 142 polylines behind the same per-chunk cull the
    // coastline uses, so the cap test is now redundant with a cull that is
    // strictly finer: 142 dot products worst case, against 2.80 us per
    // PROJECTION, is a few microseconds to decide something the chunk loop
    // decides better. Keeping it would have meant maintaining a hand-authored
    // bounding cap for USA+CAN whose only job was to duplicate a worse version of
    // the next loop's answer.
    bool stateLinesShown = false;
    {
        constexpr float STATE_MAX_VIEW_DEG = 30.0f;
        const float svd =
            asinf(fminf(1.0f, (float)SCREEN_SIZE_DIV_2 / R)) * 57.2957795f;
        stateLinesShown = (svd < STATE_MAX_VIEW_DEG);
    }

    const float gratViewDeg =
        asinf(fminf(1.0f, (float)SCREEN_SIZE_DIV_2 / R)) * 57.2957795f;
    // DROPPED ABOVE THE ZOOM WHERE IT STOPS MEANING ANYTHING.
    //
    // The graticule is here to carry curvature once the limb has left the panel.
    // It stops doing that when the cap is small enough that a parallel and a
    // meridian both render as straight lines -- at which point what is on screen
    // is a regular grid of straight lines over a flat-looking field, which is
    // GRAPH PAPER, and it makes the flatness it was added to fix worse.
    //
    // The threshold is 8 degrees, and it is not a new number: it is the last rung
    // of the spacing ladder below. Under 8 degrees the ladder was already having
    // to fall to 2 degree spacing to get any lines into the view at all, and
    // needing a denser grid to show curvature is the same statement as there
    // being no curvature left to show. One constant, used twice, so the two
    // cannot drift.
    //
    // Cost recovered is the graticule's own ~1.3 ms at high zoom, not the ~9 ms
    // the reverted attempt quoted -- that figure was the PAIR (framing plus
    // graticule) and most of it was the unclipped night fill and terminator,
    // both of which have since been bounded by the panel. Worth stating plainly
    // so the next person does not go looking for 8 ms that are already gone.
    // THE GRATICULE STAYS WHEN THE STATE LINES DRAW. Tried standing it down over
    // the US and reverted the same hour: Daniel wants it, and he is right to.
    //
    // The reasoning for removing it was that two grids of the same weight read
    // as one illegible one -- which was a correct diagnosis of the SYMPTOM and
    // the wrong fix. The lat/lon grid answers "where on Earth and how big is
    // this view", which no state box answers; a route that leaves the US keeps
    // it, so removing it over the US made the face change character depending on
    // where the aeroplane was. The problem was never that both were present, it
    // was that they were indistinguishable.
    //
    // So the fix is CONTRAST, not subtraction: the borders moved to 0x247E5C and
    // the graticule stays at 0x0E2E22, roughly three times darker. Two grids at
    // two weights is a map; two grids at one weight was the mess.
    constexpr float GRAT_MIN_VIEW_DEG = 8.0f;
    if (gratViewDeg > GRAT_MIN_VIEW_DEG) {
        const float viewDeg = gratViewDeg;
        // Spacing chosen so a handful of lines cross the view at any zoom.
        const float stepDeg = viewDeg > 60.0f ? 30.0f
                            : viewDeg > 20.0f ? 15.0f
                            :                    5.0f;
        // The view centre in lat/lon: basis.v is the vector pointing at the
        // viewer, so it IS the centre of the visible cap.
        const float cLat = asinf(fmaxf(-1.0f, fminf(1.0f, basis.v[2]))) * 57.2957795f;
        const float cLon = atan2f(basis.v[1], basis.v[0]) * 57.2957795f;
        const uint32_t GRAT = lgfx::color888(0x0E, 0x2E, 0x22);   // under the coast
        const float margin = viewDeg + stepDeg;

        const auto strokeLine = [&](bool meridian, float fixedDeg) {
            float pxL = 0.0f, pyL = 0.0f; bool pvL = false;
            constexpr int N = 48;
            for (int i = 0; i <= N; ++i) {
                const float t = (float)i / (float)N;
                // Sample only the span that can be in view, not the whole line.
                const float lo = (meridian ? cLat : cLon) - margin;
                const float hi = (meridian ? cLat : cLon) + margin;
                const float v = lo + (hi - lo) * t;
                const float la = meridian ? v : fixedDeg;
                const float lo2 = meridian ? fixedDeg : v;
                if (la < -90.0f || la > 90.0f) { pvL = false; continue; }
                float w[3], x = 0.0f, y = 0.0f;
                globeproj::UnitVec(lo2, la, w);
                const bool vis = globeproj::Project(basis, w[0], w[1], w[2],
                                                    (float)cx, (float)cy, R, x, y);
                if (vis && pvL &&
                    !globeproj::SegmentOffPanel(pxL, pyL, x, y, SCREEN_SIZE, SCREEN_SIZE))
                    backbuffer.drawLine((int)pxL, (int)pyL, (int)x, (int)y, GRAT);
                pxL = x; pyL = y; pvL = vis;
            }
        };
        for (float d = -margin; d <= margin; d += stepDeg) {
            const float lat = roundf((cLat + d) / stepDeg) * stepDeg;
            if (lat > -90.0f && lat < 90.0f) strokeLine(false, lat);   // parallel
            strokeLine(true, roundf((cLon + d) / stepDeg) * stepDeg);  // meridian
        }
    }

    // ---- state and province boundaries, LOD-gated -----------------------------
    //
    // Illegible at hemisphere scale -- a grid of hairlines over a continent
    // 30 px wide is noise -- so they appear only once the view is a regional
    // one. Same machinery as the graticule's own gate, one rung apart: the
    // graticule STOPS below 8 deg because curvature has gone; these START below
    // 30 deg because that is where a state is big enough to be a shape.
    //
    // NATURAL EARTH 1:50m ADMIN-1, THROUGH THE SAME CHUNK CULL AS THE COASTLINE.
    // The 26-row hand table this replaced could only express meridians and
    // parallels, so the rivers and the divides were simply absent and the west
    // coast drew nothing at all. See src/anim/StateBorders.cpp for what that cost
    // and why these draw as straight chords rather than being subdivided.
    if (stateLinesShown) {
        // BELOW THE COASTLINE, ABOVE THE GRATICULE, and the ladder is the point
        // rather than any one value. The coastline is the anchor that says WHERE
        // you are; a border is reference laid on top of it; the lat/lon grid is
        // scaffolding under both. Three layers at one weight is the mess that
        // produced "a grid of rectangles" -- so they are separated deliberately:
        //
        //     COAST   0x2A9E62      the planet, and it reads first
        //     BORDER  0x1A5C44      this line
        //     GRAT    0x0E2E22      the scaffolding
        //
        // Briefly brightened to 0x247E5C while the graticule was stood down over
        // the US. That experiment was reverted -- Daniel wants the graticule --
        // so the borders go back under the coast where they belong.
        const uint32_t BORDER = lgfx::color888(0x1A, 0x5C, 0x44);

        const globeproj::Coastline* blines = globeproj::Borders();
        int bChunkCount = 0;
        const globeproj::ChunkCap* bChunks = globeproj::BorderChunks(bChunkCount);

        // No fallback branch here, unlike the coastline: the border chunk table
        // is sized exactly by BORDER_CHUNK_COUNT, so it cannot overflow and
        // bChunkCount cannot come back 0 for a non-empty set.
        for (int c = 0; c < bChunkCount; ++c) {
            if (!globeproj::CapMayBeVisible(bChunks[c].cap, basis.v,
                                            cosViewC, sinViewC))
                continue;
            const globeproj::GeoVec* v = blines[bChunks[c].ring].v;
            float px = 0.0f, py = 0.0f;
            bool pv = false;   // reset per chunk: no segment is ever drawn
                               // across a gap left by a culled neighbour
            for (int s = 0; s <= bChunks[c].count; ++s) {
                // No wrap: these are open polylines, so the last vertex is the
                // end of the line and not the start of a closing segment.
                const globeproj::GeoVec& p = v[bChunks[c].first + s];
                float x = 0.0f, y = 0.0f;
                const bool vis = globeproj::Project(basis,
                    p.x * globeproj::VEC_INV, p.y * globeproj::VEC_INV,
                    p.z * globeproj::VEC_INV, (float)cx, (float)cy, R, x, y);
                if (vis && pv &&
                    !globeproj::SegmentOffPanel(px, py, x, y, SCREEN_SIZE, SCREEN_SIZE))
                    backbuffer.drawLine((int)px, (int)py, (int)x, (int)y, BORDER);
                px = x; py = y; pv = vis;
                ++vertices;
            }
        }
    }

    // The limb: the one line that makes the disc a sphere rather than a circle --
    // AND ONLY WHEN IT IS REALLY THERE.
    //
    // Drawn unconditionally at Ri this is invisible when zoomed (a circle of
    // radius 713 on a 240 panel), so the temptation is to draw it at panelRi
    // instead. That would be a drawn lie: past the limb the panel edge is a CROP
    // of a cap, not the edge of the world, and a stroke there says "this is where
    // the planet ends" about a place the planet does not end. The bezel already
    // supplies a physical edge; it does not need a painted one claiming more.
    if (Ri <= panelRi)
        backbuffer.drawCircle(cx, cy, Ri, lgfx::color888(0x12, 0x46, 0x33));

    // The terminator itself, as the great circle perpendicular to the sun.
    if (clockSynced) {
        // Any two orthogonal vectors in the plane normal to the sun. e1 is the
        // sun crossed with world north, which degenerates only with the sun
        // exactly over a pole -- impossible, since |declination| <= 23.44.
        float north[3] = { 0.0f, 0.0f, 1.0f }, e1[3], e2[3];
        globeproj::Cross3(sun, north, e1); globeproj::Norm3(e1);
        globeproj::Cross3(sun, e1, e2);    globeproj::Norm3(e2);
        // ONLY THE VISIBLE ARC, IN CLOSED FORM.
        //
        // Step 3 scaled the sample count with R, which was the crude version of
        // this: at R=1068 it walked 1,068 samples of the whole great circle so
        // that the ~60 falling on the panel would be dense enough. Solving for
        // the visible span instead costs a few trig calls and samples ONLY that
        // span, so the drawn part is denser AND the whole thing is cheaper --
        // 2.99 ms -> 0.17 ms at R=1068 by the measured 2.80 us per projection.
        //
        // A terminator point is P(a) = e1*cos(a) + e2*sin(a), and it is on the
        // visible cap when dot(P, viewCentre) > cos(viewRadius). Writing
        // A = dot(e1,c), B = dot(e2,c), that is
        //
        //     A*cos(a) + B*sin(a) > cosR   <=>   K*cos(a - phi) > cosR
        //
        // with K = hypot(A,B) and phi = atan2(B,A). So the visible span is
        // exactly a in [phi - D, phi + D], D = acos(cosR / K). cosR/K > 1 means
        // the terminator misses the view entirely -- draw nothing, which is why
        // it is often correctly absent -- and < -1 means all of it is in view.
        const float viewSin = fminf(1.0f, (float)SCREEN_SIZE_DIV_2 / R);
        const float cosR    = sqrtf(fmaxf(0.0f, 1.0f - viewSin * viewSin));
        const float A = globeproj::Dot3(e1, basis.v);
        const float B = globeproj::Dot3(e2, basis.v);
        const float K = sqrtf(A * A + B * B);
        float aFrom = 0.0f, aTo = 2.0f * 3.14159265f;
        bool  termVisible = true;
        if (K > 1e-6f) {
            const float q = cosR / K;
            if (q > 1.0f)       termVisible = false;           // misses the view
            else if (q > -1.0f) {                              // a bounded arc
                const float phi = atan2f(B, A);
                const float D   = acosf(q);
                aFrom = phi - D; aTo = phi + D;
            }
        }
        const int termSteps = 72;
        float px = 0.0f, py = 0.0f; bool pv = false;
        for (int i = 0; termVisible && i <= termSteps; ++i) {
            const float a = aFrom + (aTo - aFrom) * ((float)i / (float)termSteps);
            const float ca = cosf(a), sa = sinf(a);
            float x = 0.0f, y = 0.0f;
            const bool vis = globeproj::Project(basis,
                e1[0] * ca + e2[0] * sa, e1[1] * ca + e2[1] * sa,
                e1[2] * ca + e2[2] * sa, (float)cx, (float)cy, R, x, y);
            if (vis && pv &&
                !globeproj::SegmentOffPanel(px, py, x, y, SCREEN_SIZE, SCREEN_SIZE))
                backbuffer.drawLine((int)px, (int)py, (int)x, (int)y, TERM);
            px = x; py = y; pv = vis;
        }
    }

    // ---- the route ----------------------------------------------------------
    //
    // §9 dashed-ahead/solid-behind is now drawn from the GEOMETRY (leg one vs
    // leg two) -- see the block below. This value survives for the READOUT only.
    //
    // AND IT IS NOT ALONG-TRACK PROGRESS, whatever the previous comment here
    // said. ProgressAlong is dist(origin -> aircraft) / dist(origin -> dest),
    // clamped to [0,1]: a raw distance ratio, not a projection onto the line.
    // The old comment asserted the opposite -- "not its projection onto the
    // line" -- of a function that has never done anything else.
    //
    // THE CLAMP IS THE DANGEROUS PART. A ratio above 1.0 is positive proof the
    // aircraft is not between the endpoints, which is the single most useful
    // fact available about a wrong route. min(1, x) does not merely discard it,
    // it maps it onto 100% -- the most reassuring number in the range. SWA4083
    // read 1.60 and displayed "100%", so the strongest evidence of a bad route
    // arrived looking like a flight about to land.
    const float progress = havePos ? follow::ProgressAlong(org, dst, acLat, acLon) : 0.0f;
    // THE LINE BENDS THROUGH THE AIRCRAFT: origin -> aircraft -> destination.
    //
    // The complaint this answers is that the aeroplane is usually not on its own
    // route line, which reads as a drawing bug and is actually the truth badly
    // presented -- a great circle is not the flown track. Making the position a
    // VERTEX fixes it by construction and is not merely cosmetic: the aircraft
    // sits on the true track by definition, so the line bends toward the real
    // routing and keeps bending as the flight proceeds. On BUR->PDX the flown
    // track runs ~150 km east of the geodesic at its widest -- about 19 px on a
    // disc fitted to that route -- and this recovers a good share of it free.
    //
    // ONE ROUTINE, CALLED TWICE. A second copy of the walk is exactly the
    // mistake BuildChunks was written to avoid, and the two legs differ in
    // nothing but their endpoints and their weight.
    //
    // AND THE DASH SPLIT FALLS OUT. It used to be computed from `progress` and
    // compared against the parameter f; with the aircraft as a vertex, flown and
    // remaining ARE leg one and leg two. So the solid/faded split is now a
    // property of the geometry rather than a number that has to agree with it --
    // which matters, because ProgressAlong is a raw distance ratio and disagrees
    // with the picture for any aircraft off the geodesic.
    {
        // 48 per leg keeps the projection budget where the single 96-step walk
        // left it (98 points against 97), so the frame model is undisturbed.
        constexpr int STEPS = 48;
        const auto leg = [&](float aLat, float aLon, float bLat, float bLon,
                             bool flown) {
            float px = 0.0f, py = 0.0f; bool pv = false;
            for (int i = 0; i <= STEPS; ++i) {
                const float f = (float)i / (float)STEPS;
                float w[3];
                globeproj::GreatCirclePoint(aLon, aLat, bLon, bLat, f, w);
                float x = 0.0f, y = 0.0f;
                const bool vis = globeproj::Project(basis, w[0], w[1], w[2],
                                                    (float)cx, (float)cy, R, x, y);
                if (vis && pv && (flown || (i & 2)))
                    backbuffer.drawLine((int)px, (int)py, (int)x, (int)y,
                                        flown ? colour : FollowFade(colour, 0.5f));
                px = x; py = y; pv = vis;
            }
        };
        if (havePos) {
            leg(org.lat, org.lon, acLat, acLon, true);    // flown: solid
            leg(acLat, acLon, dst.lat, dst.lon, false);   // remaining: dashed
        } else {
            // No position, so nothing is KNOWN to be flown and the whole line is
            // drawn as remaining. This is what the old code did too -- progress
            // was 0, so every segment past the first took the dashed branch --
            // but it did it as an arithmetic side effect rather than on purpose.
            leg(org.lat, org.lon, dst.lat, dst.lon, false);
        }
    }

    // Endpoints, then the aircraft.
    const auto place = [&](float lat0, float lon0, int r, uint32_t c, bool fill,
                           float* outX = nullptr, float* outY = nullptr) {
        float w[3], x = 0.0f, y = 0.0f;
        globeproj::UnitVec(lon0, lat0, w);
        if (!globeproj::Project(basis, w[0], w[1], w[2], (float)cx, (float)cy, R, x, y))
            return false;
        if (fill) backbuffer.fillCircle((int)x, (int)y, r, c);
        else      backbuffer.drawCircle((int)x, (int)y, r, c);
        if (outX) *outX = x;
        if (outY) *outY = y;
        return true;
    };
    float oX = 0.0f, oY = 0.0f, dX = 0.0f, dY = 0.0f;
    const bool oOn = place(org.lat, org.lon, Si(3.0f), FOLLOW_DIM, false, &oX, &oY);
    const bool dOn = place(dst.lat, dst.lon, Si(3.0f), FOLLOW_DIM, true,  &dX, &dY);

    // THE ROWS THIS FACE ALWAYS DRAWS, as bands nothing else may sit in.
    //
    // THE CLOCK IS IN THIS LIST AND IS NOT DRAWN BY THIS FUNCTION. DrawClock
    // runs after the screen switch, on every screen, at chromebox::ClockRowY -- so
    // from here it is an obstacle that arrives later and cannot be negotiated
    // with. Leaving it out is how the state row came to overlap it (see below).
    const int GLOBE_HEADER_Y  = Si(26.0f);
    const int GLOBE_SUBHEAD_Y = Si(38.0f);   // used only by the two-line header
    const int GLOBE_STATE_Y   = Si(192.0f);
    const int GLOBE_READOUT_Y = Si(223.0f);
    const int CLOCK_Y         = chromebox::ClockRowY(SCREEN_SIZE);   // DrawClock's row, always drawn
    discgeom::Box reservedRow[5];
    int nReservedRow = 0;
    const auto reserveRow = [&](int y) {
        if (nReservedRow < 5)
            reservedRow[nReservedRow++] =
                discgeom::Box{ 0, y - 2, SCREEN_SIZE, y + lineH + 2 };
    };
    reserveRow(GLOBE_STATE_Y);
    reserveRow(GLOBE_READOUT_Y);
    reserveRow(CLOCK_Y);
    // GLOBE_HEADER_Y and GLOBE_SUBHEAD_Y are added below, once the header knows
    // how many rows it needs -- reserving a row nothing draws would push labels
    // away from space that is actually free.

    // Filled by endLabel below, consumed by `plated` further down. The order is
    // the point: the labels claim their space first, and the centred rows fit
    // around what is left.
    discgeom::Box labelBox[2];
    int nLabelBox = 0;

    // THE CODES BELONG AT THE ENDS OF THE ROUTE, NOT IN A HEADER.
    //
    // They used to ride in the y=26 header as "<label>  ORG -> DST", where the
    // chord is 141 px -- 23 characters. "BENCH-LHR-BCN  LHR -> BCN" is 25, so
    // FitToDisc cut it from the right and DESTROYED THE DESTINATION, leaving the
    // origin stranded mid-string in a centred, shortened line. Reported from the
    // bench as two bugs ("BCN has no label", "LHR is in the top-left corner");
    // it was one. Exactly the defect fixed on the arc face's explanation row
    // hours earlier -- and I fixed that face without checking this one.
    //
    // At the ends there is no header to overflow, and the label sits next to the
    // thing it names. Placed on the far side of each marker from the other, so
    // the two never lean toward each other.
    //
    // TWO THINGS THE FIRST VERSION LEFT OUT, both found on glass 2026-08-30 in
    // one photograph ("JFK is green-on-green over coastline at the bottom"):
    //
    //   NO PLATE. Every centred row on this face has had a backing plate since
    //   the disc went full-bleed, for the reason written at `plated` below --
    //   text over ocean is legible, text over a terminator or a coastline is
    //   not, and which one a given route produces is not knowable in advance. A
    //   code at the END of a route is over land BY CONSTRUCTION: airports are on
    //   land, so this is the row MOST likely to sit on a coastline, and it was
    //   the one row without the treatment.
    //
    //   NO RESERVATION. The centred rows are drawn afterwards and fit to the
    //   CHORD, so a plated row's black rectangle painted straight through a code
    //   near the bottom of the disc. The label now takes a box first, and the
    //   rows below shrink around it.
    //
    // The vertical nudge is the other half of the reservation, and it goes in
    // this direction on purpose. A centred SENTENCE can lose width; a three-
    // letter code cannot -- "JF..." is not a shorter code, it is a wrong one.
    // The code has somewhere to go and the row does not, so the code moves and
    // the row narrows. See discgeom::NudgeClearOfBands.
    const auto endLabel = [&](const String& code, float x, float y, bool towardLeft,
                              uint32_t c) {
        if (code.isEmpty()) return;
        String up = code; up.toUpperCase();
        const int w = (int)backbuffer.textWidth(up);
        const int lx = towardLeft ? (int)x - w - Si(6.0f) : (int)x + Si(6.0f);
        // A round panel has no edge to clip against, so keep the whole label on
        // the glass rather than letting it run off the curve.
        if (lx < 2 || lx + w > SCREEN_SIZE - 2) return;
        const int ly = discgeom::NudgeClearOfBands((int)y - lineH / 2, lineH,
                                                   reservedRow, nReservedRow,
                                                   SCREEN_SIZE, /*noFit=*/-1);
        if (ly < 0) return;   // nowhere on the glass clears the fixed rows
        const int pad = Si(4.0f);
        const discgeom::Box box = { lx - pad, ly - 2, lx + w + pad, ly + lineH + 2 };
        backbuffer.fillRect(box.x0, box.y0, box.x1 - box.x0, box.y1 - box.y0,
                            lgfx::color888(0, 0, 0));
        backbuffer.setTextColor(c);
        backbuffer.drawString(up, lx, ly);
        if (nLabelBox < 2) labelBox[nLabelBox++] = box;
    };
    // Two labels closer than this would overlap; fall back to the header form,
    // which is legible precisely when the ends are too close to label separately.
    const float sep = (oOn && dOn) ? sqrtf((dX - oX) * (dX - oX) + (dY - oY) * (dY - oY))
                                   : 0.0f;
    const bool labelAtEnds = oOn && dOn && sep >= (float)Si(46.0f);

    // ---- THE HEADER, COMPOSED BY COMPONENT AND NEVER CUT THROUGH -----------
    //
    // THE BUG THIS REPLACES. The fallback form was built by concatenation --
    // `who + "  " + o + " -> " + d` -- and handed whole to FitToDisc, which cuts
    // from the right and appends "...". At y=26 the chord is 141 px, 23
    // characters; "BENCH-LHR-JFK  LHR -> JFK" is 25. What reached the glass was
    //
    //     LHR -...
    //
    // and the destination was simply gone. This is the same family as every
    // other defect this weekend: A STRING APPENDED WITHOUT MEASURING THE SPACE
    // IT LANDS IN.
    //
    // WHY AN ELLIPSIS IS NOT ENOUGH HERE, when it is enough on the label slot.
    // FollowLabel.h argues -- correctly -- that FitToDisc's truncation is GOOD
    // for the target label, because the "..." lands ON the identifier it
    // shortened and therefore announces itself. In a composite it does not: the
    // marker attaches to whatever component happened to be last, so "LHR" reads
    // as whole and "JFK" reads as absent. A PARTIAL AIRPORT CODE IS A DIFFERENT
    // AIRPORT, and one that has been silently deleted is worse still.
    //
    // THE RULE: measure, then fit or omit. Each component goes in whole or not
    // at all, and the ladder always ends on the most informative thing that is
    // true.
    const String& who = view.label;
    String o = view.origCode, d = view.destCode;
    o.toUpperCase(); d.toUpperCase();
    const String route = o + " -> " + d;

    backbuffer.setTextSize(1);
    const int headAvail = ChordWidthPx(GLOBE_HEADER_Y, lineH);
    const auto headFits = [&](const String& t) {
        return !t.isEmpty() && (int)backbuffer.textWidth(t) <= headAvail;
    };

    // Measured here, decided in FollowLabel.h so the policy can be graded on the
    // host. The two-row form exists because in this branch the codes appear
    // nowhere else on the face -- that is what labelAtEnds being false means --
    // so they cannot be the part that is dropped.
    String headLine, subLine;
    switch (follow::HeaderFormFor(labelAtEnds,
                                  headFits(who + "  " + route),
                                  headFits(route),
                                  headFits(who))) {
        // The one component allowed to ellipsise, for FollowLabel.h's reason:
        // the marker lands ON the thing it shortened and so announces itself.
        case follow::HeaderForm::LabelOnly:      headLine = who;                break;
        case follow::HeaderForm::Combined:       headLine = who + "  " + route; break;
        case follow::HeaderForm::RouteThenLabel: headLine = route; subLine = who; break;
        case follow::HeaderForm::RouteOnly:      headLine = route;              break;
        case follow::HeaderForm::Nothing:        break;   // nothing safe to draw
    }

    reserveRow(GLOBE_HEADER_Y);
    if (!subLine.isEmpty()) reserveRow(GLOBE_SUBHEAD_Y);

    if (labelAtEnds) {
        endLabel(view.origCode, oX, oY, dX > oX, FOLLOW_DIM);
        endLabel(view.destCode, dX, dY, dX < oX, colour);
    }

    // §9: THE AIRCRAFT IS DRAWN AT ITS REAL ADS-B POSITION, NOT INTERPOLATED
    // ONTO THE LINE. "The gap between the two is the actual routing and is more
    // interesting than a bead on a wire."
    if (havePos) {
        const bool degraded = follow::Machine::IsAbsent(st);
        place(acLat, acLon, Si(4.0f), colour, !degraded);
        float w[3], x = 0.0f, y = 0.0f;
        globeproj::UnitVec(acLon, acLat, w);
        if (globeproj::Project(basis, w[0], w[1], w[2], (float)cx, (float)cy, R, x, y))
            backbuffer.drawCircle((int)x, (int)y, Si(8.0f), FollowFade(colour, 0.35f));
    }

    // ---- text, plated, over the disc ----------------------------------------
    // The backing plate: text over ocean is legible, text over the terminator is
    // not, and which one a given route produces is not knowable in advance.
    //
    // EVERY row gets one now, not just this one. While the disc stopped at R=94
    // the lower rows sat on bare background and needed nothing; full-bleed puts
    // them over coastline, terminator and night side at once, which is the exact
    // condition this plate was written for. One lambda so a row cannot be added
    // later without it.
    const auto plated = [&](const String& sTxt, int y, uint32_t c) {
        // FIT TO WHAT IS FREE, NOT TO THE CHORD. The endpoint labels have
        // already claimed their boxes, and a centred row that fits the full
        // chord will paint its plate straight through a code sitting beside it.
        // Same helper, same margin and same reason as the arc face's
        // explanation row -- an obstacle is something text keeps AWAY from,
        // not merely fails to intersect.
        const int avail = discgeom::ClearCentredWidthPx(y, lineH, SCREEN_SIZE,
                                                        labelBox, nLabelBox);
        const String fit = FitToDisc(backbuffer, sTxt, y, lineH, avail);
        if (fit.isEmpty()) return;   // nothing free at this row: draw nothing
        const int w = (int)backbuffer.textWidth(fit) + Si(8.0f);
        backbuffer.fillRect(cx - w / 2, y - 2, w, lineH + 4, lgfx::color888(0, 0, 0));
        backbuffer.setTextColor(c);
        backbuffer.drawString(fit, cx - (int)backbuffer.textWidth(fit) / 2, y);
    };
    // Composed above, by component. Empty means the ladder ran out and there was
    // nothing safe to draw -- `plated` already declines an empty string.
    plated(headLine, GLOBE_HEADER_Y, FOLLOW_DIM);
    if (!subLine.isEmpty()) plated(subLine, GLOBE_SUBHEAD_Y, FOLLOW_DIM);

    // THE STATE ROW MOVED FROM y=206 TO y=192, and that is a collision fix
    // rather than a nudge for looks. DrawClock draws at chromebox::ClockRowY = 210 on
    // every screen including this one, so at a font height of 8 the two bands
    // were 206..214 and 210..218 -- overlapping by four pixels. It has never
    // been photographed because the state row only draws in an ABSENT state and
    // the bench shots have all been of live ones, which is exactly the kind of
    // defect that ships.
    if (follow::Machine::IsAbsent(st))
        plated(follow::Headline(st, follow::Regime::Airline), GLOBE_STATE_Y, colour);
    plated(String((int)lroundf(progress * 100.0f)) + "%  of  " +
           units::FormatKm(follow::GreatCircleKm(org.lat, org.lon, dst.lat, dst.lon),
                           rangeUnit, true),
           GLOBE_READOUT_Y, FOLLOW_DIM);

    followArcUs = micros() - t0;
    followArcStrokes = (size_t)vertices;
    if (followArcUs > followArcMaxUs) followArcMaxUs = followArcUs;
}

// ===========================================================================
// THE POST-FLIGHT CARD (§11) -- "the answer to 'the screen is empty most of the
// week'"
// ===========================================================================
//
// SHAPE RATHER THAN POSITION, and that is the whole design. There is no arc, no
// bearing, no live data and no home marker: the flight is drawn about its OWN
// bounding box, not about the field, so what the customer sees is the figure
// they flew rather than where it sat on a map.
//
//   "The alternative was to drop shape and show four numbers. Rejected because
//    the shape IS the emotional payload: a racetrack of circuits is the picture
//    that says 'he practised landings today' without a word of text."
//
// Origin hollow, destination filled -- so a pattern reads as a loop that started
// and ended at the same place, which for circuits is the truth and is exactly
// what makes six touch-and-goes legible as six.
void AircraftManager::DrawFollowPostFlightCard(BandCanvas& backbuffer)
{
    constexpr int cx = SCREEN_SIZE_DIV_2;
    const follow::FlightRecord& r = followLog.Record();
    const size_t n = followLog.Size();

    backbuffer.setTextSize(1);
    const auto centred = [&](const String& s, int y, uint32_t colour) {
        backbuffer.setTextColor(colour);
        backbuffer.drawString(s, cx - (int)backbuffer.textWidth(s) / 2, y);
    };
    const uint32_t DIM   = lgfx::color888(110, 110, 110);
    const uint32_t INK   = lgfx::color888(0, 190, 220);
    const uint32_t LABEL = lgfx::color888(0, 150, 170);

    centred("LAST FLIGHT", 8, LABEL);

    // The clock is quoted only when it was real. A device that never reached NTP
    // records 0, and 0 rendered as a date is 1970 -- a wrong fact stated with the
    // same confidence as a right one, on the one face whose entire claim is that
    // nothing here can be wrong.
    if (r.landedEpoch) {
        const time_t local = (time_t)r.landedEpoch + utcOffsetSec;
        struct tm t; gmtime_r(&local, &t);
        char when[24];
        snprintf(when, sizeof(when), "%02d %s  %02d:%02d",
                 t.tm_mday,
                 (const char*[]){"Jan","Feb","Mar","Apr","May","Jun",
                                 "Jul","Aug","Sep","Oct","Nov","Dec"}[t.tm_mon],
                 t.tm_hour, t.tm_min);
        centred(when, 21, DIM);
    } else {
        centred("time not known", 21, DIM);
    }

    // ---- the shape ----------------------------------------------------------
    //
    // Auto-fit about the track's OWN extent, isotropically. A per-axis fit would
    // stretch a circuit into an oval and quietly change the figure -- the one
    // thing the card is of.
    if (n >= 2) {
        float minLat = 1e9f, maxLat = -1e9f, minLon = 1e9f, maxLon = -1e9f;
        for (size_t i = 0; i < n; ++i) {
            float la, lo; followLog.PointAt(i, la, lo);
            if (la < minLat) minLat = la;
            if (la > maxLat) maxLat = la;
            if (lo < minLon) minLon = lo;
            if (lo > maxLon) maxLon = lo;
        }
        const float midLat = (minLat + maxLat) * 0.5f;
        const float midLon = (minLon + maxLon) * 0.5f;
        const float kmLat = 111.0f;
        const float kmLon = 111.0f * cosf(radians(midLat));
        const float spanNorthKm = (maxLat - minLat) * kmLat;
        const float spanEastKm  = (maxLon - minLon) * kmLon;
        const float spanKm = std::max(0.001f, std::max(spanNorthKm, spanEastKm));

        const int boxPx = SCREEN_SIZE / 3; // half-extent of the drawing area
        const float pxPerKm = (float)boxPx / (spanKm * 0.5f) * 0.5f;

        const auto project = [&](float la, float lo, int& px, int& py) {
            const float dN = (la - midLat) * kmLat;
            const float dE = (lo - midLon) * kmLon;
            // North-up, always. The card is a record, not a view out of a
            // window, so `radar-up` deliberately does NOT apply -- rotating a
            // souvenir by a setting made for live traffic would mean the same
            // flight looked different on two devices.
            px = cx + (int)lroundf(dE * pxPerKm);
            py = cx - (int)lroundf(dN * pxPerKm);
        };

        int prevX = 0, prevY = 0;
        for (size_t i = 0; i < n; ++i) {
            float la, lo; followLog.PointAt(i, la, lo);
            int x, y; project(la, lo, x, y);
            if (i) backbuffer.drawLine(prevX, prevY, x, y, INK);
            prevX = x; prevY = y;
        }

        float la0, lo0, la1, lo1;
        followLog.PointAt(0, la0, lo0);
        followLog.PointAt(n - 1, la1, lo1);
        int ox, oy, dx, dy;
        project(la0, lo0, ox, oy);
        project(la1, lo1, dx, dy);
        backbuffer.drawCircle(ox, oy, 4, lgfx::color888(200, 200, 200)); // origin, hollow
        backbuffer.fillCircle(dx, dy, 4, lgfx::color888(255, 255, 255)); // destination, filled
    }

    // ---- the numbers --------------------------------------------------------
    //
    // Altitude is MSL and labelled for it. C5's elevation half is not delivered,
    // and a souvenir is the worst place for a figure that is quietly wrong by
    // the field elevation -- it is the number the customer looks at afterwards,
    // repeatedly, with nothing live beside it to contradict it.
    const uint32_t sec = r.durationSec;
    char dur[16];
    if (sec >= 3600) snprintf(dur, sizeof(dur), "%luh %02lum",
                              (unsigned long)(sec / 3600), (unsigned long)((sec % 3600) / 60));
    else             snprintf(dur, sizeof(dur), "%lum", (unsigned long)(sec / 60));

    centred(String(dur) + " in the air", SCREEN_SIZE - 40, INK);
    centred(String((long)r.maxAltMslFt) + " ft MSL   " + String((unsigned)r.topSpeedKt) + " kt",
            SCREEN_SIZE - 28, DIM);
    centred(units::FormatKm(r.furthestKmX10 / 10.0f, rangeUnit, /*space=*/true) + " out",
            SCREEN_SIZE - 16, DIM);
    // CIRCUIT COUNT belongs on this line and is not here -- §11 defers it in the
    // same paragraph that asks for it. See the note in include/FollowGeometry.h.
}

void AircraftManager::DrawAircraftTrail(BandCanvas& backbuffer, const TrackedAircraft& tracked, int headX, int headY, float brightness) const
{
    const int n = tracked.TrailSize();
    if (n < 1) return;

    int prevX = 0, prevY = 0;
    bool havePrev = false;
    for (int i = 0; i < n; ++i) {
        auto [lat, lon] = tracked.TrailPointAt(i);
        auto [x, y] = ProjectCoordinateToScreen(lat, lon);

        if (havePrev) {
            // Fade from dim (oldest) to bright (newest). The floor of 40 keeps
            // the tail above the 8-bit display's green quantization step so it
            // doesn't vanish. brightness scales the whole trail with the blip so
            // the contact fades as a unit when paint-and-fade is on.
            const uint8_t g = static_cast<uint8_t>((40 + (180 * i) / n) * brightness);
            backbuffer.drawLine(prevX, prevY, x, y, lgfx::color888(0, g, 0));
        }

        prevX = x;
        prevY = y;
        havePrev = true;
    }

    // connect the most recent sample to the live aircraft position so the trail
    // stays attached to the marker between samples
    backbuffer.drawLine(prevX, prevY, headX, headY, lgfx::color888(0, (uint8_t)(220 * brightness), 0));
}

void AircraftManager::HandleTouch()
{
    int32_t tx = 0, ty = 0;
    bool touched;

    // Dual-core (S3): touch sits on its own I2C bus and the network runs over WiFi on a
    // separate core, so there is no touch/TLS wedge to prevent. Gating the poll on the HTTP
    // mutex here would silently drop taps whenever always-on enrichment held the bus -- which
    // it does constantly -- so a blip tap could take many tries to land. Poll every loop.
    //
    // The retired single-core C3 DID gate this on http.TryAcquireBus(), on the radar view
    // only, because an overlapping touch I2C transfer wedged the CST816 off the bus until
    // reboot (PR #8 / commit 56a3df2). Removed 2026-08-09 with the board. Do not reinstate it
    // on an S3 as a precaution -- see the cost above, and TouchPoll.h for the same note.
    //
    // Through ReadTouch, like every other edition: it converts the panel's coordinates to the UI's (REG-U: x3 on the
    // 4-inch, x2 on the 2.1). Reading the driver directly left every radar tap in panel pixels against UI-pixel
    // targets -- the 4-inch's Reset row answered only a tap far above it (Sitting 1, REG-P4-TOUCHSCALE).
    touched = ReadTouch(tft, http, tx, ty) == TouchPoll::Touched;
#ifdef TOUCH_WEDGE_BENCH
    if (touchbench::Dead()) touched = false;   // the simulated dead chip reports nothing
#endif
    if constexpr (variant::TOUCH_WATCHDOG)
        TouchWatchdog::OnPoll(tft, touched, true); // no bus serialization on these boards

#ifdef SOAK_TEST
    // Realistic-duty soak: the sparse gesture script drives classification only
    // while one of its gestures is in flight; between bursts real touches pass
    // through unchanged (so a human poke at the bench still behaves normally).
    bool sTouched; int sx, sy;
    if (SoakHarness::NextTouchSample(sTouched, sx, sy))
        ProcessTouchSample(sTouched, sx, sy);
    else
        ProcessTouchSample(touched, tx, ty);
#elif defined(CARD_BENCH)
    // The card bench's scripted tap (PollCardBench's o and d): the sample goes through ProcessTouchSample, so the
    // classifier, the hit test and the card open are the real ones. Pressed for left - 1 polls, then one release.
    if (g_cardBenchTap.left > 0) {
        --g_cardBenchTap.left;
        ProcessTouchSample(g_cardBenchTap.left > 0, g_cardBenchTap.x, g_cardBenchTap.y);
    } else {
        ProcessTouchSample(touched, tx, ty);
    }
#else
    ProcessTouchSample(touched, tx, ty);
#endif
}

// A finger is on the glass. The only thing that makes an auto card the owner's (docs/autocard-save.md): Initialise() stamps
// the same clock at every settings save, to rest the lookups, so the clock alone cannot say that somebody touched the card.
void AircraftManager::NoteTouch(unsigned long now)
{
    lastTouchActivityMs = now; // proof the controller is alive
    if (autoCardOpen) autoCardGlass = true;
}

void AircraftManager::ProcessTouchSample(bool touched, int32_t tx, int32_t ty)
{
    const unsigned long now = millis();
    if (touched) {
        NoteTouch(now);
        // Reset 1 of the touch-wedge cap: the controller answered, so the chain is broken.
        if constexpr (variant::TOUCH_WATCHDOG)
            touchCap.OnRealTouch(touchwedge::Device());
        if (!wasTouched) {
            // LONG PRESS (docs/v17-long-press-zoom.md). A press inside the rejoin grace, close to the
            // hold, is the SAME stroke resuming after a dropout: its start point and time are kept.
            const uint32_t graceFrom = longPress.releaseMs, heldBefore = longPress.releaseMs - longPress.pressMs;
            const int driftBefore = longPress.driftMax;
            const longpress::PressOutcome p = longpress::OnPress(longPress, now, tx, ty, LongPressEligible());
            // A press that is not the held stroke's rejoin ends its grace here, through rule 3 (same as expiry).
            if (p.prev.ended) EndHoldGrace(p.prev, now, heldBefore, driftBefore);
            if (p.is == longpress::PressIs::Rejoin) {
                Serial.printf("[hold] rejoin after %lums\n", (unsigned long)(now - graceFrom));
            } else {
                touchStartX = tx; touchStartY = ty; // press edge
                touchPressMs = now;
            }
            Serial.printf("[touch] %lu press (%d,%d) inDetail=%d\n", now, (int)tx, (int)ty, (int)inDetail);
        }
        touchLastX = tx;
        touchLastY = ty;

        // A hold is a property of the contact WHILE it is happening; by release it is over.
        const bool wasRing = longPress.phase == longpress::Phase::Ring;
        switch (longpress::OnHeld(longPress, now, tx, ty)) {
        case longpress::HeldIs::Moved:
            // Only a hold that had reached the ring logs this: a FAST swipe stays exactly as silent as
            // today (prediction (f) counts no [hold] line among swipes).
            if (wasRing) Serial.printf("[hold] cancel (slow drag) drift=%dpx at=%lums\n", longPress.driftMax, (unsigned long)longPress.driftMaxAtMs);
            break;
        case longpress::HeldIs::RingStart:
            Serial.printf("[hold] ring t=%lu\n", now);
            break;
        case longpress::HeldIs::Fire: {
            // Toggle through ApplyZoom, so the pill, the ZOOM tag and the 10-min idle return are the
            // swipe's own. The stroke is consumed from here: its release opens no card and is no swipe,
            // however far the finger drifts (drift rule 1).
            Serial.printf("[hold] fire drift_max=%dpx at=%lums\n", longPress.driftMax, (unsigned long)longPress.driftMaxAtMs);
            const int target = longpress::ToggleTarget(zoomIdx, zoomLadder.Top());
            if (target < 0) Serial.println("[zoom] hold -> nothing to toggle (single-step ladder)");
            else ApplyZoom(target, radarzoom::Edge::None, "hold");
            break;
        }
        default:
            break;
        }
    } else {
        // The rejoin grace runs out on the not-touched samples: rule 3 decides -- a swipe if the stroke
        // moved 40 px (through the same classifier, with the lift's delta), otherwise the cancel.
        const uint32_t heldBefore = longPress.releaseMs - longPress.pressMs;
        const int driftBefore = longPress.driftMax;
        const longpress::GraceEnd ge = longpress::OnIdle(longPress, now);
        if (ge.ended) EndHoldGrace(ge, now, heldBefore, driftBefore);
    }

    if (!touched && wasTouched) {
        // release: classify the stroke as a tap or a 4-way swipe from its delta
        const int dx = touchLastX - touchStartX;
        const int dy = touchLastY - touchStartY;
        const int adx = abs(dx), ady = abs(dy);
        constexpr int SWIPE_MIN = 40;
        const longpress::ReleaseIs r = longpress::OnRelease(longPress, now, dx, dy);   // the same delta the classifier reads

        Serial.printf("[touch] %lu release start=(%d,%d) end=(%d,%d) d=(%d,%d) held=%lums -> %s\n",
                      now, touchStartX, touchStartY, touchLastX, touchLastY, dx, dy,
                      now - touchPressMs,
                      r == longpress::ReleaseIs::Consumed ? "HOLD (consumed)" :
                      r == longpress::ReleaseIs::Grace ? "HOLD (released early; grace)" :
                      (adx < SWIPE_MIN && ady < SWIPE_MIN) ? "TAP" : "SWIPE");

        // Only a stroke the hold does not own is classified as today -- the whole of a quick tap.
        if (r == longpress::ReleaseIs::PassThrough)
            ClassifyStroke(dx, dy, touchStartX, touchStartY);
    }

    wasTouched = touched;
}

// The v16 tap/swipe classifier, from a release delta: under 40 px on both axes a tap at the press point,
// otherwise a 4-way swipe on the larger axis. One copy, used by an ordinary release and by rule 3 at the
// end of a rejoin grace, so the two cannot classify the same delta differently.
void AircraftManager::ClassifyStroke(int dx, int dy, int tapX, int tapY)
{
    constexpr int SWIPE_MIN = 40;
    const int adx = abs(dx), ady = abs(dy);
    if (adx < SWIPE_MIN && ady < SWIPE_MIN)
        HandleTap(tapX, tapY);
    else if (adx >= ady)
        HandleSwipe(dx > 0 ? Swipe::Right : Swipe::Left);
    else
        HandleSwipe(dy > 0 ? Swipe::Down : Swipe::Up);
}

// A held stroke's rejoin grace has ended without a rejoin (expiry, or a press elsewhere): rule 3's
// outcome. Under 40 px it is the cancel (check (d)); 40 px or more it is a swipe, classified from the
// lift's own delta -- logged so bench check (g) can tell a rule-3 swipe from a fast one.
void AircraftManager::EndHoldGrace(const longpress::GraceEnd& e, uint32_t now, uint32_t heldMs, int driftMax)
{
    if (!e.swipe) {
        Serial.printf("[hold] cancel held=%lums drift_max=%dpx\n", (unsigned long)heldMs, driftMax);
        return;
    }
    const int adx = abs(e.dx), ady = abs(e.dy);
    Serial.printf("[hold] early release moved=%dpx -> swipe\n", adx > ady ? adx : ady);
    Serial.printf("[touch] %lu grace-end d=(%d,%d) -> SWIPE\n", (unsigned long)now, e.dx, e.dy);
    ClassifyStroke(e.dx, e.dy, 0, 0);   // 40 px or more: always a swipe, never the tap branch
}

// Backfill the logbook from contacts already being tracked, for the moment the
// owner switches the logbook (or the leaderboard) on with a populated scope.
//
// Deliberately mirrors the two places the logbook is normally written -- the
// first-emplacement branch in the merge, and ApplyEnrichment -- rather than
// inventing a third path, so a contact seeded here is indistinguishable from one
// that arrived a second later. Enrichment fields are only noted when already
// present: an unenriched contact is left alone and picked up by ApplyEnrichment
// in the normal way when its lookup lands.
//
// NoteContact is an odometer, so this is an EDGE-ONLY call (Initialise runs on
// every config save; seeding on each one would inflate the count by the size of
// the sky every time somebody pressed Save).
void AircraftManager::SeedLogbookFromTracked()
{
    if (trackedAircraft.empty())
        return;

    uint16_t seededTypes = 0, seededOps = 0, seededPorts = 0, seededCountries = 0;
    for (auto& kv : trackedAircraft) {
        TrackedAircraft& t = kv.second;
        logbook.NoteContact();
        if (logbook.NoteCountry(t.state.originCountry)) ++seededCountries;
        if (!t.typeCode.isEmpty()) {
            if (logbook.NoteType(t.typeCode)) ++seededTypes;
            // Same live question ApplyEnrichment asks: is this type unclaimed?
            // Without it the gold NEW badge would not appear until the contact
            // happened to be re-enriched, and the owner would be looking at a
            // scope full of claimable aircraft that do not say so.
            t.claimable = logbook.IsTypeClaimable(t.typeCode);
        }
        if (!t.operatorName.isEmpty() && logbook.NoteOperator(t.operatorName)) ++seededOps;
        if (logbook.NoteAirport(t.routeOrigin)) ++seededPorts;
        if (logbook.NoteAirport(t.routeDest)) ++seededPorts;
    }
    Serial.printf("[logbook] seeded from %u contact(s) already tracked: "
                  "%u types, %u airlines, %u countries, %u airports\n",
                  (unsigned)trackedAircraft.size(), (unsigned)seededTypes,
                  (unsigned)seededOps, (unsigned)seededCountries, (unsigned)seededPorts);
}

void AircraftManager::ExitDetail()
{
    // THE AUTO CARD'S GAP STARTS HERE, whoever closes it: its own timer, its contact leaving, the owner's tap or swipe,
    // or the idle close of a touched one. One place, so no closing path can skip it (CLAUDE.md, second paths); the one
    // path that clears inDetail without coming here (OpenFollowFromCard) is caught in UpdateAutoCard.
    if (autoCardOpen) {
        autoCardOpen = false;
        haveLastAutoCard = true;
        lastAutoCardEndMs = millis();
    }
    inDetail = false;
    detailPage = 0;
#ifdef CARD_BENCH
    // M7 (2): the bench photo card's Cloud details end with the card, here, before this Update can reach
    // ProcessMetadataLookups: the fixed contacts are never enriched.
    if (g_cardBenchCloudDetails) {
        localDetails = LocalDetails::Off;
        g_cardBenchCloudDetails = false;
    }
#endif
    // RETAIN the photo sprite on PSRAM boards; free it only where it is actually
    // contended. The original reasoning -- "holding it allocated is what tips the
    // heap below what an adsbdb/photo TLS handshake needs" -- is a C3 statement:
    // true on a banded, PSRAM-less board where the sprite lives in the same scarce
    // internal heap mbedTLS draws from, and FALSE on every shipping SKU, where
    // setPsram(true) at the allocation site puts it in PSRAM that a handshake can
    // never allocate from. Measured 2026-08-09 on the bench s3-128: creating the
    // backbuffer plus a 150x100 and a 240x240 photo sprite moved psram_free by
    // 73,532 B and left the internal heap untouched.
    //
    // So on S3 the free bought nothing and cost a malloc/free of the sprite on
    // every single card open/close. That is small today (15,000 B) and stops being
    // small under the full-bleed round card (issue #209), where it becomes a
    // 57,600 B PSRAM alloc/free per tap.
    //
    // Retention is safe because the buffer is never READ without the two flags
    // below agreeing: `hasPhoto` is `photoReady && photoIcao == selectedIcao &&
    // <buffer>`, and both of those are cleared here. With the sprite retained the
    // third conjunct is merely always-true after the first decode, not a second
    // opinion that can disagree with the first two. The fillScreen before drawJpg
    // at the allocation site stays load-bearing for a NEW reason: it now clears
    // the PREVIOUS aircraft's pixels rather than uninitialised memory.
    if constexpr (variant::BANDED_RENDER) {
        if (photoSprite.getBuffer() != nullptr)
            photoSprite.deleteSprite();
    }
    photoReady = false;
    photoResolved = false;
    photoIcao = "";
    // Arm the reopen refractory (see the member comment): if this close was one
    // half of a glitch-split tap (or swipe), the trailing half arrives within a
    // frame or two and must not open a new card. Also armed by the idle
    // auto-close, where it's harmless -- nobody is touching.
    tapSuppressUntilMs = millis() + 400;
}

void AircraftManager::HandleTap(int tx, int ty)
{
    // The reset menu takes every tap while it is open, before anything else can
    // claim one. It is drawn over the whole screen, so any other handler acting
    // here would be acting on pixels the customer cannot see.
    if (HandleResetMenuTap(tx, ty))
        return;

    // Tap the alert ring (or anywhere during a full-screen flash burst) to dismiss
    // the current military/emergency episode. It re-arms once every alerting contact
    // has left the screen, so this quiets a lingering ring without disabling the
    // feature. Checked before card/blip handling so an edge tap always reaches it.
    if (TapDismissesAlert(tx, ty)) {
        DismissVisualAlert();
        return;
    }

    // detail card: the glyph opens Follow; everything else flips or closes.
    if (inDetail) {
        // THE GLYPH TAKES THE TAP FIRST, AND ONLY WHERE IT IS DRAWN.
        //
        // Tap was already the card's busiest gesture -- flip-to-data and close,
        // the only route to either -- so binding the whole face to Follow would
        // have taken away the only way to read a card and the only way to shut
        // it. Carving out the mark instead leaves both intact: the target is the
        // box DrawFollowFaceGlyph wrote, and it exists only on the frames the
        // glyph was actually drawn, so a contact with no face to open has no
        // invisible target sitting over its card.
        if (followGlyphX0 >= 0 &&
            tx >= followGlyphX0 && tx <= followGlyphX1 &&
            ty >= followGlyphY0 && ty <= followGlyphY1) {
            Serial.println("[touch] tap on the follow glyph -> open");
            if (OpenFollowFromCard())
                return;
            // Fell through: the contact left the feed between the draw and the
            // tap. Let the flip/close below have it rather than swallowing it.
        }

        const bool hasPhoto = PhotoHeld(selectedIcao);
        Serial.printf("[touch] tap-in-detail hasPhoto=%d page=%d -> %s\n",
                      (int)hasPhoto, detailPage, (hasPhoto && detailPage == 0) ? "flip-to-data" : "CLOSE");
        if (hasPhoto && detailPage == 0)
            detailPage = 1;
        else ExitDetail();
        return;
    }

    // Inside the card-close refractory this "tap" is almost certainly the trailing
    // half of the tap that just closed the card: swallow it rather than open a card
    // for whatever sits under the finger (bench-observed: close-tap over a contact
    // instantly reopened that contact's card). Wrap-safe signed comparison.
    if ((long)(millis() - tapSuppressUntilMs) < 0)
        return;

    // Connect screen: a tap on the "Reset" row OPENS THE MENU. It is not itself
    // destructive -- see the header note; that is the whole point of the menu
    // existing. Swallowed here rather than falling through, so the tap cannot
    // also be reinterpreted as some other screen's gesture.
    if (screen == Screen::Connect && resetRowY0 >= 0 && ty >= resetRowY0 && ty <= resetRowY1) {
        Serial.println("[reset] menu opened from the Connect row");
        resetMenu = ResetMenu::Choosing;
        return;
    }

    // FOLLOW IS A MODAL, AND A TAP ANYWHERE ON IT CLOSES IT.
    //
    // Bound to ClearSessionFollow -- the SAME function the swipe down below
    // calls -- rather than a second dismissal path. "Close the modal" and "stop
    // the session follow" are one act, and two functions that both had to
    // enumerate everything a session leaves behind is two lists to drift apart.
    //
    // No hit box: the whole face is the target. There is nothing else on this
    // screen a tap could mean, and a modal whose dismissal needs aim is a modal
    // the customer gets stuck in.
    //
    // GUARDED ON FollowSessionActive() for the same reason the swipe is: the
    // face can also be raised by the auto-surface path for a CONFIGURED target,
    // and that one is not the customer's to close -- it is on a dwell timer and
    // returns itself. Tapping it clears nothing, exactly as swiping it does now.
    if (screen == Screen::Follow) {
        if (FollowSessionActive()) {
            Serial.println("[touch] tap on the follow face -> close");
            ClearSessionFollow();
        }
        return;
    }

    if (screen == Screen::Radar) {
        // Pick the contact under the finger. Markers are tiny (~3 px) and a fingertip lands a
        // couple of mm off -- worse for the low/edge contacts -- so the hit region is generous:
        // the marker within TAP_RADIUS, OR the info label (drawn below-right, which the eye reads
        // as "the aircraft"). Dense areas stack several contacts within a finger-width, so we
        // gather every candidate and, on repeated taps at ~the same spot, cycle through them
        // (nearest marker first) -- otherwise a buried contact is unreachable.
        constexpr int TAP_RADIUS = 28;
        std::vector<std::pair<int, String>> cands; // (dist2 to marker, icao)
        for (auto& [icao, tracked] : trackedAircraft) {
            if (tracked.state.onGround) continue;
            // hit-test where the blip is drawn (latched under paint-and-fade), not its live
            // position -- otherwise taps miss a blip paused mid-sweep waiting for the next pass
            auto [la, lo] = RadarBlipPosition(tracked);
            auto [x, y] = ProjectCoordinateToScreen(la, lo);
            if (ZoomCulled(x, y)) continue;   // not drawn when zoomed in, so not tappable
            // A contact projected well off the face isn't drawn, so it can't be
            // tapped. This also keeps the dist2 math below from overflowing on a
            // far-extrapolated ghost during a long stale period (a huge dx makes
            // dx*dx wrap negative, which would satisfy the radius test everywhere).
            constexpr int OFF_MARGIN = 40; // a little past the edge for label boxes
            if (x < -OFF_MARGIN || x > SCREEN_SIZE + OFF_MARGIN ||
                y < -OFF_MARGIN || y > SCREEN_SIZE + OFF_MARGIN)
                continue;
            const int dx = x - tx, dy = y - ty;
            const int dist2 = dx * dx + dy * dy;
            bool hit = dist2 <= TAP_RADIUS * TAP_RADIUS;
            if (!hit) {
                int bx, by, bw, bh;
                if (AircraftLabelBox(tracked, x, y, bx, by, bw, bh))
                    hit = (tx >= bx && tx <= bx + bw && ty >= by && ty <= by + bh);
            }
            if (hit) cands.emplace_back(dist2, icao);
        }
        if (cands.empty()) {
            pinnedIcao = ""; // tap on empty radar clears the pin
            lastTapX = lastTapY = -1000;
        } else {
            std::sort(cands.begin(), cands.end()); // nearest marker first
            const int ddx = tx - lastTapX, ddy = ty - lastTapY;
            const bool sameSpot = lastTapX > -1000 && (ddx * ddx + ddy * ddy) <= 18 * 18;
            tapCycleIndex = sameSpot ? (tapCycleIndex + 1) % (int)cands.size() : 0;
            lastTapX = tx;
            lastTapY = ty;
            selectedIcao = cands[tapCycleIndex].second;
            inDetail = true;
            detailPage = 0;
            cardOpenLogPending = true;
            usageStore.CardOpened();
            // Already enriched: claim now, so the confirmation lands with the tap.
            // Cold contacts claim later, when enrichment reveals the type.
            auto sel = trackedAircraft.find(selectedIcao);
            if (sel != trackedAircraft.end())
                ClaimTappedAircraft(sel->second);
        }
    } else if (screen == Screen::List) {
        // map the tapped row to an aircraft (same layout as DrawList)
        if (ty >= LIST_ROW_TOP) {
            const int r = (ty - LIST_ROW_TOP) / LIST_ROW_H;
            if (r >= 0 && r < LIST_ROWS) {
                const std::vector<String> order = SortedAircraftByDistance();
                const int idx = listScroll + r;
                if (idx >= 0 && idx < (int)order.size()) {
                    selectedIcao = order[idx];
                    inDetail = true;
                    detailPage = 0;
                    cardOpenLogPending = true;
                    usageStore.CardOpened();
                    auto sel = trackedAircraft.find(selectedIcao); // same claim-on-open as the radar
                    if (sel != trackedAircraft.end())
                        ClaimTappedAircraft(sel->second);
                }
            }
        }
    }
    // Stats screen: tap does nothing
}

void AircraftManager::EnterScreen(Screen s)
{
    screen = s;
    // Follow's counter was reserved in the wire format before Follow existed, so
    // the arity did not shift when it merged -- the case below is all that had to
    // be added. That was the point of reserving it.
    switch (s) {
        case Screen::Radar:  usageStore.ScreenRadar();  break;
        case Screen::List:   usageStore.ScreenList();   break;
        case Screen::Stats:  usageStore.ScreenStats();  break;
        // Connect is deliberately NOT counted. Adding a counter widens the
        // usage wire format, which requires updating README.md and the
        // support page in the same commit or a published privacy statement
        // becomes false. That is a decision to take on its own, not a side
        // effect of adding a screen -- so this is VISIBLY not counted
        // rather than quietly missing, which is what EnterScreen's own
        // comment asks for.
        case Screen::Connect: break;
        case Screen::Follow: usageStore.ScreenFollow(); break;
    }
}

// WHAT COUNTS AS A SCREEN SWITCH, and why three sites deliberately do not call
// the function above.
//
// The counter answers "did the customer use this screen", so it counts screen
// changes THE CUSTOMER ASKED FOR: swipes, and the two session-follow gestures.
// It does not count the device moving itself.
//
// Three sites assign `screen` directly, on purpose:
//
//   - the auto-surface on a Follow state transition, and its dwell return. The
//     device raised the face; nobody navigated to it. Counting it would inflate
//     screenFollow with events the customer did not cause, and Follow would read
//     as used on a device whose owner never touched it -- a metric that argues
//     for keeping a feature by counting its own notifications.
//   - the forced eviction when a followed flight lands and the Follow screen
//     stops being visible underneath someone. That is the screen being taken
//     away, not a visit to Radar.
//   - the FOLLOW_BENCH forcing key, which is synthetic by construction.
//
// Each is marked at its site. If a fourth appears, decide which kind it is
// rather than defaulting -- the honest reading of this counter depends on it.

void AircraftManager::HandleSwipe(Swipe swipe)
{
    // detail card: swipe up pins ("tracks") the aircraft and returns to the
    // radar; any other swipe just closes the card
    if (inDetail) {
        if (swipe == Swipe::Up) {
            pinnedIcao = (pinnedIcao == selectedIcao) ? "" : selectedIcao;
            EnterScreen(Screen::Radar);
        }
        // SWIPE DOWN FOLLOWS THIS FLIGHT for the session. EVERY CARD, which is
        // a REVERSAL of docs/tap-to-peek.md's original first rule.
        //
        // That rule said "no route, no affordance": the swipe kept its old
        // meaning of close, on the argument that an affordance which sometimes
        // does nothing teaches people it does nothing. The argument is sound and
        // it was aimed at the wrong target. A route-less contact is not a flight
        // with nothing to show -- it is a flight whose picture is the LOCAL FACE,
        // rings and a track and honest states, which is the face this product
        // shipped first and the one most domestic contacts deserve. Withholding
        // the gesture there meant the feature silently refused the commonest
        // aircraft on the scope, which teaches the same lesson faster.
        //
        // So the route no longer gates the gesture; it chooses the FACE (see
        // DrawFollow). The one genuinely empty combination declines out loud
        // rather than quietly, which is what the original rule actually wanted.
        if (swipe == Swipe::Down) {
            // THE ALIAS. Tapping the glyph is the way in now (HandleTap); this
            // is the same call from the gesture that used to be the only one.
            // Kept because it works, and because anyone who has already learned
            // it should not find it quietly gone.
            //
            // Falls through on a false return exactly as before -- that is the
            // "contact left the feed" case, and the ExitDetail below it is the
            // behaviour this branch always had.
            if (OpenFollowFromCard())
                return;
        }
        ExitDetail();
        return;
    }

    // Swipe down on the follow face stops a SESSION follow. A configured target
    // is not touched -- it was set deliberately on the config page, and a
    // gesture must not delete a setting somebody typed.
    //
    // TAP IS THE PRIMARY DISMISSAL NOW (HandleTap); this is the same call from
    // the gesture that used to be the only one. Kept rather than replaced
    // because swipe-down-to-dismiss is the inverse of the swipe-down-on-a-card
    // that opened the face, and a customer who found it that way should not
    // discover it stopped working. Both routes are one function, so neither can
    // learn about a piece of session state the other misses.
    //
    // AND EVERY OTHER DIRECTION DISMISSES IT TOO, because a modal that can be
    // swiped out from under is not modal. Follow is no longer in the carousel
    // (AdvanceScreen), but removing it as a DESTINATION does not stop a
    // horizontal swipe made WHILE STANDING ON IT from cycling to Radar -- and
    // that left a session follow running on a screen with no route back to it,
    // since the card that raised the face is closed and no gesture selects it.
    // The dots would have shown three, the follow would have been live, and the
    // only exit would have been the config page.
    //
    // One call for all four directions, and the same one the tap uses. The
    // gesture that dismisses is not the interesting part; the enumeration of
    // what a session leaves behind is, and there is exactly one copy of it.
    if (screen == Screen::Follow && FollowSessionActive()) {
        Serial.println("[follow] swipe on the follow face -> close");
        ClearSessionFollow();
        return;
    }

    // list view: vertical swipe scrolls
    if (screen == Screen::List && (swipe == Swipe::Up || swipe == Swipe::Down)) {
        listScroll += (swipe == Swipe::Up) ? LIST_ROWS - 1 : -(LIST_ROWS - 1);
        if (listScroll < 0) listScroll = 0; // upper bound clamped in DrawList
        return;
    }

    // horizontal swipe cycles the top-level screens (left = next, right = prev).
    //
    // A swipe while the reset menu is open CLOSES IT and changes nothing else.
    // The menu covers the screen, so cycling underneath it would leave a
    // destructive confirmation sitting over a screen it does not belong to --
    // and a cloth dragged over the panel reads as a swipe at least as readily as
    // it reads as a tap.
    if (resetMenu != ResetMenu::Closed) {
        Serial.println("[reset] menu dismissed by a swipe");
        CloseResetMenu();
        return;
    }
    //
    // A swipe is also the customer taking the wheel, so it CANCELS an
    // auto-surfaced Follow dwell (§13.3). Snapping back to Follow a few seconds
    // after someone deliberately swiped away from it is the device arguing.
    followAutoUntilMs = 0;

    // SWIPE-TO-ZOOM, on the Radar only: up zooms in a step, down zooms out. It sits
    // after every branch that owns a vertical swipe -- the detail card (pin/follow),
    // the follow face, List (scroll) and the reset menu (any swipe closes it) -- so
    // none of those meanings change, and a swipe that closes the menu never zooms.
    if (screen == Screen::Radar && (swipe == Swipe::Up || swipe == Swipe::Down)) {
        StepZoom(swipe == Swipe::Up ? -1 : +1, swipe == Swipe::Up ? "swipe up" : "swipe down");
        return;
    }

    if (swipe == Swipe::Left)  AdvanceScreen(+1);
    if (swipe == Swipe::Right) AdvanceScreen(-1);
}

// Walk to the next CAROUSEL screen: Radar, List, Stats.
//
// FOLLOW IS NOT IN THE CAROUSEL AT ALL ANY MORE -- not "hidden while empty",
// but never reachable by a swipe in either direction. It is a MODAL: raised
// from a detail card, dismissed with a tap, and gone.
//
// The old rule skipped Follow only when nothing was being followed, which made
// the carousel's length depend on state. That was right while Follow was a
// fourth screen and is wrong now, for a reason the state test cannot express:
// with a session follow ACTIVE, FollowScreenVisible() is TRUE, so the skip did
// not fire and a horizontal swipe on the modal cycled away to Radar -- leaving
// a live follow running behind a screen with no route back to it, because the
// card that opened it is closed and the face answers to no gesture.
//
// So the skip is unconditional. The loop keeps its bounded form -- the modulus
// still walks the whole enum -- and the continue is now the only thing between
// the cycle and a screen no swipe is allowed to select.
void AircraftManager::AdvanceScreen(int dir)
{
    int next = (int)screen;
    for (int i = 0; i < SCREEN_COUNT; ++i) {
        next = (next + dir + SCREEN_COUNT) % SCREEN_COUNT;
        if (!InCarousel((Screen)next))
            continue;
        EnterScreen((Screen)next);
        // One line per swipe-driven screen change, so a long press can be shown never to change screen
        // (docs/v17-long-press-zoom.md, predictions (e) and (f)).
        static const char* const kName[SCREEN_COUNT] = { "Radar", "List", "Stats", "Connect", "Follow" };
        Serial.printf("[screen] -> %s\n", kName[next]);
        return;
    }
}

void AircraftManager::CloseResetMenu()
{
    resetMenu = ResetMenu::Closed;
    // Bounds cleared with the state. A hit box left behind by a screen that is
    // no longer drawn is a tap target the customer cannot see, which is the one
    // failure mode a "the pixels and the hit test agree" rule exists to stop.
    resetOptWifiY0 = resetOptWifiY1 = -1;
    resetOptFactoryY0 = resetOptFactoryY1 = -1;
    resetConfirmY0 = resetConfirmY1 = -1;
    resetCancelY0 = resetCancelY1 = -1;
}

// The reset menu. Two screens, both drawn here, both entirely made of taps.
//
// GEOMETRY COMES FROM SCREEN_SIZE, never a literal. This runs on a 240 round,
// a 412 round and a 480 square, and the confirm target must be a deliberate aim
// on all three -- a hit box sized for one of them is a mis-tap on another.
void AircraftManager::DrawResetMenu(BandCanvas& backbuffer)
{
    constexpr int cx = SCREEN_SIZE_DIV_2;
    const int lh = 14;

    backbuffer.fillScreen(lgfx::color888(0, 0, 0));
    backbuffer.setTextSize(1);
    auto centered = [&](const String& t, int y, uint32_t colour) {
        backbuffer.setTextColor(colour);
        backbuffer.drawString(t, cx - (int)backbuffer.textWidth(t) / 2, y);
    };

    // A boxed, centred row. Returns the vertical bounds so the caller records the
    // hit box from the SAME numbers that drew it.
    auto rowBox = [&](const String& t, int top, int height, uint32_t colour, int halfWidth,
                      int& y0, int& y1) {
        backbuffer.drawRoundRect(cx - halfWidth, top, halfWidth * 2, height, 4, colour);
        centered(t, top + (height - 8) / 2, colour);
        y0 = top;
        y1 = top + height;
    };

    const uint32_t green = lgfx::color888(0, 200, 0);
    const uint32_t amber = lgfx::color888(255, 176, 0);
    const uint32_t red   = lgfx::color888(255, 80, 80);
    const uint32_t grey  = lgfx::color888(150, 150, 150);

    // Cancel is the LARGEST target and sits lowest, nearest the thumb. Sized off
    // the screen so it stays the biggest thing on the panel at every SKU.
    const int cancelH = SCREEN_SIZE / 7;
    const int cancelHalfW = SCREEN_SIZE * 5 / 16;
    const int cancelTop = SCREEN_SIZE - cancelH - SCREEN_SIZE / 12;

    // Option and confirm targets are deliberately SMALLER and higher up. The
    // asymmetry is the safety mechanism: backing out is the easy gesture and
    // destroying data is the one that takes aim.
    const int optH = SCREEN_SIZE / 10;
    const int optHalfW = SCREEN_SIZE * 4 / 16;

    if (resetMenu == ResetMenu::Choosing) {
        centered("RESET", SCREEN_SIZE / 5, grey);

        int top = SCREEN_SIZE / 5 + lh + 6;
        rowBox("Reset Wi-Fi", top, optH, green, optHalfW, resetOptWifiY0, resetOptWifiY1);

        top += optH + 8;
        rowBox("Factory Reset", top, optH, red, optHalfW, resetOptFactoryY0, resetOptFactoryY1);

        resetConfirmY0 = resetConfirmY1 = -1;  // no confirm target on this screen
        rowBox("CANCEL", cancelTop, cancelH, grey, cancelHalfW, resetCancelY0, resetCancelY1);
        return;
    }

    const bool factory = (resetMenu == ResetMenu::ConfirmFactory);

    // WHAT IT CLEARS, ON GLASS, BEFORE THE CONFIRM. A customer cannot consent to
    // a description they were never shown, and "Factory Reset" is a label rather
    // than a description -- the logbook is the thing they would actually miss.
    centered(factory ? "FACTORY RESET" : "RESET WI-FI", SCREEN_SIZE / 5, factory ? red : amber);
    int y = SCREEN_SIZE / 5 + lh + 4;
    if (factory) {
        centered("Erases logbook,", y, grey);            y += lh;
        centered("location, leaderboard", y, grey);      y += lh;
        centered("name and Wi-Fi.", y, grey);            y += lh + 2;
        centered("Cannot be undone.", y, red);
    } else {
        centered("Forgets this network.", y, grey);      y += lh;
        centered("Logbook and settings", y, grey);       y += lh;
        centered("are kept.", y, grey);
    }

    resetOptWifiY0 = resetOptWifiY1 = -1;
    resetOptFactoryY0 = resetOptFactoryY1 = -1;
    rowBox(factory ? "ERASE" : "CONFIRM", cancelTop - optH - 10, optH, factory ? red : amber,
           optHalfW, resetConfirmY0, resetConfirmY1);
    rowBox("CANCEL", cancelTop, cancelH, grey, cancelHalfW, resetCancelY0, resetCancelY1);
}

// Returns true when the tap belonged to the menu, which is every tap while it is
// open -- a tap on nothing is swallowed rather than falling through to whatever
// screen sits underneath, because that screen is not the one being looked at.
bool AircraftManager::HandleResetMenuTap(int tx, int ty)
{
    if (resetMenu == ResetMenu::Closed)
        return false;
    (void)tx;  // every target spans the usable width; the row is what identifies it

    // CANCEL FIRST, so that if two boxes ever overlapped after a layout change the
    // non-destructive one would win the ambiguity.
    if (resetCancelY0 >= 0 && ty >= resetCancelY0 && ty <= resetCancelY1) {
        Serial.println("[reset] cancelled");
        CloseResetMenu();
        return true;
    }

    if (resetMenu == ResetMenu::Choosing) {
        if (resetOptWifiY0 >= 0 && ty >= resetOptWifiY0 && ty <= resetOptWifiY1) {
            Serial.println("[reset] tier=wifi selected -- confirm or cancel");
            resetMenu = ResetMenu::ConfirmWifi;
            return true;
        }
        if (resetOptFactoryY0 >= 0 && ty >= resetOptFactoryY0 && ty <= resetOptFactoryY1) {
            Serial.println("[reset] tier=factory selected -- confirm or cancel");
            resetMenu = ResetMenu::ConfirmFactory;
            return true;
        }
        return true;  // tapped the background; stay put
    }

    if (resetConfirmY0 >= 0 && ty >= resetConfirmY0 && ty <= resetConfirmY1) {
        const factoryreset::Tier tier = (resetMenu == ResetMenu::ConfirmFactory)
                                            ? factoryreset::Tier::Factory
                                            : factoryreset::Tier::Wifi;
        Serial.printf("[reset] confirmed on device tier=%s\n", factoryreset::TierName(tier));
        // REQUEST ONLY. main.cpp performs it on the loop task and reboots -- the
        // same rule the web page follows, so there is exactly one place that
        // touches NVS for a reset.
        resetTierRequested = (uint8_t)factoryreset::Larger((factoryreset::Tier)resetTierRequested, tier);
        CloseResetMenu();
        return true;
    }
    return true;
}

bool AircraftManager::PhotoHeld(const String& icao) const
{
    return photoReady && photoIcao == icao && photoSprite.getBuffer() != nullptr;
}

void AircraftManager::ProcessDetailLookups()
{
    if (inDetail)
        LoadDetails(selectedIcao);
}

void AircraftManager::LoadDetails(const String& icao)
{
    auto it = trackedAircraft.find(icao);
    if (it == trackedAircraft.end())
        return;
    TrackedAircraft& tracked = it->second;

    // One enrichment request is outstanding at a time (shared with the radar
    // metadata path); wait for it to land before issuing the next step.
    if (enrichInFlight)
        return;

    // Same for a leaderboard submit that is already due -- but the check MUST be
    // here, at the top, and not left to the Request* calls below. This function
    // commits state BEFORE it enqueues ("photoIcao = icao" is marked
    // attempted regardless of outcome, with no retry; metadataState goes to
    // Fetching). A deferral swallowed inside RequestPhoto would therefore burn
    // the single attempt and the card would never load its photo -- the exact
    // symptom this whole change is meant to relieve. Bailing early re-runs the
    // step next loop, which is what the enrichInFlight gate above already does.
    if (EnrichDeferredForSubmit())
        return;

    // same TLS-heap guard as the radar path: a handshake with too little contiguous
    // heap only fails and churns, so defer the detail lookups until heap recovers.
    //
    // THROTTLED because this function is reached once per loop iteration. At a
    // 41-43 ms frame that is ~23 trial allocations a second, every one of them
    // failing, for as long as the sky stays busy -- measured on COM119. The
    // throttled form can only ever be MORE restrictive, so deferral behaviour is
    // unchanged; what goes away is 22 of every 23 pointless allocator walks.
    if (!heaphealth::CanHandshakeThrottled())
        return;

    // Same rule as the background sweep: the card stays receiver-only when the
    // chosen detail source is Off, or is Cloud but unusable (no URL/key). Falling
    // through to adsbdb here would silently substitute a third party for the
    // source the user actually picked.
    if (useLocalSource && !UseCloudEnrich()) {
        photoIcao = icao;   // mark resolved so the card stops saying "Loading"
        photoResolved = true;
        return;
    }

#ifdef FEATURE_CLOUD_FEED
    if (UseCloudEnrich()) {
        // Cloud detail path: ONE pre-joined /api/v1/blipscope/enrich GET covers what used to be
        // two adsbdb lookups (metadata + route), and (when the proxy's stock
        // library has an image for this hex/type) a licensed photo path in `p`.
        // A local-receiver device on details=Cloud lands here too: same single
        // host, same keep-alive client -- it REPLACES the adsbdb pair rather than
        // adding to it, so a local card costs one external host, never two.
        // Step 1 -- metadata/route/photo-path via the single enrich GET.
        if (tracked.metadataState == TrackedAircraft::MetadataState::NotFetched) {
            if (millis() < tracked.metadataRetryAfter)
                return;
            // A non-ICAO address is a TIS-B/ADS-R track ID, not an airframe: no
            // registry holds a record, so this GET is certain to return blank.
            // Settle it offline instead of spending a TLS handshake and a round
            // trip on the tight path to learn nothing. These were ~44% of the
            // fleet's failed type lookups when measured (2026-08-12), so this is
            // real traffic removed, not a micro-optimisation. The card shows
            // exactly what it would have shown anyway.
            if (SpecialAircraft::IsNonIcaoAddress(icao)) {
                // MEASURING THE FEATURE BEFORE BUILDING IT. Many of these relayed
                // contacts broadcast their REGISTRATION as the callsign, and a tail
                // resolves perfectly well -- N998JS did, by hand, after its hex came
                // back unknown. So count how many we are refusing that we could have
                // answered. enrichNonIcaoTail / enrichNonIcao is the ratio that
                // decides whether enrich-by-registration earns its traffic; a bench
                // session cannot produce it, only days of real sky can.
                //
                // The predicate does not normalise, deliberately, so the caller does:
                // a callsign that needed cleaning up to look like a tail is the kind
                // of near-miss that must not inflate the numerator.
                String cs = tracked.state.callsign;
                cs.trim();
                cs.toUpperCase();
                if (registration::LooksLikeRegistration(cs.c_str()))
                    perf.enrichNonIcaoTail++;
                ApplyEnrichment(tracked, CloudFeed::Enrichment{}, EnrichOutcome::NonIcao);
                return;
            }
            // The LRU keeps the last few enrichments across aircraft eviction, so
            // re-inspecting a contact that flapped out of range is instant and
            // network-free. On a hit, fall through to the photo step below.
            if (const CloudFeed::Enrichment* cached = enrichCache.Find(icao)) {
                ApplyEnrichment(tracked, *cached, EnrichOutcome::Cached);
            } else {
                String callsign = tracked.state.callsign;
                callsign.trim();
                auto [acLat, acLon] = tracked.GetDisplayPosition();
                tracked.metadataState = TrackedAircraft::MetadataState::Fetching;
                RequestCloudEnrich(icao, callsign, acLat, acLon,
                               tracked.state.trueTrack, tracked.state.velocity > 1.0f);
                return;
            }
        }
        if (tracked.metadataState == TrackedAircraft::MetadataState::Fetching)
            return; // await the enrich result before deciding on a photo

        // Step 2 -- photo, once per aircraft. Mirrors the BYO photo step but
        // authenticated with the cloud key (the /api/v1/blipscope/photo route requires it).
        // photoUrl is the absolute proxy URL ApplyEnrichment built from `p`, or
        // "" when the library has no image (-> silhouette, as before).
        if (photoIcao != icao) {
            photoIcao = icao; // mark attempted regardless of outcome (no retry)
            photoReady = false;
            if (!tracked.photoUrl.isEmpty()) {
                photoResolved = false; // a fetch is coming; card shows "Loading..." until it lands
                RequestPhoto(icao, tracked.photoUrl, cloudKey);
            } else {
                photoResolved = true;  // no licensed image: resolved now, card shows the silhouette
            }
        }
        return;
    }
#endif

    // 1. metadata (type/operator/registration + photo URL). Queued here -- not only
    //    in the throttled radar path -- so the card is complete even when the
    //    enrichment fields are disabled. The photo step below needs the photoUrl it
    //    resolves, so wait for it (Fetching) before moving on.
    if (tracked.metadataState == TrackedAircraft::MetadataState::NotFetched) {
        // Honor the 30 s cooldown a transient failure set (ConsumeEnrichResults):
        // without this, a card open during an adsbdb outage re-queues metadata every
        // frame, hammering the shared TLS path and holding the bus off the feed task.
        if (millis() < tracked.metadataRetryAfter)
            return;
        // ONE request covers metadata AND route: /v1/enrich pre-joins them, which
        // is why the separate route step below is gone.
        //
        // The state is set to Fetching ONLY on the branch that actually issues a
        // request. Marking it before the guard would strand the aircraft in
        // Fetching forever on a device with no proxy configured -- a card that
        // says "Loading..." with nothing loading, which is worse than an empty one.
        // GUARDED, because RequestCloudEnrich is only declared under
        // FEATURE_CLOUD_FEED and not every env defines it -- blipscope-pro-s3-175-amoled
        // does not. Without this the SKU fails to COMPILE, which is the good
        // outcome: with adsbdb gone there is no other detail source, so an
        // unguarded call would otherwise have been a silent behaviour gap on a
        // board nobody was building locally. The background lookup below already
        // had this guard; this call site was added without it.
#ifdef FEATURE_CLOUD_FEED
        if (UseCloudEnrich()) {
            String cs = tracked.state.callsign;
            cs.trim();
            tracked.metadataState = TrackedAircraft::MetadataState::Fetching;
            auto [dLat, dLon] = tracked.GetDisplayPosition();
            RequestCloudEnrich(icao, cs, dLat, dLon,
                               tracked.state.trueTrack, tracked.state.velocity > 1.0f);
        }
#endif
        return;
    }
    if (tracked.metadataState == TrackedAircraft::MetadataState::Fetching)
        return;

    // 2. route -- NO SEPARATE STEP. The proxy's /v1/enrich returns metadata and
    //    route in one response, so the route arrives with step 1. The old second
    //    lookup existed only because adsbdb had two endpoints.

    // 3. photo, once per aircraft
    if (photoIcao != icao) {
        photoIcao = icao; // mark attempted regardless of outcome (no retry)
        photoReady = false;
        if (!tracked.photoUrl.isEmpty()) {
            photoResolved = false; // a fetch is coming; the card shows "Loading..." until it lands
            RequestPhoto(icao, tracked.photoUrl);
        } else {
            photoResolved = true;  // adsbdb has none: resolved now, so the card shows the silhouette
        }
    }
}

void AircraftManager::StartEnrichTask()
{
    if (enrichTaskHandle != nullptr)
        return; // already running; survive Initialise() being re-run on a config reload

    // Depth 1: only ever one enrichment outstanding (gated by enrichInFlight), so a
    // single slot for the request and one for the result is enough.
    if (enrichRequestQueue == nullptr) {
        enrichRequestQueue = xQueueCreate(1, sizeof(EnrichRequest*));
        enrichResultQueue  = xQueueCreate(1, sizeof(EnrichResult*));
    }

    // Same workload class as the fetch task (HTTPS GET + small JSON decode, plus a
    // ~10 KB photo body carried back in the result), so the same 12 KB stack and
    // priority 1. It spends almost all its life blocked on the request queue.
    // Pinned to core 0 (the WiFi core) for the same reason as the fetch task: keep network
    // work off the panel-driving loop on core 1 (S3); no-op on the single-core C3.
    xTaskCreatePinnedToCore(EnrichTaskTrampoline, "enrich", 12288, this, 1, &enrichTaskHandle, 0);
}

void AircraftManager::EnrichTaskTrampoline(void* arg)
{
    static_cast<AircraftManager*>(arg)->RunEnrichTask();
}

void AircraftManager::RunEnrichTask()
{
    for (;;) {
        // block until the loop requests an enrichment
        EnrichRequest* req = nullptr;
        if (xQueueReceive(enrichRequestQueue, &req, portMAX_DELAY) != pdTRUE || req == nullptr)
            continue;

        EnrichResult* res = nullptr;
        const unsigned long enrichStartMs = millis(); // MEASUREMENT: the other consumer
                                                      // of the shared client
        switch (req->kind) {
            case EnrichKind::Photo:    res = fetchPhoto(http, req->url, req->cloudKey);   break;
#ifdef FEATURE_CLOUD_FEED
            case EnrichKind::CloudEnrich: res = fetchCloudEnrich(http, *req);          break;
            case EnrichKind::Leaderboard: res = postLeaderboard(http, *req);           break;
#endif
            case EnrichKind::Ntfy:     res = postNtfy(http, *req);                     break;
            default: res = new EnrichResult(); break; // unknown kind: clear the in-flight gate
        }

        if (res != nullptr) {
            res->kind = req->kind;
            res->icao24 = req->icao24; // who the result applies to (route req carries it too)
            res->busyMs = millis() - enrichStartMs;

            // hand the result back; the loop consumed the previous one before
            // requesting again, so the depth-1 queue always has room
            if (xQueueSend(enrichResultQueue, &res, 0) != pdTRUE)
                delete res;
        }

        delete req;
    }
}

// Yield the next free enrich slot to a leaderboard submit that is already due.
// Checked by every enrichment entry point below: the queue is depth 1 and one
// request is outstanding at a time, so without this a continuous enrichment
// stream simply never leaves a gap for the hourly submit (see the Update() note).
// Nothing is lost -- the deferred lookup is re-issued on the next sweep of the
// tracked set, one cycle later.
bool AircraftManager::EnrichDeferredForSubmit() const
{
#ifdef FEATURE_CLOUD_FEED
    return lbSubmitPending;
#else
    return false;
#endif
}

// RequestMetadata() and RequestRoute() are deleted with the producers they fed.
// Every detail lookup now goes through RequestCloudEnrich().

void AircraftManager::RequestPhoto(const String& icao24, const String& url, const String& authKey)
{
    if (EnrichDeferredForSubmit())
        return;
    EnrichRequest* req = new EnrichRequest{ EnrichKind::Photo, icao24, "", url };
    req->cloudKey = authKey; // "" for the BYO adsbdb thumbnail; the proxy key in cloud mode
    if (enqueueEnrich(enrichRequestQueue, req))
        enrichInFlight = true;
}

#ifdef FEATURE_CLOUD_FEED
void AircraftManager::RequestCloudEnrich(const String& icao24, const String& callsign,
                                         float acLat, float acLon,
                                         float acTrack, bool hasTrack)
{
    if (EnrichDeferredForSubmit())
        return;
    EnrichRequest* req = new EnrichRequest{};
    req->kind = EnrichKind::CloudEnrich;
    req->icao24 = icao24;
    req->callsign = callsign;
    req->cloudBase = cloudUrl;
    req->cloudKey = cloudKey;
    req->acLat = acLat;
    req->acLon = acLon;
    req->hasPos = true;
    req->acTrack = acTrack;
    req->hasTrack = hasTrack;
    if (enqueueEnrich(enrichRequestQueue, req))
        enrichInFlight = true;
}

void AircraftManager::ApplyEnrichment(TrackedAircraft& tracked, const CloudFeed::Enrichment& e,
                                      EnrichOutcome outcome)
{
    // Counted HERE rather than at the call sites: every path that settles an
    // enrichment goes through this function, so one increment cannot be missed
    // by a path that forgets to add its own.
    // WHY the card has nothing to show, decided here because this is the one
    // place every settled enrichment passes through. Derived from the PAYLOAD
    // as well as the outcome: a cache hit can carry an empty record, and that
    // is a failed lookup rather than a hit.
    if (outcome == EnrichOutcome::NonIcao) {
        tracked.absence = cardcopy::Absence::Relayed;
    } else if (e.typeCode.isEmpty() && e.typeName.isEmpty() &&
               e.operatorName.isEmpty() && e.registration.isEmpty()) {
        tracked.absence = cardcopy::Absence::NotFound;
    } else {
        tracked.absence = cardcopy::Absence::None;
    }
    switch (outcome) {
        case EnrichOutcome::Ok:      perf.enrichOk++;      break;
        case EnrichOutcome::Empty:   perf.enrichEmpty++;   break;
        case EnrichOutcome::NonIcao: perf.enrichNonIcao++; break;
        case EnrichOutcome::Cached:  perf.enrichCached++;  break;
    }
    tracked.metadataState = TrackedAircraft::MetadataState::Fetched;
    tracked.typeCode = e.typeCode;
    tracked.typeName = e.typeName;
    tracked.operatorName = e.operatorName;
    tracked.registration = e.registration;
    // Stock-photo join: when the proxy has a licensed image for this hex/type it
    // sends a relative path (`p`); make it absolute against the same cloud host
    // so the photo fetch rides the existing keep-alive connection (no new TLS
    // host). Empty `p` -> photo-less, as before (the card shows the silhouette).
    if (!e.photoPath.isEmpty()) {
        tracked.photoUrl = cloudUrl + e.photoPath;
        tracked.photoRepresentative = e.photoRepresentative;
    } else {
        tracked.photoUrl = "";
        tracked.photoRepresentative = false;
    }
    tracked.routeOrigin = e.routeOrigin;
    tracked.routeDest = e.routeDest;
    // Mark the route resolved for the CURRENT callsign (even when empty), so the
    // detail path doesn't keep asking; a callsign change re-queries as usual.
    String callsign = tracked.state.callsign;
    callsign.trim();
    tracked.routeCallsign = callsign;

    if (logbookEnabled) {
        const bool newType = logbook.NoteType(tracked.typeCode);
        const bool newOperator = logbook.NoteOperator(tracked.operatorName);
        // SEEN is recorded unconditionally; CLAIMABLE is a live question about the
        // type, asked again every time enrichment lands rather than latched at
        // first sighting. That is what lets a type seen months ago still be worth
        // tapping today, and what makes the badge disappear the instant it is
        // claimed on any aircraft of that type.
        tracked.claimable = !tracked.typeCode.isEmpty() && logbook.IsTypeClaimable(tracked.typeCode);
        // route endpoints feed the airports-seen lifelist; they are claimed as
        // riders when the card is opened, never on their own
        logbook.NoteAirport(tracked.routeOrigin);
        logbook.NoteAirport(tracked.routeDest);
        ConsiderAircraftOfDay(tracked, newType, newOperator);
        // Enrichment can land while the card is already open -- that is the
        // reveal-then-claim path, and it is the only one that works for a contact
        // tapped before its type was known.
        if (inDetail && selectedIcao == tracked.state.icao24)
            ClaimTappedAircraft(tracked);
    }
}

void AircraftManager::ConsiderAircraftOfDay(const TrackedAircraft& tracked, bool newType, bool newOperator)
{
    // Priority bands, widely separated so class always outranks the altitude
    // tiebreak within a band. Emergency > new type > military > new airline >
    // just-the-highest-flying, so on a quiet day something still shows.
    int score;
    String reason;
    if (tracked.emergency.on)                    { score = 5000; reason = "EMERGENCY"; }
    else if (newType)                            { score = 4000; reason = "New type"; }
    else if (alertMilitary && SpecialAircraft::IsMilitary(tracked.state.icao24))
                                                 { score = 3000; reason = "Military"; }
    else if (newOperator)                        { score = 2000; reason = "New airline"; }
    else                                         { score = 1000; reason = "Highest today"; }
    // Altitude tiebreak (0..~600 for 0..60 kft): decides within a band, and lets
    // the "Highest today" fallback actually track the highest contact.
    const int altFt = (int)lroundf(tracked.state.baroAltitude * METRES_TO_FEET);
    score += altFt / 100;

    if (score <= aotdScore) return;
    aotdScore = score;
    String cs = tracked.state.callsign; cs.trim();
    if (cs.isEmpty()) { cs = tracked.state.icao24; cs.toUpperCase(); }
    aotdCallsign = cs;
    aotdLabel = !tracked.typeName.isEmpty() ? tracked.typeName
              : !tracked.typeCode.isEmpty() ? tracked.typeCode
              : tracked.operatorName;
    aotdReason = reason;
}

bool AircraftManager::CloudShouldBackgroundEnrich(const TrackedAircraft& tracked) const
{
    switch (cloudCfg.enrich) {
        case CloudFeed::Config::Enrich::Off:
            return false;
        case CloudFeed::Config::Enrich::Watchlist: {
            // Only the fields available WITHOUT enrichment can gate here (hex +
            // callsign); registration/type watchlist entries still match once an
            // aircraft is enriched some other way (a tap, the LRU). Documented
            // limitation of the C3-default level -- the point is not to enrich
            // the whole sky on the tight board.
            if (watchlist.empty())
                return false;
            String callsign = tracked.state.callsign; callsign.trim(); callsign.toLowerCase();
            String icao = tracked.state.icao24; icao.toLowerCase();
            for (const String& w : watchlist) {
                if (!icao.isEmpty() && icao.startsWith(w))         return true;
                if (!callsign.isEmpty() && callsign.startsWith(w)) return true;
            }
            return false;
        }
        case CloudFeed::Config::Enrich::Full:
        default:
            // Full still respects metadataNeeded: no enrichment-consuming feature
            // on (no lookup fields, no watchlist, no logbook) means no traffic.
            return metadataNeeded;
    }
}
#endif // FEATURE_CLOUD_FEED

void AircraftManager::ConsumeEnrichResults()
{
    if (enrichResultQueue == nullptr)
        return;

    EnrichResult* res = nullptr;
    if (xQueueReceive(enrichResultQueue, &res, 0) != pdTRUE)
        return; // nothing ready

    enrichInFlight = false;
    perf.enrichReqs++;              // MEASUREMENT: the enrich half of `busy`
    perf.enrichBusyMs += res->busyMs;

    // The aircraft may have left range while the lookup was outstanding. Metadata
    // and route results target a map entry (gone -> nothing to apply); the photo is
    // keyed to photoIcao instead, since the sprite is shared, not per-entry.
    auto it = trackedAircraft.find(res->icao24);

    switch (res->kind) {
        // EnrichKind::Metadata handled the adsbdb metadata reply. Deleted with it --
        // CloudEnrich below carries the same fields from our own proxy.

#ifdef FEATURE_CLOUD_FEED
        case EnrichKind::CloudEnrich:
            if (it != trackedAircraft.end()) {
                TrackedAircraft& t = it->second;
                if (res->definitive) {
                    CloudFeed::Enrichment e;
                    e.registration = res->registration;
                    e.typeCode     = res->typeCode;
                    e.typeName     = res->typeName;
                    e.operatorName = res->operatorName;
                    e.routeOrigin  = res->routeOrigin;
                    e.routeDest    = res->routeDest;
                    e.photoPath          = res->photoPath;
                    e.photoRepresentative = res->photoRepresentative;
                    ApplyEnrichment(t, e, EnrichOutcome::Ok);
                    enrichCache.Insert(res->icao24, e); // re-taps after eviction stay instant
                } else if (t.enrichAttempts + 1 >= 3) {
                    // Three all-empty/failed answers: accept "unknown aircraft"
                    // rather than polling the proxy forever. (Empty responses are
                    // ambiguous between a warming cache and a truly unknown hex;
                    // by the third answer the proxy has long finished warming.)
                    ApplyEnrichment(t, CloudFeed::Enrichment{}, EnrichOutcome::Empty);
                } else {
                    t.enrichAttempts++;
                    t.metadataState = TrackedAircraft::MetadataState::NotFetched;
                    t.metadataRetryAfter = millis() + res->retryCooldownMs;
                }
            }
            break;
#endif

        case EnrichKind::Ntfy:
            // Nothing to apply: the POST already happened (and logged) on the
            // enrichment task; this result only clears the in-flight gate.
            break;

#ifdef FEATURE_CLOUD_FEED
        case EnrichKind::Leaderboard:
            // Adopt this device's standing for the Stats rank block. A failed
            // submit (lbOk false) keeps the previous standing until next hour.
            if (res->lbOk) {
                const int prevRank = lbRank;
                const bool hadStanding = lbHaveStanding;
                lbRank = res->lbRank;
                lbPoints = res->lbPoints;
                lbSeasonRank = res->lbSeasonRank;
                lbSeasonPoints = res->lbSeasonPoints;
                lbTotal = res->lbTotal;
                lbRarestType = res->lbRarestType;
                lbRarestPct = res->lbRarestPct;
                lbHaveStanding = true;
                // Rank-up toast: only after a standing already exists (so the first
                // rank never celebrates) and only on a genuine climb (rank is a
                // position, so lower is better).
                if (hadStanding && res->lbRank > 0 && prevRank > 0 && res->lbRank < prevRank) {
                    rankToastRank = res->lbRank;
                    rankToastDelta = prevRank - res->lbRank;
                    rankToastUntilMs = millis() + RANK_TOAST_MS;
                    Serial.printf("[leaderboard] rank up #%d -> #%d (+%d)\n",
                                  prevRank, res->lbRank, rankToastDelta);
                }
                PersistLeaderboardStanding();
                lbConsecutiveFails = 0;
                lbRetryBackoffMs = 0;
            } else {
                // ESCALATING BACKOFF. A submit that fails the same way every hour
                // is not self-correcting: the payload that overran the server is
                // the payload the next attempt sends, so a slow server wedged
                // submits permanently and the only symptom was a read timeout.
                // (Seen for real: a 40-type catch-up blew the 5 s read timeout
                // against a server doing two serial KV round trips per type, and
                // the backlog it needed to clear was what kept it failing.)
                //
                // Retrying HARDER cannot help, so retry LATER: 2 min doubling to
                // 60 min, with +-12.5 percent jitter so a fleet that hits a
                // server-side fault together does not resynchronise into a
                // thundering herd on every retry. The hourly schedule is
                // unchanged on success -- this only ever lengthens the gap after
                // a failure.
                if (lbConsecutiveFails < 255)
                    lbConsecutiveFails++;
                constexpr unsigned long LB_BACKOFF_BASE_MS = 2UL * 60UL * 1000UL;
                constexpr unsigned long LB_BACKOFF_MAX_MS  = 60UL * 60UL * 1000UL;
                unsigned long back = LB_BACKOFF_BASE_MS;
                for (uint8_t i = 1; i < lbConsecutiveFails && back < LB_BACKOFF_MAX_MS; ++i)
                    back <<= 1;
                if (back > LB_BACKOFF_MAX_MS) back = LB_BACKOFF_MAX_MS;
                const long jitter = (long)(back / 8) - (long)random(back / 4 + 1);
                lbRetryBackoffMs = (unsigned long)max(1000L, (long)back - jitter);
                // Distinct line: "failed" is a single event, this is a STATE, and
                // the two need to be separable when reading a long log.
                Serial.printf("[leaderboard] BACKOFF: %u consecutive failures, next attempt in %lu s\n",
                              (unsigned)lbConsecutiveFails, lbRetryBackoffMs / 1000UL);
            }
            break;
#endif

        // EnrichKind::Route handled the adsbdb route reply. Deleted with it -- the
        // proxy returns the route in the same response as the metadata.

        case EnrichKind::Photo:
            // decode here, on the loop, so the photo sprite is only ever touched by
            // one task. Only apply it if this photo is still wanted: ExitDetail()
            // clears photoIcao when the card closes, so a late-arriving result must
            // not paint the closed card's aeroplane into the sprite -- where the
            // next card would inherit it, since the sprite is now retained rather
            // than freed on PSRAM boards (see ExitDetail).
            if (photoIcao == res->icao24) {
                photoResolved = true; // this aircraft's photo attempt is done (decoded below, or not)
                if (res->photoFetched && res->photoBytes.length() > 0) {
                    if (photoSprite.getBuffer() == nullptr) {
                        // PSRAM boards keep the photo off the scarce internal heap (where WiFi/TLS
                        // and the JPEG decoder also live), so decoding a card doesn't fragment it.
                        // Depth must MATCH the backbuffer's (see main.cpp): a
                        // 16bpp photo pushed into an 8bpp backbuffer is quantized
                        // straight back to RGB332, so moving one without the other
                        // buys nothing and looks identical.
                        if constexpr (!variant::BANDED_RENDER) {
                            photoSprite.setPsram(true);
                            photoSprite.setColorDepth(16);
                        } else {
                            photoSprite.setColorDepth(8);
                        }
                        photoSprite.createSprite(PHOTO_W, PHOTO_H);
                    }
                    photoSprite.fillScreen(lgfx::color888(0, 0, 0));
                    // Plain top-left draw. A middle_center datum was tried here as
                    // "cheap insurance" for an unexpectedly small image and BROKE
                    // THE CORRECT CASE on hardware: with (x,y) at the sprite centre
                    // the image landed at (120,120) and only its top-left corner
                    // fell inside the sprite -- a mostly-blank card with a fragment
                    // in the bottom-right, while drawJpg still returned true and
                    // hasPhoto still read 1, so nothing logged a fault.
                    //
                    // The artifact is emitted at exactly this size, so there is
                    // nothing to centre; a mismatched one leaves black margins,
                    // which is obvious rather than silent. Insurance that can
                    // break the case it is insuring is not insurance.
                    photoReady = photoSprite.drawJpg((const uint8_t*)res->photoBytes.c_str(),
                                                     res->photoBytes.length(), 0, 0, PHOTO_W, PHOTO_H);
                    // A failed decode after a successful fetch must be LOUD: a progressive
                    // JPEG (undecodable by TJpgDec), a truncated body, or an HTML error page
                    // all land here, and silently showing the silhouette hides the bug
                    // (cost a bench hour on the cloud stock-photo bring-up).
                    if (!photoReady)
                        Serial.printf("[photo] %s: decode FAILED (bytes=%u head=%02x%02x)\n",
                                      res->icao24.c_str(), (unsigned)res->photoBytes.length(),
                                      res->photoBytes.length() > 0 ? (uint8_t)res->photoBytes[0] : 0,
                                      res->photoBytes.length() > 1 ? (uint8_t)res->photoBytes[1] : 0);
                }
            }
            break;
    }

    delete res;
}

AircraftManager::WatchClass AircraftManager::ClassifyWatchlist(const TrackedAircraft& tracked) const
{
    if (watchlist.empty())
        return WatchClass::None;

    String callsign = tracked.state.callsign; callsign.trim(); callsign.toLowerCase();
    String icao = tracked.state.icao24; icao.toLowerCase();
    String reg = tracked.registration; reg.toLowerCase();
    String type = tracked.typeCode; type.toLowerCase();

    // A specific-identity match (this exact aircraft) outranks a category (type)
    // match, so scan for identity across all entries first, then types.
    bool category = false;
    for (const String& w : watchlist) {
        if (callsign.startsWith(w) && !callsign.isEmpty()) return WatchClass::Specific;
        if (icao.startsWith(w) && !icao.isEmpty())         return WatchClass::Specific;
        if (reg.startsWith(w) && !reg.isEmpty())           return WatchClass::Specific;
        if (type.startsWith(w) && !type.isEmpty())         category = true;
    }
    return category ? WatchClass::Category : WatchClass::None;
}

float AircraftManager::CentreDistanceKm(const TrackedAircraft& tracked) const
{
    auto [aLat, aLon] = tracked.GetDisplayPosition();
    const float dLatKm = (aLat - (float)lat) * 111.0f;
    const float dLonKm = (aLon - (float)lon) * 111.0f * cosf(radians((float)lat));
    return sqrtf(dLatKm * dLatKm + dLonKm * dLonKm);
}

bool AircraftManager::IsOverhead(const TrackedAircraft& tracked) const
{
    if (tracked.state.onGround)
        return false;
    // The ghosts rule: no overhead claim from a picture too old to be true. Every claim -- the LOOK UP ring, the tone,
    // ntfy, MQTT's flag and its event -- comes through here, so the rule lives here once. (The auto card picks its own
    // way, CentreDistanceKm + autocard::Pick, so it carries the same check itself.)
    if (!PictureFreshForAlert(tracked))
        return false;
    return CentreDistanceKm(tracked) <= (float)overheadKm;
}

// THE AUTO CARD (#427). The rule is include/AutoCard.h (host-tested); this only gathers its inputs and acts on its
// answer. Called every frame from Update(), before the inDetail return.
void AircraftManager::UpdateAutoCard(unsigned long now)
{
    constexpr uint32_t AUTO_CARD_CHECK_MS = 500;   // the open check; the close check runs every frame

    if (autoCardOpen) {
        // A CARD CAN CLOSE BY A PATH THAT IS NOT ExitDetail (OpenFollowFromCard sets inDetail = false itself, on
        // purpose). The auto card ends with the card whatever closed it, and its gap starts then: without this, a
        // stale autoCardOpen would later time out the OWNER's next tapped card.
        if (!inDetail) {
            Serial.println("[autocard] ended: the card closed by another path");
            autoCardOpen = false;
            haveLastAutoCard = true;
            lastAutoCardEndMs = now;
            return;
        }
        // A TOUCH MAKES IT THE OWNER'S CARD (A7). Any touched sample after it opened (NoteTouch's mark, not the touch clock:
        // a settings save stamps that too). The logbook claim a tap would have made at open is made now; nothing here closes
        // it again.
        if (!autoCard.touched && autoCardGlass) {
            autoCard.touched = true;
            Serial.println("[autocard] touched: now the owner's card");
            auto sel = trackedAircraft.find(selectedIcao);
            if (sel != trackedAircraft.end())
                ClaimTappedAircraft(sel->second);
            return;
        }
        if (autoCard.touched)
            return;
        const bool present = trackedAircraft.find(selectedIcao) != trackedAircraft.end();
        if (autocard::ShouldClose(autoCard, (uint32_t)now, present)) {
            Serial.printf("[autocard] close: %s\n", present ? "dwell" : "contact gone");
            ExitDetail();
        }
        return;
    }

    if (inDetail)
        return;   // a card the owner opened: never ours
    if (autocard::Since((uint32_t)now, lastAutoCardCheckMs) < (int32_t)AUTO_CARD_CHECK_MS)
        return;
    lastAutoCardCheckMs = (uint32_t)now;
    if (screen == Screen::Connect)
        return;   // A14: never over the set-up screen
    if (visualAlertActive)
        return;   // A18: an emergency / military edge ring or flash comes first (docs/v17-overhead-card.md rule 5)

    autocard::Gate g{};
    const time_t utc = time(nullptr);
    g.enabled = autoCardEnabled;
    g.clockSynced = utc > 1600000000;   // the same "NTP has set the clock" test the dimming uses
    // The dimming's own night: solar night at the radar centre, the bench override applied the same way.
    g.night = nightoverride::Resolve(
        dimnight::IsNight(g.clockSynced, hasLocation, [&] { return isNightNow(lat, lon, utc); }));
    g.cardOpen = inDetail;
    g.menuOpen = resetMenu != ResetMenu::Closed;
    g.followOnScreen = screen == Screen::Follow;
#ifdef FEATURE_CLOUD_FEED
    g.cloudSource = useCloudSource;     // v21: no card on an own-receiver or OpenSky board (the owner, 2026-12-10)
#endif
    g.staleLine = StaleLineShows();     // ... nor while the STALE line shows
    g.nowMs = (uint32_t)now;
    g.lastTouchMs = (uint32_t)lastTouchActivityMs;
    g.haveLastCard = haveLastAutoCard;
    g.lastCardEndMs = lastAutoCardEndMs;

    // The photo it was loading has had its answer and is not there: none for this contact this session. The slot is freed, so
    // that a tap on it asks again.
    if (!autoCardLoading.isEmpty() && photoIcao == autoCardLoading && photoResolved && !photoReady) {
        auto failed = trackedAircraft.find(autoCardLoading);
        if (failed != trackedAircraft.end())
            failed->second.autoCardNoPhoto = true;
        Serial.println("[autocard] no photo: no card");
        photoIcao = "";
        photoResolved = false;
    }

    // One candidate per tracked contact, in map order, and every one of them: MAX_AIRCRAFT bounds one answer, not the map,
    // which also holds contacts that have left the feed and are kept for a while (75 at once, 2026-12-07). A list kept
    // between checks, as the radar's own records are; only the loop task comes here. 8 B each.
    // IN PSRAM, NEVER IN FAST MEMORY (the owner's 1.28 running sum, 2026-12-12): as a std::vector reserved at 2 x MAX_AIRCRAFT
    // it was 960 B, under ALWAYSINTERNAL's 4,096 B, so internal, and held for good: ~980 B off the 1.28's lowest free fast
    // memory. The block grows only when the map outgrows it; with no PSRAM block to be had, this check picks nothing.
    static autocard::Candidate* cand = nullptr;
    static size_t candCap = 0;
    if (trackedAircraft.size() > candCap) {
        const size_t cap = std::max(trackedAircraft.size(), (size_t)(2 * MAX_AIRCRAFT));
        void* grown = heap_caps_malloc(cap * sizeof(autocard::Candidate), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (grown == nullptr)
            return;
        if (cand != nullptr)
            heap_caps_free(cand);
        cand = (autocard::Candidate*)grown;
        candCap = cap;
    }
    int n = 0;
    int loading = -1;
    for (const auto& kv : trackedAircraft) {
        if (kv.first == autoCardLoading)
            loading = n;
        cand[n++] = {CentreDistanceKm(kv.second), kv.second.state.onGround, kv.second.autoCardFired,
                     !PictureFreshForAlert(kv.second), AutoCardPhoto(kv.first, kv.second)};
    }
    const autocard::Choice choice = autocard::Pick(g, cand, n, (float)overheadKm, loading);
    if (choice.index < 0) {
        autoCardLoading = "";
        return;
    }
    auto it = std::next(trackedAircraft.begin(), choice.index);   // the map has not changed since the loop above
    autoCardLoading = choice.open ? String() : it->first;
    if (choice.open)
        AutoOpenCard(it->second, it->first, now);
    else
        LoadDetails(it->first);   // the card's own lookups, one step a check; the screen stays as it is
}

// What the auto card may count on (AutoCard.h, Photo). Ready is the very test the card draws by, so a card that opens by itself
// shows its photo on its first frame. A library photo of the aircraft's TYPE counts: the card captions it.
autocard::Photo AircraftManager::AutoCardPhoto(const String& icao, const TrackedAircraft& tracked) const
{
    if (PhotoHeld(icao))
        return autocard::Photo::Ready;
    if (tracked.autoCardNoPhoto)
        return autocard::Photo::None;
    if (tracked.metadataState == TrackedAircraft::MetadataState::Fetched && tracked.photoUrl.isEmpty())
        return autocard::Photo::None;      // the details are here and name no photo
    if (tracked.metadataState == TrackedAircraft::MetadataState::NotFetched && millis() < tracked.metadataRetryAfter)
        return autocard::Photo::None;      // the lookup failed and is waiting; the next nearest gets its turn
    return autocard::Photo::Unknown;
}

// SILENT, AND NOT THE OWNER'S ACTION (A7): no logbook claim, no usage count, no tone, no ntfy, no MQTT, no NVS write.
// check_autocard_open.py (S1) reads this body and refuses any of them. It opens the card exactly as a tap does
// otherwise, so the card itself, its photo and its lookups are the tapped card's.
void AircraftManager::AutoOpenCard(TrackedAircraft& tracked, const String& icao, unsigned long now)
{
    tracked.autoCardFired = true;   // once per pass
    selectedIcao = icao;
    inDetail = true;
    detailPage = 0;
    autoCardOpen = true;
    autoCard = autocard::Open{(uint32_t)now, false};
    autoCardGlass = false;   // no touch on this card yet
    Serial.printf("[autocard] open d=%.1f km (within %.1f)\n", CentreDistanceKm(tracked), overheadKm);
}

bool AircraftManager::PictureFreshForAlert(const TrackedAircraft& tracked) const
{
#ifdef FEATURE_CLOUD_FEED
    // Cloud only: the one source whose pictures carry a snapshot time and pass through a cache. (a) the contact's
    // picture was no older than the limit WHEN IT ARRIVED (its age now would tie the check to the 60 s night poll);
    // (b) the board is not past its own Aging point, which is what covers an outage. DataAgeMs() >= STALE_AGING_MS is
    // CurrentStaleStage() >= Aging without that function's poll-cadence arithmetic, which a per-contact, per-frame
    // check does not need.
    if (useCloudSource)
        return pictureage::FreshForAlert(tracked.pictureLagMs, DataAgeMs() >= STALE_AGING_MS);
#endif
    (void)tracked;
    return true;
}

void AircraftManager::ProcessAlerts()
{
    if (ntfyTopic.isEmpty())
        return;
    const bool flyoverEnabled = !watchlist.empty() || alertMilitary;
    if (!flyoverEnabled && !alertOverhead && !alertEmergency)
        return;

    const unsigned long now = millis();
    if (now - lastNotifyCheck < 2000) // one blocking POST at a time, spaced out
        return;
    lastNotifyCheck = now;

    for (auto& [icao, tracked] : trackedAircraft) {
        if (tracked.state.onGround) continue;

        // emergency squawk -- highest priority, one-shot per tracking session.
        // Fires even for a contact already squawking when it entered range: an
        // active emergency is worth knowing about, unlike a stale backlog.
        if (alertEmergency && !tracked.emgNotified && tracked.emergency.on) {
            if (SendEmergencyNotification(tracked))
                tracked.emgNotified = true;
            return; // at most one notification per tick
        }

        // overhead "look up" alert -- one-shot per tracking session. The notified
        // flag is only set when the POST actually queued (the enrichment task's
        // depth-1 queue may be busy), so a deferred alert retries next tick
        // instead of being lost.
        if (alertOverhead && !tracked.overheadNotified && IsOverhead(tracked)) {
            if (SendOverheadNotification(tracked))
                tracked.overheadNotified = true;
            return; // at most one notification per tick
        }

        // watchlist / military flyover alert
        if (flyoverEnabled && !tracked.watchNotified) {
            const bool military = alertMilitary && SpecialAircraft::IsMilitary(tracked.state.icao24);
            if (military || MatchesWatchlist(tracked)) {
                if (SendFlyoverNotification(tracked, military))
                    tracked.watchNotified = true;
                return;
            }
        }
    }
}

// Queue an ntfy POST onto the enrichment task. The POST used to run right here on
// the loop -- a slow ntfy.sh or a cold TLS handshake stalled rendering for seconds
// and ate taps (the loop polls touch once per pass). False = queue busy, try later.
//
// EVERY RADAR ALERT PASSES HERE, SO THE EMPTY-ADDRESS CHECK IS HERE. ProcessAlerts has
// always returned on an empty address, but that only covers the alerts it raises: the
// follow alert is raised by HandleFollowTransition and didn't look, so a board whose
// owner had cleared the address still POSTed the followed flight to https://ntfy.sh/.
// ntfy.sh answers that with a 400 and publishes nothing, but the name had left the house.
bool AircraftManager::QueueNtfyPost(ntfypost::Kind kind, const String& title, const String& tags, const String& body)
{
    if (ntfyTopic.isEmpty())
        return false; // no address = send nothing
    if (enrichInFlight)
        return false; // one outstanding request at a time, shared with enrichment
    EnrichRequest* req = new EnrichRequest{};
    req->kind = EnrichKind::Ntfy;
    req->url = "https://ntfy.sh/" + ntfyTopic;
    req->ntfyKind = kind;
    req->ntfyTitle = title;
    req->ntfyTags = tags;
    req->ntfyBody = body;
    if (!enqueueEnrich(enrichRequestQueue, req))
        return false;
    enrichInFlight = true;
    return true;
}

#ifdef FEATURE_CLOUD_FEED
// Queue the hourly leaderboard submission onto the enrichment task (off-loop,
// like ntfy). Builds the JSON body from the logbook tallies + the salted device
// id + the opted-in spotter name.
//
// WHAT CHANGED IN v4 AND WHY IT IS AN ADDITION, NOT AN EDIT. `counts` still means
// SEEN and keeps its old meaning exactly. The scoring list is the NEW field
// `claimedTypes`. Silently redefining the old `typeCodes` to mean "claimed"
// instead would have been far worse than a schema break: a device still running
// v3 firmware would keep submitting its SEEN list into a field the server now
// scores as claimed, handing every un-updated unit the exact antenna advantage
// this rework exists to remove -- invisibly, and in their favour. The server
// instead treats a submission with no `claimedTypes` as legacy and does not rank
// it, which fails in the direction that cannot be gamed.
//
// `typeCodes` (the seen list) is no longer sent at all. Rarity is computed over
// claims now, so it had no remaining purpose -- and it was the largest thing the
// device disclosed. Airlines/countries/airports stay counts-only, as before,
// because those lists would fingerprint the user's location.
// Mirror the current standing into NVS so the config page's Collection tab can
// show it. The page is served by the ASYNC WEB TASK, which cannot read these
// members -- they live on the loop task and are mutated there. NVS is the
// existing, already-serialized channel between the two, and it is the same one
// every other config value crosses.
//
// One compact record instead of five keys: it is written together, read
// together, and is meaningless in pieces. Hourly at most, so flash wear is not a
// consideration (the logbook rewrites several KB every ten minutes by design).
void AircraftManager::PersistLeaderboardStanding()
{
    Preferences p;
    if (!p.begin("config", false))
        return; // not fatal: the tab falls back to "no standing yet"
    p.putString("lb-standing", String(lbRank) + "/" + String(lbTotal) + "/" + String(lbPoints) +
                               "/" + String(lbSeasonRank) + "/" + String(lbSeasonPoints));
    p.end();
}

bool AircraftManager::QueueLeaderboardSubmit()
{
    if (enrichInFlight || cloudUrl.isEmpty() || !logbook.WholeInMemory())
        return false;

    JsonDocument doc;
    doc["id"] = DeviceIdentity::LeaderboardId();
    doc["name"] = lbName;
    doc["radiusKm"] = (int)lround(rangeKmCfg);
    JsonObject counts = doc["counts"].to<JsonObject>();
    counts["types"]     = (uint32_t)logbook.TypeCount();
    counts["airlines"]  = (uint32_t)logbook.OperatorCount();
    counts["countries"] = (uint32_t)logbook.CountryCount();
    counts["airports"]  = (uint32_t)logbook.AirportCount();
    JsonObject claimed = doc["claimed"].to<JsonObject>();
    claimed["types"]     = (uint32_t)logbook.ClaimedTypeCount();
    claimed["airlines"]  = (uint32_t)logbook.ClaimedOperatorCount();
    claimed["countries"] = (uint32_t)logbook.ClaimedCountryCount();
    claimed["airports"]  = (uint32_t)logbook.ClaimedAirportCount();
    JsonArray types = doc["claimedTypes"].to<JsonArray>();
    for (const auto& kv : logbook.Types())
        if (kv.second.claimDay != 0)
            types.add(kv.first.c_str());

    EnrichRequest* req = new EnrichRequest{};
    req->kind = EnrichKind::Leaderboard;
    req->url = CloudFeed::LeaderboardUrl(cloudUrl);
    req->cloudKey = cloudKey;
    serializeJson(doc, req->lbBody);

    if (!enqueueEnrich(enrichRequestQueue, req))
        return false;
    enrichInFlight = true;
    return true;
}
#endif

bool AircraftManager::SendFlyoverNotification(const TrackedAircraft& tracked, bool military)
{
    String callsign = tracked.state.callsign;
    callsign.trim();
    if (callsign.isEmpty()) { callsign = tracked.state.icao24; callsign.toUpperCase(); }

    String body = military ? "MILITARY " + callsign : callsign;
    if (!tracked.typeCode.isEmpty())     body += " (" + tracked.typeCode + ")";
    if (!tracked.operatorName.isEmpty()) body += " " + tracked.operatorName;
    body += " at " + String(lroundf(tracked.state.baroAltitude * METRES_TO_FEET)) + " ft";

    return QueueNtfyPost(military ? ntfypost::Kind::MilitaryFlyover : ntfypost::Kind::Flyover,
                         military ? "Blipscope military flyover" : "Blipscope flyover",
                         military ? "rotating_light" : "airplane", body);
}

bool AircraftManager::SendOverheadNotification(const TrackedAircraft& tracked)
{
    String callsign = tracked.state.callsign;
    callsign.trim();
    if (callsign.isEmpty()) { callsign = tracked.state.icao24; callsign.toUpperCase(); }

    String body = callsign + " passing overhead";
    if (!tracked.typeCode.isEmpty()) body += " (" + tracked.typeCode + ")";
    body += " at " + String(lroundf(tracked.state.baroAltitude * METRES_TO_FEET)) + " ft";

    return QueueNtfyPost(ntfypost::Kind::Overhead, "Blipscope overhead - look up!", "eyes", body);
}

bool AircraftManager::SendEmergencyNotification(const TrackedAircraft& tracked)
{
    String callsign = tracked.state.callsign;
    callsign.trim();
    if (callsign.isEmpty()) { callsign = tracked.state.icao24; callsign.toUpperCase(); }

    const uint8_t kind = tracked.emergency.kind;   // the kept kind: the newest answer may carry no code
    const char* descriptor = "general emergency";
    if (kind == emergencycode::Hijack)     descriptor = "unlawful interference (hijack)";
    else if (kind == emergencycode::Radio) descriptor = "radio failure (NORDO)";

    String body = callsign + " squawking " + emergencycode::CodeText(kind) + " - " + descriptor;
    if (!tracked.typeCode.isEmpty())     body += " (" + tracked.typeCode + ")";
    if (!tracked.operatorName.isEmpty()) body += " " + tracked.operatorName;
    body += " at " + String(lroundf(tracked.state.baroAltitude * METRES_TO_FEET)) + " ft";

    return QueueNtfyPost(ntfypost::Kind::Emergency, "Blipscope EMERGENCY squawk", "sos", body);
}

// Follow Mode alerts (§14 toggles, §6 copy).
//
// =============================================================================
// THIS IS THE ONE PLACE THE FOLLOW TARGET IS ALLOWED TO LEAVE THE DEVICE
//
// §17: the follow target must never leave the device *except in the ntfy
// notification body*, which is the one channel the owner explicitly opted into
// by naming an aircraft (C3). A tail number tied to a named person is a
// different class of data from a type code -- it must not appear in the
// leaderboard submission, the enrollment payload, any feed or enrich request,
// the OTA telemetry headers, or serial output.
//
// So this function exists on purpose and is the exception, not an oversight.
// Everything else that builds an outbound body must be free of it, and the §17
// test is what will assert that rather than a comment like this one.
//
// The words come from FollowState.h, not from here, because §6 is the product:
// "A hobbyist radar with a coverage gap is a shrug. A device someone's spouse is
// watching that goes dark mid-Atlantic is frightening."
bool AircraftManager::SendFollowAlert(follow::State was, follow::State now)
{
    (void)was;
    if (followTarget.isEmpty())
        return false;

    // §15's asymmetry: a missed lost-alert costs mild worry and an unwanted one
    // costs panic, so SIGNAL LOST is screen-only unless it was asked for.
    switch (now) {
        case follow::State::Airborne:     if (!followAlertUp)   return false; break;
        case follow::State::Landed:       if (!followAlertDown) return false; break;
        case follow::State::SignalLost:   if (!followAlertLost) return false; break;
        // APPROACH_LOST rides the LANDED toggle rather than the LOST one. It is
        // the probably-landed case (§6) -- somebody who asked to hear about
        // landings wants this, and somebody who deliberately declined the
        // alarming alert must not receive it under a different name.
        case follow::State::ApproachLost: if (!followAlertDown) return false; break;
        default: return false;
    }

    // Uppercase, so the phone shows what the customer typed rather than the
    // lowercased form the matcher uses.
    String who = followTarget; who.toUpperCase();
    char title[96];
    if (!follow::AlertTitle(now, who.c_str(), title, sizeof(title))) {
        // SIGNAL LOST has no title in FollowState.h because it is screen-only by
        // default. Reaching here means the owner opted in, so it gets one --
        // built here rather than there, so the pure module keeps stating the
        // DEFAULT policy and this states the opt-in.
        if (now != follow::State::SignalLost)
            return false;
        snprintf(title, sizeof(title), "%s - signal lost", who.c_str());
    }

    // The body names the mechanism (§6 principle 1). "No receivers here" is
    // calming because it explains; "signal lost" alone is not.
    String body;
    const follow::Fix& f = followMachine.LastFix();
    char clock[8] = "";
    {
        const time_t utc = time(nullptr);
        if (utc > 1600000000) {
            const time_t local = utc + utcOffsetSec;
            struct tm t; gmtime_r(&local, &t);
            snprintf(clock, sizeof(clock), "%02d:%02d", t.tm_hour, t.tm_min);
        }
    }
    switch (now) {
        case follow::State::Airborne:
            body = clock[0] ? ("Off at " + String(clock) + ".") : String("Airborne.");
            break;
        case follow::State::Landed:
            body = clock[0] ? ("Landed " + String(clock) + ".") : String("Down.");
            if (followStats.DurationSec() >= 60) {
                const uint32_t m = followStats.DurationSec() / 60;
                body += " " + (m >= 60 ? String(m / 60) + " h " + String(m % 60) + " m"
                                       : String(m) + " m") + " in the air.";
            }
            break;
        case follow::State::ApproachLost:
            body = "Signal lost";
            if (followHome.elevationKnown)
                body += " at " + String((int)lroundf(follow::AglFt(f, followHome))) + " ft";
            body += " over the field";
            if (clock[0]) body += ", " + String(clock);
            body += ". Coverage near the ground is patchy, so this usually means landed.";
            break;
        case follow::State::SignalLost:
            body = "Last seen";
            if (clock[0]) body += " " + String(clock);
            body += " at " + String((int)lroundf(follow::AltitudeMslFt(f))) + " ft MSL. "
                    // The same sentence as follow::Explanation(SignalLost),
                    // written out a second time. The pronoun fix had to be made
                    // in both places and the ELF grep is what found this one --
                    // the source edit looked unique because it WAS unique in
                    // that file. Worth folding into one string when the ntfy
                    // bodies are next touched.
                    "Out of receiver range, not off the radar.";
            break;
        default:
            return false;
    }

    const char* tag = (now == follow::State::Airborne) ? "airplane"
                    : (now == follow::State::Landed)   ? "checkered_flag"
                                                       : "grey_question";
    const ntfypost::Kind kind = (now == follow::State::Airborne)     ? ntfypost::Kind::FollowTakeoff
                              : (now == follow::State::Landed)       ? ntfypost::Kind::FollowLanding
                              : (now == follow::State::ApproachLost) ? ntfypost::Kind::FollowApproachLost
                                                                     : ntfypost::Kind::FollowSignalLost;
    return QueueNtfyPost(kind, String(title), tag, body);
}

void AircraftManager::PublishMqttState()
{
    if (!mqtt.Connected())
        return;

    int count = 0;
    String highIcao, fastIcao, nearIcao, milIcao, ovhIcao;
    float maxAlt = -1e30f, maxVel = -1e30f, minD2 = 1e30f;
    bool anyMil = false, anyOvh = false;
    const bool overheadActive = showOverhead || alertOverhead;
    const float clat = cosf(radians((float)lat)); // scale longitude delta (see IsOverhead)

    for (auto& [icao, t] : trackedAircraft) {
        if (t.state.onGround) continue;
        ++count;
        if (t.state.baroAltitude > maxAlt) { maxAlt = t.state.baroAltitude; highIcao = icao; }
        if (t.state.velocity > maxVel)     { maxVel = t.state.velocity; fastIcao = icao; }
        auto [la, lo] = t.GetDisplayPosition();
        const float dLa = la - (float)lat, dLo = (lo - (float)lon) * clat;
        const float d2 = dLa * dLa + dLo * dLo;
        if (d2 < minD2) { minD2 = d2; nearIcao = icao; }
        if (SpecialAircraft::IsMilitary(t.state.icao24)) { anyMil = true; if (milIcao.isEmpty()) milIcao = icao; }
        if (overheadActive && IsOverhead(t))             { anyOvh = true; if (ovhIcao.isEmpty()) ovhIcao = icao; }
    }

    auto callsignOf = [&](const String& icao) -> String {
        auto it = trackedAircraft.find(icao);
        if (it == trackedAircraft.end()) return "";
        String cs = it->second.state.callsign; cs.trim();
        if (cs.isEmpty()) { cs = icao; cs.toUpperCase(); }
        return cs;
    };

    JsonDocument doc;
    doc["count"] = count;
    doc["military"] = anyMil;
    doc["overhead"] = anyOvh;

    if (count > 0) {
        auto it = trackedAircraft.find(nearIcao);
        if (it != trackedAircraft.end()) {
            const TrackedAircraft& n = it->second;
            auto [aLat, aLon] = n.GetDisplayPosition();
            const float dLatKm = (aLat - (float)lat) * 111.0f;
            const float dLonKm = (aLon - (float)lon) * 111.0f * cosf(radians((float)lat));
            float bearing = degrees(atan2f(dLonKm, dLatKm));
            if (bearing < 0.0f) bearing += 360.0f;

            JsonObject nearest = doc["nearest"].to<JsonObject>();
            nearest["callsign"] = callsignOf(nearIcao);
            nearest["type"] = n.typeCode;
            nearest["registration"] = n.registration;
            nearest["operator"] = n.operatorName;
            nearest["dist_km"] = roundf(sqrtf(minD2) * 111.0f * 10.0f) / 10.0f;
            nearest["alt_m"] = (int)lroundf(n.state.baroAltitude);
            nearest["speed_ms"] = (int)lroundf(n.state.velocity);
            nearest["bearing"] = (int)lroundf(bearing);
        }
        doc["highest_callsign"] = callsignOf(highIcao);
        doc["highest_alt_m"] = (int)lroundf(maxAlt);
        doc["fastest_callsign"] = callsignOf(fastIcao);
        doc["fastest_speed_ms"] = (int)lroundf(maxVel);
    }
    if (anyMil) doc["military_callsign"] = callsignOf(milIcao);
    if (anyOvh) doc["overhead_callsign"] = callsignOf(ovhIcao);

    String payload;
    serializeJson(doc, payload);
    mqtt.Publish(mqttBase + "/summary", payload, true);
}

void AircraftManager::PublishMqttDiscovery()
{
    const String id = DeviceIdentity::Name(); // e.g. "Blipscope-A1B2C3"
    String uid = id;
    uid.toLowerCase();
    const String summaryTopic = mqttBase + "/summary";
    const String statusTopic = mqttBase + "/status";

    // common fields shared by every entity: state/availability topics, unique id,
    // and the parent device so HA groups them under one "Blipscope" device.
    auto base = [&](JsonDocument& doc, const char* name, const String& key) {
        doc["name"] = name;
        doc["state_topic"] = summaryTopic;
        doc["availability_topic"] = statusTopic;
        doc["unique_id"] = uid + "_" + key;
        JsonObject dev = doc["device"].to<JsonObject>();
        dev["identifiers"].to<JsonArray>().add(uid);
        dev["name"] = id;
        dev["manufacturer"] = "Valar Systems";
        dev["model"] = "Blipscope";
    };
    auto send = [&](const char* component, const String& key, JsonDocument& doc) {
        String payload;
        serializeJson(doc, payload);
        mqtt.Publish(String("homeassistant/") + component + "/" + uid + "_" + key + "/config", payload, true);
    };

    {
        JsonDocument d; base(d, "Aircraft in range", "count");
        d["value_template"] = "{{ value_json.count }}";
        d["unit_of_measurement"] = "aircraft";
        d["icon"] = "mdi:airplane";
        send("sensor", "count", d);
    }
    {
        JsonDocument d; base(d, "Nearest aircraft", "nearest");
        d["value_template"] = "{{ value_json.nearest.callsign if value_json.nearest is defined else 'none' }}";
        d["json_attributes_topic"] = summaryTopic;
        d["json_attributes_template"] = "{{ value_json.nearest | tojson }}";
        d["icon"] = "mdi:airplane-search";
        send("sensor", "nearest", d);
    }
    {
        JsonDocument d; base(d, "Aircraft overhead", "overhead");
        d["value_template"] = "{{ 'ON' if value_json.overhead else 'OFF' }}";
        d["payload_on"] = "ON";
        d["payload_off"] = "OFF";
        d["device_class"] = "occupancy";
        send("binary_sensor", "overhead", d);
    }
    {
        JsonDocument d; base(d, "Military aircraft in range", "military");
        d["value_template"] = "{{ 'ON' if value_json.military else 'OFF' }}";
        d["payload_on"] = "ON";
        d["payload_off"] = "OFF";
        d["icon"] = "mdi:shield-airplane";
        send("binary_sensor", "military", d);
    }

    // Device triggers: HA-native automation triggers that fire on the moment a
    // contact of each class first appears (see PublishMqttEvents). Unlike the
    // binary sensors above, an automation on these fires per-appearance, with
    // the aircraft's details attached -- the "events, not state" ask. All match
    // one shared event topic, discriminated by value_json.event.
    const String eventTopic = mqttBase + "/event";
    auto trigger = [&](const char* subtype, const char* eventName) {
        JsonDocument d;
        d["automation_type"] = "trigger";
        d["type"] = "aircraft_alert";
        d["subtype"] = subtype;
        d["topic"] = eventTopic;
        d["value_template"] = "{{ value_json.event }}";
        d["payload"] = eventName;
        JsonObject dev = d["device"].to<JsonObject>();
        dev["identifiers"].to<JsonArray>().add(uid);
        dev["name"] = id;
        dev["manufacturer"] = "Valar Systems";
        dev["model"] = "Blipscope";
        String payload;
        serializeJson(d, payload);
        mqtt.Publish(String("homeassistant/device_automation/") + uid + "_ev_" + eventName + "/config", payload, true);
    };
    trigger("Watchlist aircraft appeared", "watchlist");
    trigger("Emergency squawk appeared", "emergency");
    trigger("Military aircraft appeared", "military");
    trigger("Aircraft overhead", "overhead");

    Serial.printf("[mqtt] published HA discovery for %s\n", uid.c_str());
}

void AircraftManager::PublishMqttEvents()
{
    // One-shot per contact per class: HA automations fire on appearance, not on
    // every poll. Independent of the ntfy alert toggles -- an MQTT-only user
    // still gets events. Non-retained (an event is a moment, not a state).
    const String eventTopic = mqttBase + "/event";
    auto fire = [&](TrackedAircraft& t, uint8_t bit, const char* eventName) {
        if (t.mqttEventFlags & (1 << bit)) return;
        t.mqttEventFlags |= (1 << bit);
        JsonDocument d;
        d["event"] = eventName;
        String cs = t.state.callsign; cs.trim();
        if (cs.isEmpty()) { cs = t.state.icao24; cs.toUpperCase(); }
        d["callsign"] = cs;
        d["hex"] = t.state.icao24;
        if (!t.typeCode.isEmpty())     d["type"] = t.typeCode;
        if (!t.operatorName.isEmpty()) d["operator"] = t.operatorName;
        d["alt_ft"] = (int)lroundf(t.state.baroAltitude * METRES_TO_FEET);
        String payload;
        serializeJson(d, payload);
        mqtt.Publish(eventTopic, payload, false);
    };

    for (auto& [icao, tracked] : trackedAircraft) {
        if (tracked.state.onGround) continue;
        if (tracked.emergency.on)
            fire(tracked, 1, "emergency");
        if (alertMilitary && SpecialAircraft::IsMilitary(tracked.state.icao24))
            fire(tracked, 2, "military");
        if (MatchesWatchlist(tracked))
            fire(tracked, 0, "watchlist");
        if (IsOverhead(tracked))
            fire(tracked, 3, "overhead");
    }
}

void AircraftManager::DrawAircraftSilhouette(BandCanvas& g, int cx, int cy, const TrackedAircraft& tracked) const
{
    // Dim, so it reads as a placeholder rather than data. Same vector language as the radar
    // markers, varied by emitter category like DrawAircraftTriangle.
    const uint32_t col = lgfx::color888(0, 115, 0);
    const int cat = tracked.state.category;

    if (cat == 8) { // rotorcraft: cabin + crossed main rotor + tail boom & rotor
        g.drawLine(cx - 38, cy - 20, cx + 38, cy + 8, col);
        g.drawLine(cx - 38, cy + 8, cx + 38, cy - 20, col);
        g.fillRect(cx - 2, cy - 6, 4, 46, col);   // tail boom
        g.fillRect(cx - 12, cy + 36, 24, 3, col); // tail rotor
        g.fillCircle(cx, cy - 8, 9, col);         // cabin
        return;
    }
    if (cat == 10) { // lighter-than-air: envelope + gondola
        g.fillCircle(cx, cy - 6, 28, col);
        g.fillTriangle(cx - 9, cy + 14, cx + 9, cy + 14, cx, cy + 30, col);
        return;
    }

    // fixed-wing airliner, viewed top-down, nose up
    g.fillTriangle(cx, cy - 44, cx - 5, cy - 30, cx + 5, cy - 30, col);      // nose
    g.fillRoundRect(cx - 5, cy - 34, 10, 74, 5, col);                        // fuselage
    g.fillTriangle(cx - 4, cy - 12, cx - 50, cy + 14, cx - 4, cy + 12, col); // left wing (swept)
    g.fillTriangle(cx + 4, cy - 12, cx + 50, cy + 14, cx + 4, cy + 12, col); // right wing
    g.fillTriangle(cx - 4, cy + 26, cx - 22, cy + 38, cx - 4, cy + 36, col); // left tailplane
    g.fillTriangle(cx + 4, cy + 26, cx + 22, cy + 38, cx + 4, cy + 36, col); // right tailplane
}

// WHICH FOLLOW FACE THIS CARD OPENS ONTO -- one glyph, no text row.
//
// A globe when both endpoints place, an arrow when they do not. The point is
// not decoration: the owner opens Follow from here and lands on a picture that
// was chosen for them, so the card showing WHICH picture makes the choice
// legible before it happens instead of surprising after.
//
// DECIDED BY follow::FaceForRoute, THE SAME FUNCTION DrawFollow ROUTES ON, from
// the same three inputs. Not a similar test -- the same one. A preview computed
// from its own reading of the route is a second implementation of the routing
// rule, and the first time the two disagree the glyph is a lie told confidently
// on the screen the owner is looking at when they decide whether to open it.
// Arc and Local both take the arrow: the distinction the glyph draws is exactly
// the one FaceForRoute makes first, "can this route be PLACED".
//
// NO GLYPH WHEN THERE IS NOTHING TO OPEN. A contact with neither a route nor a
// home to draw it around has no face at all, and the entry gesture DECLINES it
// (follow::OutcomeForSwipe). Previewing a face there would promise something
// the device then refuses to give -- so this asks the gesture's own predicate,
// with the same `hasLocation` the swipe path reads, rather than a lookalike.
void AircraftManager::DrawFollowFaceGlyph(BandCanvas& backbuffer, const TrackedAircraft& tracked)
{
    const bool haveRoute = !tracked.routeOrigin.isEmpty() && !tracked.routeDest.isEmpty();
    if (follow::OutcomeForSwipe(haveRoute, hasLocation) == follow::SwipeOutcome::Decline) {
        // NOT DRAWN MEANS NOT TAPPABLE. Retiring the box here rather than only
        // in ExitDetail is what keeps the two in step: this runs on every frame
        // the card is up, so the target is re-armed or withdrawn on the same
        // pass that decides whether the mark exists at all.
        followGlyphX0 = followGlyphY0 = followGlyphX1 = followGlyphY1 = -1;
        return;
    }

    const follow::Endpoint o = follow::LookupAirport(tracked.routeOrigin.c_str());
    const follow::Endpoint d = follow::LookupAirport(tracked.routeDest.c_str());
    const bool globe = (follow::FaceForRoute(haveRoute, o.known, d.known) == follow::Face::Globe);

    const float k = (float)SCREEN_SIZE / 240.0f;
    const auto Si = [k](float v) { return (int)lroundf(v * k); };

    // THE CARD'S OWN AFFORDANCE GREEN, PER PAGE, rather than a colour of its
    // own. It was the follow track's cyan, which is correct on the radar -- where
    // it distinguishes the followed contact from everything else -- and wrong
    // here, where the job is the opposite: to look like one of the card's parts.
    // The full-bleed page hints in (0,150,0) and the data page in (0,110,0), so
    // it takes whichever page it is on.
    const bool onPhotoPage =
        photoReady && photoIcao == selectedIcao &&
        photoSprite.getBuffer() != nullptr && detailPage == 0;
    const uint32_t ink = onPhotoPage ? lgfx::color888(0, 150, 0)
                                     : lgfx::color888(0, 110, 0);

    // TOP-LEFT, and the position is the constrained part rather than the art.
    // Both card layouts centre their text, and the bottom of the disc is fully
    // spoken for -- FULLBLEED_TITLE_Y and FULLBLEED_HINT_Y on the photo page,
    // the two gesture hints on the data page. Left of centre and high is the
    // one region free on BOTH, and it still sits inside the round panel: the
    // far corner of the plate is 111 px from centre on a 240, inside the 119 px
    // the bezel leaves.
    // QUIET, AND MADE OF THE SAME MATERIAL AS THE CARD.
    //
    // It read as a foreign object for three reasons and every one of them was
    // finish rather than placement: a colour nothing else on the device uses, an
    // opaque bordered plate on a card whose every other element floats on the
    // background, and a solid fill among thin pixel-font strokes. So: no plate,
    // the card's green, outlined at the type's own weight, and scaled to a text
    // row instead of to a badge.
    //
    // r = 5 makes it 10 px across against an 8 px font -- the same size class as
    // a line of text, which is what "aligned to the text block" has to mean for
    // something that is not itself text. Its vertical CENTRE is the title row's
    // vertical centre (36..52 at size 2), so on the data page it sits ON the
    // title's optical line rather than near it.
    //
    // NO PLATE, AND THAT HAS A COST WORTH NAMING. On the full-bleed page this
    // now strokes straight onto the photograph, so a bright sky behind it will
    // fight a dark green outline. The plate is precisely what made it look
    // bolted on, so if it washes out the answer is a brighter green or a
    // hairline shadow -- not the box back.
    // CENTRE-BOTTOM, WITH A WORD, because a small mark in a corner is not read
    // as a control. Tucked top-left it was competing with the callsign for the
    // one region of the card that is free, which is also what forced the tap
    // target down to 30 px wide -- any wider and it stole taps meant for the
    // title. Centred in the lower third, both problems go away at once: nothing
    // else is centred there, so the glyph can have a label AND a target a finger
    // actually hits.
    //
    // Sits above the existing footer rows (SCREEN_SIZE-46 and -34) rather than
    // among them: those are STATEMENTS about gestures, and this is the gesture.
    const int r  = Si(5.0f);
    const int gy = Si(178.0f);
    backbuffer.setTextSize(1);
    const String glyphLabel = "follow";
    const int labelW = (int)backbuffer.textWidth(glyphLabel);
    const int gapPx  = Si(5.0f);
    const int groupW = 2 * r + gapPx + labelW;
    const int gx     = SCREEN_SIZE_DIV_2 - groupW / 2 + r;   // glyph centre

    if (globe) {
        // A circle, an equator, and a meridian bowed either side of centre.
        // Four segments rather than an ellipse because BandCanvas has no
        // drawEllipse, and at this size the bow is what separates a globe from
        // a crosshair.
        const int m = r / 2;
        backbuffer.drawCircle(gx, gy, r, ink);
        backbuffer.drawLine(gx - r, gy, gx + r, gy, ink);
        backbuffer.drawLine(gx, gy - r, gx - m, gy, ink);
        backbuffer.drawLine(gx - m, gy, gx, gy + r, ink);
        backbuffer.drawLine(gx, gy - r, gx + m, gy, ink);
        backbuffer.drawLine(gx + m, gy, gx, gy + r, ink);
    } else {
        // A shaft with a head: the same ray-and-dart the local face draws from
        // home, so the symbol previewing that face looks like that face.
        //
        // STROKED, NOT FILLED. BandCanvas has no drawTriangle, so the head is
        // three lines -- which is the point rather than a workaround: a filled
        // wedge at this size is a blob beside one-pixel type, and an outline is
        // the same weight as everything around it.
        const int hw = (r * 3) / 5, hy = gy - r / 4;
        backbuffer.drawLine(gx, gy + r, gx, hy, ink);
        backbuffer.drawLine(gx, gy - r, gx - hw, hy, ink);
        backbuffer.drawLine(gx, gy - r, gx + hw, hy, ink);
        backbuffer.drawLine(gx - hw, hy, gx + hw, hy, ink);
    }

    // The word, on the glyph's optical centre line.
    {
        const int lh = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;
        backbuffer.setTextColor(ink);
        backbuffer.drawString(glyphLabel, gx + r + gapPx, gy - lh / 2);
    }

    // ---- the tap target ------------------------------------------------------
    //
    // WIDER THAN THE MARK, AND IT CAN AFFORD TO BE NOW. In the corner this had
    // to be 30 px wide or it stole taps from the callsign; centred in the lower
    // third there is nothing to steal from, so the target is the whole group
    // plus a generous margin -- about 88 x 30 on a 240.
    //
    // Bounded ABOVE the footer rows (SCREEN_SIZE-46) so "swipe up: pin" and
    // "tap: back" keep meaning what they say, and below the flowed telemetry,
    // which is capped for this reason where hardBottomY is set.
    //
    // Built from the same gx/gy/groupW the drawing used, so the target cannot
    // drift from the mark.
    followGlyphX0 = SCREEN_SIZE_DIV_2 - groupW / 2 - Si(14.0f);
    followGlyphX1 = SCREEN_SIZE_DIV_2 + groupW / 2 + Si(14.0f);
    followGlyphY0 = gy - Si(14.0f);
    followGlyphY1 = gy + Si(16.0f);
}

// The ONE way into Follow from a card. Both the glyph tap and the swipe-down
// alias call this; neither carries its own copy of the decline rule or of the
// "inDetail = false, but not ExitDetail" subtlety below.
bool AircraftManager::OpenFollowFromCard()
{
    auto sel = trackedAircraft.find(selectedIcao);
    if (sel == trackedAircraft.end())
        return false;   // the contact left the feed: let the caller fall through

    const bool haveRoute = !sel->second.routeOrigin.isEmpty() &&
                           !sel->second.routeDest.isEmpty();
    // No route AND no location: no face can be drawn. `hasLocation` rather than
    // followHome.positionKnown deliberately -- they hold the same fact, but this
    // is the one DrawNoLocation reads, and a decline that disagreed with the
    // radar about whether the device knows where it is would be worse than
    // either answer.
    if (follow::OutcomeForSwipe(haveRoute, hasLocation) ==
        follow::SwipeOutcome::Decline) {
        followDeclineUntilMs = millis() + FOLLOW_DECLINE_MS;
        Serial.println("[follow] entry declined: no route and no location; "
                       "nothing to draw");
        ExitDetail();
        return true;
    }
    SetSessionFollow(sel->second);
    inDetail = false;   // NOT ExitDetail(): SetSessionFollow already chose the
                        // screen, and ExitDetail would undo it.
    return true;
}

void AircraftManager::DrawDetailCard(BandCanvas& backbuffer, const TrackedAircraft& tracked)
{
#ifdef CARD_BENCH
    // M7, FT's control: a planted delay INSIDE the card's draw path (`Z <us>`; 0 = none). Bench images only.
    if (g_cardBenchDelayUs > 0)
        delayMicroseconds(g_cardBenchDelayUs);
#endif
    const Aircraft& s = tracked.state;
    constexpr int cx = SCREEN_SIZE_DIV_2;

    // EVERY ROW ON THIS CARD GOES THROUGH THE DISC, and it did not until now.
    //
    // discgeom::ChordWidthPx has existed for two surfaces (Stats' SSID row, the
    // Follow local face's readout) and its own header says "the rule lives here,
    // once, and every caller goes through it". The card was never converted, so
    // it kept laying out as if the panel were square -- which is why
    // "AMERICAN ROCKWELL Turbo Commander 690" and "CO FIRE AVIATION LEASING INC"
    // ran off the curve while three other faces were already safe.
    //
    // Fixing it HERE rather than at the call sites is the point: this lambda is
    // the single funnel every string on the card passes through -- title,
    // badges, captions, and the whole flowed telemetry block -- so one change
    // covers rows that do not exist yet.
    auto centered = [&](const String& str, int yy) {
        const int h = backbuffer.fontHeight() > 0 ? backbuffer.fontHeight() : 8;
        const String fit = FitToDisc(backbuffer, str, yy, h);
        if (fit.isEmpty()) return;   // the row is off the glass entirely
        const int x = cx - static_cast<int>(backbuffer.textWidth(fit)) / 2;
        backbuffer.drawString(fit, x, yy);
    };

    // title: callsign, or the ICAO address if there's no callsign
    String title = s.callsign;
    title.trim();
    if (title.isEmpty()) {
        title = s.icao24;
        title.toUpperCase();
    }

    // Three layouts, not two:
    //   showPhoto  -- page 0 with a decoded photo: FULL BLEED (below, returns early)
    //   !hasPhoto  -- no photo at all: the slot layout, silhouette or "Loading...",
    //                 with full telemetry beneath it
    //   otherwise  -- the data page, tapped over from a full-bleed photo
    const bool hasPhoto = PhotoHeld(selectedIcao);
    const bool showPhoto = hasPhoto && detailPage == 0;
    const bool photoSettled = photoIcao == selectedIcao && photoResolved; // we now know there's no photo
    const bool useSlot = !hasPhoto;                                       // silhouette / loading layout
    const bool stockPhoto = photocaption::Shows(tracked.photoRepresentative, tracked.typeCode.c_str());   // both pages

    // ---- FULL-BLEED PHOTO PAGE ---------------------------------------------
    // The photo fills the disc and the only text over it is the callsign.
    //
    // WHY ONLY THE CALLSIGN. Every row of text over the photo costs a row of
    // aircraft, and the scrim has to be tall enough to cover the lowest line --
    // so four lines of text is what made the old scrim a tall arc rather than a
    // band. The photo already answers the fields that describe the CATEGORY
    // (type, operator, and largely the route); the callsign is the one thing it
    // cannot tell you. Those fields are not lost: they are on the data page,
    // which this card has always had (detailPage 1, one tap away, hint below).
    //
    // The callsign specifically, rather than any other single field:
    //   - it identifies THIS airframe, not its category
    //   - it is what a person says out loud ("SKW6042 is overhead")
    //   - it is the only field that is ALWAYS present. Type, operator and route
    //     all wait on enrichment; the position feed carries the callsign, so any
    //     other choice leaves the primary line empty on a fresh tap.
    //
    // Measured, not assumed: the band ramp (0.66-0.80 of height, baked at ingest
    // by proxy/src/framing.ts) holds >= 8.1:1 against the card green on every
    // photo in the hostile set, three of which contain a pure-white pixel in
    // these rows. See issue #209 for the table.
    int y;
    backbuffer.setTextColor(lgfx::color888(0, 255, 0));
    if (showPhoto) {
        // No fillScreen: the photo covers every pixel of the disc, which is what
        // pays for the larger blit (BlitProbe: fillScreen 240x240 = 1.653 ms of
        // the 2.652 ms the bigger sprite costs).
        photoSprite.pushSprite(&backbuffer.sprite(), 0, -backbuffer.offsetY());
        backbuffer.drawCircle(cx - 1, cx - 1, SCREEN_SIZE_DIV_2 - 1, lgfx::color888(0, 200, 0));

        // Badges ride at the TOP of the disc on their own filled pill rather than
        // in the scrim. They are intermittent and high-salience, and putting them
        // in the band would force the band taller for text most cards never show
        // -- which is the whole cost this layout exists to avoid.
        int badgeY = 18;
        auto badge = [&](const String& text, uint32_t fg) {
            backbuffer.setTextSize(1);
            const int w = static_cast<int>(backbuffer.textWidth(text));
            const int h = backbuffer.fontHeight();
            backbuffer.fillRoundRect(cx - w / 2 - 6, badgeY - 3, w + 12, h + 6, 3,
                                     lgfx::color888(0, 0, 0));
            backbuffer.setTextColor(fg);
            centered(text, badgeY);
            badgeY += h + 9;
        };
        if (const SpecialAircraft::Class sc = SpecialClassOf(tracked); sc != SpecialAircraft::Class::None) {
            const char* label = "";
            switch (sc) {
                case SpecialAircraft::Class::Military:   label = "MILITARY";   break;
                case SpecialAircraft::Class::Special:    label = "SPECIAL";    break;
                case SpecialAircraft::Class::Helicopter: label = "HELICOPTER"; break;
                default: break;
            }
            badge(label, SpecialColor(sc));
        }
        // The claim is a MOMENT, not a field -- opening the card is what earns it,
        // so it stays on the page the owner is looking at when it fires.
        if (logbookEnabled && tracked.claimFired)
            badge("CLAIMED #" + String((int)logbook.ClaimedTypeCount()), lgfx::color888(255, 215, 0));
        else if (logbookEnabled && tracked.claimable)
            badge("NEW", lgfx::color888(255, 215, 0));

        backbuffer.setTextSize(2);
        backbuffer.setTextColor(lgfx::color888(86, 235, 60));
        centered(title, FULLBLEED_TITLE_Y);
        // THE HINT LINE GIVES WAY TO PROVENANCE WHEN THERE IS ANY DOUBT WHOSE
        // AIRCRAFT THIS IS.
        //
        // The full-bleed card is callsign-only because the photograph already
        // says everything the category fields did. That holds for a Cessna. It
        // does NOT hold for an airliner, because every airliner stock photo is a
        // real aircraft in a real operator's scheme -- so ASA713 drew a United
        // 737-9 with nothing on screen to say the picture was of the TYPE. The
        // caption that used to prevent that moved to the data page with the other
        // category-descriptive fields, and this is where the confusion happens.
        //
        // Read a livery and you read IDENTITY, not category. That is the one
        // field the photo cannot replace, whatever else it replaces.
        //
        // It costs no pixels: this line is drawn either way, and "tap: details"
        // is the most redundant text on the card -- every other screen teaches
        // the tap, and a customer learns it once. A per-airframe photo (pk:"hex")
        // IS that aircraft, so it keeps the hint and stays uncaptioned.
        //
        // IT NAMES THE TYPE (the owner, 2026-12-10): "stock photo: B739", so an
        // Alaska flight over a Delta jet reads as a picture of that type of plane.
        // The photo's own type, from its address (include/PhotoCaption.h).
        backbuffer.setTextSize(1);
        backbuffer.setTextColor(lgfx::color888(0, 150, 0));
        char stock[photocaption::SIZE];
        photocaption::Write(stock, tracked.photoUrl.c_str());
        centered(stockPhoto ? CaptionForDisc(backbuffer, stock, photocaption::PLAIN) : "tap: details",
                 FULLBLEED_HINT_Y);
        // The one exception to "nothing else belongs over the photograph", and
        // it earns the pixels: this is page 0, the page a card OPENS on, so it
        // is the page the decision to follow is actually made from. A preview
        // that only appeared after a tap through to the data page would be
        // telling the owner what they were going to get after they had stopped
        // asking.
        DrawFollowFaceGlyph(backbuffer, tracked);
        return; // nothing else belongs over the photograph
    }

    backbuffer.fillScreen(lgfx::color888(0, 0, 0));
    // frame ring to match the round display
    backbuffer.drawCircle(cx - 1, cx - 1, SCREEN_SIZE_DIV_2 - 1, lgfx::color888(0, 200, 0));

    // THE FOLLOW CONTROL IS RESERVED, unlike the gesture hints below it.
    //
    // The existing rule is that telemetry outranks the footer hints, and that is
    // right -- a hint is a statement, and a statement can wait. A CONTROL is not
    // a statement: a tap target that disappears when a card happens to be
    // data-rich is a target the customer cannot rely on, and worse, its hit box
    // would still be armed under whatever drew over it. So the flow stops above
    // it, at the cost of a line or two on the densest cards.
    //
    // Decided BEFORE the slot is laid out (#670): the slot's layout depends on how
    // much room this floor leaves.
    const bool followCtl =
        follow::OutcomeForSwipe(!tracked.routeOrigin.isEmpty() &&
                                !tracked.routeDest.isEmpty(),
                                hasLocation) != follow::SwipeOutcome::Decline;
    const int hardBottomY = cardlayout::HardBottomY(SCREEN_SIZE, followCtl); // clear of the control, else the bezel
    backbuffer.setTextSize(1);
    const int rowFontH = backbuffer.fontHeight();   // the flowed rows' text size
    const int lineHeight = rowFontH + 5;

    if (useSlot) {
        // #670: with no photo, a 240 px card offering Follow had no room for a single
        // row below the slot's silhouette and mid-card title -- it showed only the
        // callsign. Where the flow cannot hold the identity rows (route, type,
        // operator), the slot lays out as the data page does instead: no silhouette,
        // the title at the top, the caption under it, the rows from there.
        // Everywhere else (480 px; 240 px without Follow) the layout is unchanged.
        const bool compact = cardlayout::SlotCompact(SCREEN_SIZE, followCtl, rowFontH, lineHeight);
        if (photoSettled) {
            if (!compact)
                DrawAircraftSilhouette(backbuffer, cx, cardlayout::SLOT_SILHOUETTE_Y, tracked);
            backbuffer.setTextSize(1);
            backbuffer.setTextColor(lgfx::color888(0, 120, 0));
            centered("No photo available", compact ? cardlayout::DATA_CAPTION_Y : cardlayout::SLOT_NOPHOTO_Y);
        } else {
            backbuffer.setTextSize(1);
            backbuffer.setTextColor(lgfx::color888(0, 120, 0));
            centered("Loading photo...", compact ? cardlayout::DATA_CAPTION_Y : cardlayout::SLOT_LOADING_Y);
        }
        backbuffer.setTextSize(2);
        backbuffer.setTextColor(lgfx::color888(0, 255, 0));
        centered(title, compact ? cardlayout::DATA_TITLE_Y : cardlayout::SLOT_TITLE_Y);
        y = cardlayout::SlotFlowStartY(SCREEN_SIZE, followCtl, rowFontH, lineHeight);
    } else {
        backbuffer.setTextSize(2);
        centered(title, cardlayout::DATA_TITLE_Y);
        y = cardlayout::DATA_FLOW_Y;
        if (stockPhoto) {
            // Provenance for the stock library: this is a generic shot of the TYPE,
            // not this airframe (a per-hex override is uncaptioned). It moved here
            // from the photo page with the other category-descriptive fields --
            // it describes where the picture came from, which is the same kind of
            // fact as "Type:" and belongs beside it.
            backbuffer.setTextSize(1);
            backbuffer.setTextColor(lgfx::color888(0, 130, 0));
            centered(photocaption::PLAIN, cardlayout::DATA_CAPTION_Y);
            backbuffer.setTextColor(lgfx::color888(0, 200, 0));
        }
    }

    backbuffer.setTextSize(1);
    backbuffer.setTextColor(lgfx::color888(0, 200, 0));
    // 240 px screens: the flowed stat block can reach the fixed footer hints
    // (drawn at SCREEN_SIZE-46/-34), interleaving text -- seen on the s3-128's
    // photo-less military card, whose flow starts at y=162 and needs 5 lines.
    // Telemetry outranks the static gesture hints, so the flow owns the space:
    // the hints render only if the flow never entered their zone (sparse cards
    // keep them), and the flow itself stops at the bezel margin so no line can
    // ever draw off the round panel.
    const int hintZoneY   = SCREEN_SIZE - 58; // hints need everything below this
    auto line = [&](const String& str) {
        if (str.isEmpty()) return;
        if (!cardlayout::RowFits(y, hardBottomY, backbuffer.fontHeight())) return; // no room: drop
        centered(str, y);
        y += lineHeight;
    };

    // flag a special contact up top, in the same colour as its radar marker
    if (const SpecialAircraft::Class sc = SpecialClassOf(tracked); sc != SpecialAircraft::Class::None) {
        const char* label = "";
        switch (sc) {
            case SpecialAircraft::Class::Military:   label = "- MILITARY -";   break;
            case SpecialAircraft::Class::Special:    label = "- SPECIAL -";    break;
            case SpecialAircraft::Class::Helicopter: label = "- HELICOPTER -"; break;
            default: break;
        }
        backbuffer.setTextColor(SpecialColor(sc));
        line(label);
        backbuffer.setTextColor(lgfx::color888(0, 200, 0));
    }

    // The claim line. Opening this card IS the claim, so by the time it is drawn
    // the usual state is "just claimed" -- the card reports what the tap earned
    // rather than advertising something still to do. `claimable` only survives to
    // here when the type is not yet known (enrichment still in flight), which is
    // exactly when "NEW" is still the honest word.
    if (logbookEnabled && tracked.claimFired) {
        backbuffer.setTextColor(lgfx::color888(255, 215, 0));
        line("* CLAIMED #" + String((int)logbook.ClaimedTypeCount()) + " *");
        backbuffer.setTextColor(lgfx::color888(0, 200, 0));
    } else if (logbookEnabled && tracked.claimable) {
        backbuffer.setTextColor(lgfx::color888(255, 215, 0));
        line("* NEW *");
        backbuffer.setTextColor(lgfx::color888(0, 200, 0));
    }

    // identity first (route + type + operator), shown in both layouts.
    // routelabel::CardLine returns "" when there is no route, and renders a
    // flight that came back to its departure field as "Local flight: EGYD"
    // instead of "EGYD -> EGYD" -- which is real data, but reads exactly like
    // the manufactured self-loop the mirror's rev-3 rule exists to prevent.
    // Shared with the List screen's Route field; see include/RouteLabel.h.
    {
        const String routeLine = routelabel::CardLine(tracked.routeOrigin, tracked.routeDest);
        if (!routeLine.isEmpty()) line(routeLine);
    }
    if (!tracked.typeCode.isEmpty())     line("Type: " + tracked.typeCode);
    if (!showPhoto && !tracked.typeName.isEmpty()) line(tracked.typeName); // full model, data page only
    if (!tracked.operatorName.isEmpty()) line(tracked.operatorName);

    // SAY WHY THERE IS NOTHING, rather than leaving the space blank. A relayed
    // contact will never resolve and a failed lookup might, and before this
    // they rendered identically -- which cost an afternoon establishing that
    // the backend was fine and the device had asked and been answered.
    //
    // Dimmer than the data it replaces: it is an explanation, not a field.
    // line() drops what will not fit, which is why the copy is short lines in
    // priority order rather than one sentence.
    if (tracked.absence != cardcopy::Absence::None) {
        const char* why[cardcopy::MAX_LINES];
        const int n = cardcopy::Lines(tracked.absence, why);
        backbuffer.setTextColor(lgfx::color888(0, 130, 0));
        for (int i = 0; i < n; ++i) line(why[i]);
        backbuffer.setTextColor(lgfx::color888(0, 200, 0));
    }

    // the photo page hides the full telemetry for space; the data page (and
    // photo-less aircraft) show everything
    if (!showPhoto) {
        // distance + bearing from the radar centre
        auto [aLat, aLon] = tracked.GetDisplayPosition();
        const float dLatKm = (aLat - (float)lat) * 111.0f;
        const float dLonKm = (aLon - (float)lon) * 111.0f * cosf(radians((float)lat));
        float distance = sqrtf(dLatKm * dLatKm + dLonKm * dLonKm);
        float bearing = degrees(atan2f(dLonKm, dLatKm));
        if (bearing < 0.0f) bearing += 360.0f;
        static const char* DIRS[8] = { "N", "NE", "E", "SE", "S", "SW", "W", "NW" };
        const char* dir = DIRS[((int)roundf(bearing / 45.0f)) % 8];
        line("Dist: " + units::FormatKm(distance, rangeUnit, /*space=*/true) + " " + dir);

        if (!tracked.registration.isEmpty()) line("Reg: " + tracked.registration);
        line("Alt: " + String(lroundf(s.baroAltitude * METRES_TO_FEET)) + " ft");
        line("Spd: " + String(lroundf(s.velocity * MS_TO_KNOTS)) + " kt");
        line("Hdg: " + String(lroundf(s.trueTrack)) + " deg");
        if (!s.squawk.isEmpty()) line("Sqk: " + s.squawk);
    }

    if (y <= hintZoneY) {
        backbuffer.setTextColor(lgfx::color888(0, 110, 0));
        centered(pinnedIcao == selectedIcao ? "swipe up: unpin" : "swipe up: pin", SCREEN_SIZE - 46);
        centered(showPhoto ? "tap: details" : "tap: back", SCREEN_SIZE - 34);
    }

    // OUTSIDE the hint zone test above. Those two rows are suppressed when the
    // telemetry flow reaches them, because text interleaving text is unreadable
    // -- but the glyph is in the top-left corner and cannot collide with a
    // centred flow, so gating it on that test would hide it on exactly the
    // busiest cards for a reason that does not apply to it.
    DrawFollowFaceGlyph(backbuffer, tracked);
}

void AircraftManager::ProcessMetadataLookups()
{
    // Local receiver: do no background enrichment unless the CHOSEN source is
    // actually usable. "Off" obviously sends nothing. But "Cloud" with no URL or
    // key must ALSO send nothing -- it must never fall through to the adsbdb path
    // below, because that would quietly hand a third party the data of a user who
    // explicitly picked us. A chosen source that cannot run stays silent.
    if (useLocalSource && !UseCloudEnrich())
        return;

#ifdef FEATURE_CLOUD_FEED
    if (useCloudSource) {
        // The /api/v1/blipscope/config enrich level is the master switch in cloud mode. Off:
        // nothing (taps still enrich). Watchlist: the per-aircraft filter below
        // decides -- the watchlist itself is the need, so metadataNeeded doesn't
        // gate it. Full: same metadataNeeded economy as the adsbdb path.
        if (cloudCfg.enrich == CloudFeed::Config::Enrich::Off)
            return;
        if (cloudCfg.enrich == CloudFeed::Config::Enrich::Full && !metadataNeeded)
            return;
    } else
#endif
    if (!metadataNeeded)
        return;

    // one enrichment outstanding at a time, shared with the detail-card path
    if (enrichInFlight)
        return;

    // not enough contiguous heap for a TLS handshake -> don't even try. Attempting
    // it only fails ("BIGNUM alloc failed") and the churn starves the web server.
    //
    // Throttled for the same reason as the detail-card gate, though this path is
    // already paced by METADATA_LOOKUP_INTERVAL below -- the gate sits ABOVE that
    // pacing, so it was still being asked every loop even though it could only
    // act every 5 s.
    if (!heaphealth::CanHandshakeThrottled())
        return;

    const unsigned long now = millis();

    // Pause background enrichment for a few seconds after any touch. The enrichment task's
    // TLS holds the touch I2C bus (touch is serialized against it on the radar view), so
    // enriching while the user is interacting gates taps out -- during a burst of new
    // aircraft that makes touch look dead until enrichment catches up. Pausing keeps the bus
    // free while the user is active; an idle radar still enriches and catches up normally.
    constexpr unsigned long ENRICH_TOUCH_PAUSE = 4000;
    if (now - lastTouchActivityMs < ENRICH_TOUCH_PAUSE)
        return;

    // Space lookups out so a burst of new aircraft doesn't fire many HTTP calls back to back
    // (each holds the bus, gating touch) and to stay friendly to the free adsbdb service.
    // The spacing also guarantees a free-bus window between lookups so a tap can land and
    // trigger the pause above.
    constexpr unsigned long METADATA_LOOKUP_INTERVAL = 5000;
    if (now - lastMetadataLookup < METADATA_LOOKUP_INTERVAL)
        return;

    // Queue the NEAREST aircraft still awaiting a lookup, then stop for this tick --
    // not just the first in map (icao-order) order. On a full scope the fast movers
    // crossing the middle are what a user actually taps, and a map-order round-robin
    // let them age out of the fleet before their turn came up -- so airliners kept
    // coming back un-enriched. Nearest-first spends the (deliberately still-paced)
    // enrich cadence where it's most likely to be looked at; far contacts are enriched
    // once the near ones are done, and one that leaves before its turn was a plane the
    // user was never going to tap. Cache hits are free, so apply those to EVERY eligible
    // plane while scanning; only the nearest cache-MISS actually makes a network call.
    const float cosLat = cosf((float)lat * (float)DEG_TO_RAD);
    TrackedAircraft* best = nullptr;
    const String* bestIcao = nullptr;
    float bestD2 = 0.0f, bestLat = 0.0f, bestLon = 0.0f;
    for (auto& [icao, tracked] : trackedAircraft) {
        if (tracked.metadataState != TrackedAircraft::MetadataState::NotFetched)
            continue;
        if (now < tracked.metadataRetryAfter)
            continue; // still in post-failure cooldown; skip so others get a turn

#ifdef FEATURE_CLOUD_FEED
        if (UseCloudEnrich()) {
            // NB a local-receiver device never fetches /api/v1/blipscope/config, so cloudCfg here
            // is the baked default (Enrich::Full, which still respects
            // metadataNeeded). That is deliberate: it matches the economy of the
            // adsbdb path it replaces, without adding a config round trip to a
            // device whose whole point is not depending on us for the feed.
            if (!CloudShouldBackgroundEnrich(tracked))
                continue;
            // A cache hit costs nothing -- apply it and keep scanning.
            if (const CloudFeed::Enrichment* cached = enrichCache.Find(icao)) {
                ApplyEnrichment(tracked, *cached, EnrichOutcome::Cached);
                continue;
            }
        }
#endif
        // Cheap planar range to the device centre (lon scaled by cos lat); we only
        // need to RANK, not measure, so the squared value is enough.
        auto [acLat, acLon] = tracked.GetDisplayPosition();
        const float dLat = acLat - (float)lat;
        const float dLon = (acLon - (float)lon) * cosLat;
        const float d2 = dLat * dLat + dLon * dLon;
        if (best == nullptr || d2 < bestD2) {
            best = &tracked;
            bestIcao = &icao;
            bestD2 = d2;
            bestLat = acLat;
            bestLon = acLon;
        }
    }

    if (best == nullptr)
        return; // nothing needs a network lookup this tick

#ifdef FEATURE_CLOUD_FEED
    if (UseCloudEnrich()) {
        lastMetadataLookup = now;
        best->metadataState = TrackedAircraft::MetadataState::Fetching;
        String callsign = best->state.callsign;
        callsign.trim();
        RequestCloudEnrich(*bestIcao, callsign, bestLat, bestLon,
                       best->state.trueTrack, best->state.velocity > 1.0f);
        return;
    }
#endif
    // No proxy configured: nothing to ask, and nothing is marked in flight.
    // Leaving metadataState at Fetching here would strand every aircraft in a
    // permanent "Loading..." on a device that will never issue the request.
    // The radar is unaffected -- it runs on its own position source.
}

#pragma once

// WHAT OLD DATA LOOKS LIKE (the owner, 2026-12-08 21:13Z, 21:17Z and 22:48Z; REG_STALEGLOW). Three rules live here, once:
//
// 1. THE BRIGHTNESS. On live data a contact's brightness falls from 1.0 at the beam's pass to kPaintFloor one sweep
//    period later (TrackedAircraft::PaintBrightness), so it lights up as the beam crosses it. Once the data is old the
//    sweep is hidden (AircraftManager::SweepSuppressed(): stage Aging or NoData), but the beam kept turning unseen and
//    the contacts kept lighting up as if it were passing. While the sweep is hidden they now hold ONE steady
//    brightness, kSteady, and the moment fresh data hides nothing they take the fade's own value again -- the beam
//    never stopped turning, so the pulse comes back in phase. kSteady is the midpoint of the fade's own range: no
//    per-board number, and inside the 0.30-1.0 range scripts/wx-fb-check.py models a contact's ink in.
//
// 2. THE BANNER'S BOX. The STALE / NO DATA / NEEDS VERIFY line is painted last on the radar screen, on a solid dark
//    box. BannerBox() is the ONE computation of that box: what DrawStaleIndicator fills and outlines is what the badge
//    placement keeps tags out of (b7's condition (a): two computations of one rect is a second path). It takes the
//    canvas's own text metrics and padding, so on a panel that scales the UI the box is in that panel's own pixels.
//
// 3. THE HOLD. "From the moment the sweep stops, aircraft hold their place until fresh data arrives. Before that they
//    keep moving as now." A contact is drawn where its last fix projects to (TrackedAircraft::PredictPosition), and
//    ProjectMs() is how far past the fix. Live, that is now minus the fix, exactly as before. StepHold() latches the
//    time of the first frame the sweep is hidden; from that frame every contact is projected only to that time, so
//    the whole picture holds still, and the first frame the sweep is not hidden releases it. A fix that merged AFTER
//    the hold began (data that arrived but is still too old to bring the sweep back) is drawn at the fix: nothing is
//    projected past the stop. One hold for the whole sky, so every screen that draws or hit-tests a contact agrees.
//    THE JUMP (the owner, 2026-12-09): "Aircraft go straight to their new places on the first fresh frame. They do
//    not slide across from where they were held, and they do not start from where the old track would have carried
//    them." JumpOnRelease() is true on the frame the hold releases, for a contact whose fix merged after the stop;
//    AircraftManager::Update completes that contact's blend there, so it is drawn at its fix projected to now. A
//    contact with no fix since the stop is left as it was (REG-OPT1's registered default).
//    A SLOW SOURCE (the owner, 2026-12-23: "no-account planes: keep moving, with the STALE line showing as in v20.";
//    docs/slow-poll-hold.md). OpenSky with no account is polled every 217.6 s, so its sweep is hidden for most of every
//    poll with nothing wrong. HoldsSky() is the one test: a source polled no slower than the ladder's Aging time holds
//    from the frame the sweep stops, as above; a slower one only once its picture is one and a half polls old.
//
// 4. THE BOX HOLDS ITS PLACE ("STALE box: d", the owner, 2026-12-08 23:01Z). "STALE DATA and STALE Nm share STALE
//    DATA's place at one fixed width, so nothing moves when the sweep stops. NO DATA keeps its own lower place and
//    moves there once, at 10 minutes, when it turns red. From 100 hours on NO DATA reads in days." So the wording
//    lives here (Wording), and each wording belongs to a FAMILY whose box is as wide as the family's widest wording
//    (Widest), whatever is shown in it. BannerBox is fed that width, so the box moves only when the family changes:
//    once per stale episode, at NoData. The text is centred in the box.
//
// 5. THE FROM-POINT KEEPS FLYING (pause option 1, accepted by the owner, 2026-12-09; REG-OPT1 O). A fresh fix starts a
//    blend from where the contact was drawn at the merge. That from-point used to stand still while the blend's
//    target flew on at the new fix's speed, so the drawn contact first lagged and then surged to catch up (a peak of
//    1.64-1.71x its speed in the host render). Now TrackedAircraft::GetDisplayPosition carries the from-point on from
//    the merge at the PREVIOUS fix's speed and track (CarryForward: PredictPosition's own flat-earth step), by the
//    same ProjectMs and MAX_DR_SECONDS cap as the dead reckoning, so the hold stops it on the same frame. The blend
//    then eases only the correction between the old track and the new one.
//
// 6. A REPEATED SNAPSHOT IS NOT A REPORT (the owner, 2026-12-09 22:57Z: "no-report aircraft: hide until they report";
//    REG_BADGES H28). When its upstream fails, the cloud keeps answering with its last tile, the same time t in it.
//    Merging that tile again at every poll moved each contact on by one poll's flight, so the hold held nothing, and it
//    marked every contact as just seen, so one that had stopped reporting was drawn on past the freeze. Two halves:
//    a. While the sky is held, a snapshot no newer than the one merged changes no aircraft (NothingNew). Only while
//       held: live, the cloud serves one tile to several polls as a matter of course, and the absence grace relies on
//       each of them counting as seen. And only when it is NOT NEWER: a newer tile is news even if it is itself old, or a
//       feed that ran steadily late would freeze the sky for good.
//    b. At the merge that ends the hold, a contact that is not in the snapshot is dropped with no grace (DropAbsent).
//
// 7. NO PICTURE SINCE THE START (docs/no-first-picture.md). A board that restarted during an outage showed a turning sweep
//    over empty rings for as long as the outage lasted, which reads as "no planes nearby". Starting up now ends when the
//    ladder's own Aging time has passed since the board first asked for a picture: from then on it is NO DATA, with no age,
//    because there has been no picture to give the age of. A board with no location has its own screen and never says it.
//
// Header-only, including only DiscGeometry.h (itself pure), <cmath>, <cstdint> and <cstdio>, so
// test/host/test_stale_look.cpp compiles it as is.

#include <cmath>
#include <cstdint>
#include <cstdio>

#include "DiscGeometry.h"

namespace stalelook {

// The paint fade's dimmest point. TrackedAircraft::PaintBrightness clamps to it; nothing else may restate 0.30.
constexpr float kPaintFloor = 0.30f;

// Old data's one steady brightness: the midpoint of [kPaintFloor, 1.0].
constexpr float kSteady = (1.0f + kPaintFloor) / 2.0f;

// A contact's brightness this frame. sweepHidden: the frame's SweepSuppressed(), read once per frame. paintFade: the
// fade setting is on (displaySweep && displayFade). paintB: the contact's PaintBrightness for this frame. Old data is
// steady whatever the settings (fe, 2026-12-08: one rule).
inline float Blip(bool sweepHidden, bool paintFade, float paintB)
{
    if (sweepHidden) return kSteady;
    return paintFade ? paintB : 1.0f;
}

struct Rect { int x, y, w, h; };

// The banner's box, centred on the screen's column.
//   textW, textH  the shown line's textWidth and fontHeight, from the canvas, at the banner's text size
//   padX, padY    the padding inside the box on each side
//   belowY        the first row the box may take: 0, or the touch strip's bottom plus a gap while that strip shows
// Its top is the highest row at or below belowY, in the upper half, where the disc's chord holds the whole box
// (discgeom::ChordWidthPx, the rule StripTopY and the disc's text use). When no upper-half row holds it, the box sits
// at belowY or across the centre, whichever is lower, where the disc is widest.
inline Rect BannerBox(int textW, int textH, int padX, int padY, int belowY, int screenSize)
{
    const int w = textW + 2 * padX;
    const int h = textH + 2 * padY;
    const int c = screenSize / 2;
    const int from = belowY > 0 ? belowY : 0;
    int top = -1;
    for (int y = from; y + h <= c; ++y)
        if (discgeom::ChordWidthPx(y, h, screenSize) >= w) { top = y; break; }
    if (top < 0) top = from > c - h / 2 ? from : c - h / 2;
    return Rect{ c - w / 2, top, w, h };
}

// THE REMEDY ROW under NEEDS VERIFY: the config page's address on its own dark ground, on the row under the banner's
// box, centred, drawn only where the disc's chord holds the text (DrawStaleIndicator). One computation, read by the
// draw and by the badge keep-out (fe's ruling F-a, REG_BADGES (H11): the remedy is part of the message, so a tag never
// sits under it). textW, lineH: the text's measured width and the font's height, at the text size it is drawn in.
struct Remedy { int textX, textY; Rect ground; };
inline bool RemedyRow(const Rect& banner, int textW, int lineH, int screenSize, Remedy* out)
{
    const int y2 = banner.y + banner.h + 2;   // the row under the banner's box
    if (textW > discgeom::ChordWidthPx(y2, lineH, screenSize)) return false;
    const int c = screenSize / 2;
    out->textX = c - textW / 2;
    out->textY = y2;
    out->ground = Rect{ c - textW / 2 - 2, y2 - 1, textW + 4, lineH + 2 };
    return true;
}

// Rule 4: the banner's wording and its box family.
// The ladder's rung, from AircraftManager::CurrentStaleStage() (Stale, Aging, NoData; Live shows nothing).
enum class Rung { Stale, Aging, NoData };
// The box families. Verify is NEEDS VERIFY, which keeps its own box (the owner: unchanged).
enum class Family { Stale, NoData, Verify };

// NO DATA reads in days from 100 hours on, so its widest wording stays 13 characters ("NO DATA - 99h", "NO DATA - 49d").
constexpr unsigned long kDaysFromS = 100UL * 3600UL;

// The line for a rung at a data age of ageS seconds, written into buf; returns its family. ageS is DataAgeMs() / 1000,
// and DataAgeMs() is an unsigned long of ms -- 32 bits on the device -- so the age is typed at that width here: its
// largest value is 4,294,967 s ("NO DATA - 49d"), and a 64-bit host formats exactly what the device does.
inline Family Wording(Rung r, uint32_t ageS, char (&buf)[24])
{
    switch (r) {
        case Rung::Stale:
            // Quiet amber, no number: a few missed polls is routine and does not deserve a countdown.
            std::snprintf(buf, sizeof(buf), "STALE DATA");
            return Family::Stale;
        case Rung::Aging:
            // Now it earns a number: "how long has this been wrong?" is the question a user actually has.
            if (ageS < 600UL) std::snprintf(buf, sizeof(buf), "STALE %lum", (unsigned long)(ageS / 60UL));
            else              std::snprintf(buf, sizeof(buf), "STALE %luh", (unsigned long)(ageS / 3600UL));
            return Family::Stale;
        case Rung::NoData:
        default:
            // Red, and no longer describing the aircraft as merely stale: they are not a picture of anything.
            if (ageS < 3600UL)          std::snprintf(buf, sizeof(buf), "NO DATA - %lum", (unsigned long)(ageS / 60UL));
            else if (ageS < kDaysFromS) std::snprintf(buf, sizeof(buf), "NO DATA - %luh", (unsigned long)(ageS / 3600UL));
            else                        std::snprintf(buf, sizeof(buf), "NO DATA - %lud", (unsigned long)(ageS / 86400UL));
            return Family::NoData;
    }
}

// The family's widest wording; its box is as wide as this measures on the canvas, whatever is shown. Both fonts the
// banner uses are monospace (Font0, SharpMono), so the widest wording is the longest: test_stale_look.cpp enumerates
// every reachable wording and proves each fits. shown: the line itself, which is NEEDS VERIFY's own width.
inline const char* Widest(Family f, const char* shown)
{
    switch (f) {
        case Family::Stale:  return "STALE DATA";
        case Family::NoData: return "NO DATA - 00m";
        case Family::Verify:
        default:             return shown;
    }
}

// The hold (rule 3). on: the sweep is hidden this frame and was on the frame that latched atMs.
struct Hold {
    bool on = false;
    unsigned long atMs = 0;   // millis() on the first frame the sweep was hidden
};

// Does the sky hold still (rule 3)? sweepHidden: SweepSuppressed(). ageMs: the picture's age. pollMs: the source's
// current interval. agingMs: the age that hides the sweep.
inline bool HoldsSky(bool sweepHidden, unsigned long ageMs, unsigned long pollMs, unsigned long agingMs)
{
    if (!sweepHidden) return false;
    if (pollMs <= agingMs) return true;
    return ageMs >= pollMs + pollMs / 2;
}

// Once a frame, on the loop task, before anything reads a position. holds: the frame's HoldsSky().
inline void StepHold(Hold& h, bool holds, unsigned long nowMs)
{
    if (!holds) { h.on = false; return; }
    if (!h.on) { h.on = true; h.atMs = nowMs; }
}

// How far past its fix, in ms, a contact is drawn this frame. fixMs: the contact's lastSeen. The differences are taken
// in unsigned arithmetic, as millis() wraps.
inline unsigned long ProjectMs(const Hold& h, unsigned long nowMs, unsigned long fixMs)
{
    if (!h.on) return nowMs - fixMs;
    const long toStop = (long)(h.atMs - fixMs);
    return toStop > 0 ? (unsigned long)toStop : 0UL;   // a fix newer than the stop is drawn at the fix
}

// THE JUMP (rule 3). before: the hold as the frame found it; after: as StepHold left it; fixMs: the contact's
// lastSeen. True only on the release frame (on before, off after) for a fix merged AFTER the stop (strictly, in
// signed arithmetic on the unsigned difference, as millis() wraps): that contact is drawn at its new place.
inline bool JumpOnRelease(const Hold& before, const Hold& after, unsigned long fixMs)
{
    if (!before.on || after.on) return false;
    return (long)(fixMs - before.atMs) > 0;
}

// THE FROM-POINT (rule 5). Where a point at (lat, lon), moving at velMs m/s along trkDeg (clockwise from north), is
// `seconds` later: TrackedAircraft::PredictPosition's flat-earth step (111,320 m per degree, the longitude step divided
// by cos of the START latitude), worked in double. Pure, so test_stale_look.cpp pins it (rows F1-F5).
inline void CarryForward(float lat, float lon, float velMs, float trkDeg, float seconds, float& outLat, float& outLon)
{
    const double kDegToRad = 0.017453292519943295769236907684886;
    const double kMetresPerDeg = 111320.0;
    const double d = (double)velMs * (double)seconds;
    const double h = (double)trkDeg * kDegToRad;
    outLat = (float)((double)lat + d * std::cos(h) / kMetresPerDeg);
    outLon = (float)((double)lon + d * std::sin(h) / (kMetresPerDeg * std::cos((double)lat * kDegToRad)));
}

// RULE 6a. True when a snapshot taken at snapshotT tells a held sky nothing it has not been told: it is no newer than
// the one last merged. A source that states no time (0), or no merge since the settings were read (mergedT 0), is news.
inline bool NothingNew(const Hold& h, long snapshotT, long mergedT)
{
    return h.on && snapshotT > 0 && mergedT > 0 && snapshotT <= mergedT;
}

// RULE 6b. Whether a contact missing from the snapshot being merged is dropped now. Live, only past the grace: sources
// lose a contact for one poll as a matter of course. At the merge that ends the hold, at once.
inline bool DropAbsent(bool endsHold, unsigned long sinceSeenMs, unsigned long graceMs)
{
    return endsHold || sinceSeenMs > graceMs;
}

// RULE 7. merged: a picture has been merged since the start. placed: a location is saved. askedMs: millis() at the first
// request, 0 = none yet. The difference is taken in 32 bits, as millis() wraps.
inline bool NoPictureYet(bool merged, bool placed, unsigned long askedMs, unsigned long nowMs, unsigned long limitMs)
{
    if (merged || !placed || askedMs == 0) return false;
    return (uint32_t)(nowMs - askedMs) >= limitMs;
}

// Rule 7's line, in NO DATA's own box.
inline Family NoPictureLine(char (&buf)[24])
{
    std::snprintf(buf, sizeof(buf), "NO DATA");
    return Family::NoData;
}

// RULE 8 (docs/no-first-picture.md, amendment 2). A board with no key at all, refused by the cloud: the cure is the Verify
// button, not the network, so the line is NEEDS VERIFY. refusedLast: the last picture request was answered 401 or 403, so
// with no network the line stays NO DATA. late: the ladder is at 75 s or beyond, or rule 7 has fired.
inline bool NeedsFirstKey(bool cloud, bool haveKey, bool refusedLast, bool late)
{
    return cloud && !haveKey && refusedLast && late;
}

}  // namespace stalelook

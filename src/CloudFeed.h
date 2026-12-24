#pragma once

// Blipscope Cloud: the device side of the proxy/ Worker (see proxy/README.md for
// the frozen v1 wire schema). Everything here is FEATURE_CLOUD_FEED-gated so
// non-cloud builds stay byte-identical. The proxy pre-joins and caches upstream
// data server-side, so the device makes ONE keep-alive HTTPS connection to ONE
// host and parses payloads measured in hundreds of bytes:
//   GET /api/v1/blipscope/blips?lat&lon&r&limit  -> compact aircraft arrays + snapshot time t
//   GET /api/v1/blipscope/enrich/{hex}?cs&lat&lon -> reg/type/operator/route in one response
//   GET /api/v1/blipscope/config                  -> fleet tunables, resolved per X-Blip-Model
#ifdef FEATURE_CLOUD_FEED

#include <Arduino.h>
#include <ArduinoJson.h>
#include <utility>
#include <vector>

#include "models/Aircraft.h"

// Build-flag defaults; both runtime-overridable on the config page ("cloud-url",
// "cloud-key"). The key is a per-build shared secret -- never committed, never
// logged; supplied by the release pipeline or pasted into web config for bench.
#ifndef CLOUD_FEED_BASE
#define CLOUD_FEED_BASE ""
#endif
#ifndef CLOUD_FEED_KEY
#define CLOUD_FEED_KEY ""
#endif

namespace CloudFeed {

// Wire schema version. The firmware asserts this on every parse (the evolution
// rule: unknown trailing array fields / JSON keys are ignored; a breaking change
// bumps v and this constant together).
constexpr int SCHEMA_V = 1;

// Fleet tunables from /api/v1/blipscope/config, already resolved server-side for this model.
// The defaults here are the pre-first-fetch fallback and match the server's
// baked "default" tier.
struct Config {
    unsigned long pollActiveMs = 5000;   // feed cadence while the user is around
    unsigned long pollIdleMs   = 15000;  // after idleAfterMs without a touch
    unsigned long pollNightMs  = 60000;  // while the solar clock says night
    unsigned long idleAfterMs  = 600000; // touch-to-idle window
    int staleFactor = 3;                 // stale indicator past staleFactor * interval
    // Absolute floor under that threshold, in ms. staleFactor x interval alone ties
    // "is this data stale" to HOW OFTEN WE ASK, which is the wrong variable: the
    // freshness we can actually get is set by the SERVER's tile TTL, and polling
    // faster cannot improve it. Without a floor a fast poll is a hair trigger --
    // see IsDataStale() for the arithmetic and the live case it already breaks.
    unsigned long minStaleMs = 45000;
    int minFw = 0;                       // newer than FW_VERSION -> trigger the OTA check
    int rev = 0;                         // config revision, logged for fleet ops
    enum class Enrich : uint8_t { Off, Watchlist, Full };
    Enrich enrich = Enrich::Full;        // background-enrichment level
};

// One airport from /api/v1/blipscope/airports -- the overlay's long tail (the full
// OurAirports dataset, tiled server-side), superseding the baked
// include/Airports.h majors table whenever a fetch has landed. kind is the
// dataset's size class: 'L' large / 'M' medium / 'S' small, which the radar
// uses to keep small strips off the widest zooms.
struct CloudAirport {
    float lat = 0.0f;
    float lon = 0.0f;
    char code[5] = { 0 }; // IATA, else FAA local code, else ident; NUL-terminated
    char kind = 'S';
};

// One aircraft's enrichment as served by /api/v1/blipscope/enrich. Empty string = unknown.
struct Enrichment {
    String registration;
    String typeCode;
    String typeName;
    String operatorName;
    String routeOrigin;
    String routeDest;

    // Stock-photo join (proxy `p`/`pk`). photoPath is the relative proxy path
    // ("/api/v1/blipscope/photo/<key>") of a licensed image the server has for this hex or
    // type, "" when the library has none. photoRepresentative is true for a
    // generic type shot (pk:"type") -- the card captions it "representative
    // photo"; a per-airframe override (pk:"hex") IS that aircraft, uncaptioned.
    String photoPath;
    bool photoRepresentative = false;

    // False when every field is empty -- which is either a genuinely unknown
    // aircraft or the proxy still warming its caches; the caller retries a
    // bounded number of times to tell them apart. The photo join is auxiliary
    // and deliberately excluded: a type shot alone doesn't make an unknown hex
    // "known" for the retry logic.
    bool AnyField() const {
        return !(registration.isEmpty() && typeCode.isEmpty() && typeName.isEmpty() &&
                 operatorName.isEmpty() && routeOrigin.isEmpty() && routeDest.isEmpty());
    }
};

// Trim + default the scheme + strip trailing slashes, mirroring the local-URL
// normalizer's tolerance for what users paste.
String NormalizeBaseUrl(String url);

// The device headers every proxy request carries: X-Blip-Key (auth), X-Blip-Model
// (variant::SLUG -- the server resolves per-model tunables from it), X-Blip-FW.
// otaMem: the one-shot X-Blip-OTA-Mem value (OtaUpdater.h's TakeOtaMemReport),
// added only when non-empty -- the first check-in after an update attempt.
//
// usage: the periodic X-Blip-Usage value (UsageStore::Take), "" unless a report
// is due. COUNTS of feature use -- never what the use was about; see
// include/UsageReport.h, whose builder cannot carry text at all.
std::vector<std::pair<String, String>> Headers(const String& key, const String& otaMem = "",
                                               const String& usage = "",
                                               const String& bootReason = "");

String BlipsUrl(const String& base);
String EnrichUrl(const String& base, const String& icao24);
String ConfigUrl(const String& base);
String AirportsUrl(const String& base);
// The weather crop for one product (docs/wx-server.md): GET <base>/api/v1/blipscope/wx/<product>?lat=&lon=&r=
String WeatherUrl(const String& base, const char* product);
#if defined(FEATURE_CLOUD_FEED) && defined(WX_LAYER_SHIPS) && !defined(BLIPSCOPE_WEB_RENDERER)
// The map package (docs/basemap-route.md): GET <base>/api/v1/blipscope/basemap?lat=&lon=&r=&eps=&layers=[&levels=]
String BasemapUrl(const String& base);
#endif
// The hourly leaderboard submit target. Previously built inline at the POST site,
// which is how it stayed on the old path while the other four were namespaced --
// an endpoint that lives outside the list of endpoints is the one that gets
// missed. Declared here so all five sit together and move together.
String LeaderboardUrl(const String& base);

// Parsers for the payloads. Each returns false on a schema-version
// mismatch or a shape that isn't the endpoint's (e.g. an error body).
bool ParseBlips(JsonDocument& doc, std::vector<Aircraft>& out, long& dataEpoch, long nowEpoch);
bool ParseEnrich(JsonDocument& doc, Enrichment& out);
bool ParseConfig(JsonDocument& doc, Config& out);
bool ParseAirports(JsonDocument& doc, std::vector<CloudAirport>& out);

// Tiny LRU of recent enrichments keyed by hex. TrackedAircraft carries its own
// enrichment while tracked, but is evicted (with it) when the aircraft leaves
// range -- this keeps the last few taps instant when the user re-inspects a
// contact that flapped out and back, without re-touching the network.
class EnrichCache {
public:
    // nullptr on miss; a hit refreshes the entry's recency.
    const Enrichment* Find(const String& icao24);
    void Insert(const String& icao24, const Enrichment& data);

private:
    static constexpr size_t CAPACITY = 8;
    struct Entry {
        String icao24;            // empty = free slot
        Enrichment data;
        unsigned long lastUsed = 0;
    };
    Entry entries[CAPACITY];
};

} // namespace CloudFeed

#endif // FEATURE_CLOUD_FEED

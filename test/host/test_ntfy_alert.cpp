// Host test for the radar's phone alerts: a cleared ntfy address sends NOTHING, and serial never names the aircraft.
//
// THE FAULT IT GUARDS. With the address cleared, the follow alert still POSTed to https://ntfy.sh/ with the followed
// flight in its title: ProcessAlerts checked for an empty address, and the follow alert doesn't come from there. The
// serial line also printed the title of every alert, and said "sent" for any HTTP answer, a 400 included.
//
// The functions under test are the firmware's own, cut out of AircraftManager.cpp by extract_ntfy_alert.py. What is
// imitated here is what they call: the network (HttpRequestManager::Post), the queue, the serial port, and the few
// fields of TrackedAircraft they read. Post() reports success for any answer above 0, as the real one does.
//
// The expected serial lines are written out below and compared whole, not searched for a word.

#include <Arduino.h>

#include <cstdarg>
#include <ctime>
#include <string>
#include <utility>
#include <vector>

#include "EmergencyCode.h"
#include "FollowState.h"
#include "NtfyPost.h"

static int passed = 0, failed = 0;
static void check(bool ok, const std::string& what)
{
    std::printf("  %s  %s\n", ok ? "ok  " : "FAIL", what.c_str());
    ok ? ++passed : ++failed;
}

// --- the serial port, recorded -------------------------------------------------
static std::string serialOut;
struct SerialRecorder {
    void printf(const char* fmt, ...)
    {
        char buf[512];
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(buf, sizeof(buf), fmt, ap);
        va_end(ap);
        serialOut += buf;
    }
    void print(const char* s) { serialOut += s; }
    void print(const String& s) { serialOut += s.c_str(); }
    void println(const char* s) { serialOut += s; serialOut += "\n"; }
    void println(const String& s) { println(s.c_str()); }
};
static SerialRecorder Serial;

constexpr float METRES_TO_FEET = 3.28084f;

#define NTFY_TYPES
#include "ntfy_alert_real.inc"

// --- the network, recorded -----------------------------------------------------
struct HttpRequestManager {
    struct Sent { String url, body, title; };
    std::vector<Sent> sent;
    int answer = 200;
    HttpResult Post(const String& url, const String& body, const std::vector<std::pair<String, String>>& headers)
    {
        Sent s;
        s.url = url;
        s.body = body;
        for (const auto& h : headers)
            if (h.first == "Title") s.title = h.second;
        sent.push_back(s);
        HttpResult r;
        r.success = answer > 0;
        r.statusCode = answer;
        if (!r.success) r.errorMessage = "connection refused";
        return r;
    }
};

// --- the loop's side: the queue, and the fields the senders read ----------------
static std::vector<EnrichRequest*> queued;
static bool enqueueEnrich(int, EnrichRequest* req) { queued.push_back(req); return true; }

struct TrackedAircraft {
    struct { String callsign, icao24, squawk; float baroAltitude = 0.0f; } state;
    String typeCode, operatorName;
    emergencycode::Watch emergency;
};

class AircraftManager {
  public:
    String ntfyTopic;
    bool   enrichInFlight = false;
    int    enrichRequestQueue = 0;
    String followTarget;
    bool   followAlertUp = true, followAlertDown = true;
    bool   followAlertLost = true; // off by default on a device; on here, as an owner who asked for it has it
    long   utcOffsetSec = 0;
    follow::Machine     followMachine;
    follow::HomeContext followHome;
    follow::FlightStats followStats;
#define NTFY_DECLS
#include "ntfy_alert_real.inc"
};

#define NTFY_BODIES
#include "ntfy_alert_real.inc"

// --- the eight alerts ------------------------------------------------------------
// Made-up names. The followed one is typed in lower case, as a customer may; it goes out in capitals.
static const char* const CALLSIGN = "QQTEST42";
static const char* const HEX      = "a0b1c2";
static const char* const FOLLOWED = "N123ZZ";
static const char* const ADDRESS  = "blip-EXAMPLE";

enum class Raise { Flyover, Military, Overhead, Emergency, Takeoff, Landing, ApproachLost, SignalLost };
struct Case { const char* name; Raise raise; bool follow; };
static const Case CASES[] = {
    { "flyover",              Raise::Flyover,      false },
    { "military flyover",     Raise::Military,     false },
    { "overhead",             Raise::Overhead,     false },
    { "emergency",            Raise::Emergency,    false },
    { "follow takeoff",       Raise::Takeoff,      true  },
    { "follow landing",       Raise::Landing,      true  },
    { "follow approach lost", Raise::ApproachLost, true  },
    { "follow signal lost",   Raise::SignalLost,   true  },
};

struct Outcome {
    bool returned = false;
    size_t queuedCount = 0;
    bool inFlight = false;
    std::string serial;
    std::vector<HttpRequestManager::Sent> sent;
};

// Raise one alert and let the enrichment task's half run on whatever was queued.
static Outcome Run(const Case& c, const char* address, int answer)
{
    AircraftManager m;
    m.ntfyTopic = address;
    m.followTarget = "n123zz";
    TrackedAircraft t;
    t.state.callsign = CALLSIGN;
    t.state.icao24 = HEX;
    t.state.squawk = "7700";
    emergencycode::Seen(t.emergency, "7700", true, 1, 1000);
    t.state.baroAltitude = 3000.0f;
    t.typeCode = "B738";
    t.operatorName = "Example Air";

    queued.clear();
    serialOut.clear();
    Outcome o;
    const follow::State from = follow::State::Airborne;
    switch (c.raise) {
        case Raise::Flyover:      o.returned = m.SendFlyoverNotification(t, false); break;
        case Raise::Military:     o.returned = m.SendFlyoverNotification(t, true); break;
        case Raise::Overhead:     o.returned = m.SendOverheadNotification(t); break;
        case Raise::Emergency:    o.returned = m.SendEmergencyNotification(t); break;
        case Raise::Takeoff:      o.returned = m.SendFollowAlert(follow::State::Ground, follow::State::Airborne); break;
        case Raise::Landing:      o.returned = m.SendFollowAlert(from, follow::State::Landed); break;
        case Raise::ApproachLost: o.returned = m.SendFollowAlert(from, follow::State::ApproachLost); break;
        case Raise::SignalLost:   o.returned = m.SendFollowAlert(from, follow::State::SignalLost); break;
    }
    o.queuedCount = queued.size();
    o.inFlight = m.enrichInFlight;

    HttpRequestManager http;
    http.answer = answer;
    for (EnrichRequest* req : queued) {
        delete postNtfy(http, *req);
        delete req;
    }
    queued.clear();
    o.sent = http.sent;
    o.serial = serialOut;
    return o;
}

static std::string Upper(std::string s)
{
    for (char& ch : s) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
    return s;
}
static bool Holds(const std::string& hay, const char* needle) { return Upper(hay).find(Upper(needle)) != std::string::npos; }

int main()
{
    std::printf("== phone alerts: a cleared address sends nothing, and serial names no aircraft ==\n");

    for (const Case& c : CASES) {
        const std::string n = c.name;

        // A. CONTROL: with an address the alert goes out, once, and says which aircraft. Without this half, code that
        // never sent anything would pass everything below.
        const Outcome a = Run(c, ADDRESS, 200);
        check(a.returned && a.queuedCount == 1, "CONTROL " + n + ", address set: one request queued");
        check(a.sent.size() == 1 && a.sent[0].url == (std::string("https://ntfy.sh/") + ADDRESS).c_str(),
              "CONTROL " + n + ", address set: one POST, to that address");
        check(a.sent.size() == 1 && (c.follow ? Holds(a.sent[0].title.c_str(), FOLLOWED) : Holds(a.sent[0].body.c_str(), CALLSIGN)),
              "CONTROL " + n + ", address set: the phone is told which aircraft");

        // B. The address cleared.
        const Outcome b = Run(c, "", 200);
        check(!b.returned && b.queuedCount == 0, n + ", address cleared: nothing is queued");
        check(b.sent.empty() && !b.inFlight, n + ", address cleared: nothing is sent");

        // C. What serial says, over answers of every sort.
        bool named = false, whole = true, sentOnly2xx = true;
        static const int ANSWERS[] = { 200, 204, 299, 300, 400, 429, 500, -1 };
        for (int s : ANSWERS) {
            const Outcome o = Run(c, ADDRESS, s);
            const bool is2xx = s >= 200 && s < 300;
            char want[96];
            if (s > 0) std::snprintf(want, sizeof(want), "[ntfy] %s: %s, HTTP %d\n", c.name, is2xx ? "sent" : "failed", s);
            else       std::snprintf(want, sizeof(want), "[ntfy] %s: failed, no answer (%d)\n", c.name, s);
            if (Holds(o.serial, CALLSIGN) || Holds(o.serial, HEX) || Holds(o.serial, FOLLOWED)) named = true;
            if (o.serial != want) {
                if (whole) std::printf("        first difference, answer %d: got [%s] want [%s]\n", s, o.serial.c_str(), want);
                whole = false;
            }
            if ((o.serial.find("sent") != std::string::npos) != is2xx) sentOnly2xx = false;
        }
        check(!named, n + ": serial never names the aircraft");
        check(whole, n + ": serial prints the kind and the HTTP status, and nothing else");
        check(sentOnly2xx, n + ": serial says sent for a 2xx and for no other answer");
    }

    // D. The names themselves.
    const int count = static_cast<int>(ntfypost::Kind::COUNT);
    bool distinct = count == static_cast<int>(sizeof(CASES) / sizeof(CASES[0])), filled = true;
    for (int i = 0; i < count; ++i) {
        const std::string a = ntfypost::Name(static_cast<ntfypost::Kind>(i));
        if (a.empty()) filled = false;
        for (int j = 0; j < i; ++j)
            if (a == ntfypost::Name(static_cast<ntfypost::Kind>(j))) distinct = false;
    }
    check(distinct, "every alert kind is graded above, and no two share a name");
    check(filled, "no alert kind has an empty name");

    // E. The emergency text takes the KEPT code: the newest answer may carry none.
    static const char* const WANT[][2] = {
        { "7500", "QQTEST42 squawking 7500 - unlawful interference (hijack) at 9843 ft" },
        { "7600", "QQTEST42 squawking 7600 - radio failure (NORDO) at 9843 ft" },
        { "7700", "QQTEST42 squawking 7700 - general emergency at 9843 ft" },
    };
    for (const auto& w : WANT) {
        AircraftManager m;
        m.ntfyTopic = ADDRESS;
        TrackedAircraft t;
        t.state.callsign = CALLSIGN;
        t.state.squawk = "";
        t.state.baroAltitude = 3000.0f;
        emergencycode::Seen(t.emergency, w[0], true, 1, 1000);
        emergencycode::Seen(t.emergency, "", true, 1, 6000);
        queued.clear();
        m.SendEmergencyNotification(t);
        HttpRequestManager http;
        for (EnrichRequest* req : queued) { delete postNtfy(http, *req); delete req; }
        queued.clear();
        const std::string got = http.sent.size() == 1 ? http.sent[0].body.c_str() : "";
        if (got != w[1]) std::printf("        got [%s]\n", got.c_str());
        check(got == w[1], std::string("emergency ") + w[0] + ", newest answer blank: the text keeps the code");
    }

    std::printf("phone alerts: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}

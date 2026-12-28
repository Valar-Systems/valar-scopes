// A cut-off blips body is never a smaller sky (map-client's truncated-body answer, ANSWER.md 61d2225f0e7b).
//
// A TLS read cut short comes back as a 200 whose body stops early. On the cloud fetch the guard is one layer:
// ArduinoJson reports the unfinished object, GetJsonImpl's gate leaves `success` false, and RunFetchTask's cloud arm
// (ParseBlips) is reached only after success and a 2xx. This test runs that layer over EVERY prefix of a real-shaped
// body -- a population, not one case -- through the REAL gate and the REAL ParseBlips, both cut word for word out of
// the firmware by extract_blips_parse.py. The arm order and the merge under res->ok are check_truncated_body_wired.py.
//
// Two readers, because GetJsonImpl has two kinds of input: a stream that ends early (the Content-Length and chunked
// paths: read() -1, readBytes short), and a String of the bytes that arrived (the close-delimited path).
//
// THE FIXTURE is transcribed from proxy/src/schema.ts blipsBody ({v, t, n, a}, JSON.stringify, no trailing newline);
// a change to that shape is not seen here. Hexes and callsigns are made up; coordinates are 2-dp, mid-ocean.
//
// WHAT THIS CANNOT SEE: the device's ArduinoJson build (ARDUINO defined, the Stream reader) -- the same version,
// pin-checked, reaching the same end of input; BufferedSocketStream itself (file-local in HttpRequestManager.cpp);
// and that GetJsonImpl's `err` is the parse of the cut body on all three paths (read, not cut).
//
//   test_blips_truncated <ArduinoJson pin>     exit 0 all held; 1 a check red; 2 the rig

#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <time.h>
#include <vector>

#include "CloudFeed.h"
#include "EmergencyCode.h"   // WellFormed, which ParseBlips asks (src/CloudFeed.cpp includes it)

// The serial port the cut gate writes its failure line to.
struct QuietSerial {
    void printf(const char*, ...) {}
};
static QuietSerial Serial;

namespace CloudFeed {
#define BLIPS_PARSE
#include "blips_parse_real.inc"
}

// GetJsonImpl's decision, cut word for word: `success` only when the parse returned Ok.
struct GateResult {
    bool success = false;
    String errorMessage;
};

static bool Gate(DeserializationError err, int responseCode)
{
    GateResult result;
#define BLIPS_GATE
#include "blips_parse_real.inc"
    return result.success;
}

static const char BODY[] =
    R"JSON({"v":1,"t":1765000000,"n":5,"a":[["000001","TST101",123400,-456700,35000,450,90,0,3,1],["~000002","",123500,-456800,-100000,-1,-1,-100000,0,-1],["000003","TST303",123600,-456900,12000,250,270,-1500,1,5],["000004","TST404",123700,-457000,-200,120,359,640,2,30],["00000A","TST505",123800,-457100,41000,500,0,0,3,0]]})JSON";
static const size_t BODY_LEN = sizeof(BODY) - 1;

// What the counts below rest on (F1). A cut right after a '-' leaves "-" alone, which ArduinoJson's parseNumber
// does not read as a number: InvalidInput. Cut 0 finds nothing: EmptyInput. Every other cut ends inside an
// unfinished object, array or string, or after a complete number: IncompleteInput.
static const size_t EXPECT_LEN = 314;
static const int EXPECT_MINUS = 12;
static const int EXPECT_EMPTY = 1;
static const int EXPECT_INCOMPLETE = (int)EXPECT_LEN - EXPECT_EMPTY - EXPECT_MINUS;
static const size_t ROWS = 5;
static const long T = 1765000000;

// A body that stops at `len`, as BufferedSocketStream does at the end of what arrived.
struct CutStream {
    const char* p;
    size_t len;
    size_t pos;
    CutStream(const char* p_, size_t n) : p(p_), len(n), pos(0) {}
    int read() { return pos < len ? static_cast<unsigned char>(p[pos++]) : -1; }
    size_t readBytes(char* b, size_t n)
    {
        size_t k = 0;
        while (k < n && pos < len) b[k++] = p[pos++];
        return k;
    }
};

static DeserializationError ParseCut(JsonDocument& doc, size_t cut, bool viaString)
{
    if (viaString) {
        const String s(std::string(BODY, cut));
        return deserializeJson(doc, s);
    }
    CutStream in(BODY, cut);
    return deserializeJson(doc, in);
}

static int checks = 0, failures = 0;

static void Check(bool ok, const char* id, const std::string& what)
{
    checks++;
    if (!ok) failures++;
    std::printf("  %s %s %s\n", ok ? "ok  " : "FAIL", id, what.c_str());
}

struct Tally {
    int refused = 0, reached = 0, parsedTrue = 0;
    int empty = 0, invalid = 0, incomplete = 0, other = 0;
};

static Tally Sweep(bool viaString)
{
    Tally t;
    for (size_t cut = 0; cut < BODY_LEN; cut++) {
        JsonDocument doc;
        const DeserializationError err = ParseCut(doc, cut, viaString);
        if (err == DeserializationError::EmptyInput) t.empty++;
        else if (err == DeserializationError::InvalidInput) t.invalid++;
        else if (err == DeserializationError::IncompleteInput) t.incomplete++;
        else t.other++;
        if (!Gate(err, 200)) {
            t.refused++;
            continue;
        }
        // RunFetchTask's cloud arm runs only after success and a 2xx (check_truncated_body_wired.py, T1).
        t.reached++;
        std::vector<Aircraft> out;
        long epoch = 0;
        if (CloudFeed::ParseBlips(doc, out, epoch, T + 10)) t.parsedTrue++;
    }
    return t;
}

static void Prefixes(bool viaString)
{
    const char* r = viaString ? "string" : "stream";
    const char x = viaString ? 't' : 's';
    const Tally t = Sweep(viaString);
    std::printf("  %s: refused %d of %d prefixes (EmptyInput %d, InvalidInput %d, IncompleteInput %d%s); "
                "ParseBlips reached %d\n",
                r, t.refused, (int)BODY_LEN, t.empty, t.invalid, t.incomplete, t.other ? ", OTHER" : "", t.reached);
    if (t.reached > 0)
        std::printf("  %s: of those, ParseBlips returned true for %d (an observation, not graded)\n", r, t.parsedTrue);
    const std::string id1 = std::string("P1") + x, id2 = std::string("P2") + x, id3 = std::string("P3") + x;
    Check(t.refused == (int)BODY_LEN, id1.c_str(),
          std::string(r) + ": every prefix refused (" + std::to_string(t.refused) + " of " + std::to_string(BODY_LEN) + ")");
    Check(t.reached == 0, id2.c_str(), std::string(r) + ": ParseBlips reached by no prefix (" + std::to_string(t.reached) + ")");
    Check(t.empty == EXPECT_EMPTY && t.invalid == EXPECT_MINUS && t.incomplete == EXPECT_INCOMPLETE && t.other == 0,
          id3.c_str(), std::string(r) + ": the parser's codes are EmptyInput 1, InvalidInput 12, IncompleteInput 301");
}

static bool WholeBody(bool viaString, std::vector<Aircraft>& out, long& epoch, std::string& why)
{
    JsonDocument doc;
    const DeserializationError err = ParseCut(doc, BODY_LEN, viaString);
    if (err) { why = std::string("the parse said ") + err.c_str(); return false; }
    if (!Gate(err, 200)) { why = "the gate refused an Ok parse"; return false; }
    if (!CloudFeed::ParseBlips(doc, out, epoch, T + 10)) { why = "ParseBlips returned false"; return false; }
    if (out.size() != ROWS) { why = std::to_string(out.size()) + " aircraft"; return false; }
    why = "Ok, success, ParseBlips true, 5 aircraft";
    return true;
}

static bool Near(float got, double want) { return std::fabs((double)got - want) < 0.01; }

struct Row {
    const char* icao;
    const char* cs;
    double lat, lon, altM, velMs, track, vrateMs;
    int category;
    long timePosition;   // 0 = no usable age
};

int main(int argc, char** argv)
{
    if (argc < 2 || argv[1][0] == '\0') {
        std::printf("  RIG: usage: test_blips_truncated <ArduinoJson pin>\n");
        return 2;
    }
    std::printf("  ArduinoJson %s (platformio.ini pins %s)\n", ARDUINOJSON_VERSION, argv[1]);
    if (std::strcmp(ARDUINOJSON_VERSION, argv[1]) != 0) {
        std::printf("  RIG: this is not the library the firmware links\n");
        return 2;
    }

    int minus = 0;
    for (size_t i = 0; i < BODY_LEN; i++) minus += BODY[i] == '-';
    std::printf("  fixture: %d B, %d rows, %d minus signs, last byte '%c'\n", (int)BODY_LEN, (int)ROWS, minus,
                BODY[BODY_LEN - 1]);
    Check(BODY_LEN == EXPECT_LEN && BODY[BODY_LEN - 1] == '}' && minus == EXPECT_MINUS, "F1",
          "the fixture is 314 B, ends at its closing brace and holds 12 minus signs");

    Prefixes(false);
    Prefixes(true);

    std::vector<Aircraft> s, t;
    long es = 0, et = 0;
    std::string ws, wt;
    const bool cs = WholeBody(false, s, es, ws);
    const bool ct = WholeBody(true, t, et, wt);
    Check(cs, "C1s", "CONTROL, stream: the whole body: " + ws);
    Check(ct, "C1t", "CONTROL, string: the whole body: " + wt);
    Check(es == T, "E1", "dataEpoch is the body's t (" + std::to_string(es) + ")");

    const Row want[ROWS] = {
        { "000001", "TST101", 12.34, -45.67, 35000 * 0.3048, 450 * 0.514444, 90, 0, 3, T - 1 },
        { "000002", "", 12.35, -45.68, 0, 0, 0, 0, 0, 0 },
        { "000003", "TST303", 12.36, -45.69, 12000 * 0.3048, 250 * 0.514444, 270, -1500 * 0.00508, 1, T - 5 },
        { "000004", "TST404", 12.37, -45.70, -200 * 0.3048, 120 * 0.514444, 359, 640 * 0.00508, 2, T - 30 },
        { "00000a", "TST505", 12.38, -45.71, 41000 * 0.3048, 500 * 0.514444, 0, 0, 3, T },
    };
    const char* ids[ROWS] = { "R1", "R2", "R3", "R4", "R5" };
    for (size_t i = 0; i < ROWS; i++) {
        const Row& w = want[i];
        bool ok = i < s.size();
        if (ok) {
            const Aircraft& a = s[i];
            ok = a.icao24 == w.icao && a.callsign == w.cs && Near(a.latitude, w.lat) && Near(a.longitude, w.lon) &&
                 Near(a.baroAltitude, w.altM) && Near(a.geoAltitude, w.altM) && Near(a.velocity, w.velMs) &&
                 Near(a.trueTrack, w.track) && Near(a.verticalRate, w.vrateMs) && a.category == w.category &&
                 a.timePosition == w.timePosition && (w.timePosition == 0 ? a.lastContact == 0 : a.lastContact == T + 10) &&
                 !a.onGround && a.squawk.isEmpty() && a.originCountry.isEmpty();
        }
        Check(ok, ids[i], std::string("row ") + std::to_string(i + 1) + " as ParseBlips must give it (" + w.icao + ")");
    }

    // Field 10, the transponder code, appended to the wire 2026-12-23. The 5 rows above have ten fields and read "".
    {
        static const char CODES[] =
            R"JSON({"v":1,"t":1765000000,"n":7,"a":[["0000a1","SQ1",100,200,1000,100,10,0,3,1,"7700"],["0000a2","SQ2",100,200,1000,100,10,0,3,1,"1200"],["0000a3","SQ3",100,200,1000,100,10,0,3,1,""],["0000a4","SQ4",100,200,1000,100,10,0,3,1,"77000"],["0000a5","SQ5",100,200,1000,100,10,0,3,1,7700],["0000a6","SQ6",100,200,1000,100,10,0,3,1,null],["0000a7","SQ7",100,200,1000,100,10,0,3,1]]})JSON";
        const char* code[7] = { "7700", "1200", "", "", "", "", "" };
        const char* what[7] = { "7700", "1200", "blank", "five digits: dropped, never trimmed", "a number: dropped",
                                "null: dropped", "a ten-field row beside them" };
        JsonDocument doc;
        std::vector<Aircraft> q;
        long epoch = 0;
        const bool parsed = !deserializeJson(doc, CODES) && CloudFeed::ParseBlips(doc, q, epoch, T + 10) && q.size() == 7;
        for (size_t i = 0; i < 7; i++) {
            const bool ok = parsed && q[i].squawk == code[i] && q[i].callsign == ("SQ" + std::to_string(i + 1)).c_str() &&
                            Near(q[i].trueTrack, 10) && q[i].category == 3 && q[i].timePosition == T - 1;
            Check(ok, ("Q" + std::to_string(i + 1)).c_str(), std::string("the code field: ") + what[i] + ", the other fields unchanged");
        }
    }
    // H74: a contact is flown on by (lastContact - timePosition), so its receipt time must be the now ParseBlips is GIVEN
    // (pictureage::NowFor), never this computer's clock, which here is years away from the fixture's t.
    Check(!s.empty() && s[0].lastContact - s[0].timePosition == 11, "V1",
          "a 1 s old fix in a picture 10 s old is flown on 11 s");
    {
        JsonDocument doc;
        std::vector<Aircraft> out;
        long epoch = 0;
        const bool ok = !ParseCut(doc, BODY_LEN, false) && CloudFeed::ParseBlips(doc, out, epoch, 0);
        Check(ok && out.size() == ROWS && out[0].timePosition == 0 && out[0].lastContact == 0, "V2",
              "no time at all: no stamps, as before");
    }

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

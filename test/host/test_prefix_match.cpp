// The highlight list's matching rule (include/PrefixMatch.h), graded case by case against the watchlist's own rule.
//
// HIGHLIGHT_FINAL a3: in v21 the rule exists twice -- the watchlist's ClassifyWatchlist in AircraftManager.cpp, and
// the highlight matcher -- and this test is what holds the two together until v22 shares one. So every K case runs
// through BOTH:
//   M  prefixmatch::Classify, the new matcher;
//   W  the real ClassifyWatchlist, lifted out of the firmware word for word by extract_classify_watchlist.py and
//      compiled here against a stub that holds only the five things it reads.
// A case where M and W are graded against the same expected answer is a case where the two copies agree. If someone
// changes the watchlist's rule, W goes red here; if someone changes the matcher, M does.
//
// The PA cases grade the highlight list's parse, which differs from the watchlist's in one way only, on purpose: an
// entry over MAX_LEN characters, or an entry past MAX_ENTRIES, REFUSES the whole list rather than being cut or dropped
// (a list the device silently shortened would color a different set of aircraft from the one the owner typed).
//
//   g++ -std=c++11 -Wall -Wextra -Werror -I include -I <dir holding classify_watchlist_real.inc> test_prefix_match.cpp
// Prints "  FAIL <id> ..." per failed check and ends "31 checks, <f> failures". Exit 0 all pass, 1 any failed.

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <initializer_list>
#include <string>
#include <vector>

#include "PrefixMatch.h"

// ---- the stub the lifted watchlist body compiles against -------------------------------------------------------
// A TEST-LOCAL String with the four members ClassifyWatchlist calls, so this test does not touch the shared
// arduino_shim. It models a String that holds text. (The ESP32 core's startsWith also returns false when either side
// has a null buffer, WString.cpp :621; this model has no null buffer, so it cannot show that.)
class String {
public:
    String() {}
    String(const char* s) : s_(s ? s : "") {}
    void trim() {
        size_t b = 0, e = s_.size();
        while (b < e && IsSpace(s_[b])) ++b;
        while (e > b && IsSpace(s_[e - 1])) --e;
        s_ = s_.substr(b, e - b);
    }
    void toLowerCase() {
        for (size_t i = 0; i < s_.size(); ++i)
            if (s_[i] >= 'A' && s_[i] <= 'Z') s_[i] = (char)(s_[i] - 'A' + 'a');
    }
    bool startsWith(const String& p) const { return s_.size() >= p.s_.size() && s_.compare(0, p.s_.size(), p.s_) == 0; }
    bool isEmpty() const { return s_.empty(); }

private:
    static bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r'; }
    std::string s_;
};

struct StubState {
    String callsign, icao24;
};
struct TrackedAircraft {
    StubState state;
    String registration, typeCode;
};
class AircraftManager {
public:
    enum class WatchClass : uint8_t { None, Specific, Category };
    std::vector<String> watchlist;
    WatchClass ClassifyWatchlist(const TrackedAircraft& tracked) const;
};

#include "classify_watchlist_real.inc"

// ---- the checks ------------------------------------------------------------------------------------------------
namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool ok, const char* id, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        printf("  FAIL %s %s\n", id, what);
    }
}

const char* Name(prefixmatch::Class c) {
    switch (c) {
        case prefixmatch::Class::None: return "None";
        case prefixmatch::Class::Specific: return "Specific";
        case prefixmatch::Class::Category: return "Category";
    }
    return "?";
}

prefixmatch::Class FromWatch(AircraftManager::WatchClass c) {
    switch (c) {
        case AircraftManager::WatchClass::None: return prefixmatch::Class::None;
        case AircraftManager::WatchClass::Specific: return prefixmatch::Class::Specific;
        case AircraftManager::WatchClass::Category: return prefixmatch::Class::Category;
    }
    return prefixmatch::Class::None;
}

// Lists for the K cases are built DIRECTLY, bypassing either parse, so a case can hold what no parse would produce
// (K5's empty entry).
prefixmatch::List MakeList(const std::vector<const char*>& entries) {
    prefixmatch::List l;
    memset(&l, 0, sizeof(l));
    for (const char* e : entries) {
        strncpy(l.entry[l.n], e, prefixmatch::MAX_LEN);
        l.entry[l.n][prefixmatch::MAX_LEN] = '\0';
        ++l.n;
    }
    return l;
}

struct KCase {
    const char* id;
    std::vector<const char*> list;
    const char* callsign;
    const char* icao;
    const char* reg;
    const char* type;
    prefixmatch::Class want;
    const char* why;
};

void RunK(const KCase& k) {
    char idM[16], idW[16], what[160];
    snprintf(idM, sizeof(idM), "%sM", k.id);
    snprintf(idW, sizeof(idW), "%sW", k.id);

    const prefixmatch::List l = MakeList(k.list);
    const prefixmatch::Class m = prefixmatch::Classify(l, k.callsign, k.icao, k.reg, k.type);
    snprintf(what, sizeof(what), "matcher: want %s, got %s (%s)", Name(k.want), Name(m), k.why);
    Check(m == k.want, idM, what);

    AircraftManager am;
    for (const char* e : k.list) am.watchlist.push_back(String(e));
    TrackedAircraft t;
    t.state.callsign = String(k.callsign);
    t.state.icao24 = String(k.icao);
    t.registration = String(k.reg);
    t.typeCode = String(k.type);
    const prefixmatch::Class w = FromWatch(am.ClassifyWatchlist(t));
    snprintf(what, sizeof(what), "watchlist: want %s, got %s (%s)", Name(k.want), Name(w), k.why);
    Check(w == k.want, idW, what);
}

bool ListIs(const prefixmatch::List& l, const std::vector<const char*>& want) {
    if ((size_t)l.n != want.size()) return false;
    for (size_t i = 0; i < want.size(); ++i)
        if (strcmp(l.entry[i], want[i]) != 0) return false;
    return true;
}

std::string Entries(int from, int count) {
    std::string s;
    char buf[8];
    for (int i = from; i < from + count; ++i) {
        snprintf(buf, sizeof(buf), "a%02d", i);
        if (!s.empty()) s += ",";
        s += buf;
    }
    return s;
}

}  // namespace

int main() {
    using prefixmatch::Class;
    using prefixmatch::ParseResult;

    const KCase kcases[] = {
        {"K1", {"zzq"}, "zzq123", "", "", "", Class::Specific, "callsign prefix"},
        {"K2", {"zzq"}, "xzzq1", "", "", "", Class::None, "a prefix, never a substring"},
        {"K3", {"zz-test"}, "", "", "ZZ-TEST", "", Class::Specific, "case folded"},
        {"K4", {"zzq1"}, "zzq", "", "", "", Class::None, "a field shorter than the entry"},
        {"K5", {""}, "", "", "", "", Class::None, "an empty field never matches"},
        {"K6", {"zz-test"}, "", "", "", "", Class::None, "no registration yet"},
        {"K7", {"b7", "zzq"}, "zzq9", "", "", "b738", Class::Specific, "identity outranks type"},
        {"K8", {"b7"}, "abc1", "", "", "b738", Class::Category, "type prefix"},
        {"K9", {"a1b"}, "", "a1b2c3", "", "", Class::Specific, "icao prefix"},
        {"K10", {"zzq"}, "  zzq12  ", "", "", "", Class::Specific, "the callsign is trimmed"},
        {"K11", {"zz"}, "", "", " zz-1", "", Class::None, "the registration is NOT trimmed"},
        {"K12", {}, "zzq1", "", "", "", Class::None, "an empty list"},
    };
    for (const KCase& k : kcases) RunK(k);

    prefixmatch::List l;
    int bad = 0;
    ParseResult r;

    memset(&l, 0, sizeof(l));
    r = prefixmatch::Parse(" zzq ,ZZ-TEST", l, &bad);
    Check(r == ParseResult::Ok && ListIs(l, {"zzq", "zz-test"}), "PA1", "trimmed and folded: want Ok {zzq, zz-test}");

    memset(&l, 0, sizeof(l));
    r = prefixmatch::Parse("a,b;c\nd\re", l, &bad);
    Check(r == ParseResult::Ok && ListIs(l, {"a", "b", "c", "d", "e"}), "PA2", "the four separators: want Ok, 5 entries");

    memset(&l, 0, sizeof(l));
    r = prefixmatch::Parse(",, ;\n", l, &bad);
    Check(r == ParseResult::Ok && l.n == 0, "PA3", "empty tokens skipped: want Ok, 0 entries");

    memset(&l, 0, sizeof(l));
    r = prefixmatch::Parse("ZzQ", l, &bad);
    Check(r == ParseResult::Ok && ListIs(l, {"zzq"}), "PA4", "folded: want Ok {zzq}");

    {
        memset(&l, 0, sizeof(l));
        const ParseResult r15 = prefixmatch::Parse("abcdefghijklmno", l, &bad);
        const bool ok15 = r15 == ParseResult::Ok && ListIs(l, {"abcdefghijklmno"});
        memset(&l, 0, sizeof(l));
        bad = 99;
        const ParseResult r16 = prefixmatch::Parse("abcdefghijklmnop", l, &bad);
        const bool ok16 = r16 == ParseResult::TooLong && bad == 0 && l.n == 0;
        Check(ok15 && ok16, "PA5", "15 chars Ok n=1; 16 chars TooLong, bad 0, n=0 (refused, never cut)");
    }
    {
        memset(&l, 0, sizeof(l));
        const std::string s16 = Entries(0, 16);
        const ParseResult r16 = prefixmatch::Parse(s16.c_str(), l, &bad);
        const bool ok16 = r16 == ParseResult::Ok && l.n == 16 && strcmp(l.entry[15], "a15") == 0;
        memset(&l, 0, sizeof(l));
        const std::string s17 = Entries(0, 17);
        const ParseResult r17 = prefixmatch::Parse(s17.c_str(), l, &bad);
        const bool ok17 = r17 == ParseResult::TooMany && l.n == 0;
        Check(ok16 && ok17, "PA6", "16 entries Ok n=16; 17 TooMany, n=0 (refused, never dropped)");
    }
    {
        l = MakeList({"zzq"});
        const std::string s17 = Entries(0, 17);
        const ParseResult r17 = prefixmatch::Parse(s17.c_str(), l, &bad);
        Check(r17 == ParseResult::TooMany && l.n == 0, "PA7", "a refused parse leaves the list empty, not the old list");
    }

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

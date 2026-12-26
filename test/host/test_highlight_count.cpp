// The live count under the "Also color" box (the owner's word of 17 Dec: "live count: yes, with the long-entry note"),
// graded against the save it predicts. highlight_count_page.mjs lifts the page's own script out of
// src/ConfigurationWebServer.cpp, runs it on each case under node and writes what the page shows; this grades that.
//
// THE SAVE, per case, through include/PrefixMatch.h: the custom text as posted, then "," and each ticked code (the join,
// TRANSCRIBED from /save in ConfigurationWebServer.cpp: hl-custom, then every hl-a in POST order), made canonical,
// parsed. N = its entries; the first entry over MAX_LEN bytes is the one a note names. What the page must show is built
// here from MAX_ENTRIES, MAX_LEN and the words the owner approved:
//   N <= 16  "N of 16 entries used (each ticked airline counts as one)."
//   N >  16  "N of 16 entries used: remove K before saving, or the list will not be saved."
//   + a long entry: " \"<entry>\" is longer than 15 characters."   (the save's own words for that refusal)
//
// Checks:
//   <id>  all three of the page's texts (load, input, change) equal that, byte for byte; AND the save's N and whether it
//         has a long entry equal the case's PIN, written by hand, so a case cannot quietly stop being what its name says.
//   P1    over every case, the page warns (N > 16, or a long entry) exactly when the save refuses the list.
//   P2    every list the save refuses as TooLong names the entry the page's note names.
//   R1    the page's results hold exactly the pinned ids, in order.
//   R2    the corpus reaches all three of the save's answers: Ok, TooMany and TooLong.
//
// RUN:  test_highlight_count <results file>      exit 0 all pass, 1 a check failed, 2 the results could not be read
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "PrefixMatch.h"

namespace {

int g_checks = 0;
int g_failures = 0;

void Check(bool ok, const char* id, const std::string& what) {
    ++g_checks;
    if (!ok) ++g_failures;
    printf("  %s %s %s\n", ok ? "ok  " : "FAIL", id, what.c_str());
}

struct Pin {
    const char* id;
    int n;
    bool note;
};

// Each case as its name says: how many entries the save holds, and whether one is over 15 bytes.
const Pin PINS[] = {
    {"empty", 0, false},          {"one", 1, false},            {"box_only", 2, false},
    {"box_typed_same", 1, false}, {"box_typed_case", 2, false}, {"typed_case", 2, false},
    {"typed_dup", 1, false},      {"semis", 2, false},          {"trailing_comma", 2, false},
    {"crlf", 2, false},           {"vtab", 1, false},           {"tab_ff", 1, false},
    {"nbsp_dup", 2, false},       {"nbsp_long", 1, true},       {"len15", 1, false},
    {"len16", 1, true},           {"two_byte_16", 1, true},     {"two_byte_14", 1, false},
    {"four_byte_16", 1, true},    {"n16", 16, false},           {"n17", 17, false},
    {"n16_boxdup", 16, false},    {"n17_box", 17, false},       {"many_then_long", 18, true},
    {"long_then_many", 18, true}, {"two_long", 2, true},        {"blank", 0, false},
    {"inner_space", 2, false},
};
const int PIN_COUNT = (int)(sizeof PINS / sizeof PINS[0]);

struct Sink {
    std::string& s;
    void append(const char* p, size_t n) { s.append(p, n); }
};

bool Unhex(const std::string& h, std::string& out) {
    out.clear();
    if (h == "-") return true;
    if (h.size() % 2 != 0) return false;
    for (size_t i = 0; i < h.size(); i += 2) {
        int v = 0;
        for (int k = 0; k < 2; ++k) {
            const char c = h[i + k];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= c - '0';
            else if (c >= 'a' && c <= 'f') v |= c - 'a' + 10;
            else return false;
        }
        out.push_back((char)v);
    }
    return true;
}

std::vector<std::string> Split(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t from = 0;
    for (;;) {
        const size_t at = s.find(sep, from);
        out.push_back(s.substr(from, at == std::string::npos ? std::string::npos : at - from));
        if (at == std::string::npos) return out;
        from = at + 1;
    }
}

struct Row {
    std::string id, custom, load, input, change;
    std::vector<std::string> ticked;
};

struct Save {
    int n = 0;
    prefixmatch::ParseResult verdict = prefixmatch::ParseResult::Ok;
    std::string named;     // the entry a TooLong reply names (NthToken of Parse's bad index)
    bool hasLong = false;  // an entry over MAX_LEN bytes, anywhere
    std::string firstLong;
};

Save TheSave(const Row& r) {
    std::string joined = r.custom;  // /save: hl-custom, then "," and each hl-a in POST order
    for (const std::string& t : r.ticked) {
        joined += ",";
        joined += t;
    }
    std::string canonical;
    Sink sink{ canonical };
    prefixmatch::Canonical(joined.c_str(), sink);
    Save s;
    prefixmatch::List list;
    int bad = -1;
    s.verdict = prefixmatch::Parse(canonical.c_str(), list, &bad);
    if (s.verdict == prefixmatch::ParseResult::TooLong) {
        const char* start = nullptr;
        size_t len = 0;
        if (prefixmatch::NthToken(canonical.c_str(), bad, start, len)) s.named.assign(start, len);
    }
    const char* p = canonical.c_str();
    for (bool more = true; more;) {
        const char* start = nullptr;
        size_t len = 0;
        more = prefixmatch::NextToken(p, start, len);
        if (len == 0) continue;
        ++s.n;
        if (!s.hasLong && len > (size_t)prefixmatch::MAX_LEN) {
            s.hasLong = true;
            s.firstLong.assign(start, len);
        }
    }
    return s;
}

std::string Num(int v) {
    char b[16];
    snprintf(b, sizeof b, "%d", v);
    return b;
}

std::string Expected(const Save& s) {
    std::string t = Num(s.n) + " of " + Num(prefixmatch::MAX_ENTRIES) + " entries used";
    if (s.n > prefixmatch::MAX_ENTRIES)
        t += ": remove " + Num(s.n - prefixmatch::MAX_ENTRIES) + " before saving, or the list will not be saved.";
    else
        t += " (each ticked airline counts as one).";
    if (s.hasLong) t += " \"" + s.firstLong + "\" is longer than " + Num(prefixmatch::MAX_LEN) + " characters.";
    return t;
}

// For a FAIL line: printable ASCII as is, anything else as \xNN.
std::string Shown(const std::string& s) {
    std::string o;
    for (unsigned char c : s) {
        if (c >= 0x20 && c < 0x7f) o.push_back((char)c);
        else {
            char b[8];
            snprintf(b, sizeof b, "\\x%02x", c);
            o += b;
        }
    }
    return o;
}

const char* VerdictName(prefixmatch::ParseResult v) {
    return v == prefixmatch::ParseResult::Ok ? "Ok" : v == prefixmatch::ParseResult::TooMany ? "TooMany" : "TooLong";
}

bool ReadRows(const char* path, std::vector<Row>& rows) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    std::string all;
    char buf[4096];
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) all.append(buf, got);
    fclose(f);
    for (const std::string& line : Split(all, '\n')) {
        if (line.empty()) continue;
        const std::vector<std::string> f6 = Split(line, ' ');
        if (f6.size() != 6) return false;
        Row r;
        r.id = f6[0];
        if (!Unhex(f6[1], r.custom) || !Unhex(f6[3], r.load) || !Unhex(f6[4], r.input) || !Unhex(f6[5], r.change))
            return false;
        if (f6[2] != "-") {
            for (const std::string& h : Split(f6[2], ',')) {
                std::string t;
                if (!Unhex(h, t)) return false;
                r.ticked.push_back(t);
            }
        }
        rows.push_back(r);
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        printf("usage: test_highlight_count <results file>\n");
        return 2;
    }
    std::vector<Row> rows;
    if (!ReadRows(argv[1], rows)) {
        printf("RIG: the results file could not be read: %s\n", argv[1]);
        return 2;
    }
    printf("== the live count: the page's script against the save (PrefixMatch.h), %d pinned cases ==\n", PIN_COUNT);

    bool warnIffRefuse = true, namesAgree = true, seenOk = false, seenMany = false, seenLong = false;
    std::string p1why, p2why;
    for (int i = 0; i < PIN_COUNT; ++i) {
        const Pin& pin = PINS[i];
        const Row* r = nullptr;
        for (const Row& row : rows)
            if (row.id == pin.id) r = &row;
        if (r == nullptr) {
            Check(false, pin.id, "absent from the page's results");
            continue;
        }
        const Save s = TheSave(*r);
        const std::string want = Expected(s);
        const bool same = r->load == want && r->input == want && r->change == want;
        const bool pinned = s.n == pin.n && s.hasLong == pin.note;
        std::string what = "n=" + Num(s.n) + (s.hasLong ? " note" : "") + " save " + VerdictName(s.verdict) +
                           "; page load/input/change " + (r->load == want ? "=" : "DIFF") + "/" +
                           (r->input == want ? "=" : "DIFF") + "/" + (r->change == want ? "=" : "DIFF");
        if (!pinned) what += "; PIN n=" + Num(pin.n) + (pin.note ? " note" : " no note");
        if (!same) {
            what += "\n        want: " + Shown(want);
            if (r->load != want) what += "\n        load: " + Shown(r->load);
            if (r->input != want) what += "\n        input: " + Shown(r->input);
            if (r->change != want) what += "\n        change: " + Shown(r->change);
        }
        Check(same && pinned, pin.id, what);

        const bool warns = s.n > prefixmatch::MAX_ENTRIES || s.hasLong;
        const bool refuses = s.verdict != prefixmatch::ParseResult::Ok;
        if (warns != refuses) {
            warnIffRefuse = false;
            p1why += std::string(" ") + pin.id;
        }
        if (s.verdict == prefixmatch::ParseResult::TooLong && s.named != s.firstLong) {
            namesAgree = false;
            p2why += std::string(" ") + pin.id;
        }
        seenOk = seenOk || s.verdict == prefixmatch::ParseResult::Ok;
        seenMany = seenMany || s.verdict == prefixmatch::ParseResult::TooMany;
        seenLong = seenLong || s.verdict == prefixmatch::ParseResult::TooLong;
    }
    Check(warnIffRefuse, "P1", "the page warns exactly when the save refuses" + (p1why.empty() ? "" : ": not in" + p1why));
    Check(namesAgree, "P2", "a TooLong reply names the note's entry" + (p2why.empty() ? "" : ": not in" + p2why));

    bool order = (int)rows.size() == PIN_COUNT;
    for (int i = 0; order && i < PIN_COUNT; ++i) order = rows[i].id == PINS[i].id;
    Check(order, "R1", "the results hold exactly the " + Num(PIN_COUNT) + " pinned ids, in order (read " +
                           Num((int)rows.size()) + ")");
    Check(seenOk && seenMany && seenLong, "R2", "the corpus reaches Ok, TooMany and TooLong");

    printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

// "Color these aircraft": the settings page's list rules (REG_HIGHLIGHT 2026-12-17T20:46:19Z, H3).
//
// What the page and its save do with the stored hl-list text, all on PrefixMatch.h's one tokenizer:
//   T  the tick rule: a box is ticked when an entry EQUALS its code after trim + case (fe 20:29:20Z note 5)
//   C  the stored form: trimmed, ", "-joined, an exact duplicate kept once (fe default 4)
//   U  the custom box: the stored entries no box stands for
//   N  the entry a refusal names: Parse's bad index -> the entry, as typed
//   I  hl-color: "" and "0" are 0, the one color (teal); anything else refused, never coerced (fe default 2). The table
//      holds one color since the owner's word of 22 Dec ("teal only"), so "1", "2" and "3" are refused too
//   A  the 48 airlines: ONE table read by the page's markup and by the code (HighlightAirlines.h)
//   P  the page offers NO color choice (the owner, 22 Dec: "Take the color choice off the settings page for now"): in
//      the page source given as argv[1], name="hl-color" and the %HLC_/%HLS_ placeholders occur 0 times. P0 is their
//      control: the same read finds the list's own field, name="hl-custom", or a P1/P2 pass means nothing. P3: the
//      /save reply for a refused hl-color names the one color (5c's review, 22 Dec): its text occurs once, and the
//      four-color reply ("one of the four") 0 times
// Usage: test_highlight_page <src/ConfigurationWebServer.cpp>. No argument or an unreadable file: exit 2 (the RIG).
// Last line "33 checks, <f> failures"; a failure prints "  FAIL <id> ...". Exit 1 on any failure.
#include <stdio.h>
#include <string.h>

#include <string>

#include "HighlightAirlines.h"
#include "HighlightColors.h"
#include "PrefixMatch.h"

namespace {

int checks = 0;
int failures = 0;

void check(bool ok, const char* id, const std::string& detail) {
    ++checks;
    if (!ok) {
        ++failures;
        printf("  FAIL %s %s\n", id, detail.c_str());
    }
}

std::string Num(int v) {
    char b[16];
    snprintf(b, sizeof b, "%d", v);
    return b;
}

struct StrSink {
    std::string s;
    void append(const char* p, size_t n) { s.append(p, n); }
};

std::string Canon(const char* text) {
    StrSink k;
    prefixmatch::Canonical(text, k);
    return k.s;
}

std::string Custom(const char* text) {
    static const char* const codes[] = {"SKW", "UCA"};
    StrSink k;
    prefixmatch::CustomOnly(text, codes, 2, k);
    return k.s;
}

void Tick(const char* id, const char* stored, const char* code, bool want) {
    const bool got = prefixmatch::HasEntry(stored, code);
    check(got == want, id, std::string("stored \"") + stored + "\" ticks " + code + ": got " + (got ? "yes" : "no"));
}

void Eq(const char* id, const std::string& got, const std::string& want) {
    check(got == want, id, "got \"" + got + "\", want \"" + want + "\"");
}

void Color(const char* id, const char* s, bool wantOk, int wantIndex) {
    uint8_t i = 99;
    const bool ok = hlcolor::ColorIndexOf(s, i);
    const bool pass = ok == wantOk && (!ok || i == wantIndex);
    char d[96];
    snprintf(d, sizeof d, "\"%s\": got %s %d", s, ok ? "ok" : "refused", ok ? (int)i : -1);
    check(pass, id, d);
}

void Named(const char* id, const char* text, prefixmatch::ParseResult wantR, int wantBad, const char* wantEntry) {
    prefixmatch::List l;
    int bad = -9;
    const prefixmatch::ParseResult r = prefixmatch::Parse(text, l, &bad);
    const char* s = nullptr;
    size_t n = 0;
    const bool found = prefixmatch::NthToken(text, bad, s, n);
    const std::string entry = found ? std::string(s, n) : std::string("(none)");
    char d[160];
    snprintf(d, sizeof d, "parse %d bad %d entry \"%s\"", (int)r, bad, entry.c_str());
    check(r == wantR && bad == wantBad && found && entry == wantEntry, id, d);
}

bool ReadFile(const char* path, std::string& out) {
    FILE* f = fopen(path, "rb");
    if (f == nullptr) return false;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    const bool ok = ferror(f) == 0;
    fclose(f);
    return ok && !out.empty();
}

int Count(const std::string& hay, const char* needle) {
    int n = 0;
    const size_t len = strlen(needle);
    for (size_t at = hay.find(needle); at != std::string::npos; at = hay.find(needle, at + len)) ++n;
    return n;
}

#define HL_TEST_LABEL(code, label) label,

}  // namespace

int main(int argc, char** argv) {
    std::string page;
    if (argc != 2 || !ReadFile(argv[1], page)) {
        printf("RIG: give the page source (src/ConfigurationWebServer.cpp) as the one argument; it could not be read\n");
        return 2;
    }

    Tick("T1", "skw ", "SKW", true);
    Tick("T2", "XSKW", "SKW", false);
    Tick("T3", "SkW", "SKW", true);
    Tick("T4", "ab, skw;cd", "SKW", true);
    Tick("T5", "SKWX", "SKW", false);
    Tick("T6", "", "SKW", false);

    Eq("C1", Canon(" a ,b,, a ,B"), "a, b, B");
    Eq("C2", Canon(",, ;\n"), "");
    Eq("C3", Canon("N123, SKW,SKW,UCA"), "N123, SKW, UCA");
    Eq("C4", Canon("x\ny;z"), "x, y, z");

    Eq("U1", Custom("N123, skw , UCA, XSKW"), "N123, XSKW");
    Eq("U2", Custom(""), "");

    Named("N1", "a, zzzzzzzzzzzzzzzz, c", prefixmatch::ParseResult::TooLong, 1, "zzzzzzzzzzzzzzzz");
    Named("N2", "e0, e1, e2, e3, e4, e5, e6, e7, e8, e9, e10, e11, e12, e13, e14, e15, e16",
          prefixmatch::ParseResult::TooMany, 16, "e16");

    Color("I1", "", true, 0);
    Color("I2", "0", true, 0);
    Color("I3", "3", false, 0);
    Color("I4", "4", false, 0);
    Color("I5", "01", false, 0);
    Color("I6", " 1", false, 0);
    Color("I7", "a", false, 0);
    Color("I8", "-1", false, 0);
    Color("I9", "1", false, 0);
    Color("I10", "2", false, 0);

    static const char* const codes[] = {HL_AIRLINES(HL_CODE)};
    static const char* const labels[] = {HL_AIRLINES(HL_TEST_LABEL)};
    const int n = (int)(sizeof codes / sizeof codes[0]);
    check(n == 48 && (int)(sizeof labels / sizeof labels[0]) == 48, "A1", "rows " + Num(n));

    bool shape = true, unique = true;
    for (int i = 0; i < n; ++i) {
        const char* c = codes[i];
        shape = shape && strlen(c) == 3 && c[0] >= 'A' && c[0] <= 'Z' && c[1] >= 'A' && c[1] <= 'Z' && c[2] >= 'A' &&
                c[2] <= 'Z';
        for (int j = 0; j < i; ++j) unique = unique && strcmp(codes[j], c) != 0;
    }
    check(shape && unique, "A2", std::string("three letters A-Z: ") + (shape ? "yes" : "no") + ", unique: " +
                                     (unique ? "yes" : "no"));

    bool clean = true;
    for (int i = 0; i < n; ++i) clean = clean && labels[i][0] != '\0' && strpbrk(labels[i], "<>&\"%") == nullptr;
    check(clean, "A3", "labels non-empty and free of < > & \" %");

    int self = 0;
    for (int i = 0; i < n; ++i) self += prefixmatch::HasEntry(codes[i], codes[i]) ? 1 : 0;
    check(self == n, "A4", "codes that tick their own box: " + Num(self));

    static const char html[] = HL_AIRLINES(HL_BOX_HTML);
    int placeholders = 0;
    for (const char* p = strstr(html, "%HLA_"); p != nullptr; p = strstr(p + 1, "%HLA_")) ++placeholders;
    check(placeholders == 48, "A5", "\"%HLA_\" in the page's boxes: " + Num(placeholders));

    const int custom = Count(page, "name=\"hl-custom\"");
    check(custom >= 1, "P0", "control: name=\"hl-custom\" in the page source: " + Num(custom));
    const int radios = Count(page, "name=\"hl-color\"");
    check(radios == 0, "P1", "name=\"hl-color\" in the page source: " + Num(radios));
    const int hlc = Count(page, "%HLC_"), hls = Count(page, "%HLS_");
    check(hlc == 0 && hls == 0, "P2", "\"%HLC_\" in the page source: " + Num(hlc) + ", \"%HLS_\": " + Num(hls));
    const int reply = Count(page, "Saved the other settings, but the color choice was NOT SAVED: this firmware has one "
                                  "color, teal.");
    const int four = Count(page, "one of the four");
    check(reply == 1 && four == 0, "P3", "the one-color reply in the page source: " + Num(reply) +
                                         ", the four-color reply: " + Num(four));

    printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

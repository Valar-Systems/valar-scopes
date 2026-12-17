#pragma once
// PrefixMatch: the highlight list's matching rule (HIGHLIGHT_FINAL a3).
//
// THE RULE IS THE WATCHLIST'S, and it is written a second time here on purpose for v21: AircraftManager.cpp's
// ClassifyWatchlist (on String, one copy of each field per call) and this (on char*, no copies, so it can run per
// aircraft per frame). test/host/test_prefix_match.cpp lifts ClassifyWatchlist out of the firmware and grades both
// against the same cases, so the two copies cannot drift apart without a red test. v22 is where one shared copy goes.
//
//   - an entry matches a field when the field STARTS WITH it, letter case ignored; never a substring;
//   - the callsign is matched with its leading spaces skipped (the watchlist trims both ends; trailing spaces cannot
//     change a prefix match against a trimmed, non-empty entry); ICAO, registration and type are matched as they are;
//   - a callsign, ICAO or registration match is Specific and outranks a type match (Category), whatever the order;
//   - an empty field never matches.
//
// The one place the highlight list differs from the watchlist, also on purpose: a list with an entry over MAX_LEN
// characters, or with more than MAX_ENTRIES entries, is REFUSED whole (Parse returns TooLong/TooMany and keeps
// nothing). It is never cut or shortened to fit, because a list the device quietly changed would color a different set
// of aircraft from the one its owner typed, and nothing on the screen would say so.
//
// Pure: no Arduino, no allocation. The List is 257 B and lives in a PSRAM block (H3).
#include <stddef.h>
#include <stdint.h>

namespace prefixmatch {

constexpr int MAX_ENTRIES = 16;  // a 17th entry refuses the list
constexpr int MAX_LEN = 15;      // a 16-character entry refuses the list

enum class Class : uint8_t { None, Specific, Category };
enum class ParseResult : uint8_t { Ok, TooMany, TooLong };

struct List {
    uint8_t n;
    char entry[MAX_ENTRIES][MAX_LEN + 1];  // each folded to lower case, trimmed, never empty when it came from Parse
};

inline char Fold(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }
inline bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r'; }
inline bool IsSeparator(char c) { return c == ',' || c == ';' || c == '\n' || c == '\r'; }

inline ParseResult Refuse(List& out, int* bad, int index, ParseResult why) {
    out.n = 0;
    if (bad) *bad = index;
    return why;
}

// Splits on , ; \n \r, trims, folds, skips empty tokens: the watchlist's parse (AircraftManager::Initialise).
// On a refusal, *bad is the index of the offending entry (counting only non-empty ones) and the list is left empty.
inline ParseResult Parse(const char* text, List& out, int* bad) {
    out.n = 0;
    if (bad) *bad = -1;
    int count = 0;
    const char* p = text ? text : "";
    for (;;) {
        const char* start = p;
        while (*p != '\0' && !IsSeparator(*p)) ++p;
        const char* end = p;
        while (start < end && IsSpace(*start)) ++start;
        while (end > start && IsSpace(end[-1])) --end;
        size_t len = (size_t)(end - start);
        if (len > (size_t)MAX_LEN) return Refuse(out, bad, count, ParseResult::TooLong);
        if (len > 0 && count == MAX_ENTRIES) return Refuse(out, bad, count, ParseResult::TooMany);
        if (len > 0 && count < MAX_ENTRIES) {  // the memory bound; the TooMany line above makes its else unreachable
            for (size_t i = 0; i < len; ++i) out.entry[count][i] = Fold(start[i]);
            out.entry[count][len] = '\0';
            ++count;
        }
        if (*p == '\0') break;
        ++p;
    }
    out.n = (uint8_t)count;
    return ParseResult::Ok;
}

inline bool StartsWithFolded(const char* field, const char* entry) {
    for (size_t i = 0; entry[i] != '\0'; ++i) {
        if (field[i] == '\0') return false;
        if (Fold(field[i]) != Fold(entry[i])) return false;
    }
    return true;
}

inline bool Matches(const char* entry, const char* field) {
    if (field == nullptr || field[0] == '\0') return false;  // an empty field never matches
    return StartsWithFolded(field, entry);
}

inline const char* SkipSpace(const char* s) {
    if (s == nullptr) return s;
    while (IsSpace(*s)) ++s;
    return s;
}

inline Class Classify(const List& list, const char* callsign, const char* icao, const char* reg, const char* type) {
    const char* cs = SkipSpace(callsign);
    bool category = false;
    for (int i = 0; i < list.n; ++i) {
        const char* e = list.entry[i];
        if (Matches(e, cs)) return Class::Specific;
        if (Matches(e, icao)) return Class::Specific;
        if (Matches(e, reg)) return Class::Specific;
        if (Matches(e, type)) category = true;
    }
    return category ? Class::Category : Class::None;
}

}  // namespace prefixmatch

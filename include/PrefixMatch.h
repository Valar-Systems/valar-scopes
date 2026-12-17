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

// One token of a list text: from p up to the next separator (, ; \n \r) or the end, white space trimmed at both ends.
// start/len give it (len 0 for an empty token). Returns true while another token follows, with p moved past the
// separator; false at the end. THE ONE PLACE a list is split: Parse, HasEntry, Canonical, CustomOnly and NthToken all
// take their tokens from here, so the page, the save and the radar cannot split one text two ways.
inline bool NextToken(const char*& p, const char*& start, size_t& len) {
    start = p;
    while (*p != '\0' && !IsSeparator(*p)) ++p;
    const char* end = p;
    while (start < end && IsSpace(*start)) ++start;
    while (end > start && IsSpace(end[-1])) --end;
    len = (size_t)(end - start);
    if (*p == '\0') return false;
    ++p;
    return true;
}

// Splits on , ; \n \r, trims, folds, skips empty tokens: the watchlist's parse (AircraftManager::Initialise).
// On a refusal, *bad is the index of the offending entry (counting only non-empty ones) and the list is left empty.
inline ParseResult Parse(const char* text, List& out, int* bad) {
    out.n = 0;
    if (bad) *bad = -1;
    int count = 0;
    const char* p = text ? text : "";
    for (bool more = true; more;) {
        const char* start = nullptr;
        size_t len = 0;
        more = NextToken(p, start, len);
        if (len > (size_t)MAX_LEN) return Refuse(out, bad, count, ParseResult::TooLong);
        if (len > 0 && count == MAX_ENTRIES) return Refuse(out, bad, count, ParseResult::TooMany);
        if (len > 0 && count < MAX_ENTRIES) {  // the memory bound; the TooMany line above makes its else unreachable
            for (size_t i = 0; i < len; ++i) out.entry[count][i] = Fold(start[i]);
            out.entry[count][len] = '\0';
            ++count;
        }
    }
    out.n = (uint8_t)count;
    return ParseResult::Ok;
}

// ---- the list as TEXT: what the settings page and its save do with the stored hl-list (H3) ----------------------

// The same entry, case ignored: a (len characters) against the whole of NUL-terminated b.
inline bool SameFolded(const char* a, size_t len, const char* b) {
    for (size_t i = 0; i < len; ++i)
        if (b[i] == '\0' || Fold(a[i]) != Fold(b[i])) return false;
    return b[len] == '\0';
}

// The same text, byte for byte: the "exact duplicate" of fe's default 4.
inline bool SameExact(const char* a, size_t alen, const char* b, size_t blen) {
    if (alen != blen) return false;
    for (size_t i = 0; i < alen; ++i)
        if (a[i] != b[i]) return false;
    return true;
}

// HasEntry -- the tick rule (fe 20:29:20Z, note 5): the box for `code` shows ticked when an entry of the stored text
// EQUALS the code after the list's own normalisation (trimmed here, letter case ignored). Equality, never a prefix.
inline bool HasEntry(const char* text, const char* code) {
    const char* p = text ? text : "";
    for (bool more = true; more;) {
        const char* start = nullptr;
        size_t len = 0;
        more = NextToken(p, start, len);
        if (len > 0 && SameFolded(start, len, code)) return true;
    }
    return false;
}

// CanonicalExcept -- the text the save stores: the non-empty tokens, trimmed, joined by ", ", in their order; an EXACT
// duplicate (byte for byte after trimming; fe default 4) kept once, the first; and any token equal to one of `codes`
// (case ignored, as HasEntry) left out. Sink is anything with append(const char*, size_t).
template <class Sink>
inline void CanonicalExcept(const char* text, const char* const* codes, int n, Sink& out) {
    const char* t = text ? text : "";
    const char* p = t;
    bool first = true;
    for (bool more = true; more;) {
        const char* start = nullptr;
        size_t len = 0;
        more = NextToken(p, start, len);
        if (len == 0) continue;
        bool skip = false;
        for (int c = 0; c < n && !skip; ++c) skip = SameFolded(start, len, codes[c]);
        const char* q = t;  // an earlier token with the same bytes: this one is its duplicate
        for (bool qmore = true; qmore && !skip;) {
            const char* s2 = nullptr;
            size_t l2 = 0;
            qmore = NextToken(q, s2, l2);
            if (s2 >= start) break;
            if (l2 > 0 && SameExact(s2, l2, start, len)) skip = true;
        }
        if (skip) continue;
        if (!first) out.append(", ", 2);
        out.append(start, len);
        first = false;
    }
}

// Canonical: the stored form of a list text. CustomOnly: what the custom box shows, the entries no box stands for.
template <class Sink>
inline void Canonical(const char* text, Sink& out) { CanonicalExcept(text, nullptr, 0, out); }
template <class Sink>
inline void CustomOnly(const char* text, const char* const* codes, int n, Sink& out) {
    CanonicalExcept(text, codes, n, out);
}

// NthToken -- the n-th NON-EMPTY token, counted from 0 as Parse's *bad counts: the entry a refusal names.
inline bool NthToken(const char* text, int n, const char*& start, size_t& len) {
    const char* p = text ? text : "";
    int k = 0;
    for (bool more = true; more;) {
        more = NextToken(p, start, len);
        if (len == 0) continue;
        if (k == n) return true;
        ++k;
    }
    start = nullptr;
    len = 0;
    return false;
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

#pragma once
// STUB (red-first commit 1 of 2): the shape of the highlight matcher with no rule in it. Parse keeps nothing and
// Classify matches nothing, so test/host/test_prefix_match.cpp must go red on every case that needs the rule.
#include <stddef.h>
#include <stdint.h>

namespace prefixmatch {

constexpr int MAX_ENTRIES = 16;
constexpr int MAX_LEN = 15;

enum class Class : uint8_t { None, Specific, Category };
enum class ParseResult : uint8_t { Ok, TooMany, TooLong };

struct List {
    uint8_t n;
    char entry[MAX_ENTRIES][MAX_LEN + 1];
};

inline ParseResult Parse(const char*, List& out, int* bad) {
    out.n = 0;
    if (bad) *bad = -1;
    return ParseResult::Ok;
}

inline Class Classify(const List&, const char*, const char*, const char*, const char*) {
    return Class::None;
}

}  // namespace prefixmatch

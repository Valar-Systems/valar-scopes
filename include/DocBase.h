#pragma once
// REG-P4-NETWD X2: is a cloud base URL a DOCUMENTATION address (RFC 5737)?
//
// The 4-inch bench envs build CLOUD_FEED_BASE = "https://192.0.2.1" (TEST-NET-1, the Q-ID hold), so every cloud request
// fails by design, and the reachability ladder (NetWatchdog) would escalate against an outage nobody can fix: on a P4 its
// radio-reset rung wipes the C6's config (REG-P4-NOAC, 2026-12-05). netwatch asks this at COMPILE TIME of CLOUD_FEED_BASE,
// so an image built with a real base cannot carry the hold.
//
// True only for an http or https URL whose host is an EXACT dotted quad in 192.0.2.0/24, 198.51.100.0/24 or
// 203.0.113.0/24, followed by the end, a port (':') or a path ('/'). "192.0.20.1", "192.0.2.256" and
// "192.0.2.1.example.com" are not documentation addresses. Pure: no Arduino, graded by test/host/test_doc_base.cpp.
// C++11 constexpr (run.sh builds -std=c++11): one return statement each, recursion instead of loops.

namespace docbase {
namespace detail {

// Index arithmetic, never pointer arithmetic: g++ 5.1 (the host suite's compiler) refuses to compare a pointer into a
// string literal with nullptr in a constant expression. -1 means "no".

// The index just past prefix `p` when `s` has it at index `i`, else -1.
constexpr int Skip(const char* s, int i, const char* p)
{
    return *p == '\0' ? i : (s[i] == *p ? Skip(s, i + 1, p + 1) : -1);
}

// The index where the host starts, else -1.
constexpr int Host(const char* url)
{
    return Skip(url, 0, "https://") >= 0 ? Skip(url, 0, "https://") : Skip(url, 0, "http://");
}

constexpr bool IsDigit(char c) { return c >= '0' && c <= '9'; }
constexpr bool IsHostEnd(char c) { return c == '\0' || c == ':' || c == '/'; }

// The number of digits from index i, counted to at most 4 (4 means "too many for an octet").
constexpr int Digits(const char* s, int i, int n) { return n < 4 && IsDigit(s[i + n]) ? Digits(s, i, n + 1) : n; }
constexpr int Value(const char* s, int i, int n) { return n == 0 ? 0 : Value(s, i, n - 1) * 10 + (s[i + n - 1] - '0'); }

// The length of the octet at index i (1..3 digits, value <= 255), or 0 when there is none.
constexpr int Octet(const char* s, int i)
{
    return Digits(s, i, 0) >= 1 && Digits(s, i, 0) <= 3 && Value(s, i, Digits(s, i, 0)) <= 255 ? Digits(s, i, 0) : 0;
}

// Index i follows a range's three octets and their dot: one octet, then the end of the host.
constexpr bool LastOctetThenEnd(const char* s, int i) { return i >= 0 && Octet(s, i) > 0 && IsHostEnd(s[i + Octet(s, i)]); }

constexpr bool InRange(const char* s, int h)
{
    return h >= 0 && (LastOctetThenEnd(s, Skip(s, h, "192.0.2.")) || LastOctetThenEnd(s, Skip(s, h, "198.51.100.")) ||
                      LastOctetThenEnd(s, Skip(s, h, "203.0.113.")));
}

}  // namespace detail

// `url` must be a NUL-terminated string (netwatch passes the CLOUD_FEED_BASE literal).
constexpr bool IsDocumentationBase(const char* url)
{
#if defined(DOCBASE_SABOTAGE_PREFIX)
    // RED-FIRST ONLY (REG-P4-NETWD AMENDMENT 1): the naive test the host checks must catch.
    return detail::Skip(url, 0, "https://192.0.2") >= 0;
#else
    return detail::InRange(url, detail::Host(url));
#endif
}

}  // namespace docbase

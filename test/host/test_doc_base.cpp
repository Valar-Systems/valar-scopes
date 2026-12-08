// Host test for DocBase.h (REG-P4-NETWD X2): the reachability ladder is held only on an image whose cloud base is an
// RFC 5737 documentation address, decided at compile time. The FALSE cases are the ones that matter most: a wrong TRUE
// on a shipping base would switch the ladder off for the fleet. Red first: -DDOCBASE_SABOTAGE_PREFIX (a naive
// "starts with https://192.0.2" test) must fail exactly cases 2, 6, 7, 10, 11 and 12 (AMENDMENT 1).
#include <cstdio>
#include "../../include/DocBase.h"

using docbase::IsDocumentationBase;

// Constant expressions, as netwatch uses them (cases 1 and 8, which hold under the sabotage too).
static_assert(IsDocumentationBase("https://192.0.2.1"), "the bench base is a documentation address");
static_assert(!IsDocumentationBase("https://scopes.valarsystems.com"), "the production base is not");

static int failures = 0, checks = 0;
static void check(int n, const char* url, bool want)
{
    ++checks;
    const bool got = IsDocumentationBase(url);
    std::printf("  %s %2d \"%s\" -> %s (want %s)\n", got == want ? "ok  " : "FAIL", n, url, got ? "T" : "F", want ? "T" : "F");
    if (got != want) ++failures;
}

int main()
{
    std::printf("doc base (REG-P4-NETWD X2)\n");
    check(1, "https://192.0.2.1", true);
    check(2, "http://192.0.2.1", true);
    check(3, "https://192.0.2.255", true);
    check(4, "https://192.0.2.1:8443", true);
    check(5, "https://192.0.2.1/x", true);
    check(6, "https://198.51.100.7", true);
    check(7, "https://203.0.113.9", true);
    check(8, "https://scopes.valarsystems.com", false);
    check(9, "https://scopes-staging.valarsystems.com", false);
    check(10, "https://192.0.20.1", false);
    check(11, "https://192.0.2.1.example.com", false);
    check(12, "https://192.0.2.256", false);
    check(13, "", false);
    check(14, "ftp://192.0.2.1", false);
    std::printf("doc base: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

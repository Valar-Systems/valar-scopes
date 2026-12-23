// The Date header parser (include/HttpDate.h; REG-H74). Every refusal sits beside a date that must parse, so a parser
// that refuses everything, or one that accepts anything, cannot pass. The epochs are written out, not computed here.
#include "../../include/HttpDate.h"
#include <cstdio>
static int checks = 0, failures = 0;
static void ck(bool ok, const char* w) { ++checks; if (!ok) { ++failures; std::printf("  FAIL  %s\n", w); } }
using httpdate::Parse;

int main()
{
    std::printf("== the HTTP Date header ==\n");
    ck(Parse("Sun, 06 Nov 1994 08:49:37 GMT") == 784111777L, "H1 RFC 9110's own example");
    ck(Parse("Wed, 23 Dec 2026 03:22:55 GMT") == 1797996175L, "H2 a December 2026 date");
    ck(Parse("Thu, 29 Feb 2024 00:00:00 GMT") == 1709164800L, "H3 29 February in a leap year");
    ck(Parse("Thu, 31 Dec 2026 23:59:59 GMT") + 1 == Parse("Fri, 01 Jan 2027 00:00:00 GMT"), "H4 the year turns in one second");
    ck(Parse("Fri, 01 Jan 2027 00:00:00 GMT") == 1798761600L, "H5 ...onto the right one");
    ck(Parse(nullptr) == 0 && Parse("") == 0, "H6 no header: 0");
    ck(Parse("Wed, 23 Dec 2026 03:22:55 UTC") == 0, "H7 not GMT: 0");
    ck(Parse("Wed, 23 dec 2026 03:22:55 GMT") == 0, "H8 a month that is not one: 0");
    ck(Parse("Sun, 29 Feb 2026 03:22:55 GMT") == 0, "H9 29 February in a common year: 0, never 1 March");
    ck(Parse("Wed, 23 Dec 2026 24:00:00 GMT") == 0 && Parse("Wed, 23 Dec 2026 03:22:60 GMT") == 0, "H10 no such time of day: 0");
    ck(Parse("Wed, 23 Dec 2026 03:22:55 GMT ") == 0 && Parse("23 Dec 2026 03:22:55 GMT") == 0, "H11 longer or shorter: 0");
    ck(Parse("Tue, 23 Dec 2026 03:22:55 GMT") == 0, "H12 the wrong weekday: 0");
    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

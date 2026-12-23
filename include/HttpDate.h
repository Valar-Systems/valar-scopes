#pragma once
// An HTTP Date header as epoch seconds (RFC 9110's IMF-fixdate: "Tue, 22 Dec 2026 03:22:55 GMT"). Pure, so
// test/host/test_http_date.cpp holds it. PictureAge.h's NowFor is the one user: it judges a cloud picture's age by the
// time in the reply that brought it.
//
// STRICT, AND 0 FOR ANYTHING ELSE. Nothing is clamped or guessed: a date that is not exactly this shape, or that names
// a day that does not exist, is not a time, and the caller falls back to the board's own clock.
#include <cstdint>
#include <cstring>

namespace httpdate {

// Days from 1970-01-01 to y-m-d (proleptic Gregorian; Howard Hinnant's days_from_civil, for y >= 1970).
inline long DaysFromCivil(int y, int m, int d)
{
    y -= m <= 2;
    const long era = y / 400;
    const long yoe = y - era * 400;
    const long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + doe - 719468L;
}

inline int Digits(const char* s, int n)   // n decimal digits, or -1
{
    int v = 0;
    for (int i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

inline long Parse(const char* s)
{
    //                 0         1         2
    //                 01234567890123456789012345678
    // the shape       Tue, 22 Dec 2026 03:22:55 GMT
    if (s == nullptr || std::strlen(s) != 29) return 0;
    if (s[3] != ',' || s[4] != ' ' || s[7] != ' ' || s[11] != ' ' || s[16] != ' ' || s[19] != ':' || s[22] != ':' ||
        std::strcmp(s + 25, " GMT") != 0)
        return 0;
    static const char MONTHS[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    static const char DAYS[] = "ThuFriSatSunMonTueWed";   // 1970-01-01 was a Thursday
    int m = 0;
    while (m < 12 && std::strncmp(MONTHS + m * 3, s + 8, 3) != 0) m++;
    if (m == 12) return 0;
    m++;
    const int d = Digits(s + 5, 2), y = Digits(s + 12, 4);
    const int hh = Digits(s + 17, 2), mm = Digits(s + 20, 2), ss = Digits(s + 23, 2);
    if (d < 1 || y < 1970 || y > 2037 || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 59) return 0;
    static const int LEN[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    const bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    if (d > LEN[m - 1] + (m == 2 && leap ? 1 : 0)) return 0;
    const long days = DaysFromCivil(y, m, d);
    if (std::strncmp(DAYS + (days % 7) * 3, s, 3) != 0) return 0;   // the weekday must agree: a garbled date is no date
    return days * 86400L + hh * 3600L + mm * 60L + ss;
}

}  // namespace httpdate

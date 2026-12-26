#pragma once
/* test_reset_join.cpp's Arduino.h: the shared shim's String, plus a Serial that keeps what was printed, so the test
 * can read factoryreset::Perform's audit line. */
#include "../arduino_shim/Arduino.h"

#include <cstdarg>
#include <cstdio>
#include <string>

struct ResetFakeSerial
{
    std::string said;
    int printf(const char* f, ...)
    {
        char b[512];
        va_list a;
        va_start(a, f);
        const int n = vsnprintf(b, sizeof b, f, a);
        va_end(a);
        said += b;
        return n;
    }
    void println(const char* s)
    {
        said += s;
        said += '\n';
    }
    void println() { said += '\n'; }
};
inline ResetFakeSerial& TheResetSerial()
{
    static ResetFakeSerial s;
    return s;
}
#define Serial TheResetSerial()

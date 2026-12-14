// The poll pace in the WEB build: BLIPSCOPE_WEB_RENDERER defined (include/PollCadence.h; docs/poll-share.md). Row P7: the
// board's own share never applies there, so a tab asks exactly as before. The device's rows are test_poll_share.cpp's.
//
//   test_poll_share_web.exe      exit 0 all pass, 1 a check failed
#define BLIPSCOPE_WEB_RENDERER
#include <cstdio>
#include <initializer_list>

#include "../../include/PollCadence.h"

int main()
{
    const uint32_t OWN[] = {0u, 1u, 4999u, 14999u, 37123u, 59999u, 123456789u, 0xFFFFFFFFu};
    const unsigned long PACE[] = {1000, 5000, 15000, 60000, 90000};
    bool p7 = true;
    for (uint32_t own : OWN)
        for (unsigned long from : PACE)
            for (unsigned long to : PACE)
                for (unsigned long since : {0UL, to / 2, to - 1, to, to + 1}) {
                    pollcadence::Pace p;
                    pollcadence::RequestDue(p, 0, from, 0);   // at `from` for a while, nothing pending
                    p7 &= pollcadence::RequestDue(p, since, to, own) == (since >= to);
                }
    std::printf("  %s  P7 the web build asks exactly as before, at every change, the slower ones included\n", p7 ? "ok  " : "FAIL");
    std::printf("poll share (web): 1 checks, %d failures\n", p7 ? 0 : 1);
    return p7 ? 0 : 1;
}

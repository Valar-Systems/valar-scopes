#pragma once
/* The board's named memory, which a test can refuse. abort() on the board is a restart: here it throws Restarted, and the
 * test then looks at what was saved. */
#include <Preferences.h>
#include <cstdlib>
#include <stdlib.h>   // before the name is taken: it says `using std::abort`
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
struct Restarted {};
inline void* heap_caps_malloc(size_t n, unsigned caps)
{
    fakebook::State& s = fakebook::The();
    ++s.asked;
    if (!(caps & MALLOC_CAP_SPIRAM) && !s.lastRefused) ++s.notPsram;   // asked for any memory without PSRAM having said no
    s.lastRefused = s.refuseFrom != 0 && s.asked >= s.refuseFrom && s.asked < s.refuseFrom + s.refuseCount;
    return s.lastRefused ? nullptr : malloc(n);
}
inline void heap_caps_free(void* p) { free(p); }
[[noreturn]] inline void Restart() { throw Restarted(); }
#define abort Restart

#pragma once
/* test_reset_join.cpp's stand-in for include/WiFiManagerHelpers.h: only what the REAL src/FactoryReset.cpp takes from
 * it. The namespace names are the REAL ones, from include/WifiNvsNames.h, which the real header reads too.
 * ForgetFastAp() does what the real one does: open "wifi-fast" read-write and clear it. */
#include <Preferences.h>

#include "WifiNvsNames.h"

namespace WiFiManagerHelpers
{
    namespace detail
    {
        using wifinvs::FAST_NS;
        using wifinvs::JOIN_NS;
    }

    inline void ForgetFastAp()
    {
        Preferences p;
        if (!p.begin(detail::FAST_NS, false)) return;
        p.clear();
        p.end();
    }
}

#pragma once
/* test_reset_join.cpp's stand-in for include/HostWifiCopyEsp.h, as on an S3: WIFI_CREDS_ON_HOST is false, so
 * factoryreset::Perform never runs the P4 branch. The two names exist only so that discarded `if constexpr` branch
 * still resolves; nothing calls them. */
namespace variant
{
    constexpr bool WIFI_CREDS_ON_HOST = false;
}

namespace hostwifi
{
    namespace esp
    {
        constexpr const char* NS = "wifi-host";
    }
    inline bool Forget() { return false; }
}

// WifiNvsNames.h -- the NVS namespace names the Wi-Fi join path keeps, in ONE place.
//
// WiFiManagerHelpers.h writes these namespaces and factoryreset::Perform (src/FactoryReset.cpp) clears them, so both
// read the names from here rather than each spelling them. test/host/test_reset_join.cpp reads them from here too: a
// renamed namespace cannot pass the host test while the device clears a different one.
#ifndef BLIPSCOPE_WIFI_NVS_NAMES_H
#define BLIPSCOPE_WIFI_NVS_NAMES_H

namespace wifinvs
{
    /// The pinned AP hint (channel + BSSID) for the next boot's fast join.
    constexpr char FAST_NS[] = "wifi-fast";

    /// The join record: "fails" (consecutive failed boots, which stretch the portal) and "lastfail" (the last
    /// failure's reason, which the setup screen's title names). Cleared by a successful join, and by a Wi-Fi or
    /// factory reset, because both are about the network the device was given. And "oldkept" (WifiKeepEsp.h), which
    /// only a join from the setup page or a reset clears.
    constexpr char JOIN_NS[] = "wifi-join";
}

#endif  // BLIPSCOPE_WIFI_NVS_NAMES_H

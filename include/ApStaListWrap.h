// ApStaListWrap -- the P4's answer to "how many phones are on the setup network"
// (REG-P4-STALIST, fix b3). See src/ApStaListWrap.cpp.
//
// The switch is the P4 env's pair of build flags, side by side in platformio.ini:
// -DBLIPSCOPE_WRAP_AP_STA_LIST and -Wl,--wrap=esp_wifi_ap_get_sta_list. A
// link-level wrap is not a variant:: behaviour flag; keeping the macro next to the
// -Wl flag means the wrapper exists exactly where the wrap is requested, and every
// other env compiles Install() as nothing.

#ifndef BLIPSCOPE_AP_STA_LIST_WRAP_H
#define BLIPSCOPE_AP_STA_LIST_WRAP_H

namespace apsta
{
#ifdef BLIPSCOPE_WRAP_AP_STA_LIST
    /// Registers the AP connect/disconnect/start/stop events that keep the count.
    /// main.cpp, before ConfigureWiFiManager (before any portal can start).
    void Install();
#else
    inline void Install() {}
#endif
}

#endif  // BLIPSCOPE_AP_STA_LIST_WRAP_H

// ApStaListWrap -- on the P4, esp_wifi_ap_get_sta_list() answered from the radio's
// events instead of an RPC to the C6 (REG-P4-STALIST, fix b3).
//
// WHY A LINK-TIME WRAP. Two callers polled the station list and both crashed in
// reh4b: our setup-screen watcher (SetupStationCount -> WiFi.softAPgetStationNum)
// and WiFiManager's own portal-timeout check (configPortalHasTimeout ->
// WiFi_softap_num_stations). Both end in esp_wifi_ap_get_sta_list(), which on a P4
// is an RPC whose wrapper dereferences a NULL response when the C6 does not answer
// (esp_hosted rpc_wrap.c:1866). -Wl,--wrap=esp_wifi_ap_get_sta_list in the P4 env
// sends every caller here, with no edit to either library. Whether the wrap took is
// read on the built ELF (the build slot), never assumed: a reference that lives
// inside a precompiled object the wrap cannot see would still reach the RPC.
//
// Compiled only where the wrap is requested (-DBLIPSCOPE_WRAP_AP_STA_LIST, set
// beside the -Wl flag in [env:blipscope-p4-40]). No other image contains any of it.

#ifdef BLIPSCOPE_WRAP_AP_STA_LIST

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <cstring>

#include "ApStaListWrap.h"
#include "ApStationCount.h"
#include "variants/Variant.h"

static_assert(variant::WIFI_CREDS_ON_HOST,
              "the station-list wrap is for a radio behind ESP-Hosted (the P4) only");

namespace
{
    apsta::Counter g_count;
}

namespace apsta
{
    void Install()
    {
        static bool installed = false;
        if (installed) return;
        installed = true;
        // WiFi event task: an atomic counter and nothing else -- no SPI, no logging
        // of the phone's MAC (it is the customer's device).
        WiFi.onEvent([](arduino_event_id_t event, arduino_event_info_t) {
            switch (event) {
                case ARDUINO_EVENT_WIFI_AP_START:
                case ARDUINO_EVENT_WIFI_AP_STOP:          g_count.Reset();        break;
                case ARDUINO_EVENT_WIFI_AP_STACONNECTED:    g_count.Connected();    break;
                case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED: g_count.Disconnected(); break;
                default: break;
            }
        });
    }
}

extern "C" esp_err_t __wrap_esp_wifi_ap_get_sta_list(wifi_sta_list_t* sta)
{
    if (!sta) return ESP_ERR_INVALID_ARG;
    std::memset(sta, 0, sizeof *sta);
    const int n = g_count.Count();
    const int cap = (int)(sizeof sta->sta / sizeof sta->sta[0]);
    if (n > cap) {
        // An impossible count KNOWS something: disconnect events were lost. Say so
        // once, and report no more stations than the list can hold, because a
        // caller that walks sta[] up to num must not run off its end.
        static bool said = false;
        if (!said) {
            said = true;
            Serial.printf("[setup] station count %d exceeds the AP's %d -- disconnect events were lost\n", n, cap);
        }
    }
    sta->num = n > cap ? cap : n;
    return ESP_OK;
}

#endif  // BLIPSCOPE_WRAP_AP_STA_LIST

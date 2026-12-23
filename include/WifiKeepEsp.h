#pragma once

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <string.h>

#include "WifiKeep.h"
#include "variants/Variant.h"

/** The board's side of WifiKeep.h. The only file that calls esp_wifi_set_storage (check_wifi_keep_wired.py, K5). */
namespace wifikeep {

struct EspDriver {
    typedef wifi_config_t Config;
    bool StoreInRam() { return esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK; }
    bool StoreInFlash() { return esp_wifi_set_storage(WIFI_STORAGE_FLASH) == ESP_OK; }
    bool Read(Config& c) { return esp_wifi_get_config(WIFI_IF_STA, &c) == ESP_OK; }
    bool Write(Config& c) { return esp_wifi_set_config(WIFI_IF_STA, &c) == ESP_OK; }
    bool JoinedTo(const Config& c)
    {
        wifi_ap_record_t ap = {};
        if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
        return c.sta.ssid[0] != 0 &&
               strncmp(reinterpret_cast<const char*>(c.sta.ssid), reinterpret_cast<const char*>(ap.ssid), sizeof c.sta.ssid) == 0;
    }
    void Wipe(Config& c) { memset(&c, 0, sizeof c); }
};

/** Loop task only: the setup page's Save and the join both run there. */
inline State& TheState() { static State s; return s; }

inline void AtSaveNow(bool tries, bool networkSaved)
{
    EspDriver d;
    if (!AtSave(TheState(), d, tries, networkSaved, variant::WIFI_CREDS_ON_HOST))
        Serial.println("[WiFi] the driver would not keep the new network in RAM: a failed join loses the old one");
}

inline void AfterJoinNow()
{
    EspDriver d;
    const Kept k = AfterJoin(TheState(), d);
    if (k != Kept::NotHeld) Serial.printf("[WiFi] the joined network: %s\n", Name(k));
}

/**
 * Before the saved Wi-Fi is erased. With the driver on RAM the erase would clear only the RAM copy, and the unit would
 * rejoin the network it was told to forget. Before the driver is up this is refused, and it then starts on flash anyway.
 */
inline void BeforeForget()
{
    if constexpr (!variant::WIFI_CREDS_ON_HOST) {
        EspDriver d;
        d.StoreInFlash();
    }
}

} // namespace wifikeep

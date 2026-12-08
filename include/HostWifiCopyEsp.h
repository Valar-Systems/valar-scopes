// HostWifiCopyEsp -- the ESP side of HostWifiCopy (REG-WIFI-HOST).
//
// The radio is the SDK's station config (on a P4: the C6, over ESP-Hosted).
// The store is the P4's own NVS, in its OWN namespace "wifi-host", which
// nothing else uses and factoryreset::Perform clears. Every entry point is
// empty unless variant::WIFI_CREDS_ON_HOST -- the S3s keep their credentials in
// the SDK's store and compile none of this.
//
// NEVER PRINTS A VALUE. The two log lines carry hostwifi::Name()'s constant
// tokens; the network name and the password stay in NVS and in the radio.

#ifndef BLIPSCOPE_HOST_WIFI_COPY_ESP_H
#define BLIPSCOPE_HOST_WIFI_COPY_ESP_H

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_wifi.h>
#include <cstring>

#include "HostWifiCopy.h"
#include "variants/Variant.h"

namespace hostwifi
{
    namespace esp
    {
        constexpr const char* NS = "wifi-host";

        inline bool RadioRead(void*, Pair& out)
        {
            wifi_config_t conf{};
            if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return false;
            FromRaw(conf.sta.ssid, sizeof conf.sta.ssid, conf.sta.password, sizeof conf.sta.password, out);
            return true;
        }

        // Starts from the driver's current station config, so every field this
        // does not own keeps its value; only the name and the password change.
        inline bool RadioWrite(void*, const Pair& in)
        {
            wifi_config_t conf{};
            if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return false;
            std::memset(conf.sta.ssid, 0, sizeof conf.sta.ssid);
            std::memset(conf.sta.password, 0, sizeof conf.sta.password);
            std::memcpy(conf.sta.ssid, in.ssid, std::strlen(in.ssid));       // <= 32: a Pair cannot hold more
            std::memcpy(conf.sta.password, in.pass, std::strlen(in.pass));   // <= 64
            return esp_wifi_set_config(WIFI_IF_STA, &conf) == ESP_OK;
        }

        inline bool StoreLoad(void*, Pair& out)
        {
            Preferences p;
            if (!p.begin(NS, true)) return false;   // no namespace yet: never kept a pair
            const String s = p.getString("s", "");
            const String w = p.getString("p", "");
            p.end();
            // An over-long stored value is REFUSED by FromStrings and reads as no copy -- never truncated.
            return !s.isEmpty() && FromStrings(s.c_str(), w.c_str(), out);
        }

        inline bool StoreSave(void*, const Pair& in)
        {
            Preferences p;
            if (!p.begin(NS, false)) return false;
            const bool ok = p.putString("s", in.ssid) == std::strlen(in.ssid) &&
                            p.putString("p", in.pass) == std::strlen(in.pass);
            p.end();
            return ok;
        }

        inline Radio TheRadio() { return Radio{nullptr, &RadioRead, &RadioWrite}; }
        inline Store TheStore() { return Store{nullptr, &StoreLoad, &StoreSave}; }
    }

    /// D2 -- main.cpp, BEFORE ConfigureWiFiManager asks whether credentials exist.
    inline void SeedAtBoot()
    {
        if constexpr (variant::WIFI_CREDS_ON_HOST) {
            WiFi.mode(WIFI_STA);   // the radio cannot answer get/set_config before its driver is up
            const Seed s = SeedRadio(esp::TheRadio(), esp::TheStore());
            Serial.printf("[WiFi] host copy at boot: %s\n", Name(s));
        }
    }

    /// X1 (REG-P4-NETWD) -- NetWatchdog's radio-reset rung, between WiFi.mode(WIFI_STA)
    /// and WiFi.begin(). The rung re-initialises the driver, and on a P4 that empties
    /// the C6's RAM-only config exactly as a restart does: on 2026-12-05 its begin()
    /// failed "ESP_ERR_WIFI_SSID" and the board stayed offline. The same core as the
    /// boot seed, so a radio that kept its network is left alone.
    inline void ReseedAfterReinit()
    {
        if constexpr (variant::WIFI_CREDS_ON_HOST) {
            const Seed s = SeedRadio(esp::TheRadio(), esp::TheStore());
            Serial.printf("[WiFi] host copy after a radio reset: %s\n", Name(s));
        }
    }

    /// D3 -- main.cpp, once `connected` is true and BEFORE the provisioning
    /// restart: on a P4 that restart is exactly what loses the credentials.
    inline void KeepIfJoined()
    {
        if constexpr (variant::WIFI_CREDS_ON_HOST) {
            const Keep k = KeepAfterJoin(esp::TheRadio(), esp::TheStore());
            Serial.printf("[WiFi] host copy after the join: %s\n", Name(k));
        }
    }

    /// REG-P4-STALIST fix (a) -- main.cpp, right before wm.autoConnect(). autoConnect
    /// re-initialises the Wi-Fi driver, which on a P4 wipes the radio's RAM-only
    /// config, seed included. A pair in WiFiManager's own memory survives it:
    /// autoConnect joins with connectWifi(_defaultssid, _defaultpass)
    /// (WiFiManager.cpp:350). PRIVACY: in WiFiManager 2.0.17 the preloaded pair is
    /// read only by that connect, never by a page (REG-P4-STALIST's gate).
    inline void PreloadInto(WiFiManager& wm)
    {
        if constexpr (variant::WIFI_CREDS_ON_HOST) {
            Pair p;
            const Preload r = PreloadPair(esp::TheStore(), p);
            if (r == Preload::Handed) wm.preloadWiFi(String(p.ssid), String(p.pass));
            std::memset(&p, 0, sizeof p);   // this copy of the password does not outlive the call
            Serial.printf("[WiFi] host copy for the join: %s\n", Name(r));
        }
    }

    /// D4 -- factoryreset::Perform. True when a copy namespace was cleared.
    inline bool Forget()
    {
        if constexpr (variant::WIFI_CREDS_ON_HOST) {
            Preferences p;
            if (!p.begin(esp::NS, false)) return false;
            const bool ok = p.clear();
            p.end();
            return ok;
        }
        return false;
    }
}

#endif  // BLIPSCOPE_HOST_WIFI_COPY_ESP_H

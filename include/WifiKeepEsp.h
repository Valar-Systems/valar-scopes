#pragma once

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <nvs.h>
#include <string.h>

#include "WifiKeep.h"
#include "WifiNvsNames.h"
#include "variants/Variant.h"

/** The board's side of WifiKeep.h. The only file that calls esp_wifi_set_storage (check_wifi_keep_wired.py, K5) and that
    reads the driver's own storage (K8). Nothing here prints what it read. */
namespace wifikeep {

struct EspDriver {
    typedef wifi_config_t Config;
    bool StoreInRam() { return esp_wifi_set_storage(WIFI_STORAGE_RAM) == ESP_OK; }
    bool StoreInFlash() { return esp_wifi_set_storage(WIFI_STORAGE_FLASH) == ESP_OK; }
    bool Read(Config& c) { return esp_wifi_get_config(WIFI_IF_STA, &c) == ESP_OK; }
    /** A copy goes to the driver, so that the caller's config is the same for a second try. */
    bool Write(const Config& c)
    {
        Config w = c;
        const bool ok = esp_wifi_set_config(WIFI_IF_STA, &w) == ESP_OK;
        Wipe(w);
        return ok;
    }
    /** The one harmless field the driver compares. Not 3: it takes 0 and 3 for the same. */
    void Change(Config& c) { c.sta.listen_interval = c.sta.listen_interval == 10 ? 11 : 10; }
    /** An empty config that still differs from the one it was. */
    void Blank(Config& c)
    {
        const uint16_t was = c.sta.listen_interval;
        Wipe(c);
        c.sta.listen_interval = was == 10 ? 11 : 10;
    }
    Stored InFlash(const Config& c)
    {
        nvs_handle_t h;
        if (nvs_open("nvs.net80211", NVS_READONLY, &h) != ESP_OK) return Stored::CannotSay;
        uint8_t name[NAME_BLOB] = {}, password[PASSWORD_BLOB] = {};
        size_t n = sizeof name, p = sizeof password;
        const bool read = nvs_get_blob(h, "sta.ssid", name, &n) == ESP_OK && nvs_get_blob(h, "sta.pswd", password, &p) == ESP_OK;
        nvs_close(h);
        const Stored s = read ? Holds(name, n, password, p, c.sta.ssid, c.sta.password) : Stored::CannotSay;
        WipeBytes(name, sizeof name);
        WipeBytes(password, sizeof password);
        return s;
    }
    bool JoinedTo(const Config& c)
    {
        wifi_ap_record_t ap = {};
        if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return false;
        return c.sta.ssid[0] != 0 &&
               strncmp(reinterpret_cast<const char*>(c.sta.ssid), reinterpret_cast<const char*>(ap.ssid), sizeof c.sta.ssid) == 0;
    }
    void Wipe(Config& c) { WipeBytes(&c, sizeof c); }
    /** volatile: the compiler may drop a memset of something nobody reads again. */
    static void WipeBytes(void* at, size_t n)
    {
        volatile uint8_t* b = static_cast<volatile uint8_t*>(at);
        while (n--) *b++ = 0;
    }
};

/** Written on the loop task only: the setup page's Save and the join both run there. The setup screen's task reads `held`. */
inline State& TheState() { static State s; return s; }

inline void AtSaveNow(bool tries, bool networkSaved)
{
    EspDriver d;
    if (!AtSave(TheState(), d, tries, networkSaved, variant::WIFI_CREDS_ON_HOST))
        Serial.println("[WiFi] the driver would not keep the new network in RAM: a failed join loses the old one");
}

/** False: the unit joined, and it will not find this network again after the restart. The mark for the settings page says so. */
inline bool AfterJoinNow()
{
    EspDriver d;
    const unsigned long t = millis();
    const Kept k = AfterJoin(TheState(), d);
    if (k != Kept::NotHeld) Serial.printf("[WiFi] the joined network: %s (%lu ms)\n", Name(k), millis() - t);
    return Saved(k);
}

/**
 * Before the saved Wi-Fi is erased. With the driver on RAM the erase would clear only the RAM copy, and the unit would
 * rejoin the network it was told to forget. Before the driver is up this is refused, and it then starts on flash anyway.
 */
inline void BeforeForget()
{
    if constexpr (!variant::WIFI_CREDS_ON_HOST) {
        EspDriver d;
        BeforeErase(TheState(), d);
    }
}

/**
 * "The unit went back to the network it had": a yes or no for the settings page, never a name. Set when a Save held in RAM
 * has failed, or has joined and could not be stored; gone at a join from the setup page, and at both resets, which clear
 * this namespace. The stored failure ("lastfail") can't say it: a new unit that joins late with the pair it was given
 * stores one too.
 */
inline void MarkOldKept(bool on)
{
    Preferences p;
    if (!p.begin(wifinvs::JOIN_NS, false)) return;
    if (on) p.putBool("oldkept", true);
    else if (p.isKey("oldkept")) p.remove("oldkept");
    p.end();
}

inline bool OldKept()
{
    Preferences p;
    return p.begin(wifinvs::JOIN_NS, true) && p.getBool("oldkept", false);
}

} // namespace wifikeep

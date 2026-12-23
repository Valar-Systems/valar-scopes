#ifndef SAVED_WIFI_H
#define SAVED_WIFI_H

#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <esp_wifi.h>
#include <cstring>

#include "variants/Variant.h"

/**
 * H0 (v21): a board finds a NEW router that has the same name and password.
 *
 * TryFastJoin() gives WiFi.begin() the last router's address, and the core SAVES that address with the name and the
 * password (bssid_set = 1). After a miss, ForgetFastAp() drops our own note but not the saved address, and autoConnect's
 * WiFi.begin() without arguments sets the saved config again, address and all: every later try and every later start
 * asked for the router that was gone.
 *
 * So autoConnect gets the saved name and password as a pair, and joins with WiFi.begin(name, password, 0, NULL), as a
 * Save on the setup page does. That saves the pair without an address. ALWAYS, not only after a missed fast join: a board
 * that is stuck already has no note left, so it never tries a fast join.
 *
 * Nothing here prints. On a 4-inch (WIFI_CREDS_ON_HOST) hostwifi::PreloadInto already does this from the P4's own copy.
 */
namespace savedwifi {

/** Right before autoConnect. False when nothing is saved, or on a 4-inch: autoConnect then does what it did before. */
inline bool HandOver(WiFiManager& wm)
{
    if (variant::WIFI_CREDS_ON_HOST) return false;
    wifi_config_t conf = {};
    if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK || conf.sta.ssid[0] == 0) return false;
    // A 32-character name and a 64-character key fill their fields without an end mark, so each gets one here.
    char name[sizeof conf.sta.ssid + 1] = {};
    char pass[sizeof conf.sta.password + 1] = {};
    std::memcpy(name, conf.sta.ssid, sizeof conf.sta.ssid);
    std::memcpy(pass, conf.sta.password, sizeof conf.sta.password);
    wm.preloadWiFi(String(name), String(pass));
    std::memset(name, 0, sizeof name);
    std::memset(pass, 0, sizeof pass);
    std::memset(&conf, 0, sizeof conf);
    return true;
}

/**
 * Right after autoConnect, joined or not.
 *   - WiFiManager's join with a pair ends in WiFi.persistent(false). The core reads that at every start of the driver and
 *     then keeps the config in RAM only; NetWatchdog's radio reset is such a start. So it is set back.
 *   - wm is a global: without this it would hold the pair for as long as the board runs.
 */
inline void TakeBack(WiFiManager& wm)
{
    if (variant::WIFI_CREDS_ON_HOST) return;
    WiFi.persistent(true);
    wm.preloadWiFi(String(""), String(""));
}

}   // namespace savedwifi

#endif   // SAVED_WIFI_H

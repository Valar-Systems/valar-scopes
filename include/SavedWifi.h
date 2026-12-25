#ifndef SAVED_WIFI_H
#define SAVED_WIFI_H

#include <Arduino.h>
#include <WiFi.h>
#include <esp_wifi.h>
#include <cstring>

#include "variants/Variant.h"

/**
 * H0 (v21): a board finds a NEW router that has the same name and password.
 *
 * TryFastJoin() gives WiFi.begin() the last router's address, and the core SAVES that address with the name and the
 * password (bssid_set = 1). After a miss, ForgetFastAp() drops our own note but not the saved address, and autoConnect
 * joins with the saved config as it is: every later try and every later start asked for the router that was gone.
 *
 * So the address comes out of the saved config right before autoConnect, which then runs exactly as it always has. ALWAYS
 * when there is one, not only after a missed fast join: a board that is stuck already has no note left, so it never tries
 * a fast join.
 *
 * NOT by giving WiFiManager the name and password (preloadWiFi), which was the first form of this. The core's
 * connect(name, ...) ERASES the saved network before it writes the new one when a link is up that has no address yet
 * (STA.cpp, disconnect(true)), so with a slow router every retry left flash without a network for a moment.
 */
namespace savedwifi {

enum class Freed : uint8_t { NothingToDo, Done, Refused };

/** Right before autoConnect. Without a saved address it writes nothing and leaves a running driver alone. */
inline Freed ForgetOldRouter()
{
    if (variant::WIFI_CREDS_ON_HOST) return Freed::NothingToDo;   // 4-inch: hostwifi::PreloadInto; a restart empties its radio
    WiFi.mode(WIFI_STA);   // the saved config can't be read before the driver runs; does nothing when it does
    wifi_config_t conf = {};
    if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK || conf.sta.ssid[0] == 0 || !conf.sta.bssid_set)
        return Freed::NothingToDo;
    // The driver starts afresh first (autoConnect does the same again). The missed fast join has only just ended: a driver
    // that is still connecting refuses a new config, and the core's own retry could write the old one back.
    WiFi.mode(WIFI_OFF);
    WiFi.mode(WIFI_STA);
    // The same config again, so the name and the password are never out of flash.
    conf.sta.bssid_set = false;
    std::memset(conf.sta.bssid, 0, sizeof conf.sta.bssid);
    conf.sta.channel = 0;
    const bool ok = esp_wifi_set_config(WIFI_IF_STA, &conf) == ESP_OK;
    std::memset(&conf, 0, sizeof conf);
    if (!ok) Serial.println("[WiFi] the old router's address is still saved: the driver refused the change");
    return ok ? Freed::Done : Freed::Refused;
}

}   // namespace savedwifi

#endif   // SAVED_WIFI_H

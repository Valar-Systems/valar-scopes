#pragma once
/* test_saved_wifi.cpp's WiFiManager, written from 2.0.17's WiFiManager.cpp:
 *   autoConnect :280-355         a name is set, so the driver is stopped and started again; then connectWifi(preloaded pair)
 *   connectWifi :1042-1070       with a name: wifiConnectNew; without: wifiConnectDefault. 5 tries of 15 s
 *   wifiConnectNew :1105-1120    persistent(true), WiFi.begin(name, password, 0, NULL), persistent(FALSE)
 *   wifiConnectDefault :1127     WiFi.begin() without arguments */
#include "WiFi.h"

struct WiFiManager
{
    String _defaultssid, _defaultpass;
    bool portal;
    WiFiManager() : portal(false) {}
    bool preloadWiFi(String name, String pass) { _defaultssid = name; _defaultpass = pass; return true; }
    bool autoConnect(const char*)
    {
        WiFi.mode(WIFI_OFF);
        WiFi.mode(WIFI_STA);
        for (int i = 0; i < 5; ++i) {
            if (!_defaultssid.isEmpty()) {
                WiFi.persistent(true);
                WiFi.begin(_defaultssid.c_str(), _defaultpass.c_str(), 0, nullptr);
                WiFi.persistent(false);
            } else if (sim::W().ram.sta.ssid[0] != 0) {
                WiFi.begin();
            }
            for (int k = 0; k < 150; ++k) {
                if (WiFi.status() == WL_CONNECTED) return true;
                sim::W().now += 100;
            }
        }
        portal = true;
        return false;
    }
};

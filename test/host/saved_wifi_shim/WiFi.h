#pragma once
/* test_saved_wifi.cpp's made-up Wi-Fi: the air, the driver with its RAM and its flash, and the part of the core (3.3.9)
 * that our code and WiFiManager go through. No radio, no closed driver. Written from:
 *   STA.cpp STAClass::connect(...)      a call WITH arguments builds a new config, address included, and saves it; when a
 *                                       link is up it first saves an EMPTY one (disconnect(true))
 *   STA.cpp STAClass::connect()         a call WITHOUT arguments sets the saved config again as it is; when a link is up it
 *                                       leaves it alone
 *   WiFiGeneric.cpp:609, :299-301       at every start of the driver the "persistent" flag decides: flash, or RAM only
 * ASSUMED from the driver's header (esp_wifi_types_generic.h:555-557), not proven by this test: with bssid_set the driver
 * joins only that address; the channel is only a hint; a driver that is still connecting refuses a new config
 * (ESP_ERR_WIFI_STATE). The bench rows of H0 are there for the first two. */
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "Arduino.h"

typedef int esp_err_t;
enum { ESP_OK = 0, ESP_ERR_WIFI_NOT_INIT = 0x3001, ESP_ERR_WIFI_STATE = 0x3006, WIFI_IF_STA = 0, WIFI_OFF = 0, WIFI_STA = 1 };
enum wl_status_t { WL_CONNECTED = 3, WL_DISCONNECTED = 6 };
struct StaConfig { uint8_t ssid[32]; uint8_t password[64]; bool bssid_set; uint8_t bssid[6]; uint8_t channel; int threshold; };
struct wifi_config_t { StaConfig sta; };

namespace sim
{
struct Ap { std::string name, pass; uint8_t id; int channel, rssi; bool up; };
struct World
{
    std::vector<Ap> air;
    wifi_config_t flash, ram;
    bool toFlash;          // where the running driver keeps its config
    int mode, joined;      // joined: an index into air, or -1
    unsigned long now, addressesFrom, busyUntil;   // the router gives addresses from then on; the driver is connecting until then
    bool refuse;                                   // the driver refuses every new config
    int writes, empty, starts, links;              // configs saved; saved EMPTY over a network; driver starts; links started
    std::map<std::string, std::string> nvs;
};
inline World& W() { static World w = World(); return w; }
inline bool Is(const uint8_t* field, size_t n, const std::string& s)
{
    std::string f(reinterpret_cast<const char*>(field), n);
    return f.substr(0, f.find('\0')) == s;
}
inline void Address(uint8_t id, uint8_t* out) { std::memset(out, 0, 6); out[0] = 2; out[5] = id; }
inline void Connect()
{
    World& w = W();
    w.joined = -1;
    ++w.links;
    for (size_t i = 0; i < w.air.size(); ++i) {
        const Ap& a = w.air[i];
        uint8_t mac[6];
        Address(a.id, mac);
        if (!a.up || !Is(w.ram.sta.ssid, 32, a.name) || !Is(w.ram.sta.password, 64, a.pass)) continue;
        if (w.ram.sta.bssid_set && std::memcmp(w.ram.sta.bssid, mac, 6) != 0) continue;
        if (w.joined < 0 || a.rssi > w.air[w.joined].rssi) w.joined = static_cast<int>(i);
    }
    w.busyUntil = w.joined < 0 ? w.now + 10000 : 0;
}
}   // namespace sim

inline esp_err_t esp_wifi_get_config(int, wifi_config_t* c)
{
    if (sim::W().mode == WIFI_OFF) return ESP_ERR_WIFI_NOT_INIT;
    *c = sim::W().ram;
    return ESP_OK;
}
inline esp_err_t esp_wifi_set_config(int, wifi_config_t* c)
{
    sim::World& w = sim::W();
    if (w.refuse || w.now < w.busyUntil) return ESP_ERR_WIFI_STATE;
    ++w.writes;
    w.empty += w.toFlash && w.flash.sta.ssid[0] != 0 && c->sta.ssid[0] == 0;
    w.ram = *c;
    if (w.toFlash) w.flash = *c;
    return ESP_OK;
}

struct WiFiClass
{
    bool keep;   // the core's _persistent
    WiFiClass() : keep(true) {}
    void persistent(bool on) { keep = on; }
    bool mode(int m)
    {
        sim::World& w = sim::W();
        if (m == WIFI_OFF) w.joined = -1;
        if (m != WIFI_OFF && w.mode == WIFI_OFF) { w.toFlash = keep; w.ram = w.flash; w.busyUntil = 0; ++w.starts; }
        w.mode = m;
        return true;
    }
    wl_status_t status() { return sim::W().joined >= 0 && sim::W().now >= sim::W().addressesFrom ? WL_CONNECTED : WL_DISCONNECTED; }
    wl_status_t begin(const char* name, const char* pass, int32_t channel = 0, const uint8_t* bssid = nullptr)
    {
        if (std::strlen(name) > 32 || std::strlen(pass) > 64) return WL_DISCONNECTED;   // the core: "SSID too long"
        wifi_config_t c = {};
        if (sim::W().joined >= 0) { sim::W().joined = -1; esp_wifi_set_config(WIFI_IF_STA, &c); }
        std::memcpy(c.sta.ssid, name, std::strlen(name));
        std::memcpy(c.sta.password, pass, std::strlen(pass));
        c.sta.channel = static_cast<uint8_t>(channel);
        if (bssid) { c.sta.bssid_set = true; std::memcpy(c.sta.bssid, bssid, 6); }
        if (esp_wifi_set_config(WIFI_IF_STA, &c) == ESP_OK) sim::Connect();
        return status();
    }
    wl_status_t begin()
    {
        if (sim::W().joined >= 0) return status();
        wifi_config_t c;
        esp_wifi_get_config(WIFI_IF_STA, &c);
        if (esp_wifi_set_config(WIFI_IF_STA, &c) == ESP_OK) sim::Connect();
        return status();
    }
    bool disconnect(bool, bool) { sim::W().joined = -1; return true; }
    int RSSI() { return sim::W().joined < 0 ? 0 : sim::W().air[sim::W().joined].rssi; }
    uint8_t channel() { return sim::W().joined < 0 ? 0 : static_cast<uint8_t>(sim::W().air[sim::W().joined].channel); }
    const uint8_t* BSSID()
    {
        static uint8_t mac[6];
        sim::Address(sim::W().joined < 0 ? 0 : sim::W().air[sim::W().joined].id, mac);
        return mac;
    }
};
extern WiFiClass WiFi;

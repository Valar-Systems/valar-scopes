#pragma once
#include "WiFi.h"
/* Just what the fast join uses, on sim::W().nvs. */
struct Preferences
{
    std::string ns;
    bool begin(const char* name, bool readOnly)
    {
        ns = std::string(name) + "/";
        if (!readOnly) sim::W().nvs[ns] = "";
        return sim::W().nvs.count(ns) != 0;
    }
    void end() {}
    void clear() { sim::W().nvs.erase(ns + "ch"); sim::W().nvs.erase(ns + "bssid"); }
    uint8_t getUChar(const char* k, uint8_t d)
    {
        const std::string v = sim::W().nvs[ns + k];
        return v.empty() ? d : static_cast<uint8_t>(v[0]);
    }
    void putUChar(const char* k, uint8_t v) { sim::W().nvs[ns + k] = std::string(1, static_cast<char>(v)); }
    size_t getBytes(const char* k, void* out, size_t n)
    {
        const std::string v = sim::W().nvs[ns + k];
        if (v.size() != n) return 0;
        std::memcpy(out, v.data(), n);
        return n;
    }
    void putBytes(const char* k, const void* in, size_t n) { sim::W().nvs[ns + k] = std::string(static_cast<const char*>(in), n); }
};

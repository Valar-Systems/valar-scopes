#pragma once
/* A namespaced NVS store for test_reset_join.cpp, with the parts of the Arduino core's Preferences that the REAL
 * src/FactoryReset.cpp and reset_shim/WiFiManagerHelpers.h use. Like nvs_open: begin(ns, true) on a namespace that
 * does not exist fails (READONLY), and begin(ns, false) creates it (READWRITE). A read-only handle refuses writes. */
#include <Arduino.h>

#include <map>
#include <stddef.h>
#include <stdint.h>
#include <string>

namespace fakeprefs
{
    struct Value
    {
        bool isString;
        std::string s;
        uint8_t u;
    };
    typedef std::map<std::string, Value> Keys;

    inline std::map<std::string, Keys>& Store()
    {
        static std::map<std::string, Keys> s;
        return s;
    }
    inline void Reset() { Store().clear(); }
    inline bool Has(const char* ns, const char* key)
    {
        const auto n = Store().find(ns);
        return n != Store().end() && n->second.count(key) != 0;
    }
}

class Preferences
{
    std::string ns_;
    bool open_ = false;
    bool readOnly_ = false;
    fakeprefs::Keys& keys() { return fakeprefs::Store()[ns_]; }

  public:
    bool begin(const char* name, bool readOnly = false)
    {
        ns_ = name ? name : "";
        if (readOnly && fakeprefs::Store().find(ns_) == fakeprefs::Store().end()) return false;
        keys();  // READWRITE creates the namespace
        open_ = true;
        readOnly_ = readOnly;
        return true;
    }
    void end() { open_ = false; }
    bool clear()
    {
        if (!open_ || readOnly_) return false;
        keys().clear();
        return true;
    }
    bool isKey(const char* key) { return open_ && keys().count(key) != 0; }
    bool remove(const char* key)
    {
        if (!open_ || readOnly_) return false;
        return keys().erase(key) != 0;
    }
    uint8_t getUChar(const char* key, uint8_t defaultValue = 0)
    {
        if (!open_) return defaultValue;
        const auto k = keys().find(key);
        return (k == keys().end() || k->second.isString) ? defaultValue : k->second.u;
    }
    size_t putUChar(const char* key, uint8_t value)
    {
        if (!open_ || readOnly_) return 0;
        keys()[key] = fakeprefs::Value{false, std::string(), value};
        return 1;
    }
    String getString(const char* key, const String& defaultValue = String())
    {
        if (!open_) return defaultValue;
        const auto k = keys().find(key);
        return (k == keys().end() || !k->second.isString) ? defaultValue : String(k->second.s.c_str());
    }
    size_t putString(const char* key, const String& value)
    {
        if (!open_ || readOnly_) return 0;
        keys()[key] = fakeprefs::Value{true, std::string(value.c_str()), 0};
        return value.length();
    }
};

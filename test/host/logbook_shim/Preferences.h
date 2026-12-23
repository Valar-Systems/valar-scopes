#pragma once
/* A made-up NVS that keeps type and bytes, and can be told to fail a read. What it copies from the real class: a key that is
 * not there has type PT_INVALID, and so has one whose lookup failed; a blob of no bytes is not written, the char* getString() answers 0 on any failure and the
 * length with its NUL otherwise. */
#include <Arduino.h>
#include <map>
#include <string>

typedef enum { PT_I8, PT_U8, PT_I16, PT_U16, PT_I32, PT_U32, PT_I64, PT_U64, PT_STR, PT_BLOB, PT_INVALID } PreferenceType;

namespace fakebook {
struct Value {
    PreferenceType type;
    std::string bytes;
    bool operator==(const Value& o) const { return type == o.type && bytes == o.bytes; }
};
typedef std::map<std::string, Value> Store;
struct State {
    Store kv;
    bool beginFails = false;     // the namespace does not open
    bool neverSaved = false;     // there is no namespace: a new board, which only a read-write begin() changes
    std::string unreadable;      // a key whose bytes cannot be read; "*" is every key
    std::string hidden;          // a key whose very lookup fails: the real class then says it is not there
    long asked = 0, refuseFrom = 0, refuseCount = 0;   // memory: refuse `refuseCount` requests from the `refuseFrom`th
    long notPsram = 0;           // first requests that did not ask for PSRAM
    bool lastRefused = false;
};
inline State& The() { static State s; return s; }
inline bool Unreadable(const char* k) { return The().unreadable == "*" || The().unreadable == k; }
}

class Preferences
{
  public:
    bool begin(const char*, bool readOnly = false)
    {
        if (!readOnly && !fakebook::The().beginFails) fakebook::The().neverSaved = false;
        return open_ = !fakebook::The().beginFails && !fakebook::The().neverSaved;
    }
    void end() { open_ = false; }
    bool isKey(const char* k) { return getType(k) != PT_INVALID; }
    PreferenceType getType(const char* k) { return Has(k) ? kv()[k].type : PT_INVALID; }
    size_t getBytesLength(const char* k) { return Has(k) && kv()[k].type == PT_BLOB ? kv()[k].bytes.size() : 0; }
    size_t getBytes(const char* k, void* out, size_t n)
    {
        if (!Has(k) || kv()[k].type != PT_BLOB || kv()[k].bytes.size() > n || fakebook::Unreadable(k)) return 0;
        memcpy(out, kv()[k].bytes.data(), kv()[k].bytes.size());
        return kv()[k].bytes.size();
    }
    size_t putBytes(const char* k, const void* v, size_t n) { return n ? Put(k, PT_BLOB, std::string((const char*)v, n)) : 0; }
    size_t getString(const char* k, char* out, size_t n)
    {
        if (!Has(k) || kv()[k].type != PT_STR || kv()[k].bytes.size() + 1 > n || fakebook::Unreadable(k)) return 0;
        memcpy(out, kv()[k].bytes.c_str(), kv()[k].bytes.size() + 1);
        return kv()[k].bytes.size() + 1;
    }
    String getString(const char* k, const char* def) { return Has(k) && kv()[k].type == PT_STR && !fakebook::Unreadable(k) ? String(kv()[k].bytes) : String(def); }
    size_t putString(const char* k, const char* v) { return Put(k, PT_STR, v); }
    size_t putString(const char* k, const String& v) { return Put(k, PT_STR, v.c_str()); }
    uint32_t getUInt(const char* k, uint32_t def) { return Has(k) && !fakebook::Unreadable(k) ? (uint32_t)std::stoul(kv()[k].bytes) : def; }
    size_t putUInt(const char* k, uint32_t v) { return Put(k, PT_U32, std::to_string(v)); }
    size_t freeEntries() { return 2000; }

  private:
    static fakebook::Store& kv() { return fakebook::The().kv; }
    bool Has(const char* k) const { return open_ && fakebook::The().hidden != k && kv().count(k) != 0; }
    size_t Put(const char* k, PreferenceType t, const std::string& v) { kv()[k] = fakebook::Value{t, v}; return v.size(); }
    bool open_ = false;
};

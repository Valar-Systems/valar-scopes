#pragma once
/* A made-up settings store (NVS) with a LIMIT, so include/CheckedPrefs.h can be graded on the host: the real header, on
 * the three calls it makes.
 *
 * What it models, from the API's own documentation (nvs.h) and from what the bench 2.8 did on 10 and 11 December 2026:
 *   - a string costs one entry plus one for every 32 bytes of it, its closing zero included;
 *   - the new value is written BEFORE the old one is given up, so a full store refuses even a shorter one;
 *   - a value that has not changed is not written, so it needs no room;
 *   - a key over 15 characters and a value over 3,999 characters are refused for their own reasons.
 * And, so every way a latitude/longitude pair can end is reachable (putPair), a row can name the writes of a key the store
 * refuses for room (refuseAt: 1 = that key's first write that would change it), as a store whose page fills between two
 * writes would.
 *
 * What it cannot show: that the real store behaves so. That is read on a board. In particular a removal here gives its
 * room back at once; whether the real store reclaims it in time for the put-back is not shown. */
#include <cstdint>
#include <cstring>
#include <map>
#include <set>
#include <string>

typedef int esp_err_t;
typedef uint32_t nvs_handle_t;

#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NVS_BASE 0x1100
#define ESP_ERR_NVS_NOT_FOUND (ESP_ERR_NVS_BASE + 0x02)
#define ESP_ERR_NVS_NOT_ENOUGH_SPACE (ESP_ERR_NVS_BASE + 0x05)
#define ESP_ERR_NVS_INVALID_HANDLE (ESP_ERR_NVS_BASE + 0x07)
#define ESP_ERR_NVS_KEY_TOO_LONG (ESP_ERR_NVS_BASE + 0x09)
#define ESP_ERR_NVS_VALUE_TOO_LONG (ESP_ERR_NVS_BASE + 0x0e)

namespace fakenvs {

struct Store {
    std::map<std::string, std::string> kv;
    unsigned limit = 1000;     // entries the store can hold
    bool opens = true;         // what begin() gets
    bool eraseFails = false;   // a failing flash
    unsigned writes = 0;       // values really written
    std::map<std::string, std::set<unsigned> > refuseAt;   // a key's writes refused for room, counted per key from 1
    std::map<std::string, unsigned> tries;                  // a key's writes that would change it, so far
};
inline Store& The() { static Store s; return s; }
inline unsigned Cost(const std::string& v) { return 1 + static_cast<unsigned>((v.size() + 1 + 31) / 32); }
inline unsigned Used()
{
    unsigned n = 0;
    for (std::map<std::string, std::string>::const_iterator i = The().kv.begin(); i != The().kv.end(); ++i)
        n += Cost(i->second);
    return n;
}
constexpr nvs_handle_t kHandle = 7;

} // namespace fakenvs

inline esp_err_t nvs_set_str(nvs_handle_t h, const char* key, const char* value)
{
    fakenvs::Store& s = fakenvs::The();
    if (h != fakenvs::kHandle) return ESP_ERR_NVS_INVALID_HANDLE;
    if (std::strlen(key) > 15) return ESP_ERR_NVS_KEY_TOO_LONG;
    const std::string v(value);
    if (v.size() > 3999) return ESP_ERR_NVS_VALUE_TOO_LONG;
    const std::map<std::string, std::string>::const_iterator was = s.kv.find(key);
    if (was != s.kv.end() && was->second == v) return ESP_OK;
    const unsigned nth = ++s.tries[key];
    if (s.refuseAt.count(key) && s.refuseAt[key].count(nth)) return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
    if (fakenvs::Used() + fakenvs::Cost(v) > s.limit) return ESP_ERR_NVS_NOT_ENOUGH_SPACE;
    s.kv[key] = v;
    ++s.writes;
    return ESP_OK;
}

inline esp_err_t nvs_erase_key(nvs_handle_t h, const char* key)
{
    fakenvs::Store& s = fakenvs::The();
    if (h != fakenvs::kHandle) return ESP_ERR_NVS_INVALID_HANDLE;
    if (s.kv.find(key) == s.kv.end()) return ESP_ERR_NVS_NOT_FOUND;
    if (s.eraseFails) return ESP_FAIL;
    s.kv.erase(key);
    return ESP_OK;
}

inline esp_err_t nvs_commit(nvs_handle_t h) { return h == fakenvs::kHandle ? ESP_OK : ESP_ERR_NVS_INVALID_HANDLE; }

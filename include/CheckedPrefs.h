#pragma once
// SETTINGS WRITES WHOSE RESULT IS NOT THROWN AWAY.
//
// Until v21 the settings page said "Saved" whatever happened: /save ignored what every write returned. On a board whose
// settings store (NVS) is full, a changed setting is refused, the old value stays, and the page still said "Saved".
//
// Preferences::putString cannot answer the question by itself: it returns the number of characters, so 0 means either
// "refused" or "an empty value was stored", and emptying a box is a normal edit. CheckedPrefs asks the store itself and
// counts what was refused. Every page handler that writes settings declares one of these instead of a Preferences
// (test/host/check_saved_wired.py), and answers with Refusal() when anything was refused.
//
// The store does not write a value that has not changed, so saving an untouched form on a full board is not a refusal.
//
// Graded by test/host/test_checked_prefs.cpp: this header, on a made-up store with a limit.
#include <Arduino.h>
#include <Preferences.h>
#include <nvs.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

namespace checkedprefs {

struct Tally {
    unsigned tried = 0;    // writes and removals asked for
    unsigned refused = 0;  // of those, the ones the store did not take
    unsigned noRoom = 0;   // of the refused, the ones refused because the store is full
};

// Any status that is not OK is shown in red by the page and ticks nothing off its checklist (CONFIG_SHELL_JS).
constexpr int REFUSED_STATUS = 500;

/// The page's answer when a write was refused. False, and `out` untouched, when every write was taken.
inline bool Refusal(const Tally& t, char* out, size_t n)
{
    if (t.refused == 0) return false;
    const char* why = t.noRoom ? "memory full. " : "";
    if (t.refused >= t.tried) {
        snprintf(out, n, "NOT SAVED: %sNothing was stored. Reload the page to see the old settings.", why);
    } else if (t.refused == 1) {
        snprintf(out, n,
                 "NOT SAVED: %s1 setting could not be stored and keeps its old value. The rest is saved. "
                 "Reload the page to see what was kept.",
                 why);
    } else {
        snprintf(out, n,
                 "NOT SAVED: %s%u settings could not be stored and keep their old values. The rest is saved. "
                 "Reload the page to see what was kept.",
                 why, t.refused);
    }
    return true;
}

/// The same for a page that stores one thing: what = "key", "location".
inline bool RefusalOf(const Tally& t, const char* what, char* out, size_t n)
{
    if (t.refused == 0) return false;
    snprintf(out, n, "NOT SAVED: %sThe %s could not be stored.", t.noRoom ? "memory full. " : "", what);
    return true;
}

class CheckedPrefs : public Preferences {
public:
    /// True when the value is in the store now. `value` is never printed; the key is.
    bool putString(const char* key, const String& value)
    {
        esp_err_t err = _started ? nvs_set_str(_handle, key, value.c_str()) : ESP_ERR_NVS_INVALID_HANDLE;
        if (err == ESP_OK) err = nvs_commit(_handle);
        return Note(key, err);
    }

    /// True when the key is not in the store now; one that was never there is fine.
    bool remove(const char* key)
    {
        esp_err_t err = _started ? nvs_erase_key(_handle, key) : ESP_ERR_NVS_INVALID_HANDLE;
        if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
        else if (err == ESP_OK) err = nvs_commit(_handle);
        return Note(key, err);
    }

    const Tally& Writes() const { return tally_; }

private:
    bool Note(const char* key, esp_err_t err)
    {
        ++tally_.tried;
        if (err == ESP_OK) return true;
        ++tally_.refused;
        if (err == ESP_ERR_NVS_NOT_ENOUGH_SPACE) ++tally_.noRoom;
        Serial.printf("[POST] NOT stored: %s (0x%x)\n", key, (unsigned)err);
        return false;
    }

    Tally tally_;
};

} // namespace checkedprefs

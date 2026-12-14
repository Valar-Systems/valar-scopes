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
// A LATITUDE AND ITS LONGITUDE are written as a pair (putPair), never one after the other: a latitude stored beside a
// refused longitude left a position that was neither, and the next boot centred the radar on it. Every coordinate key
// reaches the store through putPair (test/host/check_saved_wired.py, W8). Not taken: both coordinates as ONE stored value,
// which no single write could split. That changes the stored format, read by AircraftManager, the eight other editions'
// managers, ConfigMigration and every page render, and a board rolled back to v20 would read neither key.
//
// Graded by test/host/test_checked_prefs.cpp: this header, on a made-up store with a limit.
#include <Arduino.h>
#include <Preferences.h>
#include <nvs.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace checkedprefs {

struct Tally {
    unsigned tried = 0;    // writes and removals asked for
    unsigned refused = 0;  // of those, the ones the store did not take
    unsigned noRoom = 0;   // of the refused, the ones refused because the store is full
    unsigned kept = 0;     // pairs whose second value was refused and whose first went back as it was
    unsigned cleared = 0;  // ... whose first was removed and could not be put back (no latitude: the board asks for one)
    unsigned mixed = 0;    // ... whose first is still the NEW value beside the second's OLD one
};

/// What became of a pair (putPair).
enum class Pair : uint8_t {
    Stored,     // both new values are in the store (or the one asked for, when only one box was written)
    Unchanged,  // the first was refused, so nothing was written: the old pair stands
    Kept,       // the second was refused and the first went back as it was: the old pair stands
    Cleared,    // the second was refused, the first was removed to make room and would not go back: no first value
    Mixed,      // the second was refused and the first could not be removed: new first value, old second
};

// Any status that is not OK is shown in red by the page and ticks nothing off its checklist (CONFIG_SHELL_JS).
constexpr int REFUSED_STATUS = 500;

// The answers' buffers, one authority for the handlers and the test: the longest text must fit whole, because an answer
// cut mid-sentence reads as a true one. SAVE_ANSWER: Refusal's longest text plus the pair note; PAIR_ANSWER: the Cleared text.
constexpr size_t SAVE_ANSWER = 256;
constexpr size_t PAIR_ANSWER = 160;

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
    if (t.cleared + t.mixed > 0) {   // a location the counts above cannot describe: its latitude did not go back
        const size_t used = strlen(out);
        snprintf(out + used, used < n ? n - used : 0, "%s", " A location is now wrong: its latitude could not be put back. Set it again.");
    }
    return true;
}

/// The same for a page that stores one thing: what = "key".
inline bool RefusalOf(const Tally& t, const char* what, char* out, size_t n)
{
    if (t.refused == 0) return false;
    snprintf(out, n, "NOT SAVED: %sThe %s could not be stored.", t.noRoom ? "memory full. " : "", what);
    return true;
}

/// The same for a page that stores one pair (putPair): what = "location". The worst ending is said.
inline bool RefusalOfPair(const Tally& t, const char* what, char* out, size_t n)
{
    if (t.refused == 0) return false;
    const char* room = t.noRoom ? "memory full. " : "";
    if (t.mixed)
        snprintf(out, n, "NOT SAVED: %sOnly the latitude was stored, so the %s is now wrong. Set the %s again.", room, what, what);
    else if (t.cleared)
        snprintf(out, n, "NOT SAVED: %sThe %s could not be stored, and the old one could not be put back. Set the %s again.", room, what, what);
    else if (t.kept)
        snprintf(out, n, "NOT SAVED: %sThe %s could not be stored. The old %s is kept.", room, what, what);
    else
        snprintf(out, n, "NOT SAVED: %sThe %s could not be stored.", room, what);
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

    /// Two settings that mean one thing: a latitude and its longitude (the location, a saved location). A null value is
    /// a box not written, and then this is a plain write of the other one (the per-box rule). With both: a refused first
    /// value means the second is not tried (and counts as refused too); a refused second value means the first is put
    /// back. The store writes a new value before it gives up the old one, so on a full store the plain put-back is
    /// usually refused as well; then the new first value is removed, which gives its room back, and the old one is put.
    /// A power cut between that remove and that put leaves no first value at all, and so does a put that is still refused
    /// (Cleared): a board with a longitude and no latitude boots asking for a location (AircraftManager's hasLocation needs
    /// both), which is honest; a new latitude beside an old longitude is a place that is neither, and says nothing.
    /// A first value saved as it was needs no put-back and is not counted: the store still holds the old pair, and only
    /// the second was refused (a count of 2 there would be a plausible wrong number on the page). The mirror: when the
    /// first is refused, a second value as stored is not counted either.
    Pair putPair(const char* k1, const String* v1, const char* k2, const String* v2)
    {
        if (v1 == nullptr || v2 == nullptr) {
            if (v1 != nullptr) return putString(k1, *v1) ? Pair::Stored : Pair::Unchanged;
            if (v2 != nullptr) return putString(k2, *v2) ? Pair::Stored : Pair::Unchanged;
            return Pair::Stored;
        }
        const bool had = _started && isKey(k1);
        const String old = had ? getString(k1, "") : String();
        if (!putString(k1, *v1)) {
            // A second value as stored lost nothing by not being tried, so it is not a refusal (P10's mirror).
            if (_started && isKey(k2) && getString(k2, "") == v2->c_str()) return Pair::Unchanged;
            tally_.tried += 1;   // the second is not tried, and its new value is not in the store either
            tally_.refused += 1;
            Serial.printf("[POST] NOT stored: %s (not tried: %s was refused)\n", k2, k1);
            return Pair::Unchanged;
        }
        if (putString(k2, *v2)) return Pair::Stored;
        if (had && old == v1->c_str()) {   // the first is as it was: the old pair stands, and the second's refusal is the only one
            tally_.kept += 1;
            return Pair::Kept;
        }
        Pair got = Pair::Kept;
        if (!Quiet(k1, had ? &old : nullptr)) {
            if (!had || !Quiet(k1, nullptr)) got = Pair::Mixed;   // the new first value could not be removed
            else if (!Quiet(k1, &old)) got = Pair::Cleared;       // removed, and the old one would not go back
        }
        if (got != Pair::Mixed) tally_.refused += 1;   // the first's new value is not in the store after all
        if (got == Pair::Kept) {
            ++tally_.kept;
            Serial.printf("[POST] put back: %s\n", k1);
        } else if (got == Pair::Cleared) {
            ++tally_.cleared;
            Serial.printf("[POST] put back refused: %s removed\n", k1);
        } else {
            ++tally_.mixed;
            Serial.printf("[POST] MIXED: %s new, %s old\n", k1, k2);
        }
        return got;
    }

    const Tally& Writes() const { return tally_; }

private:
    /// An uncounted write, or removal when value is null, for putting a value back: true when the store holds what was asked.
    bool Quiet(const char* key, const String* value)
    {
        if (!_started) return false;
        if (value == nullptr) {
            const esp_err_t gone = nvs_erase_key(_handle, key);
            return gone == ESP_ERR_NVS_NOT_FOUND || (gone == ESP_OK && nvs_commit(_handle) == ESP_OK);
        }
        return nvs_set_str(_handle, key, value->c_str()) == ESP_OK && nvs_commit(_handle) == ESP_OK;
    }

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

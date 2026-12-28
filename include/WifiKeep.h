#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/**
 * A SAVE THAT FAILS MUST NOT COST THE WI-FI THAT WORKED (H1).
 *
 * The Wi-Fi driver writes a new network name and password to flash the moment a join STARTS, over the pair that worked.
 * So one typo on the setup page left a unit that could not go back to a router that had only been switched off.
 *
 * Now the driver keeps the new pair in RAM while it is being tried, and it goes to flash after the join. Not "copy the
 * old pair and put it back": that loses the pair when the power is pulled during the tries, which is what people do with
 * a unit that seems stuck. Here flash holds the working pair the whole time.
 *
 * A unit with nothing saved writes at once, as before: there is nothing to lose, and a new unit whose router is down
 * during setup still joins by itself later.
 *
 * Only the rule and its order live here, so the PC can test them (test/host/test_wifi_keep.cpp). The driver is in
 * WifiKeepEsp.h. Nothing here can print a name or a password: Name() returns fixed words.
 */
namespace wifikeep {

/** Does this Save keep the new pair in RAM until it has joined? credsOnHost: the 4-inch, whose radio keeps nothing. */
inline bool RamOnly(bool tries, bool networkSaved, bool credsOnHost) { return tries && networkSaved && !credsOnHost; }

/** Since boot: has any Save put the driver on RAM? It stays so for later Saves; a join settles it. */
struct State {
    bool held = false;
};

/**
 * At EVERY Save, before WiFiManager starts the join. False: the driver refused, and this Save is as unsafe as it used to be.
 */
template <class Driver>
bool AtSave(State& s, Driver& d, bool tries, bool networkSaved, bool credsOnHost)
{
    if (!RamOnly(tries, networkSaved, credsOnHost)) return true;
    if (!d.StoreInRam()) return false;
    s.held = true;
    return true;
}

/** What the driver's own storage holds, read back. CannotSay: it can't be read, or it isn't in the shape this file knows. */
enum class Stored : uint8_t { Yes, No, CannotSay };

/** The driver's storage as IDF 5's Wi-Fi library writes it: the name as a 4-byte length and 32 bytes, the password as 65. */
constexpr size_t NAME_BLOB = 36, PASSWORD_BLOB = 65;

/** ssid[32] and password[64] as in the driver's config: no end mark when they are full. */
inline Stored Holds(const uint8_t* name, size_t nameLen, const uint8_t* password, size_t passwordLen, const uint8_t* ssid,
                    const uint8_t* pass)
{
    if (nameLen != NAME_BLOB || passwordLen != PASSWORD_BLOB) return Stored::CannotSay;
    const uint32_t len = (uint32_t)name[0] | (uint32_t)name[1] << 8 | (uint32_t)name[2] << 16 | (uint32_t)name[3] << 24;
    size_t n = 0, p = 0;
    while (n < 32 && ssid[n]) ++n;
    while (p < 64 && pass[p]) ++p;
    return len == n && memcmp(name + 4, ssid, n) == 0 && memcmp(password, pass, p) == 0 && password[p] == 0 ? Stored::Yes
                                                                                                         : Stored::No;
}

enum class Kept : uint8_t { NotHeld, Written, NotReadBack, NoConfig, OtherNetwork, RamRefused, ChangeRefused, StorageRefused,
                            WriteRefused, NotInFlash };

/** Will the unit find the joined network again after a restart? The screen's line and the settings page's mark hang on it. */
inline bool Saved(Kept k) { return k == Kept::NotHeld || k == Kept::Written || k == Kept::NotReadBack; }

inline const char* Name(Kept k)
{
    switch (k) {
        case Kept::NotHeld: return "already in flash";
        case Kept::Written: return "written to flash";
        case Kept::NotReadBack: return "written to flash, not read back";
        case Kept::NoConfig: return "NOT written: the driver gave no config";
        case Kept::OtherNetwork: return "NOT written: the config is not the network it joined";
        case Kept::RamRefused: return "NOT written: the driver would not go back to RAM";
        case Kept::ChangeRefused: return "NOT written: the driver refused the changed config";
        case Kept::StorageRefused: return "NOT written: the driver stayed on RAM";
        case Kept::WriteRefused: return "NOT written: the driver refused the write";
        case Kept::NotInFlash: return "NOT written: the driver said yes and flash does not hold it";
    }
    return "?";
}

/**
 * Brings `right` to flash, once. THE DRIVER ANSWERS OK AND STORES NOTHING WHEN A CONFIG EQUALS THE ONE IN ITS MEMORY; it
 * never compares with flash. After a join from RAM the memory holds the new pair already, so writing it again was always
 * "no change", and the network was lost at the restart (the bench, 2026-12-26, row R5). So the memory is made different
 * first, in one harmless field, and only in RAM; then the right config is a change, and all of it is stored.
 *
 * RAM is set again, not assumed: a driver that restarted since the Save is back on flash.
 */
template <class Driver>
Kept Store(Driver& d, const typename Driver::Config& right)
{
    typename Driver::Config changed = right;
    d.Change(changed);
    Kept k = Kept::Written;
    if (!d.StoreInRam()) k = Kept::RamRefused;
    else if (!d.Write(changed)) k = Kept::ChangeRefused;
    else if (!d.StoreInFlash()) k = Kept::StorageRefused;
    else if (!d.Write(right)) k = Kept::WriteRefused;
    else {
        const Stored in = d.InFlash(right);
        if (in == Stored::No) k = Kept::NotInFlash;
        else if (in == Stored::CannotSay) k = Kept::NotReadBack;
    }
    d.Wipe(changed);
    return k;
}

/**
 * After a join from the setup page, whatever kind of Save it came from, and before anything restarts the unit or turns
 * Wi-Fi off. The config is written only when it names the network the unit is joined to. It is read ONCE, for both tries:
 * after a refused write the driver's memory holds the changed one.
 */
template <class Driver>
Kept AfterJoin(State& s, Driver& d)
{
    if (!s.held) return Kept::NotHeld;
    typename Driver::Config c = typename Driver::Config();
    Kept k = Kept::Written;
    if (!d.Read(c)) k = Kept::NoConfig;
    else if (!d.JoinedTo(c)) k = Kept::OtherNetwork;
    else {
        k = Store(d, c);
        if (!Saved(k)) k = Store(d, c);
    }
    d.Wipe(c);   // this copy of the password does not outlive the call
    if (Saved(k)) s.held = false;
    return k;
}

/**
 * Before the saved Wi-Fi is erased. The driver goes back to flash, or the erase clears only the RAM copy. And an erase is a
 * write of an EMPTY config, so the same rule can swallow it: memory empty already, a network still in flash, "no change".
 * Only a held Save can lead there. Then the memory gets an empty config with one field changed, and the erase differs.
 * Whatever is refused here, the storage setting ends as it did without that step, and the caller erases in any case.
 */
template <class Driver>
void BeforeErase(const State& s, Driver& d)
{
    d.StoreInFlash();
    if (!s.held) return;
    typename Driver::Config c = typename Driver::Config();
    d.Read(c);
    d.Blank(c);   // its password goes with the rest of it
    d.Write(c);
}

} // namespace wifikeep

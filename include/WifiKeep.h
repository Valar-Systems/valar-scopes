#pragma once

#include <stdint.h>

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

enum class Kept : uint8_t { NotHeld, Written, NoConfig, OtherNetwork, StorageRefused, WriteRefused };

inline const char* Name(Kept k)
{
    switch (k) {
        case Kept::NotHeld: return "already in flash";
        case Kept::Written: return "written to flash";
        case Kept::NoConfig: return "NOT written: the driver gave no config";
        case Kept::OtherNetwork: return "NOT written: the config is not the network it joined";
        case Kept::StorageRefused: return "NOT written: the driver stayed on RAM";
        case Kept::WriteRefused: return "NOT written: the driver refused the write";
    }
    return "?";
}

/**
 * After a join from the setup page, whatever kind of Save it came from, and before anything restarts the unit or turns
 * Wi-Fi off. The config is written only when it names the network the unit is joined to.
 */
template <class Driver>
Kept AfterJoin(State& s, Driver& d)
{
    if (!s.held) return Kept::NotHeld;
    typename Driver::Config c = typename Driver::Config();
    Kept k = Kept::Written;
    if (!d.Read(c)) k = Kept::NoConfig;
    else if (!d.JoinedTo(c)) k = Kept::OtherNetwork;
    else if (!d.StoreInFlash()) k = Kept::StorageRefused;
    else if (!d.Write(c)) k = Kept::WriteRefused;
    d.Wipe(c);   // this copy of the password does not outlive the call
    if (k == Kept::Written) s.held = false;
    return k;
}

} // namespace wifikeep

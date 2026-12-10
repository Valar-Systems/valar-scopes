// Host test for HostWifiCopy (REG-WIFI-HOST, corrected by REG-P4-STALIST): the 4-inch keeps its Wi-Fi across a
// restart.
//
// The fake RADIO is the observed C6: its station config lives in RAM and is
// cleared whenever the P4 boots (RAM-only storage + a slave reset at every host
// boot -- see HostWifiCopy.h) AND whenever the Wi-Fi driver is re-initialised,
// which WiFiManager's autoConnect does (reh4b, 2026-12-05). The first version of
// this file modelled the restart only -- the failure as imagined -- and passed
// 17/0 while the board lost the network a second after the seed. The fake STORE is
// the P4's own NVS: it survives and counts its writes.
// A boot is: the C6 resets, the seed (fix), the copy handed to WiFiManager (fix),
// autoConnect's driver re-init, then the join -- with the handed-over pair if any,
// else whatever the radio still holds -- or the setup PORTAL.
//
// The checks are named after the predictions P1..P17 (P15-P17: REG-P4-NETWD X1, the radio-reset rung). P1 and P6 are
// CONTROLS: P1 proves the model reproduces today's failure (without it every
// other check could pass against a radio that never forgot anything), and P6
// proves the /erase intercept (D5) is load-bearing, by showing the hazard the
// core alone would leave.
//
// Every value is documentation-only ("ExampleNet-Doc", "Example-Doc-Pass").
#include <cstdio>
#include <cstring>
#include <string>
#include "../../include/HostWifiCopy.h"
#include "../../include/ApStationCount.h"

using namespace hostwifi;

static int failures = 0, checks = 0;
static void check(bool ok, const char* what)
{
    ++checks;
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}

struct FakeRadio
{
    Pair cfg;
    bool keepsAcrossRestart = false;  // true = an S3-shaped radio
    bool unreadable = false;
    int writes = 0;
    void Restart() { if (!keepsAcrossRestart) cfg = Pair{}; }
    // WiFiManager's autoConnect re-initialises the driver: a RAM-only radio forgets here too.
    void Reinit() { if (!keepsAcrossRestart) cfg = Pair{}; }
    static bool Read(void* c, Pair& out)
    {
        auto* r = static_cast<FakeRadio*>(c);
        if (r->unreadable) return false;
        out = r->cfg;
        return true;
    }
    static bool Write(void* c, const Pair& in) { auto* r = static_cast<FakeRadio*>(c); r->cfg = in; ++r->writes; return true; }
    Radio As() { return Radio{this, &FakeRadio::Read, &FakeRadio::Write}; }
};

struct FakeStore
{
    bool has = false;
    Pair copy;
    int saves = 0;
    void Forget() { has = false; copy = Pair{}; }
    static bool Load(void* c, Pair& out) { auto* s = static_cast<FakeStore*>(c); if (!s->has) return false; out = s->copy; return true; }
    static bool Save(void* c, const Pair& in) { auto* s = static_cast<FakeStore*>(c); s->copy = in; s->has = true; ++s->saves; return true; }
    Store As() { return Store{this, &FakeStore::Load, &FakeStore::Save}; }
};

enum class Outcome { Join, Portal };

struct Board
{
    FakeRadio radio;
    FakeStore store;
    bool fix = true;
    Seed lastSeed = Seed::NoCopy;

    // The portal join: the customer's pair reaches the radio and the join succeeds. With the fix, the
    // confirmed join is kept (main.cpp: before the PortalProvisioned restart).
    void PortalJoin(const char* ssid, const char* pass)
    {
        Pair p;
        FromStrings(ssid, pass, p);
        radio.cfg = p;
        if (fix) KeepAfterJoin(radio.As(), store.As());
    }

    Pair preloaded;   // WiFiManager's own memory (_defaultssid/_defaultpass): the re-init does not touch it

    // A restart or a power-up. The red-first builds (REG-P4-STALIST AMENDMENT 1):
    //   -DHOSTWIFI_SABOTAGE_NO_PRELOAD = f23d6c89's behaviour, the seed alone;
    //   -DHOSTWIFI_SABOTAGE_NO_FIX     = neither the seed nor the hand-over.
    Outcome Boot()
    {
        radio.Restart();
#ifndef HOSTWIFI_SABOTAGE_NO_FIX
        if (fix) lastSeed = SeedRadio(radio.As(), store.As());
#endif
        preloaded = Pair{};
#if !defined(HOSTWIFI_SABOTAGE_NO_PRELOAD) && !defined(HOSTWIFI_SABOTAGE_NO_FIX)
        if (fix) PreloadPair(store.As(), preloaded);
#endif
        radio.Reinit();   // inside WiFiManager's autoConnect
        if (!preloaded.Empty()) {
            radio.cfg = preloaded;   // connectWifi(_defaultssid, _defaultpass) -> WiFi.begin(ssid, pass)
        } else {
            Pair have;
            if (!FakeRadio::Read(&radio, have) || have.Empty()) return Outcome::Portal;
        }
        if (fix) KeepAfterJoin(radio.As(), store.As());
        return Outcome::Join;
    }

    Seed lastReseed = Seed::NoCopy;   // the same default convention as lastSeed

    // REG-P4-NETWD X1: the net watchdog's radio-reset rung (NetWatchdog.cpp, ActRadioReset). Its driver re-init empties
    // the RAM-only radio; the fix hands the copy back before WiFi.begin(), which joins with whatever the radio holds.
    // Red first: -DHOSTWIFI_SABOTAGE_NO_RESEED is the rung as at C1. Deliberately NOT gated by the other two sabotages.
    bool RadioReset()
    {
        radio.Reinit();
#ifndef HOSTWIFI_SABOTAGE_NO_RESEED
        if (fix) lastReseed = SeedRadio(radio.As(), store.As());
#endif
        Pair have;
        return FakeRadio::Read(&radio, have) && !have.Empty();
    }
};

static const char* SSID = "<test-ssid-p10>";   // a placeholder (docs/wifi-scrub.md), not a network
static const char* PASS = "Example-Doc-Pass";

int main()
{
    std::printf("host wifi copy (REG-WIFI-HOST)\n");

    {   // P1 CONTROL / RED FIRST: today's code -- nothing seeds -- loses the network at the restart.
        Board b; b.fix = false;
        b.PortalJoin(SSID, PASS);
        check(b.Boot() == Outcome::Portal,
              "P1 CONTROL (red first): today's code does NOT rejoin after the post-join restart");
    }
    {   // P2, P3: the fix rejoins, and keeps rejoining, for one NVS write.
        Board b;
        b.PortalJoin(SSID, PASS);
        check(b.Boot() == Outcome::Join && b.lastSeed == Seed::Seeded,
              "P2 the fix rejoins on its own after the post-join restart (seeded the radio)");
        const bool all = b.Boot() == Outcome::Join && b.Boot() == Outcome::Join && b.Boot() == Outcome::Join;
        check(all, "P3 three more restarts / power-ups all rejoin");
        check(b.store.saves == 1, "P3 ... for exactly 1 NVS write in total (an ordinary boot writes nothing)");
    }
    {   // P4: a new network given at the portal replaces the copy, and the next boot uses it.
        Board b;
        b.PortalJoin(SSID, PASS);
        b.Boot();
        b.PortalJoin("ExampleNet-Doc-2", "Example-Doc-Pass-2");
        check(b.store.saves == 2, "P4 a new network at the portal replaces the copy (2 writes)");
        const bool joined = b.Boot() == Outcome::Join;
        check(joined && std::strcmp(b.radio.cfg.ssid, "ExampleNet-Doc-2") == 0 &&
                  std::strcmp(b.radio.cfg.pass, "Example-Doc-Pass-2") == 0,
              "P4 ... and the next boot seeds the NEW pair");
    }
    {   // P5: the Perform-shaped forget (D4) clears the radio AND the copy -> setup.
        Board b;
        b.PortalJoin(SSID, PASS);
        b.Boot();
        b.radio.cfg = Pair{};
        b.store.Forget();
        check(b.Boot() == Outcome::Portal && b.lastSeed == Seed::NoCopy,
              "P5 a forget through factoryreset::Perform -> next boot is the setup portal (no copy)");
    }
    {   // P6 HAZARD CONTROL: WiFiManager's /erase clears the radio only. Without D5 the copy survives and the
        // next boot puts the erased network straight back.
        Board b;
        b.PortalJoin(SSID, PASS);
        b.Boot();
        b.radio.cfg = Pair{};   // the portal's "Erase WiFi config", radio only
        check(b.Boot() == Outcome::Join,
              "P6 HAZARD CONTROL: a radio-only erase is UNDONE by the next seed -- D5 must route /erase through Perform");
    }
    {   // P7: an S3-shaped radio keeps its config; the seed leaves it alone.
        Board b;
        b.radio.keepsAcrossRestart = true;
        b.PortalJoin(SSID, PASS);
        check(b.Boot() == Outcome::Join && b.lastSeed == Seed::NotNeeded && b.radio.writes == 0,
              "P7 a radio that keeps its network: seed reads 'not needed', 0 radio writes");
    }
    {   // P8 (RESTATED, REG-P4-STALIST AMENDMENT 1): unreadable at boot -> no seed and no radio write, but the
        // handed-over pair still joins -- the hand-over does not need the radio to read anything back.
        Board b;
        b.PortalJoin(SSID, PASS);
        b.radio.unreadable = true;
        check(b.Boot() == Outcome::Join && b.lastSeed == Seed::RadioUnreadable && b.radio.writes == 0,
              "P8 radio unreadable at boot -> no seed, 0 radio writes, and the handed-over pair still joins");
    }
    {   // P9: an empty radio after a "join" never overwrites a good copy.
        Board b;
        b.PortalJoin(SSID, PASS);
        b.radio.cfg = Pair{};
        const Keep k = KeepAfterJoin(b.radio.As(), b.store.As());
        check(k == Keep::RadioEmpty && b.store.saves == 1 && std::strcmp(b.store.copy.ssid, SSID) == 0,
              "P9 radio empty after a join -> no write, the good copy unchanged");
    }
    {   // P10: the radio's limits are kept exactly; one byte over is REFUSED, not truncated.
        const std::string s32(32, 's'), p64(64, 'p'), s33(33, 's'), p65(65, 'p');
        Board b;
        b.PortalJoin(s32.c_str(), p64.c_str());
        const bool joined = b.Boot() == Outcome::Join;
        check(joined && b.radio.cfg.ssid == s32 && b.radio.cfg.pass == p64,
              "P10 a 32-byte name and a 64-byte password round-trip exactly");
        Pair out;
        check(!FromStrings(s33.c_str(), "x", out) && out.Empty(), "P10 a 33-byte name is REFUSED, not truncated");
        check(!FromStrings("x", p65.c_str(), out) && out.Empty(), "P10 a 65-byte password is REFUSED, not truncated");
        uint8_t rawS[32], rawP[64] = {};
        std::memset(rawS, 'n', sizeof rawS);   // a full-length name: no NUL in the radio's array
        FromRaw(rawS, sizeof rawS, rawP, sizeof rawP, out);
        check(std::strlen(out.ssid) == 32, "P10 a full 32-byte radio name (no NUL) is read as exactly 32 bytes");
    }
    {   // P11: no log token can carry a value; and (CONTROL) every token says something.
        bool clean = true, said = true;
        const Seed seeds[] = {Seed::NotNeeded, Seed::NoCopy, Seed::Seeded, Seed::RadioUnreadable, Seed::WriteFailed};
        const Keep keeps[] = {Keep::Saved, Keep::Unchanged, Keep::RadioEmpty, Keep::RadioUnreadable, Keep::SaveFailed};
        for (Seed s : seeds) {
            const char* t = Name(s);
            if (std::strstr(t, SSID) || std::strstr(t, PASS) || std::strstr(t, "Example")) clean = false;
            if (!t[0] || std::strcmp(t, "?") == 0) said = false;
        }
        for (Keep k : keeps) {
            const char* t = Name(k);
            if (std::strstr(t, SSID) || std::strstr(t, PASS) || std::strstr(t, "Example")) clean = false;
            if (!t[0] || std::strcmp(t, "?") == 0) said = false;
        }
        const Preload preloads[] = {Preload::Handed, Preload::NoCopy};
        for (Preload p : preloads) {
            const char* t = Name(p);
            if (std::strstr(t, SSID) || std::strstr(t, PASS) || std::strstr(t, "Example")) clean = false;
            if (!t[0] || std::strcmp(t, "?") == 0) said = false;
        }
        check(clean, "P11 no log token contains the planted name or password");
        check(said, "P11 CONTROL: every token is a real, non-empty word");
    }
    {   // P12-P14: the setup network's station count, from the radio's events (REG-P4-STALIST fix b3).
        apsta::Counter c;
        c.Connected();
        c.Connected();
        check(c.Count() == 2, "P12 two connect events -> 2 phones");
        c.Disconnected();
        c.Disconnected();
        c.Disconnected();
        check(c.Count() == 0, "P13 three disconnects after two connects -> 0, never negative");
        c.Connected();
        c.Connected();
        c.Reset();
        check(c.Count() == 0, "P14 a portal start resets the count to 0, whatever came before");
    }
    {   // P15 (REG-P4-NETWD X1): a joined board, then the watchdog's radio reset: the copy goes back before begin().
        Board b;
        b.PortalJoin(SSID, PASS);
        const bool joined = b.RadioReset();
        check(joined && b.lastReseed == Seed::Seeded && std::strcmp(b.radio.cfg.ssid, SSID) == 0,
              "P15 after a radio reset the board rejoins with the copy (seeded the radio)");
    }
    {   // P16: no copy was kept -> the reseed says so, writes nothing, and there is nothing to join.
        Board b;
        FromStrings(SSID, PASS, b.radio.cfg);   // joined, but no copy in the store
        const bool joined = b.RadioReset();
        check(!joined && b.lastReseed == Seed::NoCopy && b.radio.writes == 0,
              "P16 radio reset with no copy: 'no copy', 0 radio writes, no join");
    }
    {   // P17: the token the hardware proof (N1) keys on.
        check(std::strcmp(Name(Seed::Seeded), "seeded the radio") == 0,
              "P17 the reseed's success token is 'seeded the radio'");
    }

    std::printf("host wifi copy: %d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

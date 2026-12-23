// A Save that fails does not cost the Wi-Fi that worked (H1, include/WifiKeep.h).
//
// The REAL rule against a made-up driver that has what the real one has: a config in RAM, a config in flash, and a
// setting for whether a write reaches flash. A restart copies flash to RAM and puts the setting back to flash. The unit
// around it does what WiFiManager and main.cpp do: the rule at the Save, the write, the join, the rule after the join.
//
//   W0   CONTROL: without the rule the made-up unit HAS the fault (a failed Save loses network 1)
//   W1   the rule, all 8 cases: RAM only for a Save that starts tries, with a network saved, on a board that keeps its own
//   W2   wrong password for the saved network; restart: it joins network 1        (bench row R1)
//   W3   a network that is not there: the same                                    (R2)
//   W4   the saved name with a blank password: the same                           (R3)
//   W5   the power is pulled during the tries: the same                           (R4)
//   W6   a right new pair joins; restart with network 1 off: it joins network 2   (R5)
//   W7   a typo, then the right new pair, in one session: the same                (R5b)
//   W8   nothing saved: a failed pair is in flash, as before H1                   (R7)
//   W9   a typo, then a password alone that joins (no name in the Save): kept after a restart
//   W10  after a failed Save an erase reaches flash, once BeforeForget's step has run (R6)
//   W11  the 4-inch: the driver's storage is never touched
//   W12  the config names another network than the one joined: nothing is written, and it says so
//   W13  every refusal has its own answer, and none of them claims a write
//   W14  the driver refuses RAM: AtSave says so
//   W15  the copy of the password is wiped on every path that read it
//   W16  the driver restarted between two Saves and is back on flash: the second failed Save costs nothing either
//
// Last line "17 checks, <f> failures"; a failure prints "  FAIL <id> ...". Exit 1 on any failure.
#include "../../include/WifiKeep.h"

#include <stdio.h>
#include <string>

namespace {

int checks = 0;
int failures = 0;

void check(bool ok, const char* id, const std::string& what)
{
    ++checks;
    if (!ok) {
        ++failures;
        printf("  FAIL %s %s\n", id, what.c_str());
    }
}

struct Pair {
    std::string name, password;
    bool operator==(const Pair& o) const { return name == o.name && password == o.password; }
};

const Pair ONE = {"example-one", "right-one"};
const Pair TWO = {"example-two", "right-two"};
const Pair NONE = {"", ""};

struct Driver {
    typedef Pair Config;
    Pair ram, flash;
    bool toFlash = true;
    std::string joined;
    int storageCalls = 0, wipes = 0;
    bool refuseRam = false, refuseFlash = false, refuseRead = false, refuseWrite = false;

    bool StoreInRam() { ++storageCalls; if (refuseRam) return false; toFlash = false; return true; }
    bool StoreInFlash() { ++storageCalls; if (refuseFlash) return false; toFlash = true; return true; }
    bool Read(Pair& c) { if (refuseRead) return false; c = ram; return true; }
    bool Write(Pair& c) { if (refuseWrite) return false; ram = c; if (toFlash) flash = c; return true; }
    bool JoinedTo(const Pair& c) { return !c.name.empty() && c.name == joined; }
    void Wipe(Pair& c) { ++wipes; c = NONE; }
};

struct Unit {
    Driver d;
    wifikeep::State s;
    bool ruleOn = true, savedAtOpen = false, oneOn = false, twoOn = false, onHost = false;
    wifikeep::Kept kept = wifikeep::Kept::NotHeld;

    explicit Unit(const Pair& saved) { d.flash = saved; Boot(); }

    bool CanJoin(const Pair& p) const { return (oneOn && p == ONE) || (twoOn && p == TWO); }
    /// Power on: flash into RAM, storage on flash, nothing held; then the saved pair is tried.
    bool Boot()
    {
        d.ram = d.flash;
        d.toFlash = true;
        s = wifikeep::State();
        savedAtOpen = !d.flash.name.empty();
        d.joined = CanJoin(d.ram) ? d.ram.name : "";
        return !d.joined.empty();
    }
    /// The form arrives. A password alone takes the driver's name (WiFiManager.cpp:1818). Then the write, before any try.
    void SaveStarts(Pair p)
    {
        if (p.name.empty() && !p.password.empty()) p.name = d.ram.name;
        if (ruleOn) wifikeep::AtSave(s, d, !p.name.empty(), savedAtOpen, onHost);
        d.Write(p);
    }
    bool Save(const Pair& p)
    {
        SaveStarts(p);
        d.joined = CanJoin(d.ram) ? d.ram.name : "";
        if (d.joined.empty()) return false;
        if (ruleOn) kept = wifikeep::AfterJoin(s, d);
        return true;
    }
};

const Pair TYPO = {"example-one", "wrong"};

} // namespace

int main()
{
    {
        Unit u(ONE);
        u.ruleOn = false;
        u.Save(TYPO);
        u.oneOn = true;
        check(!u.Boot(), "W0", "control: without the rule a failed Save must lose network 1, or this unit proves nothing");
    }
    {
        int wrong = 0;
        for (int i = 0; i < 8; ++i)
            if (wifikeep::RamOnly((i & 1) != 0, (i & 2) != 0, (i & 4) != 0) != (i == 3)) ++wrong;
        check(wrong == 0, "W1", std::to_string(wrong) + " of 8 cases wrong");
    }
    const Pair failing[] = {TYPO, {"example-absent", "x"}, {"example-one", ""}};
    const char* const ids[] = {"W2", "W3", "W4"};
    for (int i = 0; i < 3; ++i) {
        Unit u(ONE);
        const bool joined = u.Save(failing[i]);
        u.oneOn = true;
        check(!joined && u.Boot(), ids[i], "after a failed Save and a restart the unit is not back on network 1");
    }
    {
        Unit u(ONE);
        u.SaveStarts(TYPO);
        u.oneOn = true;
        check(u.Boot(), "W5", "the power went during the tries, and the unit is not back on network 1");
    }
    {
        Unit u(ONE);
        u.twoOn = true;
        const bool joined = u.Save(TWO);
        check(joined && u.kept == wifikeep::Kept::Written && u.Boot() && u.d.joined == TWO.name, "W6",
              "a network that joined is not joined again after a restart");
    }
    {
        Unit u(ONE);
        u.twoOn = true;
        const bool first = u.Save({"example-two", "wrong"});
        const bool second = u.Save(TWO);
        check(!first && second && u.Boot() && u.d.joined == TWO.name, "W7", "a typo, then the right pair: lost at the restart");
    }
    {
        Unit u(NONE);
        u.Save(TYPO);
        check(u.d.flash == TYPO && u.d.storageCalls == 0, "W8", "a new unit no longer behaves as before");
    }
    {
        Unit u(ONE);
        u.twoOn = true;
        u.Save({"example-two", "wrong"});
        const bool joined = u.Save({"", "right-two"});
        check(joined && u.Boot() && u.d.joined == TWO.name, "W9", "a password alone joined, and the restart lost it");
    }
    {
        Unit u(ONE);
        u.Save(TYPO);
        u.d.StoreInFlash();   // what WifiKeepEsp.h's BeforeForget does; its place is test_reset_join's J6
        Pair none = NONE;
        u.d.Write(none);
        u.oneOn = true;
        check(!u.Boot() && u.d.flash == NONE, "W10", "the unit rejoined a network it was told to forget");
    }
    {
        Unit u(ONE);
        u.onHost = true;
        u.twoOn = true;
        u.Save(TYPO);
        u.Save(TWO);
        check(u.d.storageCalls == 0 && u.kept == wifikeep::Kept::NotHeld, "W11", "the 4-inch's storage was touched");
    }
    {
        Unit u(ONE);
        u.SaveStarts(TWO);
        u.d.joined = ONE.name;
        const wifikeep::Kept k = wifikeep::AfterJoin(u.s, u.d);
        check(k == wifikeep::Kept::OtherNetwork && u.d.flash == ONE, "W12", wifikeep::Name(k));
    }
    {
        int wrong = 0;
        const wifikeep::Kept want[] = {wifikeep::Kept::NoConfig, wifikeep::Kept::StorageRefused, wifikeep::Kept::WriteRefused};
        for (int i = 0; i < 3; ++i) {
            Unit u(ONE);
            u.SaveStarts(TWO);
            u.d.joined = TWO.name;
            u.d.refuseRead = i == 0;
            u.d.refuseFlash = i == 1;
            u.d.refuseWrite = i == 2;
            const wifikeep::Kept k = wifikeep::AfterJoin(u.s, u.d);
            if (k != want[i] || std::string(wifikeep::Name(k)).rfind("NOT written", 0) != 0 || !(u.d.flash == ONE)) ++wrong;
        }
        check(wrong == 0, "W13", std::to_string(wrong) + " of 3 refusals not named, or called a write");
    }
    {
        Unit u(ONE);
        u.d.refuseRam = true;
        check(!wifikeep::AtSave(u.s, u.d, true, true, false) && !u.s.held, "W14", "a refused RAM setting went unsaid");
    }
    {
        int wiped = 0;
        for (int i = 0; i < 4; ++i) {
            Unit u(ONE);
            u.SaveStarts(TWO);
            u.d.joined = i == 0 ? ONE.name : TWO.name;
            u.d.refuseFlash = i == 1;
            u.d.refuseWrite = i == 2;
            wifikeep::AfterJoin(u.s, u.d);
            wiped += u.d.wipes;
        }
        check(wiped == 4, "W15", std::to_string(wiped) + " wipes on 4 paths that read the password");
    }
    {
        Unit u(ONE);
        u.Save(TYPO);
        u.d.ram = u.d.flash;   // what a driver restart does
        u.d.toFlash = true;
        u.Save(TYPO);
        u.oneOn = true;
        check(u.Boot(), "W16", "the second Save after a driver restart lost network 1");
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

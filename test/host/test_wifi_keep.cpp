// A Save that fails does not cost the Wi-Fi that worked (H1, include/WifiKeep.h).
//
// The REAL rule against a made-up driver that has what the real one has: a config in RAM, a config in flash, and a
// setting for whether a write reaches flash. A restart copies flash to RAM and puts the setting back to flash. AND ITS TRAP:
// a write equal to what its RAM holds is answered ok and stores nothing. The first version of this test did not know that,
// was green, and the network was lost on the bench (2026-12-26). The unit around it does what WiFiManager and main.cpp do:
// the rule at the Save, the write, the join, the rule after the join.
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
//   W13  every refusal has its own answer, none of them claims a write, and the Save stays held
//   W14  the driver refuses RAM: AtSave says so
//   W15  every copy of the password is wiped on every path that read it
//   W16  the driver restarted between two Saves and is back on flash: the second failed Save costs nothing either
//   W17  the changed config never reaches flash, also when the field already has the changed value
//   W18  a driver that says ok and stores nothing: "NOT written", network 1 stays in flash, two tries and no third
//   W19  only the name arrived in flash: "NOT written"
//   W20  flash can't be read back: saved, and the words say it was not read back
//   W21  a reset with the driver's RAM empty and a network in flash: flash is empty after it
//   W22  the power goes after each of the five steps: after 1 to 4 it joins network 1, after 5 network 2
//   W23  the driver is back on flash before the join is kept: as W17, and network 2 is kept
//   W24  the right write is refused once: the second try brings the config as it was READ, every field
//   W25  a reset with any one step refused empties flash wherever the reset before this change did (32 cases)
//   W26  the read-back's compare: 11 names, passwords and lengths
//
// Last line "27 checks, <f> failures"; a failure prints "  FAIL <id> ...". Exit 1 on any failure.
#include "../../include/WifiKeep.h"

#include <stdio.h>
#include <string.h>
#include <string>
#include <vector>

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
    int listen;
    Pair(const std::string& n = "", const std::string& p = "", int l = 0) : name(n), password(p), listen(l) {}
    bool operator==(const Pair& o) const { return name == o.name && password == o.password; }
    /// Every field, as the driver compares: it takes a listen interval of 0 for 3.
    bool Same(const Pair& o) const { return *this == o && (listen ? listen : 3) == (o.listen ? o.listen : 3); }
};

const Pair ONE = {"example-one", "right-one"};
const Pair TWO = {"example-two", "right-two"};
const Pair NONE = {"", ""};

struct Cut {};   // the power goes

struct Driver {
    typedef Pair Config;
    Pair ram, flash;
    bool toFlash = true;
    std::string joined;
    int storageCalls = 0, live = 0, writes = 0, left = -1;
    bool refuseRam = false, refuseFlash = false, refuseRead = false, refuseWrite = false, refuseRight = false, refuseRightOnce = false;
    bool deaf = false, nameOnly = false, noReadBack = false;
    std::vector<Pair> flashWrites;

    void Step() { if (left == 0) throw Cut(); if (left > 0) --left; }
    bool StoreInRam() { Step(); ++storageCalls; if (refuseRam) return false; toFlash = false; return true; }
    bool StoreInFlash() { Step(); ++storageCalls; if (refuseFlash) return false; toFlash = true; return true; }
    bool Read(Pair& c) { Step(); if (refuseRead) return false; c = ram; if (!c.listen) c.listen = 3; return true; }
    bool Write(const Pair& c)
    {
        Step();
        ++writes;
        if (refuseWrite || (refuseRight && toFlash)) return false;
        if (refuseRightOnce && toFlash) { refuseRightOnce = false; return false; }
        if (c.Same(ram)) return true;   // THE TRAP: ok, and nothing is stored
        ram = c;
        if (toFlash && !deaf) {
            flash = nameOnly ? Pair(c.name, flash.password, c.listen) : c;
            flashWrites.push_back(flash);
        }
        return true;
    }
    bool JoinedTo(const Pair& c) { return !c.name.empty() && c.name == joined; }
    wifikeep::Stored InFlash(const Pair& c)
    {
        return noReadBack ? wifikeep::Stored::CannotSay : flash == c ? wifikeep::Stored::Yes : wifikeep::Stored::No;
    }
    void Change(Pair& c) { ++live; c.listen = c.listen == 10 ? 11 : 10; }   // live: copies of a password not wiped yet
    void Blank(Pair& c) { c = Pair("", "", c.listen == 10 ? 11 : 10); }
    void Wipe(Pair& c) { --live; c = NONE; }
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
        wifikeep::BeforeErase(u.s, u.d);   // its place is test_reset_join's J6
        u.d.Write(NONE);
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
        using wifikeep::Kept;
        int wrong = 0;
        const Kept want[] = {Kept::NoConfig, Kept::RamRefused, Kept::ChangeRefused, Kept::StorageRefused, Kept::WriteRefused};
        for (int i = 0; i < 5; ++i) {
            Unit u(ONE);
            u.SaveStarts(TWO);
            u.d.joined = TWO.name;
            u.d.refuseRead = i == 0;
            u.d.refuseRam = i == 1;
            u.d.refuseWrite = i == 2;
            u.d.refuseFlash = i == 3;
            u.d.refuseRight = i == 4;
            const Kept k = wifikeep::AfterJoin(u.s, u.d);
            if (k != want[i] || wifikeep::Saved(k) || std::string(wifikeep::Name(k)).rfind("NOT written", 0) != 0 ||
                !(u.d.flash == ONE) || !u.s.held) ++wrong;
        }
        check(wrong == 0, "W13", std::to_string(wrong) + " of 5 refusals not named, or called a write");
    }
    {
        Unit u(ONE);
        u.d.refuseRam = true;
        check(!wifikeep::AtSave(u.s, u.d, true, true, false) && !u.s.held, "W14", "a refused RAM setting went unsaid");
    }
    {
        int wrong = 0;
        for (int i = 0; i < 6; ++i) {
            Unit u(ONE);
            u.SaveStarts(TWO);
            u.d.joined = i == 0 ? ONE.name : TWO.name;
            u.d.refuseFlash = i == 1;
            u.d.refuseRight = i == 2;
            u.d.refuseRam = i == 3;
            u.d.deaf = i == 4;
            u.d.live = 1;   // the one Read fills
            wifikeep::AfterJoin(u.s, u.d);
            wrong += u.d.live != 0;
        }
        check(wrong == 0, "W15", std::to_string(wrong) + " of 6 paths leave a copy of the password behind");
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
    {
        int wrong = 0;
        for (int listen : {0, 3, 10, 11}) {
            Unit u(ONE);
            u.SaveStarts(Pair(TWO.name, TWO.password, listen));
            u.d.joined = TWO.name;
            const Pair right(TWO.name, TWO.password, listen);
            const wifikeep::Kept k = wifikeep::AfterJoin(u.s, u.d);
            if (k != wifikeep::Kept::Written || u.d.flashWrites.size() != 1 || !u.d.flash.Same(right)) ++wrong;
        }
        check(wrong == 0, "W17", std::to_string(wrong) + " of 4 listen intervals: flash saw another config than the right one");
    }
    {
        Unit u(ONE);
        u.SaveStarts(TWO);
        u.d.joined = TWO.name;
        u.d.deaf = true;
        u.d.writes = 0;
        const wifikeep::Kept k = wifikeep::AfterJoin(u.s, u.d);
        const bool held = u.s.held;
        u.oneOn = true;
        check(k == wifikeep::Kept::NotInFlash && !wifikeep::Saved(k) && held && u.d.writes == 4 && u.Boot(), "W18",
              std::string("a write that stored nothing: ") + wifikeep::Name(k) + ", writes " + std::to_string(u.d.writes));
    }
    {
        Unit u(ONE);
        u.SaveStarts(TWO);
        u.d.joined = TWO.name;
        u.d.nameOnly = true;
        const wifikeep::Kept k = wifikeep::AfterJoin(u.s, u.d);
        check(k == wifikeep::Kept::NotInFlash && u.s.held, "W19", std::string("only the name arrived: ") + wifikeep::Name(k));
    }
    {
        Unit u(ONE);
        u.twoOn = true;
        u.d.noReadBack = true;
        u.Save(TWO);
        check(u.kept == wifikeep::Kept::NotReadBack && wifikeep::Saved(u.kept) && !u.s.held &&
              std::string(wifikeep::Name(u.kept)).find("not read back") != std::string::npos && u.Boot(), "W20", wifikeep::Name(u.kept));
    }
    {
        Unit u(ONE);
        u.Save(TYPO);
        u.d.Write(NONE);   // somebody cleared the driver while it was on RAM
        wifikeep::BeforeErase(u.s, u.d);
        u.d.Write(NONE);
        u.oneOn = true;
        check(u.d.flash == NONE && !u.Boot(), "W21", "the reset cleared nothing, and the unit is back on network 1");
    }
    {
        int wrong = 0;
        for (int n = 1; n <= 5; ++n) {
            Unit u(ONE);
            u.SaveStarts(TWO);
            u.d.joined = TWO.name;
            u.d.left = n;
            bool cut = false;
            try { wifikeep::AfterJoin(u.s, u.d); } catch (const Cut&) { cut = true; }
            u.d.left = -1;
            u.oneOn = u.twoOn = true;
            if (cut != (n < 5) || !u.Boot() || u.d.joined != (n < 5 ? ONE.name : TWO.name)) ++wrong;
        }
        check(wrong == 0, "W22", std::to_string(wrong) + " of 5 power cuts end on the wrong network");
    }
    {
        Unit u(ONE);
        u.SaveStarts(TWO);
        u.d.joined = TWO.name;
        u.d.toFlash = true;
        const wifikeep::Kept k = wifikeep::AfterJoin(u.s, u.d);
        u.twoOn = true;
        check(k == wifikeep::Kept::Written && u.d.flashWrites.size() == 1 && u.d.flash.Same(TWO) && u.Boot(), "W23",
              "after a driver restart the changed config reached flash, or network 2 was lost");
    }
    {
        Unit u(ONE);
        u.SaveStarts(TWO);
        u.d.joined = TWO.name;
        u.d.refuseRightOnce = true;
        const wifikeep::Kept k = wifikeep::AfterJoin(u.s, u.d);
        check(k == wifikeep::Kept::Written && u.d.flash.Same(TWO), "W24",
              std::string(wifikeep::Name(k)) + ", listen interval " + std::to_string(u.d.flash.listen));
    }
    {
        // a Save held or not, the driver on flash or RAM, its RAM empty or not; and no refusal, or one of read, storage, write
        int worse = 0;
        for (int i = 0; i < 32; ++i) {
            Unit u(ONE);
            if (i & 1) u.SaveStarts(TWO);
            u.d.toFlash = (i & 2) != 0;
            if (i & 4) u.d.ram = NONE;
            u.d.refuseRead = i >> 3 == 1;
            u.d.refuseFlash = i >> 3 == 2;
            u.d.refuseWrite = i >> 3 == 3;
            Driver before = u.d;
            before.StoreInFlash();
            before.Write(NONE);
            wifikeep::BeforeErase(u.s, u.d);
            u.d.Write(NONE);
            if (before.flash == NONE && !(u.d.flash == NONE)) ++worse;
            if (u.d.toFlash != before.toFlash) ++worse;
        }
        check(worse == 0, "W25", std::to_string(worse) + " resets are worse than before");
    }
    {
        using wifikeep::Stored;
        const std::string n32(32, 'n'), n31(31, 'n'), p64(64, 'a'), p63(63, 'a');
        const struct { std::string name, pass, fname, fpass; size_t nl, pl; Stored want; } T[] = {
            {"net", "pass", "net", "pass", 36, 65, Stored::Yes},   {n32, p64, n32, p64, 36, 65, Stored::Yes},
            {"net", "", "net", "", 36, 65, Stored::Yes},           {"net", "pass", "nex", "pass", 36, 65, Stored::No},
            {n31, "pass", n32, "pass", 36, 65, Stored::No},        {n32, "pass", n31, "pass", 36, 65, Stored::No},
            {"net", "pass", "net", "past", 36, 65, Stored::No},    {"net", p63, "net", p64, 36, 65, Stored::No},
            {"net", "", "net", "pass", 36, 65, Stored::No},        {"net", "pass", "net", "pass", 32, 65, Stored::CannotSay},
            {"net", "pass", "net", "pass", 36, 64, Stored::CannotSay}};
        int wrong = 0;
        for (const auto& t : T) {
            uint8_t name[36] = {}, pw[65] = {}, ssid[32] = {}, pass[64] = {};
            name[0] = (uint8_t)t.fname.size();
            memcpy(name + 4, t.fname.data(), t.fname.size());
            memcpy(pw, t.fpass.data(), t.fpass.size());
            memcpy(ssid, t.name.data(), t.name.size());
            memcpy(pass, t.pass.data(), t.pass.size());
            if (wifikeep::Holds(name, t.nl, pw, t.pl, ssid, pass) != t.want) ++wrong;
        }
        check(wrong == 0, "W26", std::to_string(wrong) + " of 11 read-backs wrong");
    }
    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

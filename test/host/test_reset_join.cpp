// A Wi-Fi or factory reset clears the persisted join failure (REG_RESET_JOIN 2026-12-22T22:15:52Z).
//
// The REAL factoryreset::Perform (src/FactoryReset.cpp, compiled against test/host/reset_shim/) runs on a fake NVS
// store seeded with a recorded WRONG PASSWORD failure, and the setup screen's title is then chosen from what is left,
// by the REAL SetupTitle.h. The namespace names come from the REAL include/WifiNvsNames.h, which the device's
// WiFiManagerHelpers.h reads too, so a renamed namespace cannot pass here while the device clears another.
//
//   C1 CONTROL  each tier calls the forget-credentials hook exactly once
//   C2 CONTROL  the audit line was captured: it starts "[reset] tier=<tier> cleared="
//   J0 CONTROL  with no reset the stored reason is 15 and the title is "WRONG PASSWORD" (the defect's precondition)
//   J1 a Wi-Fi reset: "lastfail" is gone and the title is "SETUP", not amber
//   J2 a factory reset: the same
//   J3 "fails" is gone after both tiers
//   J4 a Wi-Fi reset leaves "config" and the logbook alone
//   J5 the audit line's cleared= list names wifi-join, both tiers
//   J7 "oldkept", the settings page's mark for a unit that went back to its old Wi-Fi, is gone after both tiers
//   J6 the Wi-Fi driver was put on flash, once, BEFORE the credentials were forgotten, both tiers (H1)
//
// Last line "10 checks, <f> failures"; a failure prints "  FAIL <id> ...". Exit 1 on any failure.
#include <Arduino.h>
#include <Preferences.h>

#include <stdio.h>
#include <string.h>
#include <string>

#include "FactoryReset.h"
#include "JoinFailure.h"
#include "SetupTitle.h"
#include "WifiKeepEsp.h"
#include "WifiNvsNames.h"

namespace
{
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

    const uint8_t WRONG_PASSWORD = joinfail::R_4WAY_HANDSHAKE_TIMEOUT;

    /// The store a board has after a mistyped password: the join record, the pinned AP, a setting, a logbook.
    void Seed()
    {
        fakeprefs::Reset();
        Preferences p;
        p.begin(wifinvs::JOIN_NS, false);
        p.putUChar("lastfail", WRONG_PASSWORD);
        p.putUChar("fails", 3);
        p.putUChar("oldkept", 1);
        p.end();
        p.begin(wifinvs::FAST_NS, false);
        p.putUChar("ch", 6);
        p.end();
        p.begin("config", false);
        p.putString("example-key", "example");
        p.end();
        p.begin(factoryreset::LogbookNamespace(), false);
        p.putUChar("count", 7);
        p.end();
    }

    /// What WiFiManagerHelpers::LastPersistedJoinReason() reads: "lastfail" in the join namespace, 0 when absent.
    uint8_t StoredReason()
    {
        Preferences p;
        if (!p.begin(wifinvs::JOIN_NS, true)) return 0;
        const uint8_t r = p.getUChar("lastfail", 0);
        p.end();
        return r;
    }

    struct Run
    {
        int forgets;
        std::string said;
        int flashFirst;   // BeforeForget() calls seen at the moment of forgetting
    };

    Run ResetAs(factoryreset::Tier tier)
    {
        Seed();
        TheResetSerial().said.clear();
        int forgets = 0;
        int flashFirst = 0;
        wifikeep::BeforeForgetCalls() = 0;
        factoryreset::Perform(tier, [&forgets, &flashFirst]() {
            ++forgets;
            flashFirst = wifikeep::BeforeForgetCalls();
        });
        return Run{forgets, TheResetSerial().said, flashFirst};
    }

    /// The audit line's cleared= list: the text after "cleared=" up to a space or the end of the line.
    std::string ClearedList(const std::string& said)
    {
        const size_t at = said.find("cleared=");
        if (at == std::string::npos) return std::string();
        const size_t from = at + strlen("cleared=");
        const size_t to = said.find_first_of(" \n", from);
        return said.substr(from, to == std::string::npos ? std::string::npos : to - from);
    }

    /// True when `ns` is one whole entry of the comma-separated list.
    bool Names(const std::string& list, const char* ns)
    {
        size_t start = 0;
        while (start <= list.size()) {
            const size_t comma = list.find(',', start);
            const size_t end = comma == std::string::npos ? list.size() : comma;
            if (list.compare(start, end - start, ns) == 0 && strlen(ns) == end - start) return true;
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        return false;
    }

    std::string Num(long n) { return std::to_string(n); }

    /// The title a setup screen would draw now, on a board with no saved Wi-Fi (both tiers forget it).
    bool TitleIsSetup(std::string& said)
    {
        const uint8_t reason = StoredReason();
        const setuptitle::Kind k = setuptitle::Choose(false, reason);
        const char* text = setuptitle::Text(k, reason);
        said = std::string("reason ") + Num(reason) + ", title \"" + text + "\"" +
               (setuptitle::Amber(k) ? ", amber" : ", green");
        return k == setuptitle::Kind::Setup && strcmp(text, "SETUP") == 0 && !setuptitle::Amber(k);
    }
}

int main()
{
    {   // J0: the precondition. Nothing reset, and the board still names the old failure.
        Seed();
        const uint8_t reason = StoredReason();
        const setuptitle::Kind k = setuptitle::Choose(false, reason);
        const char* text = setuptitle::Text(k, reason);
        check(reason == WRONG_PASSWORD && k == setuptitle::Kind::LastFailure && strcmp(text, "WRONG PASSWORD") == 0,
              "J0", "control: with no reset, reason " + Num(reason) + ", title \"" + text + "\"");
    }

    const Run wifi = ResetAs(factoryreset::Tier::Wifi);
    const bool wifiLastfail = fakeprefs::Has(wifinvs::JOIN_NS, "lastfail");
    const bool wifiFails = fakeprefs::Has(wifinvs::JOIN_NS, "fails");
    std::string wifiTitle;
    const bool wifiSetup = TitleIsSetup(wifiTitle);
    const bool wifiConfig = fakeprefs::Has("config", "example-key");
    const bool wifiLog = fakeprefs::Has(factoryreset::LogbookNamespace(), "count");

    const bool wifiMark = fakeprefs::Has(wifinvs::JOIN_NS, "oldkept");

    const Run factory = ResetAs(factoryreset::Tier::Factory);
    const bool factoryLastfail = fakeprefs::Has(wifinvs::JOIN_NS, "lastfail");
    const bool factoryFails = fakeprefs::Has(wifinvs::JOIN_NS, "fails");
    std::string factoryTitle;
    const bool factorySetup = TitleIsSetup(factoryTitle);

    check(wifi.forgets == 1 && factory.forgets == 1, "C1",
          "control: forget-credentials calls, wifi " + Num(wifi.forgets) + ", factory " + Num(factory.forgets));
    check(wifi.said.rfind("[reset] tier=wifi cleared=", 0) == 0 &&
              factory.said.rfind("[reset] tier=factory cleared=", 0) == 0,
          "C2", "control: the audit lines were captured");
    check(!wifiLastfail && wifiSetup, "J1",
          std::string("Wi-Fi reset: lastfail ") + (wifiLastfail ? "kept" : "gone") + ", " + wifiTitle);
    check(!factoryLastfail && factorySetup, "J2",
          std::string("factory reset: lastfail ") + (factoryLastfail ? "kept" : "gone") + ", " + factoryTitle);
    check(!wifiFails && !factoryFails, "J3",
          std::string("fails after Wi-Fi reset ") + (wifiFails ? "kept" : "gone") + ", after factory reset " +
              (factoryFails ? "kept" : "gone"));
    check(wifiConfig && wifiLog, "J4",
          std::string("Wi-Fi reset: config ") + (wifiConfig ? "kept" : "gone") + ", logbook " + (wifiLog ? "kept" : "gone"));
    const std::string wl = ClearedList(wifi.said), fl = ClearedList(factory.said);
    check(Names(wl, wifinvs::JOIN_NS) && Names(fl, wifinvs::JOIN_NS), "J5",
          "cleared= lists: wifi \"" + wl + "\", factory \"" + fl + "\"");

    check(wifi.flashFirst == 1 && factory.flashFirst == 1, "J6",
          "driver put on flash before forgetting: wifi " + Num(wifi.flashFirst) + ", factory " + Num(factory.flashFirst));

    check(!wifiMark && !fakeprefs::Has(wifinvs::JOIN_NS, "oldkept"), "J7", "a reset left the went-back mark");

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

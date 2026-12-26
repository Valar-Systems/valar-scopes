// Host test for include/PortalLockdown.h -- which setup-network routes are refused (REG_SETUP_MENU, v21).
//
// What this CAN see: the decision, for every path the setup flow, a phone's captive-portal probe, or a near-miss
// typo would send. What it CANNOT see: whether the core honours the handlers the firmware registers. That is the
// bench check's job (K0-K6 in REG_SETUP_MENU), and test/host/check_portal_lockdown.py only proves the wiring is
// written. A green here says nothing about the radio.
//
// The two directions fail differently, so both are pinned:
//   * a refused path that stops being refused -> the upload/erase page is back for anyone in range;
//   * a setup path that becomes refused       -> a customer can no longer join their network.
#include <cstdio>
#include "../../include/PortalLockdown.h"

static int checks = 0;
static int failures = 0;
static void check(bool ok, const char* id, const char* what)
{
    ++checks;
    if (!ok) { std::printf("  FAIL %s %s\n", id, what); ++failures; }
}

using portallock::Refused;

int main()
{
    std::printf("portal lockdown\n");

    // ---- refused: the upload form, the upload, erase, the chip page, reboot ----------------------------------
    check(Refused("/update"), "T1", "/update (the upload form) is refused");
    check(Refused("/u"), "T2", "/u (the upload itself) is refused");
    check(Refused("/erase"), "T3", "/erase (Erase WiFi config) is refused");
    check(Refused("/info"), "T4", "/info (the chip page, MACs, and its erase/update buttons) is refused");
    check(Refused("/restart"), "T5", "/restart (a reboot by anyone in range) is refused");

    // ---- never refused: the setup flow and the phones' captive-portal probes ---------------------------------
    check(!Refused("/"), "T6", "/ (the menu) is served");
    check(!Refused("/wifi"), "T7", "/wifi (Configure WiFi) is served");
    check(!Refused("/0wifi"), "T8", "/0wifi (Configure WiFi, no scan) is served");
    check(!Refused("/wifisave"), "T9", "/wifisave (the password save) is served");
    check(!Refused("/status"), "T10", "/status is served");
    check(!Refused("/param"), "T11", "/param is served");
    check(!Refused("/paramsave"), "T12", "/paramsave is served");
    check(!Refused("/close"), "T13", "/close is served");
    check(!Refused("/exit"), "T14", "/exit is served (how the portal leaves setup; fe's Q2 ruling)");
    check(!Refused("/generate_204"), "T15", "/generate_204 (Android's probe) is served");
    check(!Refused("/hotspot-detect.html"), "T16", "/hotspot-detect.html (Apple's probe) is served");

    // ---- near-misses: exact, case-sensitive, as the core's own route match ----------------------------------
    check(!Refused("/update/"), "T17", "/update/ is not /update");
    check(!Refused("/UPDATE"), "T18", "/UPDATE is not /update");
    check(!Refused("/u2"), "T19", "/u2 is not /u");
    check(!Refused("/info2"), "T20", "/info2 is not /info");
    check(!Refused("/erase?x=1"), "T21", "a query string is never part of the path compared");
    check(!Refused(""), "T22", "the empty path is not refused");
    check(!Refused(nullptr), "T23", "nullptr is not refused");

    // ---- the set itself ---------------------------------------------------------------------------------------
    check(portallock::kRefusedCount == 5, "T24", "exactly five routes are refused");

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

// H0 (v21, include/SavedWifi.h): a board finds a new router that has the same name and password.
// Run against a made-up driver and a made-up WiFiManager (saved_wifi_shim/, each written from the library's source): the REAL
// SavedWifi.h, the REAL fast join and the REAL join block of main.cpp (extract_saved_wifi.py). Before H0, S1 to S6 and W1 were red.
// WHAT THIS CAN'T SHOW: that the closed Wi-Fi driver treats a saved address as binding. The shim assumes it from the
// driver's header; H0's bench rows show it.
// Built twice: as a 1.28, and as a 4-inch by test_saved_wifi_p4.cpp (H0 does nothing there).
#ifndef BLIPSCOPE_VARIANT_P4_40
#define BLIPSCOPE_VARIANT_S3_128
#endif
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <WiFiManager.h>
static std::vector<std::string> g_lines;
static struct { void printf(const char*, ...) {} void println(const char* s) { g_lines.push_back(s); } } Serial;
#include "SavedWifi.h"
#include "WifiNvsNames.h"

WiFiClass WiFi;
static unsigned long millis() { return sim::W().now; }
static void delay(unsigned long ms) { sim::W().now += ms; }

namespace WiFiManagerHelpers
{
#define SAVED_WIFI_FAST
#include "saved_wifi_real.inc"
#undef SAVED_WIFI_FAST
static String WiFiManagerName() { return String("x"); }
}   // namespace WiFiManagerHelpers

static int g_handed = 0;
namespace hostwifi
{
// On a 4-inch the real one hands over the P4's own copy; on every other board it does nothing.
static void PreloadInto(WiFiManager& wm)
{
    if (!variant::WIFI_CREDS_ON_HOST) return;
    ++g_handed;
    wm.preloadWiFi(String("net"), String("pw"));
}
}   // namespace hostwifi

static WiFiManager wm;   // a global, as in main.cpp

struct Start { bool joined, portal; int id; };
// One power-on, in main.cpp's order. ConfigureWiFiManager has started the driver by the time this block runs.
static Start PowerOn()
{
    sim::W().mode = WIFI_OFF;
    sim::W().joined = -1;
    WiFi.keep = true;
    wm = WiFiManager();
    WiFi.mode(WIFI_STA);
#define SAVED_WIFI_BOOT
#include "saved_wifi_real.inc"
#undef SAVED_WIFI_BOOT
    if (connected) WiFiManagerHelpers::RememberFastAp();
    const Start s = {connected, wm.portal, sim::W().joined < 0 ? 0 : sim::W().air[sim::W().joined].id};
    return s;
}

static sim::Ap Router(uint8_t id, int channel, const char* pass = "pw", int rssi = -50)
{
    const sim::Ap a = {"net", pass, id, channel, rssi, true};
    return a;
}
static void Only(const sim::Ap& a) { sim::W().air.assign(1, a); }
// Set up on router 1, as a Save leaves it: the pair is in flash, without an address and without a note of ours.
static void SetUp()
{
    sim::W() = sim::World();
    Only(Router(1, 6));
    std::strcpy(reinterpret_cast<char*>(sim::W().flash.sta.ssid), "net");
    std::strcpy(reinterpret_cast<char*>(sim::W().flash.sta.password), "pw");
}
static void Tied() { SetUp(); PowerOn(); PowerOn(); }   // the second start tries the fast join, which saves the address
static bool PairInFlash() { return sim::Is(sim::W().flash.sta.ssid, 32, "net") && sim::Is(sim::W().flash.sta.password, 64, "pw"); }

static int g_checks = 0, g_failures = 0;
static void Check(const char* id, bool ok, const char* what)
{
    ++g_checks;
    if (!ok) ++g_failures;
    std::printf("  %s %s %s\n", ok ? "ok  " : "FAIL", id, what);
}

static void FourInch()
{
    SetUp();
    Only(Router(2, 11));
    WiFi.keep = true;
    const Start a = PowerOn();
    Check("P1", a.joined && g_handed == 1, "4-inch: the P4's own copy is handed over, once");
    sim::W().ram.sta.bssid_set = true;
    sim::W().writes = sim::W().starts = 0;
    Check("P2", savedwifi::ForgetOldRouter() == savedwifi::Freed::NothingToDo && sim::W().writes == 0 && sim::W().starts == 0,
          "4-inch: H0 writes nothing and never restarts the radio, which would empty it");
}

static void EveryOtherBoard()
{
    Start a, b, c;
    Tied();
    Check("C1", sim::W().joined >= 0 && sim::W().now < 1000, "control: the same router: a fast join, no waiting");
    Check("C2", sim::W().flash.sta.bssid_set, "control: a fast join saves the router's address");
    SetUp(); Only(Router(2, 11)); a = PowerOn();
    Check("C3", a.joined && a.id == 2, "control: a board that never tried a fast join finds a new router");

    Tied(); Only(Router(2, 11)); a = PowerOn();
    Check("S1", a.joined && a.id == 2, "the router was replaced: the first start finds the new one");
    b = PowerOn();
    Check("S2", b.joined && b.id == 2, "and so does the second");
    Tied(); Only(Router(2, 6)); a = PowerOn();
    Check("S3", a.joined && a.id == 2, "replaced, on the same channel");
    Tied(); sim::W().air[0].up = false; sim::W().air.push_back(Router(2, 11, "pw", -60)); a = PowerOn();
    Check("S4", a.joined && a.id == 2, "a mesh: the unit it was tied to is off, the other one is found");
    Tied(); sim::W().air[0].rssi = -80; PowerOn(); Only(Router(2, 11)); a = PowerOn();
    Check("S5", a.joined && a.id == 2, "after a weak join, which drops our note, the address doesn't stay behind");
    SetUp(); sim::W().flash.sta.bssid_set = true; sim::Address(1, sim::W().flash.sta.bssid); Only(Router(2, 11)); a = PowerOn();
    Check("S6", a.joined && a.id == 2, "a board that was stuck before the update: an address, no note");

    Tied(); Only(Router(2, 11, "other")); a = PowerOn();
    Check("K1", !a.joined && a.portal && PairInFlash(), "another password: the setup page opens and the saved pair is kept");
    Only(Router(1, 6)); b = PowerOn();
    Check("K2", b.joined && b.id == 1, "and the old router coming back is joined");
    Tied(); sim::W().air[0].up = false; a = PowerOn(); b = PowerOn(); sim::W().air[0].up = true; c = PowerOn();
    Check("K3", !a.joined && !b.joined && c.joined && PairInFlash(), "a power cut: the router is late twice, then joined");
    sim::W() = sim::World(); Only(Router(1, 6)); a = PowerOn();
    Check("K4", !a.joined && a.portal && sim::W().flash.sta.ssid[0] == 0, "nothing saved: the setup page, nothing written");
    SetUp();
    std::memset(sim::W().flash.sta.ssid, 'n', 32);
    std::memset(sim::W().flash.sta.password, 'a', 64);
    sim::W().air[0].name.assign(32, 'n');
    sim::W().air[0].pass.assign(64, 'a');
    a = PowerOn();
    Check("K5", a.joined, "a 32-character name and a 64-character key arrive whole");
    SetUp(); std::memset(sim::W().flash.sta.password, 0, 64); Only(Router(2, 11, "")); a = PowerOn();
    Check("K6", a.joined, "a network without a password");

    // A router that is slow after a power cut lets a board in long before it gives it an address.
    Tied(); sim::W().empty = 0; sim::W().addressesFrom = sim::W().now + 60000; a = PowerOn();
    Check("D1", a.joined && sim::W().empty == 0, "addresses after a minute: joined, the saved network was never erased");
    Tied(); sim::W().empty = sim::W().links = 0; sim::W().addressesFrom = sim::W().now + 100000000; a = PowerOn();
    Check("D2", !a.joined && a.portal && sim::W().empty == 0 && PairInFlash(), "never: the setup page, and it was never erased");
    Check("D3", sim::W().links == 2, "and the link that is up is left alone: the fast join's, then one");

    Tied(); WiFiManagerHelpers::ForgetFastAp(); sim::W().flash.sta.threshold = 7; Only(Router(2, 11)); PowerOn();
    Check("W1", PairInFlash() && sim::W().flash.sta.threshold == 7 && !sim::W().flash.sta.bssid_set && sim::W().flash.sta.channel == 0,
          "only the address and the channel go");
    SetUp(); sim::W().mode = WIFI_OFF; WiFi.mode(WIFI_STA); sim::W().writes = sim::W().starts = 0;
    Check("W2", savedwifi::ForgetOldRouter() == savedwifi::Freed::NothingToDo && sim::W().writes == 0 && sim::W().starts == 0,
          "no saved address: nothing is written and the driver is left alone");
    Tied(); sim::W().mode = WIFI_OFF;
    Check("W4", savedwifi::ForgetOldRouter() == savedwifi::Freed::Done && !sim::W().flash.sta.bssid_set, "it starts a driver that isn't running yet");
    Tied(); const wifi_config_t was = sim::W().flash; g_lines.clear(); sim::W().refuse = true;
    const savedwifi::Freed r = savedwifi::ForgetOldRouter();
    sim::W().refuse = false;
    Check("W3", r == savedwifi::Freed::Refused && std::memcmp(&was, &sim::W().flash, sizeof was) == 0 && g_lines.size() == 1 &&
                g_lines[0] == "[WiFi] the old router's address is still saved: the driver refused the change",
          "a refused write changes nothing and says so in one fixed line");
    Tied(); Only(Router(2, 11)); PowerOn();
    Check("F1", WiFi.keep && sim::W().toFlash && wm._defaultssid.isEmpty(), "the driver stays on flash, WiFiManager holds no pair");
}

int main()
{
    if (variant::WIFI_CREDS_ON_HOST) FourInch();
    else EveryOtherBoard();
    std::printf("test_saved_wifi: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}

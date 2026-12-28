#pragma once

#include <WiFiManager.h>
#include <Preferences.h>
#include <esp_wifi.h>

#include "DeviceIdentity.h"
#include "Layout.h"
#include "BootScreen.h"
// NOT inside the diag guard below: the portal ladder ships. (It was briefly put
// there by an edit whose anchor matched exactly once -- in the wrong block.)
#include "PortalTimeoutPolicy.h"
#include "WifiNvsNames.h"      // the two namespace names below, shared with FactoryReset.cpp
#include "FactoryReset.h"      // REG-WIFI-HOST D5: the portal's /erase goes through Perform on a P4
#include "PortalLockdown.h"    // v21: the setup network's upload/erase/info/reboot routes are refused
#include "JoinFailure.h"       // the setup screen names the last failure
#include "WifiKeepEsp.h"       // H1: a new network stays in RAM until it has joined
#include "SaveWatch.h"      // the one attempt the setup page's latest Save makes
#include "SetupTitle.h"        // v21: ...or that saved Wi-Fi could not be reached
#ifdef BLIPSCOPE_JOIN_DIAG
#include "JoinDiagScreen.h"
#endif

namespace WiFiManagerHelpers
{
    /**
     * Did the captive portal hand us these credentials this boot?
     *
     * THE CONFIG PAGE DOES NOT COME UP AFTER THE PORTAL, and this is how setup()
     * knows to restart instead of carrying on. Observed on a bench board and
     * reproducible on any first-run device:
     *
     *     *wm:[2] config portal exiting
     *     [WiFi] autoConnect() returned true (connected)
     *     [124697][E][AsyncTCP.cpp:1517] begin(): bind error: -8
     *
     * lwIP -8 is ERR_USE. WiFiManager's portal serves the captive page from its
     * own web server ON PORT 80, and closing the portal does not release the
     * listening socket before ConfigurationWebServer::Initialise() reaches
     * server.begin(). The bind fails, AsyncWebServer has no way to report that to
     * its caller, and the device runs perfectly with port 80 refusing every
     * connection until it is power-cycled.
     *
     * THE BLAST RADIUS IS EVERY NEW CUSTOMER. First setup has no saved
     * credentials, so it ALWAYS goes through the portal -- which means a factory-
     * fresh unit reaches its owner's network and then refuses the config page, on
     * exactly the boot where they are most likely to go looking for it. It hid
     * because the far more common path (boot with saved credentials, portal never
     * starts, port 80 free) works correctly, and because a reboot silently fixes
     * it. It was found here only because a stray double-tap wiped a soak board's
     * WiFi and forced the portal path on a device someone then tried to reach.
     *
     * The restart is not a workaround for the socket alone -- setup() has already
     * run WiFi bring-up, NTP and the OTA check by then, and re-running the whole
     * boot on the network the user just chose is more predictable than patching
     * one leaked descriptor. It also costs nothing anyone notices: it happens once,
     * during a setup flow that already involves joining a hotspot and typing a
     * password.
     */
    inline bool& PortalProvisionedFlag() { static bool provisioned = false; return provisioned; }
    inline bool  PortalProvisioned()     { return PortalProvisionedFlag(); }

    // Per-device setup hotspot name, e.g. "Blipscope-A1B2C3", so multiple
    // boards in setup mode on the same network can be told apart.
    inline const String& WiFiManagerName() { return DeviceIdentity::Name(); }

    // ---- fast-path join: aim at the last known-good AP, skip the scan ----
    //
    // The retry ladder in ConfigureWiFiManager absorbs mesh band-steering, but it
    // pays in wall clock: every attempt re-scans all channels first, and a failed
    // one burns the whole 15 s timeout, so an unlucky boot took minutes to join.
    // The ledger showed WHY a boot is unlucky -- on one stationary desk, joins
    // landed anywhere from -55 to -80 dBm, i.e. the scan was taking whichever mesh
    // node answered first, and the weak ones are what lose the 4-way handshake
    // (30x reason=204 HANDSHAKE_TIMEOUT in the same ledger).
    //
    // So: remember the channel + BSSID of the last connect that was actually GOOD,
    // and aim straight at that node next boot -- no scan, no band-steering dance,
    // typically a ~1-2 s join. Anything unexpected (no hint yet, device moved, that
    // node gone) falls through to the normal scan/portal path below, and the stale
    // hint is dropped so we never chase a dead node twice.
    namespace detail
    {
        using wifinvs::FAST_NS;                   // "wifi-fast" (WifiNvsNames.h)
        constexpr int32_t  FAST_MIN_RSSI  = -70;  // don't pin a node we barely heard
        constexpr uint32_t FAST_JOIN_MS   = 6000; // then give up and scan properly

        // Its OWN namespace, deliberately NOT the fast-AP one above: ForgetFastAp()
        // calls p.clear(), and a counter living there would be wiped by every weak
        // connect -- silently returning a moved board to the vanishing-hotspot
        // behaviour this counter exists to end.
        using wifinvs::JOIN_NS;                   // "wifi-join" (WifiNvsNames.h)
    }

    /// Consecutive boots that failed to join, persisted because the evidence has
    /// to survive the very reboot it is counting.
    inline uint8_t JoinFailureCount()
    {
        Preferences p;
        if (!p.begin(detail::JOIN_NS, true)) return 0;
        const uint8_t n = p.getUChar("fails", 0);
        p.end();
        return n;
    }

    inline void SetJoinFailureCount(uint8_t n)
    {
        Preferences p;
        if (!p.begin(detail::JOIN_NS, false)) return;
        p.putUChar("fails", n);
        p.end();
    }

    /* ---- THE LAST FAILURE, KEPT WHERE SOMEONE WILL ACTUALLY SEE IT ---------
     *
     * The on-screen "WRONG PASSWORD" after a failed provisioning lasts 8 s and
     * is then replaced by the generic setup screen. THAT IS A TOAST NOBODY SEES:
     * a person mid-setup is looking at their phone, not at the glass, and by the
     * time they look up the device has rebooted and the diagnosis is gone. It
     * would be the same defect this whole investigation was about -- the device
     * knowing exactly what was wrong and telling nobody -- rebuilt smaller.
     *
     * So the reason is persisted and rendered on the SETUP screen itself, which
     * is the screen they are looking at when they come back to try again. It
     * survives the reboot, and it is cleared by a successful join, or by a Wi-Fi
     * or factory reset (factoryreset::Perform), rather than by a timer, so it can
     * never outlive the problem it describes.
     */
    inline void PersistJoinFailure(uint8_t reason)
    {
        Preferences p;
        if (!p.begin(detail::JOIN_NS, false)) return;
        p.putUChar("lastfail", reason);
        p.end();
    }

    inline uint8_t LastPersistedJoinReason()
    {
        Preferences p;
        if (!p.begin(detail::JOIN_NS, true)) return 0;
        const uint8_t r = p.getUChar("lastfail", 0);
        p.end();
        return r;
    }

    inline void ClearPersistedJoinFailure()
    {
        Preferences p;
        if (!p.begin(detail::JOIN_NS, false)) return;
        if (p.isKey("lastfail")) p.remove("lastfail");
        p.end();
    }

    /// Call with the outcome of every join attempt. A success clears the ladder.
    inline void RecordJoinOutcome(bool joined)
    {
        const uint8_t before = JoinFailureCount();
        const uint8_t after  = portaltimeout::NextFailureCount(before, joined);
        if (after != before) SetJoinFailureCount(after);
        // A join proves the stored credentials work, so the stored complaint
        // about them must go with it -- otherwise the setup screen keeps
        // accusing a password that is now demonstrably correct.
        if (joined) ClearPersistedJoinFailure();
        if (joined && before > 0)
            Serial.printf("[WiFi] joined -- clearing %u consecutive failures; "
                          "portal returns to the %u s retry\n",
                          (unsigned)before, (unsigned)portaltimeout::FAST_TIMEOUT_S);
    }

    inline void ForgetFastAp()
    {
        Preferences p;
        if (!p.begin(detail::FAST_NS, false)) return;
        p.clear();
        p.end();
    }

    // Cache the AP we just joined -- but only when the link was solid. Pinning a
    // marginal node would make the NEXT boot reproduce exactly the slow, handshake-
    // timing-out join this is meant to avoid, so a weak connect clears the hint
    // instead and lets the next boot scan for something better.
    inline void RememberFastAp()
    {
        const int32_t rssi = WiFi.RSSI();
        if (rssi < detail::FAST_MIN_RSSI) {
            Serial.printf("[WiFi] not pinning AP: RSSI %d dBm is below %d\n",
                          (int)rssi, (int)detail::FAST_MIN_RSSI);
            ForgetFastAp();
            return;
        }
        Preferences p;
        if (!p.begin(detail::FAST_NS, false)) return;
        p.putUChar("ch", WiFi.channel());
        p.putBytes("bssid", WiFi.BSSID(), 6);
        p.end();
        Serial.printf("[WiFi] pinned AP ch=%u RSSI=%d dBm for the next boot\n",
                      (unsigned)WiFi.channel(), (int)rssi);
    }

    // true iff we joined using the remembered node.
    inline bool TryFastJoin()
    {
        uint8_t bssid[6] = {};
        uint8_t ch = 0;
        {
            Preferences p;
            if (!p.begin(detail::FAST_NS, true)) return false; // no hint yet (first boot)
            ch = p.getUChar("ch", 0);
            const size_t got = p.getBytes("bssid", bssid, sizeof(bssid));
            p.end();
            if (ch == 0 || got != sizeof(bssid)) return false;
        }

        // Credentials live in the SDK's own store (WiFiManager put them there); read
        // them back rather than keeping a second copy of the password anywhere.
        // EXCEPT ON A P4 (variant::WIFI_CREDS_ON_HOST): there the SDK's store is on
        // the C6, RAM-only and reset at every boot, so it is empty on every boot
        // until hostwifi::SeedAtBoot() writes the P4's own copy back into it (main.cpp,
        // before ConfigureWiFiManager). This still reads the SDK's store -- the copy
        // only refills it. The copy is the S3 store's exposure class: plaintext NVS
        // on the device's own flash, never sent anywhere, never printed.
        WiFi.mode(WIFI_STA); // starts the driver so the saved config is readable
        wifi_config_t conf = {};
        if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) return false;
        if (conf.sta.ssid[0] == '\0') return false; // never provisioned -> portal path

        // Only the BSSID's last two bytes: a full access-point MAC is what Wi-Fi positioning databases key
        // on, and customers' logs can carry this line (docs/bssid-guard.md; the 2026-10-23 ruling).
        Serial.printf("[WiFi] fast join: ch=%u bssid=..:..:..:..:%02X:%02X\n", (unsigned)ch, bssid[4], bssid[5]);
        WiFi.begin(reinterpret_cast<const char*>(conf.sta.ssid),
                   reinterpret_cast<const char*>(conf.sta.password), ch, bssid);

        const uint32_t start = millis();
        while (millis() - start < detail::FAST_JOIN_MS) {
            if (WiFi.status() == WL_CONNECTED) {
                Serial.printf("[WiFi] fast join OK in %lu ms\n",
                              (unsigned long)(millis() - start));
                return true;
            }
            delay(50); // vTaskDelay: keeps the WiFi/event tasks fed while we wait
        }
        Serial.println("[WiFi] fast join missed; falling back to a full scan");
        WiFi.disconnect(false, false);
        ForgetFastAp(); // that node moved or went away -- don't chase it next boot
        return false;
    }

    // ---- boot-time touch-to-forget: the FALLBACK recovery path ----
    //
    // The on-screen Stats reset is the primary route and covers the normal stuck
    // case (wrong credentials: the device still boots and renders, the radar just
    // has no data). This covers the states where that UI does not exist yet --
    // the config portal itself, where setup() has not returned, and any future
    // wedge that never reaches the main loop. It is the touchscreen equivalent of
    // "hold the button while powering on", for an enclosure with no exposed button.
    //
    // Shape: the customer is PROMPTED to touch, and must arrive AFTER boot. That
    // is not a UX preference, it is forced by the hardware.
    //
    // This used to watch for a finger that was ALREADY down at power-on, which
    // could never work and never did (#173). The CST816 calibrates its no-touch
    // baseline coming out of reset, and LovyanGFX's Touch_CST816S::init() pulses
    // TP_RST inside tft.init() -- which runs immediately before this. So a finger
    // held through power-on is calibrated INTO the baseline by our own init and
    // reported as absent until it lifts. Measured on a conforming board: contact
    // detected instantly and held solid for 12 s, then one TP_RST pulse, then
    // ZERO touches for the next 48 s with the thumb still on the glass; lifted
    // and re-tapped, every tap seen. Neither a longer settle nor a direct
    // register poll helps -- the chip genuinely believes nothing is there.
    //
    // A finger arriving after init, by contrast, is detected on the first poll and
    // reported indefinitely with no decay, so the confirm stage below is sound as
    // written and is unchanged. Hence: prompt for ~3 s, then confirm as before.
    // The 3 s is the whole added cost of an ordinary boot, and unlike the old
    // 1.2 s it buys a window a customer can actually use.
    //
    // Returns true if the user held it through. Caller does the resetSettings().
    inline bool BootTouchToForget(LGFX& tft, LGFX_Sprite& backbuffer)
    {
        constexpr uint32_t PROMPT_MS = 3000; // prompted window for a touch to ARRIVE
        constexpr uint32_t HOLD_MS   = 3000; // then require this much unbroken contact

        // Is the touch controller actually up this early? tft.init() brings it up
        // with the panel, but "the driver exists" and "the chip answers" are
        // different claims, and this whole path is worthless if it silently never
        // sees a finger. Logged every boot so a regression (or a batch with a
        // different touch IC -- see INCOMING-INSPECTION.md) shows up as a line in
        // the ledger rather than as a recovery route that quietly stopped working.
        int32_t x = 0, y = 0;
        const bool haveDriver = (tft.touch() != nullptr);
        uint32_t polls = 0;
        bool sawTouch = false;

        const uint32_t promptUntil = millis() + PROMPT_MS;
        uint32_t lastShown = UINT32_MAX;
        while ((int32_t)(millis() - promptUntil) < 0) {
            ++polls;
            if (tft.getTouch(&x, &y)) { sawTouch = true; break; }

            // The prompt IS the feature. A silent window is unusable by anyone who
            // was not already told it exists, and an unusable recovery path is the
            // thing that made #173 invisible for as long as it was.
            const uint32_t left = (promptUntil - millis() + 999) / 1000;
            if (left != lastShown) {
                lastShown = left;
                DrawCenteredScreen(tft, backbuffer, lgfx::color888(0, 0, 0),
                                   lgfx::color888(255, 176, 0), "TOUCH & HOLD",
                                   "to reset Wi-Fi",
                                   ("Booting in " + String((int)left) + "...").c_str());
            }
            delay(20);
        }
        Serial.printf("[wifi-reset] boot touch window: driver=%d polls=%lu touched=%d\n",
                      (int)haveDriver, (unsigned long)polls, (int)sawTouch);

        if (!sawTouch)
            return false; // nobody touched -- the overwhelmingly common path

        // NOTE: deliberately no second getTouch() re-check here. The old code had
        // one, which was harmless when the finger was assumed to be resting but
        // would now race a quick tap. The confirm loop below already requires
        // continuous contact, so a tap-and-release simply falls through to the
        // CANCELLED branch -- which is the correct, and safe, outcome.
        Serial.println("[wifi-reset] boot touch detected; hold to confirm");

        // A release must be SUSTAINED to count. The CST816 intermittently reads 0
        // mid-touch when polled between its report pulses -- that is the documented
        // phantom-release behaviour the INT gating exists to mask, and the variant
        // header calls it out in as many words. This loop polls at 30 ms, which is
        // above the driver's 10 ms INT-gated rate limiter, so it is precisely the
        // blind-polling case that produces those zeros. Exiting on the FIRST zero
        // therefore cancels a gesture the customer is still performing, which is
        // exactly what the first acceptance run recorded: touch detected, then
        // "released early", twice, with a finger on the glass both times.
        //
        // The gap counters are logged on cancel so this stays measurable rather
        // than assumed -- a cancel with longestGap=0 is a genuine release, one with
        // a large gap is the chip dropping samples and wants a longer RELEASE_MS.
        constexpr uint32_t RELEASE_MS = 250;

        const uint32_t holdStart = millis();
        uint32_t lastSeen   = holdStart;
        uint32_t misses     = 0;
        uint32_t longestGap = 0;
        lastShown = UINT32_MAX; // reused from the prompt countdown above

        for (;;) {
            if (tft.getTouch(&x, &y)) {
                const uint32_t gap = millis() - lastSeen;
                if (gap > longestGap) longestGap = gap;
                lastSeen = millis();
            } else {
                ++misses;
                if (millis() - lastSeen >= RELEASE_MS) break; // really let go
            }

            const uint32_t held = millis() - holdStart;
            if (held >= HOLD_MS) {
                DrawCenteredScreen(tft, backbuffer, lgfx::color888(0, 0, 0),
                                   lgfx::color888(255, 176, 0),
                                   "WI-FI RESET", "Forgetting network...", "Release now");
                delay(1200);
                Serial.printf("[wifi-reset] hold completed -- clearing credentials"
                              " (misses=%lu longestGap=%lums)\n",
                              (unsigned long)misses, (unsigned long)longestGap);
                return true;
            }
            // Count down out loud. Silent detection would be worse than none: the
            // customer needs to know it is working AND that letting go cancels.
            const uint32_t left = (HOLD_MS - held + 999) / 1000;
            if (left != lastShown) {
                lastShown = left;
                DrawCenteredScreen(tft, backbuffer, lgfx::color888(0, 0, 0),
                                   lgfx::color888(255, 176, 0), "KEEP HOLDING",
                                   ("Reset Wi-Fi in " + String((int)left) + "...").c_str(),
                                   "Release to cancel");
            }
            delay(30);
        }
        Serial.printf("[wifi-reset] released early -- cancelled"
                      " (misses=%lu longestGap=%lums)\n",
                      (unsigned long)misses, (unsigned long)longestGap);
        DrawCenteredScreen(tft, backbuffer, lgfx::color888(0, 0, 0), lgfx::color888(0, 255, 0),
                           "CANCELLED", "Wi-Fi settings kept", "");
        delay(900);
        return false;
    }

    // ---- the setup screen while a phone is joining (v15 item 6) -----------------
    //
    // FIELD RESULT 2026-09-25, iPhone: Join worked, and ~5 s passed before the setup
    // page appeared. The QR stayed on screen the whole time, so it read as "Join did
    // nothing" and Join was tapped again and again. So once a phone is associated the
    // screen says so, and returns to the QR only if no phone has been associated for
    // SETUP_QR_RETURN_MS.
    //
    // WHY A TASK: autoConnect() blocks setup() inside WiFiManager's portal loop, which
    // has no per-iteration callback, so nothing on the main task runs between the
    // first draw and the portal ending. The watcher is the ONLY drawer during that
    // window: it starts after the AP callback's first draw, and StopSetupWatcher()
    // (called the moment autoConnect() returns, in main.cpp) waits for it to exit
    // before anything else draws. It redraws on a state change only.
    //
    // AND THE DELAY IS MEASURED, NOT GUESSED: association, DHCP and every portal
    // request are logged with millis(), so "is the 5 s the phone or us?" is a number.
    constexpr uint32_t SETUP_QR_RETURN_MS = 5000;

    struct SetupWatch {
        LGFX* tft = nullptr;
        LGFX_Sprite* fb = nullptr;
        uint32_t fg = 0;
        const char* title = "";       // a string literal (SetupTitle.h: SETUP, CAN'T REACH WI-FI, or joinfail advice)
        bool saved = false;           // what the AP callback knew: saved credentials...
        uint8_t persistedReason = 0;  // ...and the failure persisted by an earlier boot
        volatile bool stop = false;
        TaskHandle_t task = nullptr;
        SemaphoreHandle_t done = nullptr;
    };
    inline SetupWatch& Watch() { static SetupWatch w; return w; }
    inline volatile uint32_t& AssocMs() { static volatile uint32_t v = 0; return v; }
    inline volatile uint32_t& ReqSinceAssoc() { static volatile uint32_t v = 0; return v; }

    // THE ONE SEAM. The screen's state is decided from this and nothing else, so a
    // rehearsal that makes it return 0 proves the QR never gives way to a phone.
    inline int SetupStationCount() { return WiFi.softAPgetStationNum(); }

    inline void SetupWatchTask(void*)
    {
        SetupWatch& w = Watch();
        bool shownConnected = false;
        uint32_t zeroSince = 0;
        while (!w.stop) {
            // A SAVE THAT FAILED SAYS WHY, AND THE PORTAL STAYS OPEN (the owner's fix 2). WiFiManager calls nothing on a
            // failed join, so this poll is the only place that can see it. The title changes on the QR screen whether or not a
            // phone is still connected, because the QR and the line are what the buyer needs next. A verdict is persisted
            // when it is drawn, so a later reboot still says it, and cleared by the next successful join (RecordJoinOutcome)
            // or by a Wi-Fi or factory reset (factoryreset::Perform).
            bool phoneMayCover = true;
            {
                bool saveSeen = false;
                const joinfail::Verdict v = savewatch::VerdictNow(millis(), (WiFi.getMode() & WIFI_MODE_STA) != 0, saveSeen);
                phoneMayCover = setuptitle::PhoneMayCover(saveSeen, v);
                const setuptitle::Shown s = setuptitle::Current(w.saved, w.persistedReason, saveSeen, v);
                if (strcmp(s.title, w.title) != 0) {
                    w.title = s.title;
                    w.fg = s.amber ? lgfx::color888(255, 176, 0) : lgfx::color888(0, 255, 0);
                    if (s.failedSinceSave) PersistJoinFailure(v.reason);
                    if (s.failedSinceSave && wifikeep::TheState().held) wifikeep::MarkOldKept(true);
                    DrawSetupQrScreen(*w.tft, *w.fb, w.fg, w.title, WiFiManagerName().c_str());
                    static const char* const WHY[] = { "a new Save, still trying", "the key was rejected twice",
                                                       "the time limit", "the tries are over" };
                    Serial.printf("[setup] t=%lu screen -> QR titled \"%s\" (%s; reason %u)\n", (unsigned long)millis(),
                                  w.title, WHY[(int)v.why], (unsigned)v.reason);
                }
            }
            const int n = SetupStationCount();
            const uint32_t now = millis();
            if (n > 0) {
                zeroSince = 0;
                if (!shownConnected) {
                    shownConnected = true;   // also when not drawn: a phone that is still here must not cover the verdict
                    if (phoneMayCover) {
                        DrawPhoneConnectedScreen(*w.tft, *w.fb, w.fg);
                        Serial.printf("[setup] t=%lu screen -> Phone connected (%lu ms after association)\n",
                                      (unsigned long)millis(), (unsigned long)(millis() - AssocMs()));
                    }
                }
            } else if (shownConnected) {
                if (zeroSince == 0) zeroSince = now ? now : 1;
                else if (now - zeroSince > SETUP_QR_RETURN_MS) {
                    shownConnected = false;
                    DrawSetupQrScreen(*w.tft, *w.fb, w.fg, w.title, WiFiManagerName().c_str());
                    Serial.printf("[setup] t=%lu screen -> QR (no phone for %lu ms)\n",
                                  (unsigned long)now, (unsigned long)SETUP_QR_RETURN_MS);
                }
            }
            vTaskDelay(pdMS_TO_TICKS(100));
        }
        xSemaphoreGive(w.done);
        vTaskDelete(nullptr);
    }

    inline void StartSetupWatcher(LGFX& tft, LGFX_Sprite& fb, uint32_t fg, const char* title,
                                  bool saved, uint8_t persistedReason)
    {
        SetupWatch& w = Watch();
        if (w.task) return;                           // one watcher per portal
        w.tft = &tft; w.fb = &fb; w.fg = fg; w.title = title; w.stop = false;
        w.saved = saved; w.persistedReason = persistedReason;
        if (!w.done) w.done = xSemaphoreCreateBinary();
        // 6144, not 4096: the watcher now also writes NVS (PersistJoinFailure) on top of drawing the QR screen.
        if (xTaskCreatePinnedToCore(SetupWatchTask, "setupwatch", 6144, nullptr, 1, &w.task, 0) != pdPASS) {
            w.task = nullptr;                          // the QR stays; only the feedback is lost
            Serial.println("[setup] watcher task NOT started -- QR only, no 'Phone connected'");
        }
    }

    /// Called the moment autoConnect() returns. Waits for the watcher to exit so it
    /// can never draw over whatever setup() draws next.
    inline void StopSetupWatcher()
    {
        SetupWatch& w = Watch();
        if (!w.task) return;
        w.stop = true;
        if (xSemaphoreTake(w.done, pdMS_TO_TICKS(3000)) != pdTRUE)
            Serial.println("[setup] watcher did not stop within 3 s");
        w.task = nullptr;
    }

    inline void LogSetupRadioEvents()
    {
        static bool registered = false;
        if (registered) return;
        registered = true;
        // WiFi event task: POD writes and a log line only -- never SPI.
        // The phone's MAC is deliberately NOT logged: it is the customer's device.
        WiFi.onEvent([](arduino_event_id_t event, arduino_event_info_t) {
            const uint32_t now = millis();
            switch (event) {
                case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
                    AssocMs() = now;
                    ReqSinceAssoc() = 0;
                    Serial.printf("[setup] t=%lu phone ASSOCIATED\n", (unsigned long)now);
                    break;
                case ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED:
                    Serial.printf("[setup] t=%lu phone got DHCP lease (+%lu ms)\n",
                                  (unsigned long)now, (unsigned long)(now - AssocMs()));
                    break;
                case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED:
                    Serial.printf("[setup] t=%lu phone disassociated\n", (unsigned long)now);
                    break;
                default:
                    break;
            }
        });
    }

    /// Every portal request: when it arrived relative to association, and how long
    /// the device took to serve it. Path and Host only -- never the query string or
    /// the body, which carry the customer's Wi-Fi password on /wifisave.
    inline void TimePortalRequests(WiFiManager& wm)
    {
        WiFiManager* const wmp = &wm;
        wm.setWebServerCallback([wmp]() {
            // v21 (PortalLockdown.h): a 404 for each refused route, registered HERE because WiFiManager runs this
            // callback before it registers its own routes, and the core takes the first handler that matches.
            // No upload function: canUpload() is false, so not one byte of a POST /u reaches the library. (The
            // middleware below cannot do this: the core has parsed the upload before any middleware runs.)
            for (const char* p : portallock::kRefused)
                wmp->server->on(p, HTTP_ANY, [wmp]() { wmp->server->send(404, "text/plain", "Not found"); });
            wmp->server->addMiddleware([wmp](WebServer& srv, Middleware::Callback next) -> bool {
                // Captured BEFORE next(): WebServer::_handleRequest() clears the URI
                // when the handler returns (WebServer.cpp: _currentUri = ""), and the
                // first version of this read it afterwards and logged every request
                // with no path -- unable to tell the captive page from /wifi's scan.
                const String host = srv.hostHeader();
                const String path = srv.uri();

                // v21: a refused route is answered 404 by its handler above, and never reaches the P4 /erase hook
                // below, which runs before any handler. The path printed is one of kRefused's five strings.
                if (portallock::Refused(path.c_str())) {
                    const bool r = next();
                    Serial.printf("[portal] refused %s\n", path.c_str());
                    return r;
                }

                // REG-WIFI-HOST D5: the path around factoryreset::Perform. WiFiManager's
                // own "Erase WiFi config" (its info-page button, the /erase route)
                // calls WiFi_eraseConfig() directly -- no reset callback, no Perform.
                // On a P4 that erases the radio and leaves the P4's own copy, so the
                // next boot would seed the erased network straight back. Route it
                // through Perform first; next() then lets WiFiManager's erase page and
                // reboot run as before. Perform runs on the setup task here (this
                // WebServer is served from inside autoConnect, and loop() has not
                // started), so FactoryReset.h's loop-task rule, which guards against
                // the ASYNC config server racing the loop's NVS writers, is not
                // crossed. Not done on the S3s: there the same button only leaves the
                // fast-join pin behind, which TryFastJoin ignores once the store is
                // empty (a finding for after v20).
                if constexpr (variant::WIFI_CREDS_ON_HOST) {
                    if (path == "/erase")
                        factoryreset::Perform(factoryreset::Tier::Wifi, [wmp]() { wmp->resetSettings(); });
                }

                const uint32_t t0 = millis();
                const bool r = next();
                const uint32_t n = ++ReqSinceAssoc();
                if (n <= 12) {
                    Serial.printf("[portal] t=%lu req#%lu +%lu ms after association: %s%s served in %lu ms\n",
                                  (unsigned long)t0, (unsigned long)n,
                                  (unsigned long)(t0 - AssocMs()), host.c_str(), path.c_str(),
                                  (unsigned long)(millis() - t0));
                }
                return r;
            });
        });
    }

    static void ConfigureWiFiManager(WiFiManager& wm, LGFX& tft, LGFX_Sprite& backbuffer)
    {
        LogSetupRadioEvents();
        TimePortalRequests(wm);
        // NOTIFY (WiFiManager's own default), never DEV. DEV level printed the
        // customer's Wi-Fi password to serial in the clear on every provision and
        // every saved-AP reconnect:
        //
        //     *wm:[4] Using Password: <the password, verbatim>
        //
        // so any Blipscope handed over a USB cable handed over the owner's home
        // network with it. Level 3 is nearly as bad for a different reason: it
        // prints the full scan list (`*wm:[3] AP:  -51 <ssid>`), and a set of
        // co-visible SSIDs is what Wi-Fi geolocation databases index -- that is
        // the neighbourhood, not just the network.
        //
        // We found this the way these things always get found: the strings were
        // sitting in bench logs committed to a PUBLIC repo. CLAUDE.md already says
        // a user secret is never read, committed, or logged; this is that rule
        // applied to the secret the firmware itself was emitting.
        //
        // Nothing the inspection procedure reads lives above level 2. The connect
        // flow, retry count, AP start, SUCCESS/FAILED and final IP are all [2],
        // and INCOMING-INSPECTION.md's reason-204 gate reads our OWN
        // `[WiFi] DISCONNECTED reason=N` line, not WiFiManager's.
        wm.setDebugOutput(true, WM_DEBUG_NOTIFY);
        wm.setTitle("Blipscope - Setup WiFi");
        // v21: the setup menu is the setup copy (the "custom" token, filled by setCustomMenuHTML below) above Configure
        // WiFi -- no Info, Exit or Update buttons. No menu before v21 had the "custom" token, so the copy never showed.
        // This HIDES buttons only; the routes themselves are refused in TimePortalRequests (PortalLockdown.h).
        const char* kSetupMenu[] = { "custom", "wifi" };
        wm.setMenu(kSetupMenu, 2);
        wm.setShowInfoErase(false);
        wm.setShowInfoUpdate(false);

        /* ------------------------------------------------------------------
         * THE PORTAL IS THE FIRST SCREEN A CUSTOMER EVER SEES, and it was the
         * least considered page in the product: two lines of CSS and no copy at
         * all. Three specific problems, each fixed below.
         *
         * 1. #00ff00 ON #111 IS 13.9:1, AND THAT IS THE PROBLEM. Maximum
         *    contrast at full saturation BLOOMS on a phone OLED -- letters
         *    halate into each other, worst at the low brightness someone uses
         *    indoors. It also reads as a hacker tool rather than a product on
         *    the one screen that introduces it. The palette now matches the
         *    config page exactly (#22c55e on #111827, 8.0:1), so a customer
         *    going portal -> config page does not watch the brand change
         *    underneath them.
         *
         * 2. `div:has(> a)` IS A SILENT FAILURE IN THE ONE BROWSER WE DO NOT
         *    CHOOSE. A captive portal renders in the OS mini-browser, and older
         *    Android WebViews do not support :has() -- CSS fails silently, so
         *    those users got unstyled markup with nothing to indicate why.
         *    It was targeting the scan-result rows, which are
         *    `<div><a data-ssid=...>` -- so `a[data-ssid]` says the same thing
         *    precisely, and is supported everywhere :has() is not.
         *
         * 3. NO FONT SIZE AND NO COPY. WiFiManager's default type is small on a
         *    phone, and its own text ("Configure WiFi", "Save") is developer
         *    facing. A customer who typed a password wrong got "Saving
         *    Credentials / Trying to connect" and no error, ever -- which is
         *    how a typo turned into a two-day hardware investigation.
         *
         * Selectors are taken from wm_strings_en.h rather than guessed: buttons
         * are real <button> elements, rows are <div><a data-ssid>, messages are
         * .msg, and .D/.S/.q/.h are WiFiManager's own classes.
         * ------------------------------------------------------------------ */
        wm.setCustomHeadElement(
            R"(<meta name="viewport" content="width=device-width,initial-scale=1">)"
            R"(<style>)"
            R"(:root{--bg:#111827;--ink:#22c55e;--dim:#4ade80;--warn:#fbbf24})"
            R"(*{box-sizing:border-box})"
            R"(body{background:var(--bg);color:var(--ink);margin:0;padding:1rem;)"
            R"(font-family:ui-monospace,Menlo,Consolas,monospace;font-size:1rem;line-height:1.5})"
            R"(.wrap{max-width:26rem;margin:0 auto})"
            R"(h1,h2,h3{font-size:1.15rem;margin:.6rem 0})"
            /* Real buttons, full width, thumb-sized. The default is a small
               inline control that is easy to miss and easier to mis-tap. */
            R"(button{width:100%;background:var(--ink);color:#000;border:0;border-radius:5px;)"
            R"(padding:.85rem 1rem;font:inherit;font-weight:700;cursor:pointer})"
            R"(button.D{background:#ef4444;color:#fff})"
            R"(input{width:100%;background:var(--bg);color:var(--ink);border:1px solid var(--ink);)"
            R"(border-radius:5px;padding:.75rem;font:inherit})"
            R"(input:focus{outline:2px solid var(--dim);outline-offset:1px})"
            R"(a{color:var(--ink);text-decoration:none})"
            /* The scan list: one tappable row per network, instead of a solid
               green block that reads as a banner rather than a choice. */
            R"(a[data-ssid]{display:block;padding:.7rem .2rem;font-size:1.05rem;border-bottom:1px solid #1f3a2b})"
            R"(.q{display:inline-block;margin-left:.4rem;color:var(--dim);font-size:.85rem})"
            R"(.h{display:none})"
            R"(.msg{border:1px solid var(--ink);border-left:4px solid var(--ink);border-radius:5px;)"
            R"(padding:.85rem;color:var(--dim);line-height:1.55})"
            R"(.msg.D{border-color:#ef4444;border-left-color:#ef4444;color:#fca5a5})"
            R"(.msg.S{border-color:var(--dim);border-left-color:var(--dim)})"
            R"(</style>)");

        /* THE COPY THE PORTAL NEVER HAD. Three numbered steps and the one
         * sentence that would have saved the customer this was written for:
         * that a wrong password is a thing that happens, is survivable, and is
         * retried from this same page. WiFiManager says "If it fails reconnect
         * to AP to try again" only AFTER a save, in small text, on a page the
         * phone has often already navigated away from.
         * It shows from v21: the menu's "custom" token (kSetupMenu above) is
         * what renders it, and no menu had that token before. The last line's
         * wording is held by test/host/check_portal_lockdown.py's L6. */
        wm.setCustomMenuHTML(
            R"(<div class="msg" style="margin-bottom:1rem">)"
            R"(<b>Set up your Blipscope</b><br>)"
            R"(1. Tap <b>Configure WiFi</b> below<br>)"
            R"(2. Choose your home network and enter its password<br>)"
            R"(3. Give it about 30 seconds to join<br><br>)"
            R"(If it doesn't join, the password is the usual reason. )"
            R"(Reconnect to this hotspot and try again.)"
            R"(</div>)");

        // unique DHCP/mDNS hostname so the router lists each board distinctly
        wm.setHostname(DeviceIdentity::Name().c_str());

        // Mesh APs (e.g. Google Nest/eero) reject the first few association attempts
        // while they band-steer between nodes. WiFiManager's defaults (1 try, no
        // timeout) bail on the first transient failure and fall back to the portal.
        // Give it several timed attempts so it keeps trying until one sticks, the
        // way a normal client does.
        // JoinFailure.h computes from these two when a failed join may be named.
        wm.setConnectRetries(joinfail::TRIES);
        wm.setConnectTimeout(joinfail::TRY_SECONDS); // seconds per attempt; polls through transient reason-2 disconnects

        // ---------------------------------------------------------------
        // WHY WE DO NOT ASK WiFiManager WHETHER CREDENTIALS EXIST.
        //
        // wm.getWiFiIsSaved() -> WiFi_hasAutoConnect() -> WiFi_SSID(true), which
        // in WiFiManager 2.0.17 is:
        //
        //     wifi_config_t conf;                       // NOT initialised
        //     esp_wifi_get_config(WIFI_IF_STA, &conf);  // result DISCARDED
        //     return String(conf.sta.ssid);
        //
        // Called before the WiFi driver is started, esp_wifi_get_config()
        // returns ESP_ERR_WIFI_NOT_INIT and never writes `conf` -- so the SSID
        // is read out of uninitialised stack, and garbage is usually non-empty.
        // The predicate is not stale, it is UNDEFINED, and on this board it read
        // "true" on a device whose credentials had just been erased.
        //
        // The consequence was a 3-minute reboot loop on exactly the boards that
        // must never have one: 180 s portal timeout -> autoConnect() false ->
        // main.cpp reboots "to retry saved credentials" that do not exist ->
        // portal -> repeat. A customer still scanning for the hotspot on their
        // phone watches it disappear every three minutes.
        //
        // It has nothing to do with whether credentials ever existed, so a
        // FACTORY-FRESH board hits it too -- first power-on, every unit.
        //
        // So we read the config ourselves: struct zeroed, return value checked,
        // and the driver brought up first so the answer is real rather than
        // merely safe. WiFi.mode() is idempotent and autoConnect() sets the mode
        // it wants moments later; bringing it up here is what makes the question
        // answerable at all.
        // ---------------------------------------------------------------
        const auto haveSavedCredentials = []() -> bool {
            WiFi.mode(WIFI_STA);  // esp_wifi_get_config() cannot answer before this
            wifi_config_t conf{};
            if (esp_wifi_get_config(WIFI_IF_STA, &conf) != ESP_OK) {
                // Cannot prove credentials exist -> behave as if there are none.
                // That errs toward a rock-steady setup portal, which is the
                // failure direction a customer can actually recover from.
                Serial.println("[WiFi] STA config unreadable; treating as unprovisioned");
                return false;
            }
            return conf.sta.ssid[0] != '\0';
        };

        // THE PORTAL MUST GIVE UP -- BUT ONLY WHEN THERE IS SOMETHING TO RETRY.
        //
        // Default is 0 = block in the portal forever, which loses a device to the
        // commonest household event there is: a power cut. The board is up in ~10 s,
        // a router takes 1-3 min, so the join fails, the portal opens, and the unit
        // sits in setup mode indefinitely -- long after the network came back, with
        // the customer having done nothing wrong. Timing out and rebooting retries
        // the saved credentials, which is the self-heal.
        //
        // On a NEVER-PROVISIONED board there are no saved credentials, so a reboot
        // retries nothing -- all it does is drop the setup hotspot every 3 minutes
        // while the customer is still scanning for it on their phone. So the timeout
        // is armed only when credentials exist. (Out-of-box first setup is exactly
        // this case, and it is the one moment the portal must be rock steady.)
        //
        // setAPClientCheck is the other half: the timeout is suspended while anyone
        // is connected to the setup hotspot (WiFiManager checks
        // WiFi_softap_num_stations()), so a customer typing their password is never
        // cut off mid-setup even on the timed path.
        // ESCALATION, added 2026-09-14. The 180 s above is right for a router that
        // is merely slow to come back, and WRONG for a board that has been carried
        // to a different house -- there the hotspot the new owner is hunting for
        // vanishes every five minutes and the device reads as broken. The two look
        // identical at the first failure and obvious after several, so the timeout
        // stretches once failures pile up. See PortalTimeoutPolicy.h; it still
        // times out, so the self-heal above is preserved.
        //
        // Asked ONCE and kept: the setup screen's title below needs the same answer (a unit with saved Wi-Fi that is
        // on the setup screen could not reach it, and says so -- SetupTitle.h).
        const bool saved = haveSavedCredentials();
        if (saved) {
            const uint8_t fails = JoinFailureCount();
            const uint16_t timeout = portaltimeout::TimeoutSeconds(true, fails);
            wm.setConfigPortalTimeout(timeout);
            wm.setAPClientCheck(true);
            Serial.printf("[WiFi] credentials saved: portal times out after %u s "
                          "and retries them (%u consecutive failures)\n",
                          (unsigned)timeout, (unsigned)fails);
            if (timeout != portaltimeout::FAST_TIMEOUT_S)
                Serial.println("[WiFi]   repeated failures -- holding the setup hotspot "
                               "up longer in case this device has MOVED");
        } else {
            wm.setConfigPortalTimeout(0); // explicit: never drop the hotspot during first setup
            Serial.println("[WiFi] no saved credentials: portal stays up indefinitely for first setup");
        }

        // log the moment the portal hands new credentials to the radio, AND record
        // that the portal was used at all -- setup() has to restart afterwards, and
        // this is the only reliable way to know the portal actually ran. See
        // PortalProvisioned() for why the restart is not optional.
        // MARK THE SAVE (the owner's fix 2). The pre-save callback runs when the setup page's form arrives, before the
        // join is tried (WiFiManager.cpp:1872, then connect=true at :1899). Whether the station is already on decides where
        // this Save's events begin (SaveAttempt::Save). (The save callback below runs only after a SUCCESSFUL join, which is
        // why it could never carry a failure.)
        // A Save with nothing to join starts no attempt (WillTry): it said JOINING... and then stored COULD NOT CONNECT.
        // The form's fields are only asked whether they are empty; nothing here may print them.
        wm.setPreSaveConfigCallback([&wm, saved]() {
            const bool stationOn = (WiFi.getMode() & WIFI_MODE_STA) != 0;
            const uint32_t now = millis();
            const bool tries = joinfail::WillTry(wm.server->arg("s").c_str()[0] != 0, wm.server->arg("p").c_str()[0] != 0,
                                                 wm.getWiFiSSID(true).length() != 0);
            if (tries) savewatch::With([&](joinfail::SaveAttempt& a) { a.Save(stationOn, now); });
            // H1: at EVERY Save, because WiFiManager writes the new pair as soon as this callback returns. `saved` is what was
            // in flash when the setup screen opened, not what the driver holds now: that may be a pair that just failed.
            wifikeep::AtSaveNow(tries, saved);
            Serial.printf("[setup] t=%lu Save (station %s)%s\n", (unsigned long)now, stationOn ? "on" : "off",
                          tries ? "" : ": nothing to join");
        });

        wm.setSaveConfigCallback([]() {
            Serial.println("[WiFi] Portal saved credentials, attempting to connect...");
            PortalProvisionedFlag() = true;
        });

        wm.setAPCallback([&tft, &backbuffer, saved](WiFiManager* wifiManager) {
#ifdef BLIPSCOPE_JOIN_DIAG
            // BENCH DIAGNOSTIC BUILD: the portal opening IS the failure signal, so
            // this is the moment to scan and put the evidence on the glass.
            //
            // Rendering HERE rather than from loop() is forced, not preferred:
            // wm.autoConnect() blocks setup() for the whole join, and a failed join
            // reboots without ever reaching loop(). This callback runs on the MAIN
            // task, so the actual constraint -- no SPI from the WiFi event task --
            // is kept. See include/JoinDiagScreen.h.
            joindiag::ScanTarget();
            joindiag::Draw(tft, joindiag::CycleCount());
            joindiag::LogSerial(joindiag::CycleCount());
            return;
#endif
            // Composed through the backbuffer so it renders on the SPD2010 (direct per-glyph writes
            // don't); direct on every other SKU. See BootScreen.h.
            //
            // THE TITLE SAYS WHAT HAPPENED (SetupTitle.h). The last failure at the
            // setup page when there is one ("SETUP" is the least informative line to
            // someone who has already tried once and failed); else, on a unit with
            // saved Wi-Fi, that it could not reach it (v21: such a unit used to say
            // "SETUP" and look like it had forgotten everything); else "SETUP". The QR
            // and the hotspot name stay either way, because joining the hotspot is the
            // thing they have to do.
            //
            // A Wi-Fi QR since v15 (DrawSetupQrScreen, BootScreen.h): the phone's
            // camera offers "Join", and the name below it is the fallback. The AP is
            // OPEN (main.cpp's autoConnect has no password), hence T:nopass.
            const uint8_t failReason = LastPersistedJoinReason();
            const setuptitle::Kind kind = setuptitle::Choose(saved, failReason);
            const char* title = setuptitle::Text(kind, failReason);
            const uint32_t colour = setuptitle::Amber(kind)
                                        ? lgfx::color888(255, 176, 0)   // amber: something went wrong
                                        : lgfx::color888(0, 255, 0);
            DrawSetupQrScreen(tft, backbuffer, colour, title, WiFiManagerName().c_str());
            StartSetupWatcher(tft, backbuffer, colour, title, saved, failReason);
            }
        );
    }
}
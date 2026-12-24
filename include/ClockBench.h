#pragma once
// THE CLOCK BENCH -- bench only, NEVER SHIPS (env:blipscope-s3-128-clockbench, -DCLOCK_BENCH; H74). It makes this
// board's clock run ahead by a chosen number of seconds, which is what a router that answers time requests with a
// wrong clock does to a customer's board -- without touching any router. Each time sync is taken as usual and the
// offset added after it, so the offset survives the hourly re-sync. It lives in RTC memory: a restart keeps it (the
// "empty radar after a restart" case) and a power cut clears it. Nothing is written to NVS.
//
// It prints "[clock-bench]": scripts/check-no-bench-hooks.sh lists that marker and scans every shipping image for it.
#ifdef CLOCK_BENCH
#include <Arduino.h>
#include <esp_attr.h>
#include <esp_sntp.h>
#include <sys/time.h>
#include <time.h>

namespace clockbench {

constexpr uint32_t MAGIC = 0xC10C7E57;
RTC_NOINIT_ATTR static uint32_t rtcMagic;
RTC_NOINIT_ATTR static int32_t rtcAheadS;
static volatile bool synced = false;

inline int32_t AheadS() { return rtcMagic == MAGIC ? rtcAheadS : 0; }

inline void Shift(int32_t byS)
{
    timeval tv;
    gettimeofday(&tv, nullptr);
    tv.tv_sec += byS;
    settimeofday(&tv, nullptr);
}

// SNTP has just set the true time: move it.
inline void OnSync(timeval*) { Shift(AheadS()); synced = true; }

// Before configTime(), so the first sync is already shifted.
inline void Begin()
{
    if (rtcMagic != MAGIC) { rtcMagic = MAGIC; rtcAheadS = 0; }
    sntp_set_time_sync_notification_cb(OnSync);
    Serial.printf("[clock-bench] keys: 0=true time 1=+60 s 2=+130 s R=restart (offset kept). Now %ld s ahead\n",
                  (long)AheadS());
}

inline void Set(int32_t aheadS)
{
    const int32_t was = AheadS();
    rtcAheadS = aheadS;
    if (synced) Shift(aheadS - was);   // not synced yet: OnSync will apply it
    Serial.printf("[clock-bench] t=%lu clock %ld s ahead (was %ld), synced=%d\n", millis(), (long)aheadS, (long)was,
                  (int)synced);
}

inline void Poll()
{
    while (Serial.available() > 0) {
        switch (Serial.read()) {
            case '0': Set(0); break;
            case '1': Set(60); break;
            case '2': Set(130); break;
            case 'R': Serial.println("[clock-bench] restart"); delay(200); ESP.restart(); break;
            default: break;
        }
    }
}

}  // namespace clockbench
#endif

// REG-P4-FLICKER instrument (811f7719b44a + AMENDMENT 1), bench image "dsicount" only.
//
// The bridge latches a raw UNDERRUN bit (int_raw bit 0) when the DPI FIFO runs dry, and a raw VSYNC bit (bit 1) once a
// frame; int_clr clears them. ESP-IDF's DPI ISR reads int_st (the MASKED status) and clears only that mask, so a bit it
// never enabled is ours to read and clear. The boot line prints int_ena so that ownership is a fact in the log: a bit
// IDF enabled is counted but never cleared here, and its count is not trusted (REG-P4-FLICKER M0).
//
// One poll a tick (1 ms; the static_assert holds the tick rate), so underrun_ms is "1-ms polls that saw an underrun",
// not a count of underruns. polls= says how many polls actually ran that second: fewer than 900 means the task was
// starved and every count that second is a LOWER BOUND (M2). Register access is by .val and bit masks, which reads the
// same on the hw_ver1 and hw_ver3 struct layouts.
#if defined(BLIPSCOPE_VARIANT_P4_40) && defined(BLIPSCOPE_DSI_COUNT)

#include <Arduino.h>
#include "soc/mipi_dsi_bridge_struct.h"
#include "DsiCount.h"

namespace {

constexpr uint32_t kUnderrun = 1u << 0;
constexpr uint32_t kVsync = 1u << 1;
uint32_t g_ena = 0;   // int_ena at Start(): the bits IDF owns

void PollTask(void*)
{
    static_assert(configTICK_RATE_HZ == 1000, "one poll a tick must be one poll a millisecond");
    const bool underOurs = (g_ena & kUnderrun) == 0;
    const bool vsyncOurs = (g_ena & kVsync) == 0;
    uint32_t under = 0, vsync = 0, polls = 0;
    uint32_t secStart = millis();
    for (;;) {
        const uint32_t raw = MIPI_DSI_BRIDGE.int_raw.val;
        uint32_t clr = 0;
        if (raw & kUnderrun) { ++under; if (underOurs) clr |= kUnderrun; }
        if (vsyncOurs && (raw & kVsync)) { ++vsync; clr |= kVsync; }
        if (clr) MIPI_DSI_BRIDGE.int_clr.val = clr;
        ++polls;
        const uint32_t now = millis();
        if (now - secStart >= 1000) {
            if (vsyncOurs)
                Serial.printf("[dsi] s=%lu underrun_ms=%lu vsync=%lu polls=%lu\n", (unsigned long)(now / 1000),
                              (unsigned long)under, (unsigned long)vsync, (unsigned long)polls);
            else
                Serial.printf("[dsi] s=%lu underrun_ms=%lu vsync=owned polls=%lu\n", (unsigned long)(now / 1000),
                              (unsigned long)under, (unsigned long)polls);
            secStart = now;
            under = vsync = polls = 0;
        }
        vTaskDelay(1);
    }
}

}  // namespace

void dsicount::Start()
{
    g_ena = MIPI_DSI_BRIDGE.int_ena.val;
    Serial.printf("[dsi] int_ena=0x%lx discard_vcnt=%u\n", (unsigned long)g_ena,
                  (unsigned)MIPI_DSI_BRIDGE.dpi_misc_config.fifo_underrun_discard_vcnt);
    // Start from clean bits, but only the ones IDF does not own.
    const uint32_t ours = ~g_ena & (kUnderrun | kVsync);
    if (ours) MIPI_DSI_BRIDGE.int_clr.val = ours;
    xTaskCreate(PollTask, "dsicount", 3072, nullptr, 1, nullptr);
}

#endif  // BLIPSCOPE_VARIANT_P4_40 && BLIPSCOPE_DSI_COUNT

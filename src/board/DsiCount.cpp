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
#include "variants/Variant.h"
#include "DsiCount.h"
#if defined(BLIPSCOPE_DSI_STORM)
#include <esp_heap_caps.h>
#include <string.h>
#endif
#if defined(BLIPSCOPE_DSI_DMASTORM)
#include <atomic>
#include <esp_async_memcpy.h>
#include <esp_heap_caps.h>
#endif
#if defined(BLIPSCOPE_DSI_LINK)
#include "soc/mipi_dsi_host_struct.h"
#endif
#if defined(BLIPSCOPE_RADIO_PAUSE)
#include <WiFi.h>
#include "HostWifiCopyEsp.h"
#endif

namespace {

constexpr uint32_t kUnderrun = 1u << 0;
constexpr uint32_t kVsync = 1u << 1;
uint32_t g_ena = 0;   // int_ena at Start(): the bits IDF owns

#if defined(BLIPSCOPE_DSI_LINK)
// REG-P4-LINK (4727054f052c + AMENDMENT 1), bench image only: the DSI host's own error status and PHY state. int_st0/1
// clear on read, so a once-a-second read gives "set since the last second". phy_status is sampled in the 1-ms poll.
constexpr uint32_t kPhyLock = 1u << 0;
constexpr uint32_t kPhyStopClk = 1u << 2;
constexpr uint32_t kPhyStopData = (1u << 4) | (1u << 7);
constexpr uint32_t kForceDpiPldWrErr = 1u << 7;   // int_force1 / int_st1 bit 7
struct LinkCounts { uint32_t clkchg = 0, datchg = 0, lockloss = 0; };

void LinkSample(uint32_t& prev, LinkCounts& c)
{
    const uint32_t phy = MIPI_DSI_HOST.phy_status.val;
    const uint32_t diff = phy ^ prev;
    if (diff & kPhyStopClk) ++c.clkchg;
    if (diff & kPhyStopData) ++c.datchg;
    if ((prev & kPhyLock) && !(phy & kPhyLock)) ++c.lockloss;
    prev = phy;
}

void LinkSecond(uint32_t sec, LinkCounts& c)
{
    const uint32_t st0 = MIPI_DSI_HOST.int_st0.val;   // clear-on-read
    const uint32_t st1 = MIPI_DSI_HOST.int_st1.val;
    Serial.printf("[dsi] link s=%lu st0=0x%08lx st1=0x%08lx clkchg=%lu datchg=%lu lockloss=%lu\n", (unsigned long)sec,
                  (unsigned long)st0, (unsigned long)st1, (unsigned long)c.clkchg, (unsigned long)c.datchg,
                  (unsigned long)c.lockloss);
    c = LinkCounts{};
    // CONTROL C-L: once, at uptime 60 s, a synthetic dpi_pld_wr_err; the next second's st1 must show bit 7, once.
    static bool forced = false;
    if (!forced && sec >= 60) {
        forced = true;
        MIPI_DSI_HOST.int_force1.val = kForceDpiPldWrErr;
        MIPI_DSI_HOST.int_force1.val = 0;
        Serial.println("[dsi] link control: forced dpi_pld_wr_err");
    }
}
#endif

#if defined(BLIPSCOPE_RADIO_PAUSE)
// REG-P4-LINK R-RF, bench image only: the Wi-Fi off for 60 s at uptime 180 s, then the rejoin through X1's reseed.
void RadioPauseTask(void*)
{
    while (millis() < 180000) vTaskDelay(pdMS_TO_TICKS(200));
    Serial.println("[dsi] radio off");
    WiFi.mode(WIFI_OFF);
    vTaskDelay(pdMS_TO_TICKS(60000));
    Serial.println("[dsi] radio on");
    WiFi.mode(WIFI_STA);
    vTaskDelay(pdMS_TO_TICKS(100));
    hostwifi::ReseedAfterReinit();
    WiFi.begin();
    vTaskDelete(nullptr);
}
#endif

void PollTask(void*)
{
    static_assert(configTICK_RATE_HZ == 1000, "one poll a tick must be one poll a millisecond");
    const bool underOurs = (g_ena & kUnderrun) == 0;
    const bool vsyncOurs = (g_ena & kVsync) == 0;
    uint32_t under = 0, vsync = 0, polls = 0;
    uint32_t secStart = millis();
#if defined(BLIPSCOPE_DSI_LINK)
    uint32_t phyPrev = MIPI_DSI_HOST.phy_status.val;
    LinkCounts link;
#endif
    for (;;) {
#if defined(BLIPSCOPE_DSI_LINK)
        LinkSample(phyPrev, link);
#endif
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
#if defined(BLIPSCOPE_DSI_LINK)
            LinkSecond(now / 1000, link);
#endif
            secStart = now;
            under = vsync = polls = 0;
        }
        vTaskDelay(1);
    }
}

#if defined(BLIPSCOPE_DSI_STORM)
// REG-P4-FLICKER CONTROL (AMENDMENT 3, T2), bench image only: proves the board's underrun detector CAN fire. At uptime
// 90 s, 3 s of memcpy between two 4 MB PSRAM buffers on this core, to starve the DPI's scan-out of PSRAM bandwidth.
void StormTask(void* arg)
{
    const int core = (int)(intptr_t)arg;
    constexpr size_t kBytes = 4u * 1024u * 1024u;
    uint8_t* src = static_cast<uint8_t*>(heap_caps_malloc(kBytes, MALLOC_CAP_SPIRAM));
    uint8_t* dst = static_cast<uint8_t*>(heap_caps_malloc(kBytes, MALLOC_CAP_SPIRAM));
    if (src == nullptr || dst == nullptr) {
        Serial.printf("[dsi] storm: alloc failed on core %d\n", core);
        heap_caps_free(src);
        heap_caps_free(dst);
        vTaskDelete(nullptr);
        return;
    }
    memset(src, 0x5A, kBytes);
    while (millis() < 90000) vTaskDelay(pdMS_TO_TICKS(100));
    Serial.printf("[dsi] storm start core=%d\n", core);
    const uint32_t t0 = millis();
    uint32_t copies = 0;
    while (millis() - t0 < 3000) {
        memcpy(dst, src, kBytes);
        ++copies;
    }
    Serial.printf("[dsi] storm end core=%d copies=%lu\n", core, (unsigned long)copies);
    heap_caps_free(src);
    heap_caps_free(dst);
    vTaskDelete(nullptr);
}
#endif

#if defined(BLIPSCOPE_DSI_DMASTORM)
// REG-P4-FLICKER AMENDMENT 4, bench image only: a storm the CPU cannot limit. The AXI GDMA copies PSRAM to PSRAM in 1 MB
// chunks, back to back (backlog 8), in two 3-s windows at uptime 90 s and 120 s; the board prints its own copy rate, so a
// storm too weak to mean anything (under 150 MB/s) shows as such.
std::atomic<uint32_t> g_dmaDone{0};

bool IRAM_ATTR DmaDone(async_memcpy_handle_t, async_memcpy_event_t*, void*)
{
    g_dmaDone.fetch_add(1, std::memory_order_relaxed);
    return false;
}

void DmaStormTask(void*)
{
    constexpr size_t kBytes = 4u * 1024u * 1024u;
    constexpr size_t kChunk = 1024u * 1024u;
    async_memcpy_config_t cfg = {};
    cfg.backlog = 8;
    cfg.dma_burst_size = 64;
    async_memcpy_handle_t h = nullptr;
    uint8_t* src = static_cast<uint8_t*>(heap_caps_aligned_alloc(128, kBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA));
    uint8_t* dst = static_cast<uint8_t*>(heap_caps_aligned_alloc(128, kBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_DMA));
    const esp_err_t inst = esp_async_memcpy_install_gdma_axi(&cfg, &h);
    if (src == nullptr || dst == nullptr || inst != ESP_OK) {
        Serial.printf("[dsi] dmastorm: setup failed (alloc %d, install %s)\n", (src && dst) ? 1 : 0, esp_err_to_name(inst));
        heap_caps_free(src);
        heap_caps_free(dst);
        if (inst == ESP_OK) esp_async_memcpy_uninstall(h);
        vTaskDelete(nullptr);
        return;
    }
    const uint32_t windows[] = {90000u, 120000u};
    for (uint32_t at : windows) {
        while (millis() < at) vTaskDelay(pdMS_TO_TICKS(50));
        Serial.println("[dsi] dmastorm start");
        const uint32_t done0 = g_dmaDone.load(std::memory_order_relaxed);
        uint32_t issued = 0;
        size_t off = 0;
        esp_err_t last = ESP_OK;
        const uint32_t t0 = millis();
        while (millis() - t0 < 3000) {
            const esp_err_t e = esp_async_memcpy(h, dst + off, src + off, kChunk, DmaDone, nullptr);
            if (e == ESP_OK) {
                ++issued;
                off = (off + kChunk) % kBytes;
            } else {
                last = e;
                vTaskDelay(1);   // the backlog is full (or the call failed): a tick, then try again
            }
        }
        const uint32_t tEnd = millis();
        while (g_dmaDone.load(std::memory_order_relaxed) - done0 < issued && millis() - tEnd < 500) vTaskDelay(1);
        const uint32_t copies = g_dmaDone.load(std::memory_order_relaxed) - done0;
        Serial.printf("[dsi] dmastorm end copies=%lu bytes=%lu ms=%lu issued=%lu lasterr=%s\n", (unsigned long)copies,
                      (unsigned long)(copies * kChunk), (unsigned long)(millis() - t0), (unsigned long)issued,
                      esp_err_to_name(last));
    }
    esp_async_memcpy_uninstall(h);
    heap_caps_free(src);
    heap_caps_free(dst);
    vTaskDelete(nullptr);
}
#endif

}  // namespace

void dsicount::Start()
{
    g_ena = MIPI_DSI_BRIDGE.int_ena.val;
    Serial.printf("[dsi] int_ena=0x%lx discard_vcnt=%u\n", (unsigned long)g_ena,
                  (unsigned)MIPI_DSI_BRIDGE.dpi_misc_config.fifo_underrun_discard_vcnt);
    // Start from clean bits, but only the ones IDF does not own.
    const uint32_t ours = ~g_ena & (kUnderrun | kVsync);
    if (ours) MIPI_DSI_BRIDGE.int_clr.val = ours;
#if defined(BLIPSCOPE_DSI_LINK)
    Serial.printf("[dsi] link msk0=0x%08lx msk1=0x%08lx phy=0x%lx\n", (unsigned long)MIPI_DSI_HOST.int_msk0.val,
                  (unsigned long)MIPI_DSI_HOST.int_msk1.val, (unsigned long)MIPI_DSI_HOST.phy_status.val);
    (void)MIPI_DSI_HOST.int_st0.val;   // clear-on-read: start the first second from clean
    (void)MIPI_DSI_HOST.int_st1.val;
#endif
    xTaskCreate(PollTask, "dsicount", 3072, nullptr, 1, nullptr);
    // AMENDMENT 3 (c): the image states its own pixel clock, so F1's 40 MHz is read off the board, not assumed.
    Serial.printf("[dsi] dpi_clock_mhz=%d\n", (int)BLIPSCOPE_DPI_FREQ_MHZ);
#if defined(BLIPSCOPE_DSI_STORM)
    xTaskCreatePinnedToCore(StormTask, "dsistorm0", 3072, (void*)0, 1, nullptr, 0);
    xTaskCreatePinnedToCore(StormTask, "dsistorm1", 3072, (void*)1, 1, nullptr, 1);
#endif
#if defined(BLIPSCOPE_DSI_DMASTORM)
    xTaskCreate(DmaStormTask, "dsidma", 4096, nullptr, 1, nullptr);
#endif
#if defined(BLIPSCOPE_RADIO_PAUSE)
    xTaskCreate(RadioPauseTask, "radiopause", 4096, nullptr, 1, nullptr);
#endif
}

#endif  // BLIPSCOPE_VARIANT_P4_40 && BLIPSCOPE_DSI_COUNT

// Host render: main.cpp's radar half, as tools/web-renderer/web/web_main.cpp has it -- the same globals in the same
// order, the same boot calls (tft.init, a 16-bit full-screen backbuffer, appManager.Initialise), and a frame that is
// loop()'s draw cycle line for line -- run on a virtual clock, then the last frame's backbuffer written out.
//
//   host-render <out.ppm> <serial.log> <IATA> <seconds> <fps> [default-range]
//
// <IATA> picks the scene's centre from the firmware's own baked airport table (include/Airports.h), so the scene
// is on a public airport and no position is typed anywhere. Prints counts only.
#include <Arduino.h>
#include "LGFX.h"
#include "Layout.h"
#include "BandCanvas.h"
#include "DrawHelpers.h"
#include "AircraftManager.h"
#include "ConfigurationWebServer.h"
#include "HttpRequestManager.h"
#include "OpenSkyAuthTokenHandler.h"
#include "Airports.h"
#include "host_scene.h"
#include "host_harness.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>

LGFX tft;
LGFX_Sprite backbuffer(&tft);
ConfigurationWebServer configServer;
HttpRequestManager http;
OpenSkyAuthTokenHandler authHandler(http);
AircraftManager appManager(configServer, authHandler, http, tft);

static void Frame()
{
    const uint32_t frameStartUs = micros();
    appManager.Update();
    const bool drawScan = appManager.SweepEnabled() && appManager.IsRadarView() && !appManager.NightClockActive() &&
                          !appManager.SweepSuppressed();
    const float sweep = appManager.CurrentSweepAngle();
    for (int bandY = 0; bandY < SCREEN_SIZE; bandY += BAND_H) {
        BandCanvas canvas(backbuffer, bandY);
        const bool firstPass = (bandY == 0);
        canvas.fillScreen(lgfx::color888(0, 0, 0));
        if (drawScan)
            DrawRadarSweep(canvas, SCREEN_SIZE_DIV_2 - 1, SCREEN_SIZE_DIV_2 - 1, SCREEN_SIZE_DIV_2, sweep);
        appManager.Draw(canvas, firstPass);
        // backbuffer.pushSprite(0, bandY) on a board; here the sprite IS the frame.
    }
    appManager.RecordFrameUs(micros() - frameStartUs);
    rtos_run_ready_tasks();
}

int main(int argc, char** argv)
{
    // An optional 6th argument, "default-range" (REG-SHARP-CAPS): leave radius and radius-unit unset so the firmware
    // takes its OWN default (AircraftManager.cpp reads "" as 100, include/DisplayUnits.h's DefaultUnit is "mi"), and
    // scale the scene's distances by that range over the 40 km the scene was laid out for, so the same sky fills it.
    // Without it, the run is the one every earlier frame came from.
    const bool defaultRange = argc == 7 && std::strcmp(argv[6], "default-range") == 0;
    if (argc != 6 && !defaultRange) {
        std::printf("usage: host-render <out.ppm> <serial.log> <IATA> <seconds> <fps> [default-range]\n");
        return 2;
    }
    const char* iata = argv[3];
    const int seconds = std::atoi(argv[4]), fps = std::atoi(argv[5]);
    if (seconds <= 0 || fps <= 0) { std::printf("seconds and fps must be positive\n"); return 2; }

    const Airport* centre = nullptr;
    for (const Airport& a : AIRPORTS)
        if (std::strcmp(a.code, iata) == 0) centre = &a;
    if (!centre) { std::printf("%s is not in include/Airports.h\n", iata); return 2; }

    host::g_log = std::fopen(argv[2], "w");
    if (!host::g_log) { std::printf("cannot write the log\n"); return 2; }
    host::g_epochAtBoot = 1796760000L;   // 2026-12-08T20:00:00Z: midday on the US west coast, so no solar night

    char la[24], lo[24];
    std::snprintf(la, sizeof la, "%.2f", (double)centre->lat);
    std::snprintf(lo, sizeof lo, "%.2f", (double)centre->lon);
    scene::SetCentre(std::atof(la), std::atof(lo));
    host_config_set("latitude", la);
    host_config_set("longitude", lo);
    if (defaultRange) {
        scene::SetScale(100.0 * 1.609344 / 40.0);   // the firmware's default range (100 mi) over the scene's 40 km
        std::printf("range: the firmware's default (radius and radius-unit unset); scene scale 100 mi / 40 km\n");
    } else {
        host_config_set("radius", "40");
        host_config_set("radius-unit", "km");
    }
    host_config_commit();

    // setup()'s radar half (web_main.cpp's web_start).
    tft.init();
    backbuffer.setPsram(true);
    backbuffer.setColorDepth(16);
    if (!backbuffer.createSprite(SCREEN_SIZE, BAND_H)) { std::printf("createSprite failed\n"); return 3; }
    configServer.Initialise();
    appManager.Initialise();
    rtos_run_ready_tasks();

    const int frames = seconds * fps;
    for (int i = 0; i < frames; ++i) {
        host::Advance(1000000ull / (uint64_t)fps);
        Frame();
    }

    FILE* o = std::fopen(argv[1], "wb");
    if (!o) { std::printf("cannot write %s\n", argv[1]); return 2; }
    std::fprintf(o, "P6\n%d %d\n255\n", SCREEN_SIZE, SCREEN_SIZE);
    for (int y = 0; y < SCREEN_SIZE; ++y)
        for (int x = 0; x < SCREEN_SIZE; ++x) {
            // Through the fields: get() loads 4 bytes of this 3-byte value (ASan: a 1-byte stack overread).
            // PPM wants (r, g, b). Until this commit the writer emitted (b, g, r), from `get() >> 16, >> 8, & 255`
            // on a value whose get() is r | g << 8 | b << 16, so every earlier frame had red and blue swapped.
            const auto c = backbuffer.readPixelRGB(x, y);   // RGBColor, LovyanGFX's bgr888_t: fields r, g, b
            const unsigned char px[3] = { c.r, c.g, c.b };
            std::fwrite(px, 1, 3, o);
        }
    std::fclose(o);
    std::fclose(host::g_log);
    // Null it, so the firmware's exit-time logging (destructors a device never runs) is dropped instead of written
    // into the FILE fclose just freed. That stray write corrupted glibc's heap and aborted about 1 run in 4 during
    // static destruction; ASan cannot see it, since the write is inside libc. serialEmit and EspClass::restart both
    // test for null.
    host::g_log = nullptr;
    std::printf("host-render size=%d frames=%d blips=%u enrich=%u local404=%u posts=%u\n", SCREEN_SIZE, frames,
                host::g_net.blips, host::g_net.enrich, host::g_net.local404, host::g_net.posts);
    return 0;
}

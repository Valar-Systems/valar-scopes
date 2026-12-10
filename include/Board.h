#pragma once

#include <cstdint>

#include "variants/Variant.h"

// LGFX_Sprite is named by Present below, and its inline branch calls into it, so the type must be complete here. Board.h
// includes it itself: a TU that includes Board.h first (the web renderer's web_board.cpp) must still compile.
#include <LovyanGFX.hpp>

class LGFX; // defined in LGFX.h; only referenced by-reference below

// Optional on-board peripherals (IMU, buzzer) that only some SKUs carry, behind the
// variant capability flags. SKUs without them get inline no-ops here, so call sites stay
// identical on every board -- guard them with `if constexpr (variant::HAS_IMU/HAS_AUDIO)`
// and the dead branch (plus these no-ops) drops out at compile time.
//
// The real implementations live in src/board/board_s3_touch21.cpp (compiled only for that
// variant). variant::BoardPreInit() -- the expander/reset/CS bring-up that must run before
// tft.init() -- is declared per-variant in include/variants/*.h, not here.
namespace board {

    struct Imu {
        float ax, ay, az; // acceleration in g
    };

#if defined(BLIPSCOPE_VARIANT_S3_21) || defined(BLIPSCOPE_VARIANT_S3_146)
    void BuzzerChirp(uint16_t ms); // start a short beep (non-blocking)
    void BuzzerUpdate();           // pump each loop: ends a beep when its time is up
    bool ImuRead(Imu& out);        // read the accelerometer; false if the read failed
    // Write the RGB panel's PSRAM framebuffer back from cache so the LCD_CAM DMA scans the
    // freshly-drawn pixels. LovyanGFX's RGB bus omits this and it's required on ESP-IDF 5.5;
    // call after every frame is pushed to the panel.
    void DisplayFlush(LGFX& tft);
#else
    inline void BuzzerChirp(uint16_t) {}
    inline void BuzzerUpdate() {}
    inline bool ImuRead(Imu&) { return false; }
    inline void DisplayFlush(LGFX&) {}
#endif
    // A FRAME IS BEGUN, DRAWN, AND SHOWN: BeginFrame before the first pixel, Present after the last (scripts/check_canvas_frames.py).
    // On the 2.1 the canvas is one of the panel's two buffers, so BeginFrame waits for the free one and points the canvas at it, and
    // Present puts it on the glass without a copy. The canvas then holds the frame before last: fill it first. Everywhere else the
    // canvas has its own memory, and BeginFrame is nothing.
#if defined(BLIPSCOPE_VARIANT_S3_21)
    void* AdoptCanvas(LGFX& tft, LGFX_Sprite& canvas);   // in place of createSprite; nullptr when the panel has no buffers
    void BeginFrame(LGFX& tft, LGFX_Sprite& canvas);
    void Present(LGFX& tft, LGFX_Sprite& frame, int bandY);
    // The picture on the glass, whole, for the screenshot page, which runs on another task. BeginFrame waits while it is copied, so
    // never hold it for anything but the copy. false: no canvas, or a wait longer than waitMs; `out` is then untouched.
    bool CopyGlass(uint8_t* out, size_t bytes, uint32_t waitMs);
#elif defined(BLIPSCOPE_VARIANT_P4_40)
    // REG-U U2: the UI frame shown UI_SCALE times larger on the panel (src/board/board_p4_40.cpp).
    inline void BeginFrame(LGFX&, LGFX_Sprite&) {}
    void Present(LGFX& tft, LGFX_Sprite& frame, int bandY);
#else
    inline void BeginFrame(LGFX&, LGFX_Sprite&) {}
    inline void Present(LGFX&, LGFX_Sprite& frame, int bandY) { frame.pushSprite(0, bandY); }
#endif

}

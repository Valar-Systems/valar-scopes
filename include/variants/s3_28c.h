#pragma once

// Blipscope Pro 2.8 -- Waveshare ESP32-S3-Touch-LCD-2.8C: ESP32-S3R8 + 2.8" round ST7701 480x480 RGB LCD + GT911
// touch.
//
// The Pro 2.1's header (s3_21.h) with only these changes (REG-28C-VARIANT V1): the touch chip (a GT911 at 0x5D, not
// the 2.1's CST820), the RGB vertical sync (pulse 2, back porch 18), SLUG and NAME, and the comments that named the
// 2.1's parts. Every pin, the 3-wire init SPI, the I2C bus, the TCA9554 expander at 0x20 with the same roles (EXIO1
// panel reset, EXIO2 touch reset, EXIO3 LCD_CS, EXIO8 buzzer), backlight GPIO 6 and the 480x480 geometry are the
// 2.1's, so variant::BoardPreInit(), the buzzer, the IMU and the scan-out are shared with it
// (src/board/board_s3_touch21.cpp, src/board/Panel_ST7701_esplcd.cpp). The ST7701 start-up table is the 2.8C's own
// (src/board/st7701_init_s3_28c.inc).
//
// Source: Espressif's esp-arduino-libs/ESP32_Display_Panel @ 69717ba62aad (Apache-2.0),
// src/board/supported/waveshare/BOARD_WAVESHARE_ESP32_S3_TOUCH_LCD_2_8_C.h. Its 2.1 board file differs from it in
// exactly nine defines; this header takes the ones above and keeps the 2.1's pixel clock and backlight PWM.

// ---- driver selection (consumed by LGFX.h) ----
#define BLIPSCOPE_PANEL_ST7701 1
#define BLIPSCOPE_TOUCH_GT911 1    // GT911 (the 2.8C's touch chip; the 2.1 has a CST820)

// ---- ST7701 3-wire init SPI (bit-banged by LovyanGFX; CS is on the expander, so -1) ----
#define BLIPSCOPE_DISP_PIN_SCLK 2
#define BLIPSCOPE_DISP_PIN_MOSI 1
#define BLIPSCOPE_DISP_INVERT   false  // ST7701 init leaves the panel non-inverted (INVOFF)

// ---- RGB bus (16-bit parallel) ----
// Pixel clock. The vendor runs 18 MHz on this board, but we scan the PSRAM framebuffer without a bounce buffer
// (see Panel_ST7701_esplcd.cpp), so a lower pclk gives the LCD FIFO more slack to ride out PSRAM-bus
// latency spikes from the CPU/WiFi -- otherwise the image drifts left/right under network load.
// 8 MHz still refreshes at ~29 Hz (flicker-free on this IPS, the radar sweep stays smooth). Raise
// toward 16 MHz only if a bounce buffer is reinstated.
#define BLIPSCOPE_RGB_FREQ        8000000
#define BLIPSCOPE_RGB_PIN_D0      5
#define BLIPSCOPE_RGB_PIN_D1      45
#define BLIPSCOPE_RGB_PIN_D2      48
#define BLIPSCOPE_RGB_PIN_D3      47
#define BLIPSCOPE_RGB_PIN_D4      21
#define BLIPSCOPE_RGB_PIN_D5      14
#define BLIPSCOPE_RGB_PIN_D6      13
#define BLIPSCOPE_RGB_PIN_D7      12
#define BLIPSCOPE_RGB_PIN_D8      11
#define BLIPSCOPE_RGB_PIN_D9      10
#define BLIPSCOPE_RGB_PIN_D10     9
#define BLIPSCOPE_RGB_PIN_D11     46
#define BLIPSCOPE_RGB_PIN_D12     3
#define BLIPSCOPE_RGB_PIN_D13     8
#define BLIPSCOPE_RGB_PIN_D14     18
#define BLIPSCOPE_RGB_PIN_D15     17
#define BLIPSCOPE_RGB_PIN_HSYNC   38
#define BLIPSCOPE_RGB_PIN_VSYNC   39
#define BLIPSCOPE_RGB_PIN_DE      40
#define BLIPSCOPE_RGB_PIN_PCLK    41
#define BLIPSCOPE_RGB_HSYNC_PULSE 8
#define BLIPSCOPE_RGB_HSYNC_BACK  10
#define BLIPSCOPE_RGB_HSYNC_FRONT 50
#define BLIPSCOPE_RGB_VSYNC_PULSE 2
#define BLIPSCOPE_RGB_VSYNC_BACK  18
#define BLIPSCOPE_RGB_VSYNC_FRONT 8
#define BLIPSCOPE_RGB_PCLK_ACTIVE_NEG false  // vendor drives data on the rising PCLK edge

// ---- backlight (PWM, direct GPIO) ----
#define BLIPSCOPE_BL_PIN    6
#define BLIPSCOPE_BL_INVERT false
#define BLIPSCOPE_BL_FREQ   20000

// ---- capacitive touch (GT911 on the shared I2C bus; RST is on expander EXIO2, so -1) ----
#define BLIPSCOPE_TOUCH_I2C_PORT 0
#define BLIPSCOPE_TOUCH_PIN_SDA  15
#define BLIPSCOPE_TOUCH_PIN_SCL  7
#define BLIPSCOPE_TOUCH_PIN_INT  16
#define BLIPSCOPE_TOUCH_PIN_RST  (-1)
#define BLIPSCOPE_TOUCH_I2C_ADDR 0x5D  // LovyanGFX's Touch_GT911 also tries 0x14
#define BLIPSCOPE_TOUCH_FREQ     400000
#define BLIPSCOPE_UI_SCALE 2   // REG-S3-21-2X C1: each UI pixel a 2x2 block on the 480x480 panel

namespace variant {
    // Screen geometry (round; square bounding box).
    // REG-S3-21-2X (the owner, 2026-12-07 03:52Z: "sizes: 2x code now"): the UI is the 1.28" one, drawn at 240
    // and shown 2x on the 480 glass. BLIPSCOPE_UI_SCALE is above; variant::PANEL_SIZE comes from Variant.h.
    constexpr int SCREEN_SIZE = 240;

    // Capabilities.
    constexpr bool BANDED_RENDER = false; // dual-core + PSRAM: render the whole frame at once
    constexpr bool HAS_AUDIO     = true;  // active buzzer on TCA9554 EXIO8
    constexpr bool HAS_IMU       = true;  // QMI8658 6-axis accel/gyro on the shared I2C bus
    constexpr bool TOUCH_WATCHDOG = false;      // the supervisor is CST816-only (TouchWatchdog.h): it compiles
                                                // out with the GT911, as on the 4-inch
    constexpr bool WIFI_CREDS_ON_HOST = false;  // on-chip radio: the SDK's own store keeps the credentials (HostWifiCopy.h)

    // OTA + identity. SLUG names the per-SKU release asset (firmware-<SLUG>.bin / version-<SLUG>.txt).
    constexpr char SLUG[] = "s3-28c";
    constexpr char NAME[] = "Blipscope Pro 2.8";

    // Board pre-init: drives the TCA9554 expander (panel/touch reset, hold LCD_CS low) and
    // brings up the IMU, before tft.init(). Implemented in src/board/board_s3_touch21.cpp.
    void BoardPreInit();
}

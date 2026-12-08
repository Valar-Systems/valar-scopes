#pragma once

// Variant first: it defines BLIPSCOPE_PANEL_* / the pin macros that select the blocks below.
#include "variants/Variant.h"

#include <LovyanGFX.hpp>

#if defined(BLIPSCOPE_PANEL_ST7701)
// Custom ST7701 panel that drives the RGB bus via esp_lcd (LovyanGFX's own Bus_RGB doesn't bring
// up scan-out on IDF 5.5). See the header for the full rationale.
  #include "Panel_ST7701_esplcd.hpp"
#endif
#if defined(BLIPSCOPE_PANEL_SPD2010)
// Custom SPD2010 QSPI panel (LovyanGFX has no SPD2010 driver). Subclasses lgfx::Panel_AMOLED.
  #include "Panel_SPD2010.hpp"
#endif
#if defined(BLIPSCOPE_TOUCH_SPD2010)
// Custom SPD2010 touch (the touch half of the same TDDI chip; not in LovyanGFX).
  #include "Touch_SPD2010.hpp"
#endif
#if defined(BLIPSCOPE_PANEL_JD9365)
// JD9365 on MIPI-DSI (ESP32-P4): LovyanGFX's own Bus_DSI + a Panel_DSI subclass carrying Waveshare's
// init table (Apache-2.0; sources and changes in the header). Bench-only: docs/p4-40-bringup.md.
  #include "Panel_JD9365.hpp"
#endif

// Per-variant LovyanGFX device. The display/touch driver classes and the whole bring-up
// body are selected by the BLIPSCOPE_PANEL_* / BLIPSCOPE_TOUCH_* macros the active variant
// header defines; pins and bus params come from that header too. To add a new SKU's panel,
// add an `#elif defined(BLIPSCOPE_PANEL_xxx)` block here (and a touch block below) -- the
// app code above this layer never changes.

class LGFX : public lgfx::LGFX_Device
{
#if defined(BLIPSCOPE_PANEL_GC9A01)
    lgfx::Panel_GC9A01 _panel;
    lgfx::Bus_SPI _bus;
#elif defined(BLIPSCOPE_PANEL_ST7701)
    Panel_ST7701_esplcd _panel; // RGB bus via esp_lcd; no separate lgfx Bus needed
#elif defined(BLIPSCOPE_PANEL_SPD2010)
    Panel_SPD2010 _panel;
    lgfx::Bus_SPI _bus; // QSPI mode (selected by setting all four pin_io* below)
#elif defined(BLIPSCOPE_PANEL_CO5300)
    lgfx::Panel_CO5300 _panel; // built-in AMOLED QSPI driver (1.75" 466x466)
    lgfx::Bus_SPI _bus;        // QSPI mode (selected by setting all four pin_io* below)
#elif defined(BLIPSCOPE_PANEL_JD9365)
    Panel_JD9365 _panel;       // Panel_DSI + the JD9365 init table (4" 720x720)
    lgfx::Bus_DSI _bus;        // MIPI-DSI, ESP32-P4 only
#else
  #error "No BLIPSCOPE_PANEL_* selected for this variant -- add a panel block to LGFX.h."
#endif
    lgfx::Light_PWM _light; // every SKU drives a PWM backlight (config is shared below)

#if defined(BLIPSCOPE_TOUCH_CST816)
    lgfx::Touch_CST816S _touch;
#elif defined(BLIPSCOPE_TOUCH_SPD2010)
    lgfx::Touch_SPD2010 _touch;
#elif defined(BLIPSCOPE_TOUCH_FT5X06)
    lgfx::Touch_FT5x06 _touch; // FT3168 is FT5x06-compatible
#elif defined(BLIPSCOPE_TOUCH_GT911)
    lgfx::Touch_GT911 _touch;
#endif

public:
    LGFX(void)
    {
#if defined(BLIPSCOPE_PANEL_GC9A01)
        {
            auto cfg = _bus.config();
            cfg.spi_host = BLIPSCOPE_DISP_SPI_HOST;
            cfg.freq_write = BLIPSCOPE_DISP_FREQ_WRITE;
            cfg.pin_miso = -1;
            cfg.pin_mosi = BLIPSCOPE_DISP_PIN_MOSI;
            cfg.pin_sclk = BLIPSCOPE_DISP_PIN_SCLK;
            cfg.pin_dc = BLIPSCOPE_DISP_PIN_DC;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            auto cfg = _panel.config();
            cfg.pin_cs = BLIPSCOPE_DISP_PIN_CS;
            cfg.pin_rst = BLIPSCOPE_DISP_PIN_RST;
            cfg.pin_busy = BLIPSCOPE_DISP_PIN_BUSY;
            // cfg.rgb_order = true;
            _panel.config(cfg);
        }
#elif defined(BLIPSCOPE_PANEL_ST7701)
        {
            // ST7701 480x480 round panel. Geometry comes from the variant (square bounding box).
            auto cfg = _panel.config();
            cfg.memory_width  = variant::SCREEN_SIZE;
            cfg.memory_height = variant::SCREEN_SIZE;
            cfg.panel_width   = variant::SCREEN_SIZE;
            cfg.panel_height  = variant::SCREEN_SIZE;
            cfg.offset_x = 0;
            cfg.offset_y = 0;
            // cfg.rgb_order = true; // flip if red/blue come out swapped on first bring-up
            _panel.config(cfg);
        }
        {
            // The init command stream is a 3-wire SPI bit-banged on these GPIOs. CS is on the
            // TCA9554 expander (EXIO3), held low for the whole session by variant::BoardPreInit(),
            // so LovyanGFX must NOT try to toggle it -> pin_cs = -1.
            auto cfg = _panel.config_detail();
            cfg.pin_cs   = -1;
            cfg.pin_sclk = BLIPSCOPE_DISP_PIN_SCLK;
            cfg.pin_mosi = BLIPSCOPE_DISP_PIN_MOSI;
            _panel.config_detail(cfg);
        }
        {
            // RGB-interface wiring + timing -> esp_lcd (created inside the panel's init()).
            Panel_ST7701_esplcd::esp_rgb_cfg_t cfg = {};
            cfg.pin_data[0]  = BLIPSCOPE_RGB_PIN_D0;
            cfg.pin_data[1]  = BLIPSCOPE_RGB_PIN_D1;
            cfg.pin_data[2]  = BLIPSCOPE_RGB_PIN_D2;
            cfg.pin_data[3]  = BLIPSCOPE_RGB_PIN_D3;
            cfg.pin_data[4]  = BLIPSCOPE_RGB_PIN_D4;
            cfg.pin_data[5]  = BLIPSCOPE_RGB_PIN_D5;
            cfg.pin_data[6]  = BLIPSCOPE_RGB_PIN_D6;
            cfg.pin_data[7]  = BLIPSCOPE_RGB_PIN_D7;
            cfg.pin_data[8]  = BLIPSCOPE_RGB_PIN_D8;
            cfg.pin_data[9]  = BLIPSCOPE_RGB_PIN_D9;
            cfg.pin_data[10] = BLIPSCOPE_RGB_PIN_D10;
            cfg.pin_data[11] = BLIPSCOPE_RGB_PIN_D11;
            cfg.pin_data[12] = BLIPSCOPE_RGB_PIN_D12;
            cfg.pin_data[13] = BLIPSCOPE_RGB_PIN_D13;
            cfg.pin_data[14] = BLIPSCOPE_RGB_PIN_D14;
            cfg.pin_data[15] = BLIPSCOPE_RGB_PIN_D15;
            cfg.pin_hsync = BLIPSCOPE_RGB_PIN_HSYNC;
            cfg.pin_vsync = BLIPSCOPE_RGB_PIN_VSYNC;
            cfg.pin_de    = BLIPSCOPE_RGB_PIN_DE;
            cfg.pin_pclk  = BLIPSCOPE_RGB_PIN_PCLK;
            cfg.pclk_hz   = BLIPSCOPE_RGB_FREQ;
            cfg.hpw = BLIPSCOPE_RGB_HSYNC_PULSE;
            cfg.hbp = BLIPSCOPE_RGB_HSYNC_BACK;
            cfg.hfp = BLIPSCOPE_RGB_HSYNC_FRONT;
            cfg.vpw = BLIPSCOPE_RGB_VSYNC_PULSE;
            cfg.vbp = BLIPSCOPE_RGB_VSYNC_BACK;
            cfg.vfp = BLIPSCOPE_RGB_VSYNC_FRONT;
            _panel.setEspRgbConfig(cfg);
        }
#elif defined(BLIPSCOPE_PANEL_SPD2010)
        {
            // QSPI bus: setting all four pin_io* puts lgfx::Bus_SPI into quad mode. The SPD2010 carries
            // the command in-band (the 0x02 frame Panel_AMOLED emits), so there is no DC line.
            auto cfg = _bus.config();
            cfg.spi_host   = BLIPSCOPE_DISP_SPI_HOST;
            cfg.freq_write = BLIPSCOPE_DISP_FREQ_WRITE;
            cfg.pin_sclk = BLIPSCOPE_DISP_PIN_SCLK;
            cfg.pin_dc   = -1;
            cfg.pin_mosi = -1;
            cfg.pin_miso = -1;
            cfg.pin_io0  = BLIPSCOPE_DISP_PIN_IO0;
            cfg.pin_io1  = BLIPSCOPE_DISP_PIN_IO1;
            cfg.pin_io2  = BLIPSCOPE_DISP_PIN_IO2;
            cfg.pin_io3  = BLIPSCOPE_DISP_PIN_IO3;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            // SPD2010 412x412 round panel. Geometry from the variant (square bounding box). The init
            // command stream + sizes live in Panel_SPD2010; here we just attach CS and confirm geometry.
            auto cfg = _panel.config();
            cfg.pin_cs   = BLIPSCOPE_DISP_PIN_CS;
            cfg.pin_rst  = BLIPSCOPE_DISP_PIN_RST; // -1: panel reset is on the TCA9554 expander
            cfg.pin_busy = -1;
            cfg.memory_width  = variant::SCREEN_SIZE;
            cfg.memory_height = variant::SCREEN_SIZE;
            cfg.panel_width   = variant::SCREEN_SIZE;
            cfg.panel_height  = variant::SCREEN_SIZE;
            cfg.offset_x = 0;
            cfg.offset_y = 0;
            // cfg.rgb_order = true; // flip if red/blue come out swapped on first bring-up
            _panel.config(cfg);
        }
#elif defined(BLIPSCOPE_PANEL_CO5300)
        {
            // QSPI bus: all four pin_io* put Bus_SPI into quad mode. The CO5300 carries the command
            // in-band (Panel_AMOLED framing), so there is no DC line -- same as the SPD2010 block.
            auto cfg = _bus.config();
            cfg.spi_host   = BLIPSCOPE_DISP_SPI_HOST;
            cfg.freq_write = BLIPSCOPE_DISP_FREQ_WRITE;
            cfg.pin_sclk = BLIPSCOPE_DISP_PIN_SCLK;
            cfg.pin_dc   = -1;
            cfg.pin_mosi = -1;
            cfg.pin_miso = -1;
            cfg.pin_io0  = BLIPSCOPE_DISP_PIN_IO0;
            cfg.pin_io1  = BLIPSCOPE_DISP_PIN_IO1;
            cfg.pin_io2  = BLIPSCOPE_DISP_PIN_IO2;
            cfg.pin_io3  = BLIPSCOPE_DISP_PIN_IO3;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            // CO5300 466x466 round AMOLED. Geometry from the variant (square bounding box).
            auto cfg = _panel.config();
            cfg.pin_cs   = BLIPSCOPE_DISP_PIN_CS;
            cfg.pin_rst  = BLIPSCOPE_DISP_PIN_RST;
            cfg.pin_busy = -1;
            cfg.memory_width  = variant::SCREEN_SIZE;
            cfg.memory_height = variant::SCREEN_SIZE;
            cfg.panel_width   = variant::SCREEN_SIZE;
            cfg.panel_height  = variant::SCREEN_SIZE;
            cfg.offset_x = 0;
            cfg.offset_y = 0;
            _panel.config(cfg);
        }
#elif defined(BLIPSCOPE_PANEL_JD9365)
        {
            // MIPI-DSI link, from Waveshare's BSP: 2 lanes at 1500 Mbit/s, D-PHY powered from LDO channel 3
            // at 2500 mV. Bus_DSI acquires the LDO, creates the DSI bus and a DBI command channel.
            auto cfg = _bus.config();
            cfg.bus_id = 0;
            cfg.lane_num = BLIPSCOPE_DSI_LANES;
            cfg.lane_mbps = BLIPSCOPE_DSI_LANE_MBPS;
            cfg.ldo_chan_id = BLIPSCOPE_DSI_LDO_CHAN;
            cfg.ldo_voltage_mv = BLIPSCOPE_DSI_LDO_MV;
            _bus.config(cfg);
            _panel.setBus(&_bus);
        }
        {
            // JD9365 720x720 round panel. Geometry from the variant (square bounding box). rgb_order = true
            // makes Panel_DSI write MADCTL 0x00 (RGB), which is what the BSP asks for and what the init
            // table's lead-in already sent. The framebuffer is memory, so it is readable.
            auto cfg = _panel.config();
            cfg.memory_width  = variant::SCREEN_SIZE;
            cfg.memory_height = variant::SCREEN_SIZE;
            cfg.panel_width   = variant::SCREEN_SIZE;
            cfg.panel_height  = variant::SCREEN_SIZE;
            cfg.offset_x = 0;
            cfg.offset_y = 0;
            cfg.offset_rotation = 0;
            cfg.readable = true;
            cfg.rgb_order = true;
            cfg.bus_shared = false;
            cfg.pin_cs   = -1;
            cfg.pin_rst  = BLIPSCOPE_DISP_PIN_RST;
            cfg.pin_busy = -1;
            _panel.config(cfg);
        }
        {
            // DPI video timing, from the BSP. One framebuffer, in PSRAM; Panel_FrameBufferBase writes the
            // CPU cache back itself, so board::DisplayFlush stays the inline no-op here.
            auto det = _panel.config_detail();
            det.dpi_freq_mhz      = BLIPSCOPE_DPI_FREQ_MHZ;
            det.hsync_back_porch  = BLIPSCOPE_DPI_HSYNC_BACK;
            det.hsync_pulse_width = BLIPSCOPE_DPI_HSYNC_PULSE;
            det.hsync_front_porch = BLIPSCOPE_DPI_HSYNC_FRONT;
            det.vsync_back_porch  = BLIPSCOPE_DPI_VSYNC_BACK;
            det.vsync_pulse_width = BLIPSCOPE_DPI_VSYNC_PULSE;
            det.vsync_front_porch = BLIPSCOPE_DPI_VSYNC_FRONT;
            _panel.config_detail(det);
        }
#endif // panel selection

        {
            // Backlight PWM, shared by every panel. Drive it well above hearing: the LovyanGFX
            // default of 1.2 kHz sits in the audible band and makes the backlight rail's
            // inductor/caps whine when partially dimmed (night auto-dim, custom brightness).
            // See the variant's BLIPSCOPE_BL_FREQ.
            auto cfg = _light.config();
            cfg.pin_bl = BLIPSCOPE_BL_PIN;
            cfg.invert = BLIPSCOPE_BL_INVERT;
            cfg.freq = BLIPSCOPE_BL_FREQ;
            _light.config(cfg);
            _panel.setLight(&_light);
        }

#if defined(BLIPSCOPE_TOUCH_CST816)
        {
            // CST816 capacitive touch on its own I2C bus (not the display SPI).
            auto cfg = _touch.config();
            cfg.x_min = 0;
            cfg.x_max = variant::SCREEN_SIZE - 1;
            cfg.y_min = 0;
            cfg.y_max = variant::SCREEN_SIZE - 1;
            cfg.pin_int = BLIPSCOPE_TOUCH_PIN_INT;
            cfg.pin_rst = BLIPSCOPE_TOUCH_PIN_RST;
            cfg.bus_shared = false;
            cfg.offset_rotation = 0;
            cfg.i2c_port = BLIPSCOPE_TOUCH_I2C_PORT;
            cfg.pin_sda = BLIPSCOPE_TOUCH_PIN_SDA;
            cfg.pin_scl = BLIPSCOPE_TOUCH_PIN_SCL;
            cfg.i2c_addr = BLIPSCOPE_TOUCH_I2C_ADDR;
            cfg.freq = BLIPSCOPE_TOUCH_FREQ;
            _touch.config(cfg);
            _panel.setTouch(&_touch);
        }
#endif // BLIPSCOPE_TOUCH_CST816

#if defined(BLIPSCOPE_TOUCH_SPD2010)
        {
            // SPD2010 capacitive touch, sharing the I2C bus with the IMU + IO expander.
            auto cfg = _touch.config();
            cfg.x_min = 0;
            cfg.x_max = variant::SCREEN_SIZE - 1;
            cfg.y_min = 0;
            cfg.y_max = variant::SCREEN_SIZE - 1;
            cfg.pin_int = BLIPSCOPE_TOUCH_PIN_INT;
            cfg.pin_rst = BLIPSCOPE_TOUCH_PIN_RST;
            cfg.bus_shared = true; // shared I2C (touch + IMU + TCA9554)
            cfg.offset_rotation = 0;
            cfg.i2c_port = BLIPSCOPE_TOUCH_I2C_PORT;
            cfg.pin_sda = BLIPSCOPE_TOUCH_PIN_SDA;
            cfg.pin_scl = BLIPSCOPE_TOUCH_PIN_SCL;
            cfg.i2c_addr = BLIPSCOPE_TOUCH_I2C_ADDR;
            cfg.freq = BLIPSCOPE_TOUCH_FREQ;
            _touch.config(cfg);
            _panel.setTouch(&_touch);
        }
#endif // BLIPSCOPE_TOUCH_SPD2010

#if defined(BLIPSCOPE_TOUCH_FT5X06)
        {
            // FT3168 capacitive touch (FT5x06-compatible), sharing the I2C bus with the IMU.
            auto cfg = _touch.config();
            cfg.x_min = 0;
            cfg.x_max = variant::SCREEN_SIZE - 1;
            cfg.y_min = 0;
            cfg.y_max = variant::SCREEN_SIZE - 1;
            cfg.pin_int = BLIPSCOPE_TOUCH_PIN_INT;
            cfg.pin_rst = BLIPSCOPE_TOUCH_PIN_RST;
            cfg.bus_shared = true; // shared I2C (touch + IMU)
            cfg.offset_rotation = 0;
            cfg.i2c_port = BLIPSCOPE_TOUCH_I2C_PORT;
            cfg.pin_sda = BLIPSCOPE_TOUCH_PIN_SDA;
            cfg.pin_scl = BLIPSCOPE_TOUCH_PIN_SCL;
            cfg.i2c_addr = BLIPSCOPE_TOUCH_I2C_ADDR;
            cfg.freq = BLIPSCOPE_TOUCH_FREQ;
            _touch.config(cfg);
            _panel.setTouch(&_touch);
        }
#endif // BLIPSCOPE_TOUCH_FT5X06

#if defined(BLIPSCOPE_TOUCH_GT911)
        {
            // GT911 on I2C1, shared with the board's ES8311 codec (which nothing here drives). INT and RST
            // are not wired, so the chip is polled; Touch_GT911 tries 0x5D and 0x14 in turn.
            auto cfg = _touch.config();
            cfg.x_min = 0;
            cfg.x_max = variant::SCREEN_SIZE - 1;
            cfg.y_min = 0;
            cfg.y_max = variant::SCREEN_SIZE - 1;
            cfg.pin_int = BLIPSCOPE_TOUCH_PIN_INT;
            cfg.pin_rst = BLIPSCOPE_TOUCH_PIN_RST;
            cfg.bus_shared = false;
            cfg.offset_rotation = 0;
            cfg.i2c_port = BLIPSCOPE_TOUCH_I2C_PORT;
            cfg.pin_sda = BLIPSCOPE_TOUCH_PIN_SDA;
            cfg.pin_scl = BLIPSCOPE_TOUCH_PIN_SCL;
            cfg.i2c_addr = BLIPSCOPE_TOUCH_I2C_ADDR;
            cfg.freq = BLIPSCOPE_TOUCH_FREQ;
            _touch.config(cfg);
            _panel.setTouch(&_touch);
        }
#endif // BLIPSCOPE_TOUCH_GT911

        setPanel(&_panel);
    }

    // THE DISPLAY WRITE CLOCK (the screen-speed switch, include/DispSpeed.h). The constructor above builds the bus with
    // the variant's BLIPSCOPE_DISP_FREQ_WRITE; SetBusWriteHz() replaces it and must run BEFORE init() -- Bus_SPI::config()
    // stores the value and resets its divider cache, so the next transaction derives the divider from it. BusWriteHz()
    // reads the clock back FROM THE BUS CONFIG, not from a macro, so the boot line reports what the bus was given. The
    // ST7701 drives an RGB bus through esp_lcd, and the 4-inch's JD9365 a MIPI-DSI bus (Bus_DSI's config has no
    // freq_write), neither with an SPI write clock: they read 0 and cannot be set.
#if defined(BLIPSCOPE_PANEL_ST7701) || defined(BLIPSCOPE_PANEL_JD9365)
    uint32_t BusWriteHz() const { return 0; }
#else
    uint32_t BusWriteHz() const { return _bus.config().freq_write; }
    void SetBusWriteHz(uint32_t hz)
    {
        auto cfg = _bus.config();
        cfg.freq_write = hz;
        _bus.config(cfg);
    }
#endif
};

#pragma once

// HOST RENDER ONLY (tools/host-render), staged as include/LGFX.h. build.sh copies the tree's include/ and src/ into a staging folder and puts
// this file over include/LGFX.h there; the tree itself is never changed. No device build sees this file.
//
// The real LovyanGFX 1.2.21 (its Linux platform, built with LGFX_LINUX_FB) behind a null panel. The firmware draws
// into its LGFX_Sprite backbuffer exactly as it does on a board -- same rasteriser, same fonts, same 16-bit sprite --
// and the harness reads that sprite's pixels instead of pushing them to glass.

#include "variants/Variant.h"
#include <LovyanGFX.hpp>

class LGFX : public lgfx::LGFX_Device
{
    lgfx::Panel_NULL _panel;

public:
    LGFX() { setPanel(&_panel); }
    uint32_t BusWriteHz() const { return 0; }
    void SetBusWriteHz(uint32_t) {}
};

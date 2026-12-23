#pragma once

// REG-P4-TOUCHSCALE: the panel-to-UI touch conversion, as a pure function so the host suite grades it
// (test/host/test_touch_scale.cpp). The UI is drawn at variant::SCREEN_SIZE and shown variant::UI_SCALE times larger
// (REG-U: 3 on the 4-inch, 2 on the 2.1), so a touch the panel reports at (x, y) is the UI's (x / k, y / k).
//
// Every edition reads touch through ReadTouch() (include/TouchPoll.h), which calls this, and
// scripts/check_touch_reads.py fails the host suite on any edition that reads the driver around it. Until 2026-12-07
// the radar did exactly that: its taps landed in panel pixels against UI-pixel targets, and the 4-inch's Reset row
// answered only a tap far above it (Sitting 1). No hardware here, so test/host can include it.

#include <stdint.h>

namespace touchscale {

constexpr int32_t ToUi(int32_t panel, int scale) { return scale > 1 ? panel / scale : panel; }

} // namespace touchscale

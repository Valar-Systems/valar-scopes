#pragma once
// EMPTY on purpose. LovyanGFX's Linux-framebuffer platform layer (lgfx/v1/platforms/framebuffer/common.cpp) includes
// <linux/fb.h> and uses nothing from it (it holds millis/micros/delay and empty bus bodies). MinGW has no Linux headers,
// so test/host/run_marker_scratch_lgfx.sh puts this directory on that file's include path on MinGW only. The library's
// own file is compiled as it is.

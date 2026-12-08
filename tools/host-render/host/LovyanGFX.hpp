#pragma once
// HOST RENDER ONLY. <LovyanGFX.hpp> resolves here first (build.sh puts host/ ahead of the library). The web
// renderer's Arduino.h defines ARDUINO, which would send LovyanGFX down its Arduino platform; the host build is its
// Linux one (LGFX_LINUX_FB). So ARDUINO is hidden while the library's headers are read, and LGFX_HOST_STRING turns on
// the Arduino-String overloads (inline, non-virtual: the class layout is unchanged) in the host's patched copy of
// LGFXBase.hpp (build.sh), because the radar passes String to drawString and textWidth. The shim's memcpy_P and
// memcmp_P macros are hidden too: off Arduino the library defines functions of those names.
#include <Arduino.h>
#pragma push_macro("ARDUINO")
#pragma push_macro("memcpy_P")
#pragma push_macro("memcmp_P")
#undef ARDUINO
#undef memcpy_P
#undef memcmp_P
#ifndef LGFX_HOST_STRING
#define LGFX_HOST_STRING 1
#endif
#include_next <LovyanGFX.hpp>
#pragma pop_macro("memcmp_P")
#pragma pop_macro("memcpy_P")
#pragma pop_macro("ARDUINO")

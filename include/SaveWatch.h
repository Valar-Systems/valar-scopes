#pragma once
// THE LATEST SAVE AT THE SETUP PAGE: the one SaveAttempt (JoinFailure.h) and the one lock around it. Three tasks touch it: the
// loop task marks the Save, the WiFi event task feeds it, the setup watcher asks. Every use is a few plain assignments, so a
// spinlock is right, and nothing under it may print or allocate.
//
// THE ATTEMPT IS NOT INSIDE With(). With() is a template, and a static inside it would be a different object for every caller:
// the first bench image of this fix did that, and no verdict was ever drawn (2026-12-23). test_join_failure.cpp compiles this file.
#ifdef ARDUINO
#include <Arduino.h>   // portMUX_TYPE; the test brings its own stand-ins
#endif
#include "JoinFailure.h"

namespace savewatch {

inline joinfail::SaveAttempt& TheAttempt() { static joinfail::SaveAttempt a; return a; }
inline portMUX_TYPE& Mux() { static portMUX_TYPE m = portMUX_INITIALIZER_UNLOCKED; return m; }

template <typename Fn>
inline void With(Fn fn)
{
    portENTER_CRITICAL(&Mux());
    fn(TheAttempt());
    portEXIT_CRITICAL(&Mux());
}

inline joinfail::Verdict VerdictNow(uint32_t nowMs, bool stationOn, bool& saveSeen)
{
    joinfail::Verdict v = { joinfail::Why::None, 0 };
    With([&](joinfail::SaveAttempt& a) { if (!stationOn) a.StationOff(); v = a.Now(nowMs); saveSeen = a.SaveSeen(); });
    return v;
}

}  // namespace savewatch

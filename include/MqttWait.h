#pragma once
// MqttWait.h -- how the MQTT task waits: for a broker's reply, and between failed tries. Pure (no Arduino, no FreeRTOS), so
// test/host/test_mqtt_wait.cpp runs it.
//
// WHY. PubSubClient waits for a reply by asking its client available() in a loop that never sleeps, for up to 15 s. The MQTT
// task runs on core 0 above the idle task, and the idle task is what feeds the 10 s watchdog (setup() in main.cpp). So a broker
// that accepted the connection and then said nothing, or closed it, restarted the board, and again after every restart.
#include <stdint.h>

namespace mqttwait {

/// Seconds PubSubClient waits for each byte of a reply. TWICE this stays under the watchdog's time (check_mqtt_wait_wired.py
/// reads both). A reply sent byte by byte can take longer, and only the pause below covers that: it is the first defence.
constexpr uint16_t REPLY_WAIT_S = 4;

constexpr uint32_t GAP_FIRST_MS = 5000;    // after the first failed try, and at least this long after a connection was made
constexpr uint32_t GAP_MAX_MS   = 60000;   // a broker that comes back is found within about a minute

/// The network client given to PubSubClient: when nothing is waiting, available() pauses before it says so. PubSubClient's two
/// waiting loops both ask it, so both let other tasks run. With data waiting there is no pause.
template <class Base, void (*Pause)()>
class PausingClient : public Base {
public:
    int available() override
    {
        const int n = Base::available();
        if (n <= 0) Pause();
        return n;
    }
};

/// The gap between tries, counted from the END of the last one: a try can itself take several seconds.
struct Retry {
    uint32_t endedMs = 0;
    uint32_t gapMs = 0;                 // 0: the next try may start now
    uint32_t nextGapMs = GAP_FIRST_MS;  // the gap the next failure earns
};

inline bool Due(const Retry& r, uint32_t nowMs) { return nowMs - r.endedMs >= r.gapMs; }

/// 5, 10, 20, 40, 60, 60, ... seconds.
inline void Failed(Retry& r, uint32_t nowMs)
{
    r.endedMs = nowMs;
    r.gapMs = r.nextGapMs;
    r.nextGapMs = r.nextGapMs >= GAP_MAX_MS / 2 ? GAP_MAX_MS : r.nextGapMs * 2;
}

/// Connected. The count starts again, and a broker that takes the connection and drops it at once is not hammered.
inline void Connected(Retry& r, uint32_t nowMs)
{
    r.endedMs = nowMs;
    r.gapMs = GAP_FIRST_MS;
    r.nextGapMs = GAP_FIRST_MS;
}

/// New settings: try them now.
inline void NewSettings(Retry& r) { r = Retry(); }

}  // namespace mqttwait

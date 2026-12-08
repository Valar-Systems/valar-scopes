// Host render: the Arduino/ESP-IDF calls that need a body, on a VIRTUAL clock. A port of
// tools/web-renderer/web/web_platform.cpp. Every clock the firmware can read -- millis, micros, esp_timer and the
// wall clock through time() -- is driven by host::Advance(), so a run is reproducible to the pixel: the same scene,
// the same sweep angle, the same fade, at every size.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <cstdarg>
#include <cstdio>
#include <ctime>
#include <string>
#include "host_harness.h"

HardwareSerial Serial;
EspClass ESP;
WiFiClass WiFi;

namespace host {
uint64_t g_nowUs = 0;                 // virtual time since boot
long g_epochAtBoot = 0;               // the wall clock at boot (set by the harness)
FILE* g_log = nullptr;                // the firmware's Serial, to a file the harness names
double NowMs() { return (double)g_nowUs / 1000.0; }
void Advance(uint64_t us) { g_nowUs += us; }
}

unsigned long millis() { return (unsigned long)(host::g_nowUs / 1000); }
unsigned long micros() { return (unsigned long)host::g_nowUs; }
int64_t esp_timer_get_time() { return (int64_t)host::g_nowUs; }
void delay(unsigned long) {}
void delayMicroseconds(unsigned int) {}

// The wall clock: the firmware reads it only through time(nullptr). Interposed here so it is the virtual one.
extern "C" time_t time(time_t* t)
{
    const time_t v = (time_t)(host::g_epochAtBoot + (long)(host::g_nowUs / 1000000));
    if (t) *t = v;
    return v;
}

static unsigned long g_seed = 1;
long random(long max)
{
    g_seed = g_seed * 1103515245UL + 12345UL;
    return max > 0 ? (long)((g_seed >> 16) % (unsigned long)max) : 0;
}
long random(long min, long max) { return max > min ? min + random(max - min) : min; }
void randomSeed(unsigned long s) { g_seed = s; }

void EspClass::restart() { if (host::g_log) std::fprintf(host::g_log, "[host] ESP.restart() requested -- ignored\n"); }
void esp_restart() { ESP.restart(); }

String IPAddress::toString() const
{
    char b[20];
    std::snprintf(b, sizeof b, "%u.%u.%u.%u", a_[0], a_[1], a_[2], a_[3]);
    return String(b);
}

// The line being assembled. Built on first use and NEVER destroyed: the firmware logs from destructors that run at
// exit (~AircraftManager -> ~follow::Track -> Disable() -> Serial.printf), and a file-scope std::string was destroyed
// before them, so those writes landed in freed memory (ASan: heap-use-after-free at this line). A real defect, but NOT
// the exit-time "free(): invalid pointer" abort: that was host_main writing into a closed g_log (see its comment). A
// device never runs these destructors: its globals are never destroyed.
static std::string& SerialLine()
{
    static std::string* line = new std::string;
    return *line;
}
static void serialEmit(const char* s)
{
    std::string& serialLine = SerialLine();
    for (; *s; ++s) {
        if (*s == '\n') {
            if (host::g_log) std::fprintf(host::g_log, "%s\n", serialLine.c_str());
            serialLine.clear();
        } else if (*s != '\r') {
            serialLine += *s;
        }
    }
}
size_t HardwareSerial::print(const String& s) { serialEmit(s.c_str()); return s.length(); }
int HardwareSerial::printf(const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    serialEmit(buf);
    return n;
}

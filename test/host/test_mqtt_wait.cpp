// The MQTT task's waits (include/MqttWait.h): the pause in available(), and the gap between tries. Named rows, one line each,
// so test/host/sabotage_mqtt_wait.py can require exactly the sabotaged rows to go red.
//
//   test_mqtt_wait.exe      exit 0 all pass, 1 a check failed
#include <cstdio>

#include "../../include/MqttWait.h"

using namespace mqttwait;

static int checks = 0, failures = 0;
static void check(const char* row, bool ok, const char* what)
{
    ++checks;
    if (!ok) ++failures;
    std::printf("  %s %s %s\n", ok ? "ok  " : "FAIL", row, what);
}

static int pauses = 0;
static void CountPause() { ++pauses; }

struct Client {
    virtual ~Client() {}
    virtual int available() = 0;
};
struct Fake : Client {
    int waiting = 0;
    int available() override { return waiting; }
};

int main()
{
    PausingClient<Fake, CountPause> net;
    Client& asked = net;   // PubSubClient holds a Client&, so the call must reach the pausing one through it
    int got = 0;
    for (int i = 0; i < 50; ++i) got += asked.available();
    check("M1", pauses == 50 && got == 0, "nothing waiting: one pause for every ask, and the answer is still 0");
    pauses = 0;
    net.waiting = 7;
    for (int i = 0; i < 50; ++i) got += asked.available();
    check("M2", pauses == 0 && got == 350, "data waiting: no pause, and the count is passed on unchanged");
    pauses = 0;
    net.waiting = -1;
    check("M3", asked.available() == -1 && pauses == 1, "an error answer pauses too");

    // The gaps, each measured from the END of a try that itself took 4 s.
    const uint32_t want[] = {5000, 10000, 20000, 40000, 60000, 60000, 60000};
    Retry r;
    uint32_t now = 1000;
    check("M4", Due(r, 0) && Due(r, now), "the first try starts at once");
    bool sequence = true, fromTheEnd = true;
    for (uint32_t w : want) {
        now += 4000;                                       // the try
        Failed(r, now);
        if (r.gapMs != w) sequence = false;
        if (Due(r, now) || Due(r, now + w - 1) || !Due(r, now + w)) fromTheEnd = false;
        now += w;
    }
    check("M5", sequence, "failed tries: 5, 10, 20, 40, 60, 60, 60 s");
    check("M6", fromTheEnd, "each gap runs its whole length after the try has ended, and no longer");
    for (int i = 0; i < 1000; ++i) Failed(r, now);
    check("M7", r.gapMs == 60000 && r.nextGapMs == 60000, "1,000 more failures: still 60 s");

    Connected(r, now);
    const bool notAtOnce = !Due(r, now + 4999) && Due(r, now + 5000);
    Failed(r, now);
    check("M8", notAtOnce && r.gapMs == 5000, "after a connection: 5 s at least, and the next failure starts again at 5 s");
    Failed(r, now);
    NewSettings(r);
    const bool atOnce = Due(r, now);
    Failed(r, now);
    check("M9", atOnce && r.gapMs == 5000, "new settings: tried at once, and the count starts again");
    Retry late;
    Failed(late, 0xFFFFF000u);                             // the millisecond clock wraps after 49.7 days
    check("M10", !Due(late, 0xFFFFF100u) && !Due(late, 0x00000100u) && Due(late, 0xFFFFF000u + 5000u), "a gap across the clock's wrap keeps its length");

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

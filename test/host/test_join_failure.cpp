// Host test for the join-failure classification.
//
// The mapping is a switch, so the point is not the arithmetic. It is that the
// two ways of being wrong here have very different costs, and the expensive one
// is the one that reads as helpful:
//
//   * saying WRONG PASSWORD when the password was right sends the owner to
//     re-type a correct password while an antenna or a weak link is the real
//     fault. That is precisely the two-day hole this feature exists to close,
//     and it would close it in the wrong direction.
//   * saying WEAK SIGNAL when the key was rejected leaves them adjusting their
//     router forever.
//
// So every case asserts which CAUSE it maps to, and the 15-vs-204 pair gets its
// own named assertions, because merging them is the single most likely future
// "simplification".
//
// WHEN a failure may be named (v21, JoinFailure.h SaveAttempt) is graded below it as sequences of what the radio reports,
// F1-F26, each compared with the whole list of titles the setup screen would have shown. The wiring is read from the
// firmware's own source, F27-F30. Every plant is in sabotage_join_verdict.py.
//
// Usage: test_join_failure <repo root>     Exit: 0 ok, 1 a check failed, 2 the source could not be read.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include "../../include/JoinFailure.h"
#include "../../include/SetupTitle.h"
// The lock of SaveWatch.h, as counters: every entry must have its exit.
typedef int portMUX_TYPE;
static int entered = 0, left = 0;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(m) ((void)(m), (void)++entered)
#define portEXIT_CRITICAL(m) ((void)(m), (void)++left)
#include "../../include/SaveWatch.h"

static int checks = 0, failures = 0;
static void check(bool ok, const char* what)
{
    ++checks;
    if (!ok) { std::printf("  FAIL: %s\n", what); ++failures; }
}

using namespace joinfail;

// Plays one sequence and returns every title the setup screen showed, in order, each with the step that brought it and its number.
//   on / off  a Save with the station already on / off     start stop in ip   STA_START, STA_STOP, associated, an address
//   <number>  that disconnect reason                        +<seconds>         time passes
// The title before the first step is the one from `stored`, the failure an earlier boot kept (0: none).
static std::string titles(const char* sequence, uint8_t stored = 0)
{
    SaveAttempt a;
    uint32_t now = 5000;
    std::string shown = setuptitle::Current(false, stored, false, Verdict{ Why::None, 0 }).title, all = shown;
    std::istringstream in(sequence);
    int n = 0;
    for (std::string step; in >> step;) {
        ++n;
        if (step == "on" || step == "off") a.Save(step == "on", now);
        else if (step == "start") a.Started();
        else if (step == "stop") {}   // the firmware tells the attempt nothing (F28)
        else if (step == "in") a.Associated();
        else if (step == "ip") a.GotAddress();
        else if (step[0] == '+') now += (uint32_t)std::atoi(step.c_str() + 1) * 1000;
        else a.Failed((uint8_t)std::atoi(step.c_str()));
        const Verdict v = a.Now(now);
        const setuptitle::Shown s = setuptitle::Current(false, stored, a.SaveSeen(), v);
        // What is stored must say the same words after a restart.
        if (s.failedSinceSave && std::strcmp(setuptitle::Text(setuptitle::Choose(false, v.reason), v.reason), s.title) != 0)
            all += " (stored as something else)";
        if (shown != s.title) { shown = s.title; all += " | " + std::to_string(n) + ". " + step + ": " + shown; }
    }
    return all;
}
static void plays(const char* row, const char* sequence, const char* want, const char* what, uint8_t stored = 0)
{
    const std::string got = titles(sequence, stored);
    ++checks;
    if (got != want) { std::printf("  FAIL %s %s\n       got  %s\n       want %s\n", row, what, got.c_str(), want); ++failures; }
}

// The firmware's source without its comments, so a line that has been commented out does not count.
static std::string code(const std::string& path)
{
    std::ifstream f(path.c_str(), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    const std::string raw = ss.str();
    std::string out;
    for (size_t i = 0; i < raw.size();) {
        if (raw.compare(i, 2, "/*") == 0) { const size_t e = raw.find("*/", i + 2); i = e == std::string::npos ? raw.size() : e + 2; }
        else if (raw.compare(i, 2, "//") == 0) { const size_t e = raw.find('\n', i); i = e == std::string::npos ? raw.size() : e; }
        else if (raw[i] == '\r') ++i;
        else out += raw[i++];
    }
    return out;
}
static int count(const std::string& in, const char* needle)
{
    int c = 0;
    for (size_t at = in.find(needle); at != std::string::npos; at = in.find(needle, at + 1)) ++c;
    return c;
}
static void wired(const char* row, bool ok, const char* what)
{
    ++checks;
    if (!ok) { std::printf("  FAIL %s %s\n", row, what); ++failures; }
}

int main(int argc, char** argv)
{
    if (argc < 2) { std::printf("usage: test_join_failure <repo root>\n"); return 2; }
    const std::string root = argv[1];
    std::printf("join failure classification\n");

    // ---- key rejected -------------------------------------------------------
    check(Classify(R_AUTH_FAIL)   == Cause::WrongPassword, "AUTH_FAIL is a wrong password");
    // It was called one until v21. A busy router sends it to a unit whose password is right.
    check(Classify(R_AUTH_EXPIRE) == Cause::Unknown, "AUTH_EXPIRE is not a wrong password");
    // THE ONE THAT ACTUALLY HAPPENS. A wrong WPA2 passphrase fails during the
    // 4-way exchange, not at auth -- so if this row is ever dropped, the real
    // world case stops being recognised while the tidy-looking ones still pass.
    check(Classify(R_4WAY_HANDSHAKE_TIMEOUT) == Cause::WrongPassword,
          "4WAY_HANDSHAKE_TIMEOUT is what a wrong WPA2 key really produces");

    // ---- not a password problem --------------------------------------------
    check(Classify(R_NO_AP_FOUND)       == Cause::NetworkNotFound, "NO_AP_FOUND is a missing network");
    check(Classify(R_HANDSHAKE_TIMEOUT) == Cause::WeakSignal,      "HANDSHAKE_TIMEOUT is RF, not the key");

    // ---- THE DISTINCTION, ASSERTED DIRECTLY --------------------------------
    // 15 and 204 are both "handshake timeout" by name and mean opposite things.
    // Anyone tidying this switch will be tempted to fold them together.
    check(Classify(R_4WAY_HANDSHAKE_TIMEOUT) != Classify(R_HANDSHAKE_TIMEOUT),
          "CONTROL: the two handshake timeouts must NOT classify the same");

    // ---- unknown stays unknown ---------------------------------------------
    check(Classify(0)   == Cause::Unknown, "0 is unknown");
    check(Classify(99)  == Cause::Unknown, "an unmapped code is unknown");
    check(Classify(255) == Cause::Unknown, "and so is the top of the range");
    // Guessing the commonest cause would be right most of the time, and wrong
    // in the one direction that costs days.
    check(Classify(99) != Cause::WrongPassword,
          "an unmapped code must NOT be reported as a wrong password");

    // ---- every cause says something, and says what to DO --------------------
    const Cause all[] = { Cause::Unknown, Cause::WrongPassword,
                          Cause::NetworkNotFound, Cause::WeakSignal };
    for (Cause c : all) {
        const Advice a = AdviceFor(c);
        check(a.l0 && a.l0[0], "every cause states what happened");
        check(a.l1 && a.l1[0], "every cause states an action");
        check(a.l2 && a.l2[0], "...including its second line");
        // A round 240x240 disc. An overrunning line is unreadable exactly when
        // it matters, so the width is asserted rather than eyeballed.
        check(std::strlen(a.l0) <= 20, "line 0 fits the disc");
        check(std::strlen(a.l1) <= 20, "line 1 fits the disc");
        check(std::strlen(a.l2) <= 20, "line 2 fits the disc");
    }

    // ---- CONTROL: the advice is not one constant ---------------------------
    // Without this, an AdviceFor() that returned the same three lines for
    // everything would satisfy every assertion above.
    check(std::strcmp(AdviceFor(Cause::WrongPassword).l0,
                      AdviceFor(Cause::WeakSignal).l0) != 0,
          "CONTROL: different causes produce different screens");
    check(std::strcmp(AdviceFor(Cause::NetworkNotFound).l0,
                      AdviceFor(Cause::Unknown).l0) != 0,
          "CONTROL: ...and not-found differs from unknown too");

    // ---- when it may be said -----------------------------------------------------------------------------------------
    plays("F1", "off start 2 2 in ip", "SETUP | 1. off: JOINING...", "a busy router, then a join: nothing is named");
    plays("F2", "off start 201 36 201 36 in ip", "SETUP | 1. off: JOINING...", "a network that appears late, then a join: nothing is named");
    plays("F3", "off start 201 36 201 36 201 +98", "SETUP | 1. off: JOINING... | 8. +98: NETWORK NOT FOUND", "never there: named at the limit");
    plays("F4", "off start 15 15", "SETUP | 1. off: JOINING... | 4. 15: WRONG PASSWORD", "rejected twice: named at once");
    plays("F5", "off start 15 +98", "SETUP | 1. off: JOINING... | 4. +98: WRONG PASSWORD", "rejected once, and no more by the limit");
    plays("F6", "off start 2 2 2 +98", "SETUP | 1. off: JOINING... | 6. +98: COULD NOT CONNECT", "a router that never finishes: not called a wrong password");
    plays("F7", "off start 201 204 +98", "SETUP | 1. off: JOINING... | 5. +98: WEAK SIGNAL", "a lost handshake outranks a missed network");
    plays("F8", "off start 2 15 15", "SETUP | 1. off: JOINING... | 5. 15: WRONG PASSWORD", "busy first, then rejected twice");
    plays("F9", "off start 15 15 8 36", "SETUP | 1. off: JOINING... | 4. 15: WRONG PASSWORD", "our own disconnects do not change it");
    plays("F10", "off start 201 +97 201 +1", "SETUP | 1. off: JOINING... | 6. +1: NETWORK NOT FOUND", "named at the limit (97.5 s) and not before");
    plays("F11", "off start 15 off start 15", "SETUP | 1. off: JOINING...", "a new Save starts the count again");
    plays("F11b", "off start 201 +98 off start 2", "SETUP | 1. off: JOINING... | 4. +98: NETWORK NOT FOUND | 5. off: JOINING...", "a new Save takes the last verdict down");
    plays("F12", "start 15 15 stop", "SETUP", "with no Save, nothing is named");
    plays("F13", "", "COULD NOT CONNECT", "a 2 stored by an older version is no longer called a wrong password", R_AUTH_EXPIRE);
    plays("F14", "off start 15 in 8 +98", "SETUP | 1. off: JOINING... | 6. +98: COULD NOT CONNECT", "let in and then dropped: the password was right");
    plays("F15", "off start 2 201 +98", "SETUP | 1. off: JOINING... | 5. +98: COULD NOT CONNECT", "a router that answered once: its name is right");
    plays("F15b", "off start in 201 +98", "SETUP | 1. off: JOINING... | 5. +98: COULD NOT CONNECT", "so is that of one that let the unit in");
    plays("F18", "off start 15 204 204 +98", "SETUP | 1. off: JOINING... | 6. +98: WRONG PASSWORD", "one rejection outranks lost handshakes");
    plays("F19", "off start 2 in ip", "WRONG PASSWORD | 1. off: JOINING...", "a stored failure comes down at the Save, not after the join", R_4WAY_HANDSHAKE_TIMEOUT);
    plays("F20b", "off 15 start 15", "SETUP | 1. off: JOINING...", "a reason from before the START does not count");
    plays("F21", "on 15 15", "SETUP | 1. on: JOINING... | 3. 15: WRONG PASSWORD", "the station was on (the setup page scanned): no START comes, and it still counts");
    plays("F23", "off start 15 2 15", "SETUP | 1. off: JOINING... | 5. 15: WRONG PASSWORD", "rejections count in total, not in a row");
    plays("F24", "off +98", "SETUP | 1. off: JOINING... | 2. +98: COULD NOT CONNECT", "no reason at all: said at the limit");
    plays("F25", "off start in 15 in 15", "SETUP | 1. off: JOINING... | 6. 15: WRONG PASSWORD", "let in BEFORE the key is checked: still rejected twice");
    plays("F26", "off start in 15 36 in 15 36", "SETUP | 1. off: JOINING... | 7. 15: WRONG PASSWORD", "the same, with the core's own disconnects between");
    plays("F31", "off start 15 15 in ip +200", "SETUP | 1. off: JOINING... | 4. 15: WRONG PASSWORD | 6. ip: JOINING...", "a join after the verdict takes it down for good");

    plays("F34", "off stop start stop 2 stop +97 stop +1", "SETUP | 1. off: JOINING... | 9. +1: COULD NOT CONNECT", "STA_STOP early, late or in between changes nothing");
    plays("F35", "off start 201 +97 in ip +200", "SETUP | 1. off: JOINING...", "a join just before the limit: nothing is named, ever");
    plays("F36", "off start 201 +90 off start 201 +8 201 +89 +1", "SETUP | 1. off: JOINING... | 11. +1: NETWORK NOT FOUND", "a second Save starts the clock again");
    plays("F37", "off start 201 +98 in ip +200", "SETUP | 1. off: JOINING... | 4. +98: NETWORK NOT FOUND | 6. ip: JOINING...", "a join after the limit takes the message down for good");
    plays("F32", "off start 2 in ip +200", "SETUP | 1. off: JOINING...", "and after a join the time limit says nothing");

    plays("F40", "off start 15 15 2 201 15 +70 201 +40", "SETUP | 1. off: JOINING... | 4. 15: WRONG PASSWORD",
          "the message stays while the unit goes on trying, and past the limit");

    plays("F47", "off start 201 8 201 8 +98", "SETUP | 1. off: JOINING... | 7. +98: NETWORK NOT FOUND", "our own disconnect is no answer from a router");

    // JOINING... for every saved state, stored reason and verdict: only after a Save in this boot, so never after a restart;
    // green, and never a failure to store.
    bool onlyAfterASave = true, plain = true;
    for (int r = 0; r <= 255; ++r)
        for (const bool haveSaved : { false, true }) {
            const Verdict none{ Why::None, 0 }, some{ Why::TimeLimit, (uint8_t)r };
            for (const Verdict& v : { none, some })
                onlyAfterASave = onlyAfterASave && std::strcmp(setuptitle::Current(haveSaved, (uint8_t)r, false, v).title, "JOINING...") != 0;
            const setuptitle::Shown s = setuptitle::Current(haveSaved, (uint8_t)r, true, none);
            plain = plain && std::strcmp(s.title, "JOINING...") == 0 && !s.amber && !s.failedSinceSave &&
                    std::strcmp(setuptitle::Current(haveSaved, (uint8_t)r, true, some).title, "JOINING...") != 0;
        }
    wired("F41", onlyAfterASave, "with no Save in this boot it never says JOINING...");
    wired("F42", plain, "after a Save it says JOINING..., green, not a failure; a verdict never does");

    // The watcher reads the clock, then takes the lock; the Save can land between the two.
    SaveAttempt raced;
    raced.Save(false, 1001);
    wired("F39", !raced.Now(1000).given(), "a clock read just before the Save is not past the limit");

    // Each step by a caller of its own, as in the firmware, through the real SaveWatch.h.
    savewatch::With([](SaveAttempt& a) { a.Save(false, 0); });
    savewatch::With([](SaveAttempt& a) { a.Started(); });
    savewatch::With([](SaveAttempt& a) { a.Failed(R_NO_AP_FOUND); });
    bool seen = false;
    const Verdict before = savewatch::VerdictNow(LIMIT_MS - 1, true, seen);
    const Verdict after = savewatch::VerdictNow(LIMIT_MS, true, seen);
    wired("F33", seen && !before.given() && after.why == Why::TimeLimit && after.reason == R_NO_AP_FOUND && entered == 5 && left == 5,
          "the Save, the radio's events and the screen share one attempt, and every lock is let go");

    // THE TRIES ARE OVER: the station was switched off under an attempt that has a rejection (a second wrong password on WPA3).
    SaveAttempt one, none202, joined;
    one.Save(false, 0); one.Started(); one.Failed(202);
    const Verdict waiting = one.Now(4000);
    one.StationOff();
    const Verdict over = one.Now(4001);
    one.Save(false, 9000);
    one.StationOff();
    wired("F51", !waiting.given() && over.why == Why::TriesOver && over.reason == 202 && !one.Now(9001).given(),
          "one rejection and the station off: the message at once; a new Save starts clean");
    none202.Save(false, 0); none202.StationOff(); none202.Started(); none202.Failed(R_NO_AP_FOUND); none202.StationOff();
    joined.Save(false, 0); joined.Started(); joined.Failed(202); joined.GotAddress(); joined.StationOff();
    wired("F52", !none202.Now(LIMIT_MS - 1).given() && none202.Now(LIMIT_MS).reason == R_NO_AP_FOUND && !joined.Now(LIMIT_MS).given(),
          "with no rejection the clock still decides, and after a join nothing does");
    savewatch::With([](SaveAttempt& a) { a.Save(false, 0); a.Started(); a.Failed(202); });
    const bool early = savewatch::VerdictNow(4000, true, seen).given(), late = savewatch::VerdictNow(4001, false, seen).why == Why::TriesOver;

    // ---- the wiring, from the firmware's own source ------------------------------------------------------------------
    const std::string wmh = code(root + "/include/WiFiManagerHelpers.h"), app = code(root + "/src/main.cpp");
    if (wmh.empty() || app.empty()) { std::printf("  cannot read the source under %s\n", root.c_str()); return 2; }
    const size_t restart = app.find("provisioned via the portal");
    const size_t portal = app.rfind("if (WiFiManagerHelpers::PortalProvisioned()) {", restart);
    const size_t recorded = app.find("if (connected) WiFiManagerHelpers::RecordJoinOutcome(true);");
    wired("F22", restart != std::string::npos && portal < recorded && recorded < restart && app.find("StopSetupWatcher()") < portal,
          "a join through the setup page clears the stored failure before the restart, after the watcher has stopped");
    wired("F27", count(wmh, "wm.setPreSaveConfigCallback(") == 1 && count(wmh, "a.Save(stationOn, now)") == 1 &&
                     count(wmh, "stationOn = (WiFi.getMode() & WIFI_MODE_STA) != 0") == 1 && count(wmh, "setuptitle::Current(") == 1,
          "the Save is marked with whether the station is on, and the watcher asks for the title once");
    const char* const EVENTS[][2] = { { "STA_START", "a.Started();" }, { "STA_CONNECTED", "a.Associated();" },
                                      { "STA_GOT_IP", "a.GotAddress();" }, { "STA_DISCONNECTED", "a.Failed((uint8_t)reason);" } };
    bool fed = true;
    for (const auto& e : EVENTS) {
        const size_t at = app.find(std::string("case ARDUINO_EVENT_WIFI_") + e[0] + ":");
        const size_t end = at == std::string::npos ? at : app.find("break;", at);
        fed = fed && at != std::string::npos && count(app, e[1]) == 1 && app.find(e[1]) > at && app.find(e[1]) < end;
    }
    const size_t stop = app.find("case ARDUINO_EVENT_WIFI_STA_STOP:");
    const std::string stopCase = stop == std::string::npos ? "" : app.substr(stop, app.find("break;", stop) - stop);
    wired("F28", fed && count(app, "savewatch::With(") == 4 && count(stopCase, "STA stopped") == 1 && count(stopCase, "savewatch") == 0,
          "each of the four radio events reaches the attempt, once, from its own case; STA_STOP is only logged");
    wired("F38", count(wmh, "wm.setConnectRetries(joinfail::TRIES)") == 1 && count(wmh, "wm.setConnectTimeout(joinfail::TRY_SECONDS)") == 1 &&
                     count(wmh + app, "setConnectRetries(") == 1 && count(wmh + app, "setConnectTimeout(") == 1 &&
                     count(wmh + app, "setSaveConnectTimeout(") == 0 && count(wmh + app, "setCleanConnect(") == 0 && count(wmh + app, "_aggresiveReconn") == 0,
          "WiFiManager's tries and their length are the two numbers the limit is computed from");
    const Verdict none{ Why::None, 0 }, some{ Why::TimeLimit, R_NOT_SAID };
    wired("F44", setuptitle::PhoneMayCover(false, none) && !setuptitle::PhoneMayCover(true, none) && setuptitle::PhoneMayCover(true, some),
          "a phone that comes back while the unit is joining does not cover JOINING...; before a Save and after a verdict it may");
    wired("F45", count(wmh, "phoneMayCover = setuptitle::PhoneMayCover(saveSeen, v);") == 1 && count(wmh, "DrawPhoneConnectedScreen(") == 1 &&
                     count(wmh, "shownConnected = true;   \n                    if (phoneMayCover) {\n                        DrawPhoneConnectedScreen(") == 1,
          "the watcher asks before it draws Phone connected, and a phone that was not drawn still counts as seen");
    wired("F46", count(wmh, "savewatch::VerdictNow(millis(), ") == 1 && count(wmh, "VerdictNow(") == 1, "the watcher gives the attempt the clock");
    bool tries = true;
    for (int c = 0; c < 8; ++c) tries = tries && WillTry(c & 1, c & 2, c & 4) == ((c & 1) != 0 || c == 6);
    wired("F48", tries, "a Save is an attempt with a name, or with a password while a network is saved; an empty one never is");
    // An empty Save after a failed one: the callback touches nothing, so the message and its clock stay as they were.
    SaveAttempt kept;
    kept.Save(false, 0); kept.Started(); kept.Failed(15); kept.Failed(15);
    const Verdict said = kept.Now(9000);
    if (WillTry(false, false, true)) kept.Save(false, 20000);
    const Verdict still = kept.Now(20001);
    wired("F50", said.why == Why::RejectedTwice && still.why == said.why && still.reason == said.reason, "an empty Save after a failed one leaves its message up");
    wired("F49", count(wmh, "const bool tries = joinfail::WillTry(wm.server->arg(\"s\").c_str()[0] != 0, wm.server->arg(\"p\").c_str()[0] != 0,") == 1 &&
                     count(wmh, "wm.getWiFiSSID(true).length() != 0);") == 1 && count(wmh, "a.Save(") == 1 &&
                     count(wmh, "if (tries) savewatch::With([&](joinfail::SaveAttempt& a) { a.Save(stationOn, now); });") == 1,
          "the setup page's callback asks that before it starts the attempt");
    wired("F43", count(wmh, "if (s.failedSinceSave) PersistJoinFailure(v.reason);") == 1 && count(wmh, "PersistJoinFailure(") == 2,
          "the watcher stores a verdict and nothing else");
    wired("F53", !early && late && count(wmh, "savewatch::VerdictNow(millis(), (WiFi.getMode() & WIFI_MODE_STA) != 0, saveSeen)") == 1 &&
                     count(wmh, "\"the time limit\", \"the tries are over\" };") == 1,
          "the watcher asks whether the station is on every time, and says which of the three it was");
    wired("F54", count(app, "savewatch::VerdictNow(millis(), (WiFi.getMode() & WIFI_MODE_STA) != 0, saveSeen)") == 1 && count(wmh + app, "VerdictNow(") == 2,
          "main.cpp's own question after the portal carries the station too, and nobody else asks");
    wired("F29", count(wmh + app, "_asyncScan") == 0 && count(wmh + app, "_preloadwifiscan") == 0,
          "WiFiManager's asynchronous scans stay off: 'the station is on, so nothing old is waiting' rests on it");

    std::printf("  %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

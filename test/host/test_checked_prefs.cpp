// The settings page says when a setting was not stored (v21). The SHIPPING include/CheckedPrefs.h, on a made-up store with
// a limit (test/host/nvs_shim/nvs.h). Rows S1 to S8, and P1 to P11 for a latitude/longitude pair (putPair). Every text and
// every store is compared whole, never by a fragment of it.
//
// That the real store takes an unchanged value when it is full is NOT shown here: it is read on a board. Nor is what a
// board boots to with a longitude and no latitude (P6's store): AircraftManager is not built here; W9 of
// check_saved_wired.py pins the line that decides it.
#include <Arduino.h>

#include "CheckedPrefs.h"

#include <cstdio>
#include <string>

using checkedprefs::CheckedPrefs;
using checkedprefs::Pair;

static int failures = 0;
static void check(bool ok, const char* what)
{
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++failures;
}
static void same(const std::string& got, const std::string& want, const char* what)
{
    check(got == want, what);
    if (got != want) printf("      got  [%s]\n      want [%s]\n", got.c_str(), want.c_str());
}
static fakenvs::Store& Fresh(unsigned limit)
{
    fakenvs::The() = fakenvs::Store();
    fakenvs::The().limit = limit;
    TheSerial().said.clear();
    return fakenvs::The();
}
static std::string Says(const CheckedPrefs& p)
{
    char b[checkedprefs::SAVE_ANSWER];
    return checkedprefs::Refusal(p.Writes(), b, sizeof b) ? std::string(b) : std::string("(nothing)");
}
static std::string SaysPair(const CheckedPrefs& p)
{
    char b[checkedprefs::PAIR_ANSWER];
    return checkedprefs::RefusalOfPair(p.Writes(), "location", b, sizeof b) ? std::string(b) : std::string("(nothing)");
}
/// The whole store, key=value; in key order.
static std::string Kv()
{
    std::string out;
    for (std::map<std::string, std::string>::const_iterator i = fakenvs::The().kv.begin(); i != fakenvs::The().kv.end(); ++i)
        out += i->first + "=" + i->second + ";";
    return out;
}
/// A store holding a location, with room to spare.
static fakenvs::Store& OldPair()
{
    fakenvs::Store& s = Fresh(100);
    s.kv["latitude"] = "10.0001";
    s.kv["longitude"] = "-20.0002";
    return s;
}
static const char* const OLD = "latitude=10.0001;longitude=-20.0002;";
static const char* const T_UNCHANGED = "NOT SAVED: memory full. The location could not be stored.";
static const char* const T_KEPT = "NOT SAVED: memory full. The location could not be stored. The old location is kept.";
static const char* const T_CLEARED = "NOT SAVED: memory full. The location could not be stored, and the old one could not be put "
                                     "back. Set the location again.";
static const char* const T_MIXED = "NOT SAVED: memory full. Only the latitude was stored, so the location is now wrong. Set "
                                   "the location again.";
static std::string SaysOf(const CheckedPrefs& p, const char* what)
{
    char b[96];
    return checkedprefs::RefusalOf(p.Writes(), what, b, sizeof b) ? std::string(b) : std::string("(nothing)");
}

int main()
{
    {   // S1
        fakenvs::Store& s = Fresh(100);
        CheckedPrefs p;
        p.begin("config", false);
        const bool a = p.putString("tones", "true"), b = p.putString("trail", "false");
        p.end();
        check(a && b && p.Writes().tried == 2 && p.Writes().refused == 0 && s.kv["tones"] == "true",
              "S1 room for everything: both values are in the store and nothing is refused");
        same(Says(p), "(nothing)", "S1 ... and there is no refusal to show");
        same(SaysOf(p, "key"), "(nothing)", "S1 ... nor for a page that stores one thing");
    }
    {   // S2, with the core's own rule beside it
        fakenvs::Store& s = Fresh(100);
        CheckedPrefs p;
        p.begin("config", false);
        const bool ok = p.putString("watchlist", "");
        check(ok && p.Writes().refused == 0 && s.kv.count("watchlist") == 1, "S2 an empty value that was stored counts as stored");
        Preferences core;
        core.begin("config", false);
        check(core.putString("watchlist", "") == 0, "S2 CONTROL: the core's own return value for the same write is 0");
        p.end();
    }
    {   // S3
        fakenvs::Store& s = Fresh(100);
        s.kv["tones"] = "true"; s.kv["trail"] = "true"; s.kv["brightness"] = "40";
        s.limit = fakenvs::Used();
        CheckedPrefs p;
        p.begin("config", false);
        const bool a = p.putString("tones", "false"), b = p.putString("trail", "true"), c = p.putString("brightness", "40");
        p.end();
        check(!a && b && c && p.Writes().refused == 1 && p.Writes().noRoom == 1,
              "S3 a full store: the changed value is refused, the two unchanged ones are not");
        check(s.kv["tones"] == "true" && s.writes == 0, "S3 ... and the old value is still there");
        same(Says(p), "NOT SAVED: memory full. 1 setting could not be stored and keeps its old value. The rest is saved. "
                      "Reload the page to see what was kept.", "S3 ... and the page says so (text A)");
        same(TheSerial().said, "[POST] NOT stored: tones (0x1105)\n", "S3 ... and the log names the setting, never its value");
    }
    {   // S4
        fakenvs::Store& s = Fresh(100);
        s.kv["a"] = "1"; s.kv["b"] = "1"; s.kv["c"] = "1"; s.kv["d"] = "1";
        s.limit = fakenvs::Used();
        CheckedPrefs p;
        p.begin("config", false);
        p.putString("a", "2"); p.putString("b", "2"); p.putString("c", "2"); p.putString("d", "1");
        p.end();
        same(Says(p), "NOT SAVED: memory full. 3 settings could not be stored and keep their old values. The rest is saved. "
                      "Reload the page to see what was kept.", "S4 three refused (text B)");
    }
    {   // S5
        Fresh(100000);
        CheckedPrefs p;
        p.begin("config", false);
        p.putString("tones", "true");
        const bool ok = p.putString("watchlist", String(std::string(4000, 'x')));
        p.end();
        check(!ok && p.Writes().refused == 1 && p.Writes().noRoom == 0, "S5 a value that is too long is refused, with room to spare");
        same(Says(p), "NOT SAVED: 1 setting could not be stored and keeps its old value. The rest is saved. "
                      "Reload the page to see what was kept.", "S5 ... and the page does not blame the memory (text C)");
    }
    {   // S6
        fakenvs::Store& s = Fresh(100);
        s.opens = false;
        CheckedPrefs p;
        p.begin("config", false);
        const bool a = p.putString("tones", "true"), b = p.putString("trail", "true");
        p.end();
        check(!a && !b && p.Writes().refused == 2 && s.kv.empty(), "S6 a store that does not open stores nothing, and every write knows");
        same(Says(p), "NOT SAVED: Nothing was stored. Reload the page to see the old settings.", "S6 ... and the page says so (text D)");
    }
    {   // S6, full: nothing at all was stored, for want of room
        fakenvs::Store& s = Fresh(0);
        CheckedPrefs p;
        p.begin("config", false);
        p.putString("cloud-key-fac", "k");
        p.end();
        same(Says(p), "NOT SAVED: memory full. Nothing was stored. Reload the page to see the old settings.", "S6 ... text D for a full store");
        same(SaysOf(p, "key"), "NOT SAVED: memory full. The key could not be stored.", "S6 ... and the one-thing page names the thing");
        check(s.kv.empty(), "S6 ... and nothing is in the store");
    }
    {   // S7
        fakenvs::Store& s = Fresh(100);
        s.kv["tz-offset"] = "1";
        s.limit = fakenvs::Used();   // full: a removal needs no room
        CheckedPrefs p;
        p.begin("config", false);
        const bool there = p.remove("tz-offset"), absent = p.remove("never-set");
        check(there && s.kv.empty(), "S7 a removed key is gone, on a full store too");
        check(absent && p.Writes().refused == 0, "S7 a key that was never there is not a failure");
        s.kv["tz-offset"] = "1";
        s.eraseFails = true;
        const bool fails = p.remove("tz-offset");
        p.end();
        check(!fails && p.Writes().refused == 1 && p.Writes().noRoom == 0 && s.kv.size() == 1, "S7 a removal that fails is refused");
    }
    {   // S8
        fakenvs::Store& s = Fresh(100);
        s.kv["a"] = "1"; s.kv["b"] = "1";
        s.limit = fakenvs::Used();
        CheckedPrefs p;
        p.begin("config", false);
        p.putString("a", "1"); p.putString("b", "2"); p.putString("a-name-of-16-chr", "1");
        p.end();
        check(p.Writes().refused == 2 && p.Writes().noRoom == 1, "S8 one refused for want of room, one for its name");
        same(Says(p), "NOT SAVED: memory full. 2 settings could not be stored and keep their old values. The rest is saved. "
                      "Reload the page to see what was kept.", "S8 ... the memory is named");
    }
    // P1-P11: a latitude/longitude pair (putPair). The old pair is 10.0001 / -20.0002; the new one 30.0003 / -40.0004.
    const String LA("30.0003"), LO("-40.0004");
    {   // P1
        fakenvs::Store& s = OldPair();
        CheckedPrefs p;
        p.begin("config", false);
        const Pair got = p.putPair("latitude", &LA, "longitude", &LO);
        p.end();
        check(got == Pair::Stored && p.Writes().tried == 2 && p.Writes().refused == 0 && s.writes == 2,
              "P1 room for both: the pair is stored and nothing is refused");
        same(Kv(), "latitude=30.0003;longitude=-40.0004;", "P1 ... the store holds the new pair");
        same(SaysPair(p), "(nothing)", "P1 ... there is no refusal to show");
        same(TheSerial().said, "", "P1 ... and nothing is logged");
    }
    {   // P2
        fakenvs::Store& s = OldPair();
        s.refuseAt["latitude"].insert(1);
        CheckedPrefs p;
        p.begin("config", false);
        const Pair got = p.putPair("latitude", &LA, "longitude", &LO);
        p.end();
        check(got == Pair::Unchanged && s.writes == 0 && p.Writes().tried == 2 && p.Writes().refused == 2 &&
                  p.Writes().noRoom == 1,
              "P2 the latitude refused: the longitude is not tried, and both count as refused");
        same(Kv(), OLD, "P2 ... the store still holds the old pair");
        same(SaysPair(p), T_UNCHANGED, "P2 ... the page says the location was not stored");
        same(TheSerial().said, "[POST] NOT stored: latitude (0x1105)\n[POST] NOT stored: longitude (not tried: latitude was refused)\n",
             "P2 ... and the log names both keys, never a value");
    }
    {   // P3
        fakenvs::Store& s = OldPair();
        s.refuseAt["longitude"].insert(1);
        CheckedPrefs p;
        p.begin("config", false);
        const Pair got = p.putPair("latitude", &LA, "longitude", &LO);
        p.end();
        check(got == Pair::Kept && p.Writes().tried == 2 && p.Writes().refused == 2,
              "P3 the longitude refused: the old latitude is put back, and both count as refused");
        same(Kv(), OLD, "P3 ... the store holds the old pair, not a mixed one");
        same(SaysPair(p), T_KEPT, "P3 ... the page says the old location is kept");
        same(TheSerial().said, "[POST] NOT stored: longitude (0x1105)\n[POST] put back: latitude\n", "P3 ... and the log says so");
    }
    {   // P4, fe's exact case: the plain put-back is refused too, so the new latitude is removed to make room
        fakenvs::Store& s = OldPair();
        s.refuseAt["longitude"].insert(1);
        s.refuseAt["latitude"].insert(2);
        CheckedPrefs p;
        p.begin("config", false);
        const Pair got = p.putPair("latitude", &LA, "longitude", &LO);
        p.end();
        check(got == Pair::Kept && s.writes == 2 && p.Writes().tried == 2 && p.Writes().refused == 2,
              "P4 a full store: the new latitude is removed, then the old one put back");
        same(Kv(), OLD, "P4 ... the store holds the old pair");
        same(SaysPair(p), T_KEPT, "P4 ... the page says the old location is kept");
        same(TheSerial().said, "[POST] NOT stored: longitude (0x1105)\n[POST] put back: latitude\n", "P4 ... and the log says so");
    }
    {   // P5
        fakenvs::Store& s = Fresh(100);
        s.kv["longitude"] = "-20.0002";
        s.refuseAt["longitude"].insert(1);
        CheckedPrefs p;
        p.begin("config", false);
        const Pair got = p.putPair("latitude", &LA, "longitude", &LO);
        p.end();
        check(got == Pair::Kept && p.Writes().tried == 2 && p.Writes().refused == 2,
              "P5 no old latitude: the new one is removed again, and both count as refused");
        same(Kv(), "longitude=-20.0002;", "P5 ... the store is as it was");
        same(SaysPair(p), T_KEPT, "P5 ... the page says the old location is kept");
        same(TheSerial().said, "[POST] NOT stored: longitude (0x1105)\n[POST] put back: latitude\n", "P5 ... and the log says so");
    }
    {   // P6: the put-back refused after the remove. THE POWER-CUT STATE: a longitude and no latitude
        fakenvs::Store& s = OldPair();
        s.refuseAt["longitude"].insert(1);
        s.refuseAt["latitude"].insert(2);
        s.refuseAt["latitude"].insert(3);
        CheckedPrefs p;
        p.begin("config", false);
        const Pair got = p.putPair("latitude", &LA, "longitude", &LO);
        p.end();
        check(got == Pair::Cleared && p.Writes().tried == 2 && p.Writes().refused == 2,
              "P6 the old latitude cannot be put back after the remove: no latitude at all");
        same(Kv(), "longitude=-20.0002;", "P6 ... the store holds a longitude and no latitude (a board boots to the location prompt)");
        same(SaysPair(p), T_CLEARED, "P6 ... the page says to set the location again");
        same(TheSerial().said, "[POST] NOT stored: longitude (0x1105)\n[POST] put back refused: latitude removed\n",
             "P6 ... and the log says so");
    }
    {   // P7
        fakenvs::Store& s = OldPair();
        s.refuseAt["longitude"].insert(1);
        s.refuseAt["latitude"].insert(2);
        s.eraseFails = true;
        CheckedPrefs p;
        p.begin("config", false);
        const Pair got = p.putPair("latitude", &LA, "longitude", &LO);
        p.end();
        check(got == Pair::Mixed && p.Writes().tried == 2 && p.Writes().refused == 1,
              "P7 the new latitude cannot be removed: the pair is mixed, and the latitude counts as stored");
        same(Kv(), "latitude=30.0003;longitude=-20.0002;", "P7 ... the store holds the new latitude beside the old longitude");
        same(SaysPair(p), T_MIXED, "P7 ... the page says the location is now wrong");
        same(TheSerial().said, "[POST] NOT stored: longitude (0x1105)\n[POST] MIXED: latitude new, longitude old\n",
             "P7 ... and the log names the keys, never a value");
    }
    {   // P8: one box (the per-box rule), and a cleared box beside a set one
        {
            OldPair();
            CheckedPrefs p;
            p.begin("config", false);
            const Pair got = p.putPair("latitude", &LA, "longitude", nullptr);
            p.end();
            check(got == Pair::Stored && p.Writes().refused == 0, "P8a only the latitude: a plain write of it");
            same(Kv(), "latitude=30.0003;longitude=-20.0002;", "P8a ... the longitude keeps what it had");
        }
        {
            fakenvs::Store& s = OldPair();
            s.refuseAt["longitude"].insert(1);
            CheckedPrefs p;
            p.begin("config", false);
            const Pair got = p.putPair("latitude", nullptr, "longitude", &LO);
            p.end();
            check(got == Pair::Unchanged && p.Writes().tried == 1 && p.Writes().refused == 1,
                  "P8b only the longitude, refused: one refusal");
            same(Kv(), OLD, "P8b ... the store holds the old pair");
        }
        {
            OldPair();
            const String cleared("");
            CheckedPrefs p;
            p.begin("config", false);
            const Pair got = p.putPair("latitude", &cleared, "longitude", &LO);
            p.end();
            check(got == Pair::Stored && p.Writes().tried == 2 && p.Writes().refused == 0,
                  "P8c a cleared latitude beside a new longitude goes through the pair, and is stored");
            same(Kv(), "latitude=;longitude=-40.0004;", "P8c ... the store holds both");
        }
    }
    {   // P9: /save's answer on its real path, a pair and one more setting
        {
            fakenvs::Store& s = OldPair();
            s.kv["brightness"] = "40";
            s.refuseAt["longitude"].insert(1);
            s.refuseAt["latitude"].insert(2);
            s.eraseFails = true;
            CheckedPrefs p;
            p.begin("config", false);
            p.putPair("latitude", &LA, "longitude", &LO);
            p.putString("brightness", "60");
            p.end();
            same(Says(p), "NOT SAVED: memory full. 1 setting could not be stored and keeps its old value. The rest is saved. "
                          "Reload the page to see what was kept. A location is now wrong: its latitude could not be put back. "
                          "Set it again.", "P9 after a mixed pair, /save's answer says the location is now wrong");
        }
        {
            fakenvs::Store& s = OldPair();
            s.kv["brightness"] = "40";
            s.refuseAt["longitude"].insert(1);
            CheckedPrefs p;
            p.begin("config", false);
            p.putPair("latitude", &LA, "longitude", &LO);
            p.putString("brightness", "60");
            p.end();
            same(Says(p), "NOT SAVED: memory full. 2 settings could not be stored and keep their old values. The rest is saved. "
                          "Reload the page to see what was kept.", "P9 after a kept pair, no note: nothing is wrong");
        }
    }
    {   // P10: the latitude saved as it was, the longitude refused. Nothing to put back, and only the longitude was refused
        fakenvs::Store& s = OldPair();
        s.refuseAt["longitude"].insert(1);
        const String asItWas("10.0001");
        CheckedPrefs p;
        p.begin("config", false);
        const Pair got = p.putPair("latitude", &asItWas, "longitude", &LO);
        p.end();
        check(got == Pair::Kept && s.writes == 0 && p.Writes().tried == 2 && p.Writes().refused == 1 && p.Writes().kept == 1,
              "P10 an unchanged latitude beside a refused longitude: one refusal, nothing put back");
        same(Kv(), OLD, "P10 ... the store holds the old pair");
        same(SaysPair(p), T_KEPT, "P10 ... the page says the old location is kept");
        same(Says(p), "NOT SAVED: memory full. 1 setting could not be stored and keeps its old value. The rest is saved. "
                      "Reload the page to see what was kept.", "P10 ... /save's answer counts 1 setting, not 2");
        same(TheSerial().said, "[POST] NOT stored: longitude (0x1105)\n", "P10 ... and the log has no put-back line");
    }
    {   // P11, P10's mirror: the latitude refused, the longitude saved as it was. Only the latitude was refused. A second
        // setting is in the same save because on the pair alone both counts read "Nothing was stored"
        fakenvs::Store& s = OldPair();
        s.kv["brightness"] = "40";
        s.refuseAt["latitude"].insert(1);
        const String asItWas("-20.0002");
        CheckedPrefs p;
        p.begin("config", false);
        const Pair got = p.putPair("latitude", &LA, "longitude", &asItWas);
        p.putString("brightness", "60");
        p.end();
        check(got == Pair::Unchanged && s.writes == 1 && p.Writes().tried == 2 && p.Writes().refused == 1 &&
                  p.Writes().noRoom == 1,
              "P11 a refused latitude beside an unchanged longitude: one refusal");
        same(Kv(), "brightness=60;latitude=10.0001;longitude=-20.0002;", "P11 ... the store holds the old pair and the new brightness");
        same(SaysPair(p), T_UNCHANGED, "P11 ... the page says the location was not stored");
        same(Says(p), "NOT SAVED: memory full. 1 setting could not be stored and keeps its old value. The rest is saved. "
                      "Reload the page to see what was kept.", "P11 ... /save's answer counts 1 setting, not 2");
        same(TheSerial().said, "[POST] NOT stored: latitude (0x1105)\n", "P11 ... and the log has no not-tried line");
    }
    printf("checked prefs: %d failures\n", failures);
    return failures ? 1 : 0;
}

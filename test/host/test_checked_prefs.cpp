// The settings page says when a setting was not stored (v21). The SHIPPING include/CheckedPrefs.h, on a made-up store with
// a limit (test/host/nvs_shim/nvs.h). Rows S1 to S8. Every text is compared whole, never by a fragment of it.
//
// That the real store takes an unchanged value when it is full is NOT shown here: it is read on a board.
#include <Arduino.h>

#include "CheckedPrefs.h"

#include <cstdio>
#include <string>

using checkedprefs::CheckedPrefs;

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
    char b[176];
    return checkedprefs::Refusal(p.Writes(), b, sizeof b) ? std::string(b) : std::string("(nothing)");
}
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
    printf("checked prefs: %d failures\n", failures);
    return failures ? 1 : 0;
}

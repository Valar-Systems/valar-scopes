// The owner's collection survives (src/Logbook.cpp, the shipping file): a saved book is read as it always was, and one that
// could not be read, or for which there is no memory, is never replaced by a short one.
//
// WHY. A failed read and an empty book used to give the same answer, "", and the next new entry was saved, alone, over the good one. A
// store's text also grew in a String, which drops what it has no memory for and carries on.
#include <Arduino.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <memory>
#include <string>

#include "Logbook.h"

FakeSerial Serial;
static unsigned long gMs = 1000;
unsigned long millis() { return gMs; }
static int checks = 0, failures = 0;
static void check(const char* row, bool ok, const char* what) { ++checks; if (!ok) { ++failures; printf("  FAIL %s %s\n", row, what); } }

using fakebook::Store;
using fakebook::The;
using fakebook::Value;
static const char* const STORES[] = {"types", "operators", "countries", "airports"};
static const char* const ALL[] = {"types", "operators", "countries", "airports", "contacts", "rec-high", "rec-fast", "rec-near"};

static Store book(const char* t, const char* o, const char* c, const char* a, PreferenceType type = PT_BLOB)
{
    Store s;
    const char* const v[] = {t, o, c, a};
    for (int i = 0; i < 4; ++i) if (*v[i]) s[STORES[i]] = Value{type, v[i]};
    return s;
}
static Store good()
{
    Store s = book("A320|20000|5|20001\nB738|19999|2|0\nC172|20100|9|0", "DELTA|20000|0\nUNITED|19000|20002", "Canada|20000|20001\nFrance|20005|0", "KPDX|20000|0\nKSEA|19990|20001");
    s["contacts"] = Value{PT_U32, "4321"};
    s["rec-high"] = Value{PT_STR, "UAL1|41000.0|20000"};
    s["rec-fast"] = Value{PT_STR, "DAL22|601.5|20001"};
    s["rec-near"] = Value{PT_STR, "N123AB|0.4|20002"};
    return s;
}
static void healthy() { The().beginFails = The().neverSaved = false; The().unreadable.clear(); The().hidden.clear(); The().refuseFrom = The().refuseCount = The().asked = 0; The().lastRefused = false; }
static void sightings(Logbook& l) { l.NoteType("ZZ99"); l.NoteOperator("ZZ AIR"); l.NoteCountry("Zambia"); l.NoteAirport("ZZZZ"); l.NoteContact(); }
static std::string json()
{
    Logbook::JsonStream s;
    std::string out;
    uint8_t b[64];
    for (size_t n; (n = s.Read(b, sizeof b)) != 0;) out.append((const char*)b, n);
    return out;
}
static bool holds(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }
// Load a book, make one change so that it is saved, and give back what is saved.
static Store loadedAndSaved(const Store& s)
{
    The().kv = s;
    Logbook l;
    l.Begin();
    l.NoteContact();
    l.PersistNow();
    return The().kv;
}
static std::string shown(const std::string& s)   // plain text only: a name may hold any byte
{
    std::string out;
    for (unsigned char c : s) { char b[8]; snprintf(b, sizeof b, c >= ' ' && c < 127 ? "%c" : "\\x%02x", c); out += b; }
    return out;
}
static bool stores(const Store& s, const char* t, const char* o, const char* c, const char* a)
{
    const Store want = book(t, o, c, a);
    for (const char* k : STORES) {
        const bool has = s.count(k) != 0;
        if (has != (want.count(k) != 0) || (has && !(s.at(k) == want.at(k)))) { printf("    %s = \"%s\"\n", k, has ? shown(s.at(k).bytes).c_str() : "(none)"); return false; }
    }
    return true;
}
// Every record of the old store is still there, byte for byte, and nothing but `extra` was added.
static bool whole(const std::string& now, const std::string& was, const std::string& extra)
{
    return now == was || now == was + "\n" + extra;
}
static bool keptWhole(const Store& now, const Store& was)
{
    static const char* const EXTRA[] = {"ZZ99|20444|1|0", "ZZ AIR|20444|0", "Zambia|20444|0", "ZZZZ|20444|0"};
    for (int i = 0; i < 4; ++i)
        if (now.count(STORES[i]) == 0 || !whole(now.at(STORES[i]).bytes, was.at(STORES[i]).bytes, EXTRA[i])) return false;
    for (int i = 5; i < 8; ++i) if (now.count(ALL[i]) == 0 || !(now.at(ALL[i]) == was.at(ALL[i]))) return false;
    return now.count("contacts") != 0 && std::stoul(now.at("contacts").bytes) >= 4321;
}

int main()
{
    printf("Logbook\n");

    // ---- a saved book is read, and saved again, as it always was ------------------------------------------------------
    Store want = good(), got = loadedAndSaved(good());
    want["contacts"].bytes = "4322";
    check("L1", got == want, "a book in today's form is saved again byte for byte");
    got = loadedAndSaved(book("A320|20000|5\nB738|19999|65535", "DELTA|20000\nUNITED|1", "Canada|7", "KSEA|7", PT_STR));
    check("L2", stores(got, "A320|20000|5|0\nB738|19999|65535|0", "DELTA|20000|0\nUNITED|1|0", "Canada|7|0", "KSEA|7|0"), "the older text form is read, nothing claimed, and rewritten as a blob");
    got = loadedAndSaved(book("A320\nB738", "DELTA", "Canada", "KSEA", PT_STR));
    check("L3", stores(got, "A320|0|1|0\nB738|0|1|0", "DELTA|0|0", "Canada|0|0", "KSEA|0|0"), "the first form, names only, is read");
    got = loadedAndSaved(book("A1||\nA2|12abc|7x|9z\nA3|70000|70000|70000\nA4|-1|-2|-3\n\nA6|1|0|0\nA7|1|2|3|4\n|1|1|1\n", "O2||5\nO3|x|y\n", "|\nC1|1|1", ""));
    check("L4", stores(got, "A1|0|1|0\nA2|12|7|9\nA3|4464|4464|4464\nA4|65535|65534|65533\nA6|1|1|0\nA7|1|2|3", "O2|0|5\nO3|0|0", "C1|1|1", ""), "a badly formed record is read as String::toInt() read it");
    got = loadedAndSaved(book("zulu|1|1|0\nA|1|1|0\n\xc3\x84|1|1|0\na|1|1|0\n\xff|1|1|0\nAB|1|1|0", "SMITH, CO-OWNER|20|0\nSMITH|30|40\n  PAD , X|3|3", "", ""));
    check("L5", stores(got, "A|1|1|0\nAB|1|1|0\na|1|1|0\nzulu|1|1|0\n\xc3\x84|1|1|0\n\xff|1|1|0", "PAD|3|3\nSMITH|20|40", "", ""), "the order is by unsigned bytes, and a co-owner's spelling is folded with its earliest dates");

    The().kv = good();
    { Logbook l; l.Begin(); sightings(l); l.ClaimType("B738"); l.PersistNow(); }
    want = good();
    want["types"].bytes = "A320|20000|5|20001\nB738|19999|2|20444\nC172|20100|9|0\nZZ99|20444|1|0";
    want["operators"].bytes += "\nZZ AIR|20444|0"; want["countries"].bytes += "\nZambia|20444|0"; want["airports"].bytes += "\nZZZZ|20444|0"; want["contacts"].bytes = "4322";
    check("L6", The().kv == want, "CONTROL: with nothing wrong, a new sighting and a claim are saved");
    The().kv = good();
    check("L7", json() == "{\"v\":4,\"types\":[{\"code\":\"A320\",\"first\":\"2024-10-04\",\"count\":5,\"claimed\":true,\"claimedOn\":\"2024-10-05\"},{\"code\":\"B738\",\"first\":\"2024-10-03\",\"count\":2,\"claimed\":false,\"claimedOn\":\"\"},{\"code\":\"C172\",\"first\":\"2025-01-12\",\"count\":9,\"claimed\":false,\"claimedOn\":\"\"}],\"airlines\":[{\"name\":\"DELTA\",\"first\":\"2024-10-04\",\"claimed\":false,\"claimedOn\":\"\"},{\"name\":\"UNITED\",\"first\":\"2022-01-08\",\"claimed\":true,\"claimedOn\":\"2024-10-06\"}],\"countries\":[{\"name\":\"Canada\",\"first\":\"2024-10-04\",\"claimed\":true,\"claimedOn\":\"2024-10-05\"},{\"name\":\"France\",\"first\":\"2024-10-09\",\"claimed\":false,\"claimedOn\":\"\"}],\"airports\":[{\"code\":\"KPDX\",\"first\":\"2024-10-04\",\"claimed\":false,\"claimedOn\":\"\"},{\"code\":\"KSEA\",\"first\":\"2024-09-24\",\"claimed\":true,\"claimedOn\":\"2024-10-05\"}],\"records\":{\"high\":{\"callsign\":\"UAL1\",\"value\":41000.0,\"unit\":\"ft\",\"date\":\"2024-10-04\"},\"fast\":{\"callsign\":\"DAL22\",\"value\":601.5,\"unit\":\"kt\",\"date\":\"2024-10-05\"},\"near\":{\"callsign\":\"N123AB\",\"value\":0.4,\"unit\":\"km\",\"date\":\"2024-10-06\"}},\"contacts\":4321,\"counts\":{\"types\":3,\"airlines\":2,\"countries\":2,\"airports\":2},\"claimed\":{\"types\":1,\"airlines\":1,\"countries\":1,\"airports\":1}}",
          "the Collection page's document is the same, to the byte");

    // ---- a part that could not be read keeps its saved bytes ----------------------------------------------------------
    // Each key in turn cannot be read, for good: sightings come in, the book is saved, and that key is as it was. Twice: its
    // bytes do not come, and its very lookup fails, which Preferences reports as "no such key".
    bool kept = true, told = true, others = true;
    for (const bool lookup : {false, true}) for (const char* k : ALL) {
        healthy(); The().kv = good(); (lookup ? The().hidden : The().unreadable) = k;
        { Logbook l; l.Begin(); sightings(l); l.NoteBest("NEW1", 99000, 999, 0.1f); l.PersistNow(); gMs += 11000; l.MaybePersist(); sightings(l); l.PersistNow();
          if (std::string(k) != "contacts") told = told && holds(json(), "\"partial\":true"); }
        if (The().kv.count(k) == 0 || !(The().kv.at(k) == good().at(k))) { kept = false; printf("    %s changed\n", k); }
        for (int i = 0; i < 4; ++i) if (std::string(STORES[i]) != k) others = others && The().kv.at(STORES[i]).bytes.size() > good().at(STORES[i]).bytes.size();
    }
    check("L8", kept, "a part that can't be read but is still stored is never written over (this store never erases one; NVS does, on a wrong checksum)");
    check("L9", others, "CONTROL: the parts that were read are still saved");
    check("L10", told, "the Collection page's document says that part of the book is missing");
    healthy(); The().kv = book("A320|20000|5", "DELTA|20000", "Canada|7", "KSEA|7", PT_STR); The().unreadable = "*";
    { Logbook l; l.Begin(); sightings(l); l.PersistNow(); }
    kept = true;
    for (const char* k : STORES) kept = kept && The().kv.at(k) == book("A320|20000|5", "DELTA|20000", "Canada|7", "KSEA|7", PT_STR).at(k);
    check("L11", kept, "nor is one in the older text form");

    // The namespace does not open at the start, and then it does: the book comes back by itself, with what is seen from then on.
    healthy(); The().kv = good(); The().beginFails = true;
    { Logbook l; l.Begin(); The().beginFails = false; sightings(l); l.PersistNow();
      check("L12", The().kv == good() && l.TypeCount() == 0, "a book that was not opened is not written");
      gMs += 9000; l.MaybePersist(); const size_t early = l.TypeCount(); gMs += 2000; l.MaybePersist();
      sightings(l); l.PersistNow();
      check("L13", early == 0 && l.TypeCount() == 4 && l.Contacts() == 4322 && keptWhole(The().kv, good()) && The().kv != good(), "it is read again after 10 s, and is whole"); }

    // A retry reads only what is missing: what was seen in the meantime stays, and no claim is counted twice.
    healthy(); The().kv = good(); The().unreadable = "airports";
    { Logbook l; l.Begin(); sightings(l); The().unreadable.clear(); gMs += 11000; l.MaybePersist();
      check("L16", l.TypeCount() == 4 && l.ClaimedTypeCount() == 1 && l.OperatorCount() == 3 && l.ClaimedOperatorCount() == 1 && l.CountryCount() == 3 && l.ClaimedCountryCount() == 1 && l.AirportCount() == 2 && l.ClaimedAirportCount() == 1,
            "a retry reads the missing part and no other"); }
    // The page's document: a board that never saved a book has an empty one; a book that does not open is a part missing.
    healthy(); The().kv.clear(); The().neverSaved = true;
    const std::string fresh = json();
    healthy(); The().kv = good(); The().beginFails = true;
    check("L17", !holds(fresh, "partial") && holds(json(), "\"partial\":true"), "a new board's page is empty, one that cannot open its book says so");

    // ---- memory -------------------------------------------------------------------------------------------------------
    healthy(); The().notPsram = 0; The().kv = good();
    { Logbook l; l.Begin(); sightings(l); l.PersistNow(); }
    const long requests = The().asked;
    check("L14", requests >= 20 && The().notPsram == 0, "the book asks for PSRAM, every time");
    // Refuse one request, two in a row, or all of them, from the 1st, the 2nd, .. the last.
    long runs = 0, restarts = 0, bad = 0;
    for (const long count : {1L, 2L, 1000000L})
        for (long from = 1; from <= requests; ++from) {
            healthy(); The().kv = good(); The().refuseFrom = from; The().refuseCount = count;
            try { Logbook l; l.Begin(); sightings(l); l.PersistNow(); } catch (const Restarted&) { ++restarts; }
            ++runs;
            if (!keptWhole(The().kv, good())) { if (++bad == 1) printf("    first: %ld refused from request %ld\n", count, from); }
        }
    printf("  memory refused: %ld runs, %ld ended in a restart, %ld damaged the book\n", runs, restarts, bad);
    check("L15", runs >= 60 && restarts > 0 && bad == 0, "no refused request damages the saved book");

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

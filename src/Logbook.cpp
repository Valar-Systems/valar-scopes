#include "Logbook.h"

#include <nvs.h>

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>

#include <esp_heap_caps.h>

namespace {

constexpr char SEP = '\n';   // record separator: newline, so airline names may contain commas/spaces
constexpr char FIELD = '|';  // field separator inside one record (never appears in codes/names we store)

// Split one blob record "A|B|C" into up to n fields. Returns how many were found.
int splitFields(const String& rec, String* out, int n)
{
    int field = 0, start = 0;
    for (int i = 0; i <= (int)rec.length() && field < n; ++i) {
        if (i == (int)rec.length() || rec[i] == FIELD) {
            out[field++] = rec.substring(start, i);
            start = i + 1;
        }
    }
    return field;
}

// A plain block, PSRAM first. Empty when no memory can be had: every caller must ask.
struct FreeBlock { void operator()(char* p) const { heap_caps_free(p); } };
typedef std::unique_ptr<char, FreeBlock> Block;
Block newBlock(size_t n)
{
    char* p = static_cast<char*>(heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (p == nullptr) p = static_cast<char*>(heap_caps_malloc(n, MALLOC_CAP_8BIT));
    return Block(p);
}

// Preferences says "no such key" for every failure of a lookup, a storage error included. This asks the storage itself, and is
// true only when its answer is that the key is not there.
bool provenAbsent(const char* key)
{
    nvs_handle_t h;
    esp_err_t e = nvs_open("logbook", NVS_READONLY, &h); // "not found" here: no book was ever saved, so no key either
    if (e == ESP_OK) {
        e = nvs_find_key(h, key, nullptr);
        nvs_close(h);
    }
    return e == ESP_ERR_NVS_NOT_FOUND;
}

constexpr size_t MAX_NVS_TEXT = 4000; // the longest string NVS stores, its NUL included

// Read one saved value as text. v3 writes the stores as NVS BLOBs; v2 wrote STRINGs, so fall back on the string when the key
// still carries the legacy type (the first persist after an OTA rewrites it as a blob). getType() first, because calling
// getBytesLength() on a string-typed key logs an NVS_TYPE_MISMATCH error.
//
// "NOT THERE" AND "COULD NOT BE READ" ARE DIFFERENT ANSWERS. Both used to come back as an empty text, and the next new entry
// was then saved, alone, over the good book. False means its bytes were not read, or it is not known whether it is there; true with no text means not there.
bool readText(Preferences& p, const char* key, Block& out)
{
    out.reset();
    const PreferenceType type = p.getType(key);
    if (type == PT_INVALID)
        return provenAbsent(key);
    const size_t n = type == PT_BLOB ? p.getBytesLength(key) : MAX_NVS_TEXT;
    if (n == 0)
        return false; // a blob of no bytes is never written
    Block b = newBlock(n + 1);
    if (!b)
        return false;
    if (type == PT_BLOB) {
        if (p.getBytes(key, b.get(), n) != n)
            return false;
        b.get()[n] = '\0';
    } else if (p.getString(key, b.get(), n) == 0) {
        return false;
    }
    out = std::move(b);
    return true;
}

// Split one record in place into up to n fields; what follows the nth is ignored. Unused fields read as "". No String, so
// no field can go missing for want of memory. atol() on a field is String::toInt().
int splitInPlace(char* rec, const char** f, int n)
{
    for (int i = 0; i < n; ++i) f[i] = "";
    int found = 0;
    for (char* p = rec; found < n; ) {
        char* bar = strchr(p, FIELD);
        f[found++] = p;
        if (bar == nullptr) break;
        *bar = '\0';
        p = bar + 1;
    }
    return found;
}

// Walk a text's non-empty records in place.
template <typename Fn>
void forEachLine(char* text, Fn fn)
{
    while (text != nullptr) {
        char* end = strchr(text, SEP);
        if (end != nullptr) *end = '\0';
        if (*text != '\0') fn(text);
        text = end != nullptr ? end + 1 : nullptr;
    }
}

} // namespace

namespace {

// yyyy-mm-dd from days-since-epoch; "" for the 0 "unknown" sentinel.
String dayToIso(uint16_t day)
{
    if (day == 0)
        return "";
    const time_t t = (time_t)day * 86400;
    struct tm tmv;
    gmtime_r(&t, &tmv);
    char buf[11];
    snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tmv.tm_year + 1900, tmv.tm_mon + 1, tmv.tm_mday);
    return String(buf);
}

String jsonEscape(const String& s)
{
    String out;
    out.reserve(s.length() + 4);
    for (size_t i = 0; i < s.length(); ++i) {
        const char c = s[i];
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if ((uint8_t)c >= 0x20) out += c; // drop control chars
    }
    return out;
}

} // namespace

uint16_t Logbook::TodayEpochDay()
{
    const time_t utc = time(nullptr);
    if (utc < 1600000000)
        return 0; // NTP hasn't set the clock; "unknown"
    return (uint16_t)(utc / 86400);
}

void Logbook::Begin()
{
    if (started)
        return;
    started = true;

    loadMissing();
    lastPersist = millis();
    reportCapacity();
}

bool Logbook::loadTypes()
{
    Block text;
    if (!readText(prefs, "types", text))
        return false;
    forEachLine(text.get(), [this](char* rec) {
        const char* f[4];
        const int n = splitInPlace(rec, f, 4);
        TypeStat st;
        st.firstDay = n >= 2 ? (uint16_t)atol(f[1]) : 0;
        st.count = n >= 3 ? (uint16_t)atol(f[2]) : 1;
        st.claimDay = n >= 4 ? (uint16_t)atol(f[3]) : 0;
        if (st.count == 0) st.count = 1;
        if (*f[0] == '\0') return;
        types[Key(f[0])] = st;
        if (st.claimDay != 0) ++claimedTypes;
    });
    return true;
}

bool Logbook::loadSeen(const char* key, Shelf<SeenStat>& into, uint16_t& claimedCount)
{
    Block text;
    if (!readText(prefs, key, text))
        return false;
    forEachLine(text.get(), [&](char* rec) {
        const char* f[3];
        const int n = splitInPlace(rec, f, 3);
        if (*f[0] == '\0') return;
        SeenStat st;
        st.firstDay = n >= 2 ? (uint16_t)atol(f[1]) : 0;
        st.claimDay = n >= 3 ? (uint16_t)atol(f[2]) : 0;
        into[Key(f[0])] = st;
        if (st.claimDay != 0) ++claimedCount;
    });
    return true;
}

bool Logbook::loadTotals()
{
    // getUInt() answers a failed read with the default it was given, so two defaults that disagree show the failure.
    const uint32_t n = prefs.getUInt("contacts", 0);
    if (n == 0 && prefs.getUInt("contacts", 1) != 0 && !provenAbsent("contacts"))
        return false;
    Record high, fast, near;
    if (!loadRecord(prefs, "rec-high", high) || !loadRecord(prefs, "rec-fast", fast) || !loadRecord(prefs, "rec-near", near))
        return false;
    contacts = n;
    recHigh = std::move(high);
    recFast = std::move(fast);
    recNear = std::move(near);
    return true;
}

// Read every part that is not in memory yet. At Begin() that is all of them.
//
// Every store parses SHORT records without complaint, which is what makes the v3 -> v4 upgrade a non-event: a record with no
// claim field yields claimDay 0 = unclaimed. That is simultaneously the migration and the deliberate reset of every existing
// score.
//   types:     v4 "CODE|firstDay|count|claimDay", v2 "CODE|firstDay|count", v1 "CODE"
//   operators: v4 "NAME|firstDay|claimDay",       v2 "NAME|firstDay",       v1 "NAME"
//   countries/airports: v4 "NAME|firstDay|claimDay", earlier the bare name
void Logbook::loadMissing()
{
    lastLoadTry = millis();
    // Opening read-write creates the namespace if it's missing (first ever run), so the later reads don't log NOT_FOUND.
    if (prefs.begin("logbook", false)) {
        const auto take = [this](uint8_t part, bool ok) { if (ok) loadedParts |= part; };
        if (!has(StTypes)) take(1u << StTypes, loadTypes());
        if (!has(StOperators)) {
            take(1u << StOperators, loadSeen("operators", operators, claimedOperators));
            // BEFORE the summary line, so what it prints is the book as it now stands rather than a count that is already
            // stale by one statement. Idempotent: it leaves no comma keys behind, so every later boot folds zero and says
            // nothing.
            const uint16_t foldedOps = foldCommaVariants();
            if (foldedOps)
                Serial.printf("[logbook] folded %u co-owner spelling(s); operators now %u\n",
                              (unsigned)foldedOps, (unsigned)operators.size());
        }
        if (!has(StCountries)) take(1u << StCountries, loadSeen("countries", countries, claimedCountries));
        if (!has(StAirports)) take(1u << StAirports, loadSeen("airports", airports, claimedAirports));
        if (!has(StCount)) take(1u << StCount, loadTotals());
        prefs.end();
    }
    Serial.printf("[logbook] loaded %u types (%u claimed), %u airlines (%u), %u countries (%u), %u contacts\n",
                  (unsigned)types.size(), (unsigned)claimedTypes,
                  (unsigned)operators.size(), (unsigned)claimedOperators,
                  (unsigned)countries.size(), (unsigned)claimedCountries,
                  (unsigned)contacts);
    if (loadedParts != ALL_PARTS)
        Serial.printf("[logbook] NOT ALL OF THE SAVED BOOK COULD BE READ (parts 0x%02x of 0x%02x). What is missing is left "
                      "as it is saved, takes nothing new, and is read again\n", (unsigned)loadedParts, (unsigned)ALL_PARTS);
}

// How much room this board actually has, checked against what the caps want.
//
// The NVS size is a per-env partition table, not a property of the code, and the
// shipping radar SKUs differ by 4x: blipscope-s3-128 (and, since 2026-12-22,
// blipscope-pro-s3-21) gets 84 KB / 2646 entries (partitions-s3-16mb-bignvs.csv),
// while blipscope-s3-146 takes the stock default_16MB.csv and gets 20 KB / 630 -- the same 20 KB that
// CSV's own header documents as unable to hold this application. The caps in
// Logbook.h were sized for the big table and say so; nothing in the source can
// see which table a board actually booted with.
//
// So the fit is checked here, against the running partition, on every boot --
// not at the moment a write finally fails ten minutes into a customer's evening.
// Reading the artifact rather than the config is the standing practice in
// CLAUDE.md, and a per-env partition table is exactly the asymmetry it is about.
void Logbook::reportCapacity()
{
    nvs_stats_t st{};
    if (nvs_get_stats(nullptr, &st) != ESP_OK) {
        Serial.println("[logbook] NVS stats unavailable -- capacity UNCHECKED");
        return;
    }

    // Measured on the bench s3-128, 2026-07-31, by reading the partition back off
    // the board and parsing it: config 149 + nvs.net80211 97 + phy 66 + wifi-fast
    // 4 = 316 entries are spoken for before the logbook stores a single aircraft.
    // NVS also permanently reserves one page for garbage collection and can never
    // spend it.
    constexpr size_t kNonLogbookEntries = 316;
    constexpr size_t kGcReservedEntries = 126; // one 4 KB page
    // A blob's payload costs one 32-byte entry per 32 bytes. The four stores are
    // the only part of this that scales with the sky a device is pointed at.
    constexpr size_t kStoresWorstCase = (MAX_BLOB_TOTAL + 31) / 32;

    const size_t overhead = kNonLogbookEntries + kGcReservedEntries;
    const size_t budget = st.total_entries > overhead ? st.total_entries - overhead : 0;

    /* -----------------------------------------------------------------------
     * DID THIS EDITION BOOT ON THE PARTITION TABLE IT WAS BUILT FOR?
     *
     * The table is a per-env setting, so two editions for the SAME board can
     * disagree: blipscope-s3-128 uses partitions-s3-16mb-bignvs.csv (84 KB NVS)
     * while every *-s3-146 env takes the stock default_16MB.csv (20 KB). Today
     * that is survivable because no other edition has an s3-128 env -- but the
     * day someone adds `missileer-s3-128` with the stock table, the NVS
     * PARTITION MOVES. Everything in it becomes unreachable at once: the
     * logbook, the location, the WiFi credentials, and the enrolled device key.
     *
     * It would present as "my Blipscope forgot everything", pointing at the
     * feature the customer last touched and never at a line in an .ini. That is
     * the worst possible shape for a fault, so it is checked at boot on the
     * RUNNING partition rather than left to be discovered.
     *
     * Guarded on the total, not the offset: nvs_get_stats() reports what the
     * running table actually granted, which is the artifact. A build flag
     * asserting what the ini INTENDED would restate the thing that is wrong.
     * -------------------------------------------------------------------- */
#ifdef BLIPSCOPE_EXPECT_BIG_NVS
    constexpr size_t kExpectedMinEntries = 2000; // bignvs grants ~2646
#else
    constexpr size_t kExpectedMinEntries = 400;  // stock default_16MB grants ~630
#endif
    if (st.total_entries < kExpectedMinEntries) {
        Serial.printf(
            "[logbook] *** WRONG PARTITION TABLE *** this build expects at least %u NVS entries "
            "and the running partition has %u. The board booted a table this edition was not "
            "built for -- check board_build.partitions for this env in platformio.ini. Stored "
            "data (logbook, location, WiFi, device key) may be unreachable rather than lost.\n",
            (unsigned)kExpectedMinEntries, (unsigned)st.total_entries);
    }

    // "ceilings" and not "caps" on purpose: this is MAX_BLOB_TOTAL, the most the
    // four stores can occupy, which is a slightly larger number than the count caps
    // actually need (they need ~1277 of these 1375). The ceiling is the right
    // number for a capacity check -- it is the bound that cannot be exceeded -- but
    // calling it "caps" would put two different figures under one name, and the
    // next person would reconcile them against Logbook.h and find a discrepancy
    // that isn't one.
    Serial.printf("[logbook] NVS %u/%u entries used (%u free); logbook budget ~%u, ceilings need %u\n",
                  (unsigned)st.used_entries, (unsigned)st.total_entries,
                  (unsigned)st.free_entries, (unsigned)budget, (unsigned)kStoresWorstCase);

    // Everything here is counted in ENTRIES, never bytes. An entry is 32 B but a
    // 4 KB page only holds 126 of them (the rest is page header and state bitmap),
    // so entries*32 renders a 20 KB partition as "19 KB" and invites an argument
    // about which number is wrong. Entries are what NVS actually rations.
    if (kStoresWorstCase > budget)
        Serial.printf("[logbook] WARNING: this partition cannot hold a full logbook. %u total entries "
                      "leaves ~%u for stores; the ceilings need %u. Writes will start failing with "
                      "NOT_ENOUGH_SPACE once the sky fills them -- see partitions-s3-16mb-bignvs.csv.\n",
                      (unsigned)st.total_entries, (unsigned)budget, (unsigned)kStoresWorstCase);
}

bool Logbook::loadRecord(Preferences& p, const char* key, Record& out)
{
    Block text;
    if (!readText(p, key, text))
        return false;
    if (!text)
        return true;
    const char* f[3];
    if (splitInPlace(text.get(), f, 3) == 3 && *f[0] != '\0') {
        out.callsign = f[0];
        if (out.callsign.length() != strlen(f[0]))
            return false; // the String could not be had
        out.value = (float)atof(f[1]);
        out.day = (uint16_t)atol(f[2]);
        out.set = true;
    }
    return true;
}

bool Logbook::saveRecord(const char* key, const Record& r)
{
    if (!r.set)
        return true;
    char value[56];
    dtostrf(r.value, 3, 1, value); // String(value, 1), without its own allocation
    const size_t n = r.callsign.length() + strlen(value) + 10;
    Block text = newBlock(n);
    if (!text)
        return false;
    snprintf(text.get(), n, "%s%c%s%c%u", r.callsign.c_str(), FIELD, value, FIELD, (unsigned)r.day);
    return prefs.putString(key, text.get()) != 0;
}

// ---- capacity ---------------------------------------------------------------
// A full store used to be a cliff, and a silent one. Note*() refused to insert,
// so the entry was ABSENT -- and absent read as "unclaimed" to the badge
// predicate but as "reject" to Claim*(). The owner got a gold NEW ring on an
// aircraft that could never be claimed, on every contact of every new type,
// forever. IsTypeClaimable() removed the lie by asking one question instead of
// two; noteFull() made the cause visible instead of leaving it to be inferred
// from a store size that happens to equal its cap.
//
// Both of those were repairs to the SYMPTOM. The cause was that the caps were
// reachable at all: 220/220 types, 120/120 airlines, 300/300 airports after ONE
// WEEK under a GA-heavy sky (bench, 2026-08-08). v5 raises them against a
// measured budget AND makes the boundary a slope instead of a cliff -- a full
// store now forgets its least valuable unclaimed entry rather than refusing to
// grow.
//
// So this warning now means something much narrower than it used to, and it is
// worth being precise about it: reaching it means every single entry in the
// store is CLAIMED. That is not a storage failure, it is a customer who has
// collected everything, and refusing is the only honest answer -- the
// alternative is deleting a trophy to make room for a duplicate of one.
void Logbook::noteFull(Store s, const char* what, size_t cap)
{
    if (rejected[s] < 0xFFFF) ++rejected[s];
    if (!warnedFull[s]) {
        warnedFull[s] = true;
        Serial.printf("[logbook] AT CAPACITY: %s full at %u and EVERY entry is claimed, so "
                      "nothing can be evicted. First-time entries are no longer recorded.\n",
                      what, (unsigned)cap);
    }
}

// ---- eviction ---------------------------------------------------------------
// The rule, and it is the whole design: A CLAIM IS NEVER EVICTABLE.
//
// The two things in the book are not equivalent. "Seen" is produced by the sky
// and costs the owner nothing; a claim is the one thing they did on purpose, by
// noticing an aircraft and tapping it. Evicting a claim to make room for
// something a feed happened to mention would spend the only irreplaceable half
// of the record to store the replaceable half. So eviction only ever considers
// unclaimed entries, and when there are none it refuses (see noteFull above).
//
// Among unclaimed entries, "least valuable" is deliberately not "oldest". Oldest
// alone would evict the rarity you saw once in March to make room for the
// fiftieth Cessna of the afternoon, which inverts what a lifelist is for. For
// types the ordering is count first: seen-once beats seen-often, and firstDay
// breaks the tie toward forgetting the more recent one (an old single sighting
// is more interesting than a new one). The seen-only stores carry no count, so
// they fall back to oldest-first.
bool Logbook::evictOneType()
{
    auto victim = types.end();
    for (auto it = types.begin(); it != types.end(); ++it) {
        if (it->second.claimDay != 0)
            continue; // claimed: not a candidate, ever
        if (victim == types.end() ||
            it->second.count > victim->second.count ||
            (it->second.count == victim->second.count &&
             it->second.firstDay > victim->second.firstDay))
            victim = it;
    }
    if (victim == types.end())
        return false; // everything is claimed
    if (evicted[StTypes] < 0xFFFF) ++evicted[StTypes];
    types.erase(victim);
    return true;
}

// The seen-only stores carry no count, so the only signal is age -- and the
// choice goes the same way as the tie-break above: forget the MOST RECENT
// unclaimed entry, not the oldest.
//
// Oldest-first is the reflex, and it is wrong here. It turns a lifelist into a
// rolling window of the last 250 airlines and quietly deletes the beginning of
// the record, which is the part a collection is actually about. Keeping the
// earliest costs one honest consequence, stated here so it isn't discovered as a
// bug: once the store is full its newest slot becomes a revolving door -- each
// new airline evicts the previous new one -- while everything earlier is frozen.
// "Your first 250, plus whoever just flew over" is a defensible book. "Your most
// recent 250" is not.
bool Logbook::evictOneSeen(Shelf<SeenStat>& store, Store which)
{
    auto victim = store.end();
    for (auto it = store.begin(); it != store.end(); ++it) {
        if (it->second.claimDay != 0)
            continue;
        if (victim == store.end() || it->second.firstDay > victim->second.firstDay)
            victim = it;
    }
    if (victim == store.end())
        return false;
    if (evicted[which] < 0xFFFF) ++evicted[which];
    store.erase(victim);
    return true;
}

// ---- the v4 -> v5 operator migration ----------------------------------------
// MAX_OP_LEN widened 24 -> 40, and the truncated name IS the key, so every long
// airline would otherwise re-enter under a new spelling as unclaimed -- the
// customer's claim stranded on a key nothing will ever look up again.
//
// It cannot be fixed by a pass at startup: "AIR WISCONSIN AIRLINES L" is all the
// v4 store kept, and the full name is not recoverable from it. The information
// only comes back when an aircraft supplies it. So the migration runs there, at
// the moment the long spelling first arrives, and hands the old entry's firstDay
// and claimDay to the new key.
//
// Only a key of EXACTLY the old cut is a candidate. A shorter name was never
// truncated, so it is a real name that merely happens to be a prefix -- and
// adopting that would merge two genuinely different operators.
bool Logbook::adoptTruncatedOperator(const String& fullName)
{
    if (fullName.length() <= OLD_MAX_OP_LEN)
        return false; // this name was never truncated by the old cut
    const Key oldKey(fullName.c_str(), OLD_MAX_OP_LEN);
    const Key newKey(fullName.c_str());
    auto old = operators.find(oldKey);
    if (old == operators.end())
        return false;
    operators[newKey] = old->second; // firstDay AND claimDay carry across
    operators.erase(old);
    dirty = true;
    Serial.printf("[logbook] migrated operator '%s' -> '%s' (claim %s)\n",
                  oldKey.c_str(), fullName.c_str(),
                  operators[newKey].claimDay != 0 ? "carried" : "none");
    return true;
}

// ---- the one-time co-owner fold, at load -----------------------------------
//
// adoptCommaVariant() below handles a variant that a LIVE SIGHTING reaches. This
// handles the rest: entries already banked under "<base>, CO-OWNER" that may not
// fly over again for weeks, and which until then hold slots in a store that is
// refusing new entries because it is full.
//
// That is the difference between the two, and it is why this exists at all.
// Truncating at the comma stops the store GROWING; only this reopens one that
// has already closed. On the bench: .55 sat at 220/220 with eleven NetJets and
// two Flexjet variants among them, so its newest slot had become a revolving
// door -- each new operator evicting the previous one. Folding returns twelve
// slots and the store starts recording again.
//
// NOT A DELETION, which is the line this had to stay inside: every entry removed
// is another spelling of an operator that remains in the book. Nothing a customer
// collected stops being there; a list that said "NETJETS SALES INC" eleven times
// with different tails appended now says it once.
//
// Merge rules:
//   firstDay -- the EARLIEST wins. The collection is a record of when you first
//               saw an operator, and folding must not move that date later.
//   claimDay -- the EARLIEST non-zero wins, and a claim can never be lost to a
//               merge: if any spelling was claimed, the survivor is claimed.
//
// claimedOperators is RECOMPUTED rather than adjusted by deltas. It is an
// incrementally-maintained counter and two claimed spellings collapsing into one
// makes the delta arithmetic a place to be wrong silently; a full recount is
// O(n) once at boot and cannot drift.
uint16_t Logbook::foldCommaVariants()
{
    uint16_t folded = 0;
    for (auto it = operators.begin(); it != operators.end(); ) {
        const size_t c = it->first.find(',');
        if (c == Key::npos) { ++it; continue; }
        size_t from = 0, to = c;
        while (from < to && isspace(it->first[from])) ++from;
        while (to > from && isspace(it->first[to - 1])) --to;
        if (from == to) { ++it; continue; }
        const Key base = it->first.substr(from, to - from);

        const SeenStat src = it->second;
        const Key was = it->first;
        // std::map::erase returns the next iterator and invalidates only the
        // erased one; a later insert leaves every other iterator valid, so `it`
        // stays good across both operations.
        it = operators.erase(it);

        auto b = operators.find(base);
        if (b == operators.end()) {
            operators[base] = src;
        } else {
            if (src.firstDay != 0 && (b->second.firstDay == 0 || src.firstDay < b->second.firstDay))
                b->second.firstDay = src.firstDay;
            if (src.claimDay != 0 && (b->second.claimDay == 0 || src.claimDay < b->second.claimDay))
                b->second.claimDay = src.claimDay;
        }
        Serial.printf("[logbook] folded '%s' -> '%s'%s\n", was.c_str(), base.c_str(),
                      src.claimDay != 0 ? " (claim carried)" : "");
        ++folded;
    }
    if (folded) {
        claimedOperators = 0;
        for (const auto& kv : operators)
            if (kv.second.claimDay != 0) ++claimedOperators;
        dirty = true;
    }
    return folded;
}

// ---- the co-owner variant migration ----------------------------------------
// Sibling of adoptTruncatedOperator above, for the OTHER way a stored key can
// stop being the key a sighting now produces: normOperator truncates at the
// first comma, so an entry banked as "SMITH KEVIN, SMITH JOHANNA" is no longer
// reachable from the aircraft that created it.
//
// Left alone, the visible symptom is not a lost claim -- the old entry stays in
// the book, still claimed -- but a DUPLICATE PAIR: the claimed long spelling and
// a fresh unclaimed short one, for the same operator, with nothing on the page
// to explain why. Both bench boards had exactly one claimed comma entry, so this
// is a small case that would have looked like a bug on the two devices most
// likely to be looked at.
//
// Adopting hands firstDay and claimDay to the base key, exactly as the v4
// migration does. It is a MERGE OF ONE OPERATOR'S OWN ALIASES, never a deletion
// of something distinct -- which is why it stays inside "delete nothing".
//
// Deliberately adopts AT MOST ONE variant, preferring a claimed one:
//   - the base key already existing wins outright (checked by the caller), so
//     NetJets' eleven variants do not fight over a slot that is already taken;
//   - remaining variants are left in the book rather than swept up, because
//     folding eleven entries into one WOULD be a deletion of entries a customer
//     can see, and that decision is not this function's to make.
bool Logbook::adoptCommaVariant(const String& base)
{
    const Key key(base.c_str());
    auto victim = operators.end();
    for (auto it = operators.begin(); it != operators.end(); ++it) {
        if (it->first.size() <= key.size() || it->first[key.size()] != ',' || it->first.compare(0, key.size(), key) != 0)
            continue;
        if (victim == operators.end()) { victim = it; continue; }
        // A claimed variant wins: the claim is the irreplaceable half, and
        // carrying it is the entire reason this runs at all. Among equals, the
        // earliest sighting -- the same "keep the beginning of the record"
        // instinct as evictOneSeen, for the same reason.
        const bool itClaimed  = it->second.claimDay != 0;
        const bool vicClaimed = victim->second.claimDay != 0;
        if (itClaimed && !vicClaimed)
            victim = it;
        else if (itClaimed == vicClaimed && it->second.firstDay < victim->second.firstDay)
            victim = it;
    }
    if (victim == operators.end())
        return false;
    operators[key] = victim->second; // firstDay AND claimDay carry across
    Serial.printf("[logbook] folded operator '%s' -> '%s' (claim %s)\n",
                  victim->first.c_str(), base.c_str(),
                  victim->second.claimDay != 0 ? "carried" : "none");
    operators.erase(victim);
    dirty = true;
    return true;
}

bool Logbook::NoteType(const String& typeCode)
{
    if (!has(StTypes))
        return false; // its saved half has not been read: see loadedParts
    String t = typeCode;
    t.trim();
    if (t.isEmpty())
        return false;

    auto it = types.find(Key(t.c_str()));
    if (it != types.end()) {
        if (it->second.count < 0xFFFF) ++it->second.count; // saturating
        dirty = true;
        return false; // known type: counted, not a fresh catch
    }
    if (types.size() >= MAX_TYPES && !evictOneType()) {
        noteFull(StTypes, "types", MAX_TYPES);
        return false; // full AND all claimed: don't claim a new catch we can't store
    }
    types[Key(t.c_str())] = TypeStat{ TodayEpochDay(), 1 };
    dirty = true;
    return true;
}

namespace {
// Normalisers, shared by the Note (seen) and Claim paths so a claim can never
// miss its own entry because the two spelled the key differently.
// TRUNCATE AT THE FIRST COMMA, and this is the whole bound on the store.
//
// adsbdb returns the FAA registry's registered-owner field, which appends
// co-owners after a comma: "NETJETS SALES INC, AIR SERRA LLC, BVMW LLC". That is
// a different string PER AIRFRAME, so one operator becomes one entry per tail --
// NetJets alone held 4 slots on one bench board and 11 on the other, and Flexjet
// another 3 and 2. That is the growth mechanism, and it is not a policy question
// about who deserves to be in the book: it is one operator wearing eleven names.
//
// Measured on the two bench boards (2026-08-12, from their own exports): 120 ->
// 115 and 220 -> 209 entries, with every removal a duplicate of an operator
// already present under its base name.
//
// The primary registrant is the part before the comma, so the base name is both
// the shortest and the most correct key. It also does most of the work the
// widened MAX_OP_LEN was doing -- these composites are exactly the names that
// ran past 24 characters.
//
// Applied HERE rather than at the call site because this normaliser is shared by
// the Note (seen) and Claim paths, and a claim that spelled its key differently
// from the sighting would never find its own entry.
String normOperator(const String& raw, size_t maxLen)
{
    String s = raw;
    const int comma = s.indexOf(',');
    if (comma >= 0) s = s.substring(0, comma);
    s.trim();
    if (s.length() > maxLen) s = s.substring(0, maxLen);
    return s;
}
String normCountry(const String& raw, size_t maxLen)
{
    String s = raw;
    s.trim();
    if (s.length() > maxLen) s = s.substring(0, maxLen);
    return s;
}
String normAirport(const String& raw)
{
    String s = raw;
    s.trim();
    s.toUpperCase();
    if (s.length() > 4) return String();
    return s;
}
} // namespace

bool Logbook::NoteOperator(const String& operatorName)
{
    if (!has(StOperators))
        return false; // its saved half has not been read: see loadedParts
    const String op = normOperator(operatorName, MAX_OP_LEN);
    if (op.isEmpty())
        return false;
    if (operators.count(Key(op.c_str())))
        return false;
    // Before treating this as a new airline, check whether it is an old one under
    // its v4 truncated spelling. Adopting returns the entry to the book WITH its
    // claim, and it is not a fresh catch -- the customer already had it.
    if (adoptTruncatedOperator(op))
        return false;
    // Then the co-owner form: an entry banked under "<op>, SOMEONE ELSE" before
    // normOperator started cutting at the comma. Ordered AFTER the v4 adoption
    // because the two cannot both apply -- v4 keys are exactly 24 chars and this
    // one matches on a comma boundary -- and because a v4 key is the older and
    // more fragile of the two.
    if (adoptCommaVariant(op))
        return false;
    if (operators.size() >= MAX_OPERATORS && !evictOneSeen(operators, StOperators)) {
        noteFull(StOperators, "airlines/owners", MAX_OPERATORS);
        return false;
    }
    operators[Key(op.c_str())] = SeenStat{ TodayEpochDay(), 0 };
    dirty = true;
    return true;
}

bool Logbook::NoteCountry(const String& country)
{
    if (!has(StCountries))
        return false; // its saved half has not been read: see loadedParts
    const String c = normCountry(country, MAX_CN_LEN);
    if (c.isEmpty())
        return false;
    if (countries.count(Key(c.c_str())))
        return false;
    if (countries.size() >= MAX_COUNTRIES && !evictOneSeen(countries, StCountries)) {
        noteFull(StCountries, "countries", MAX_COUNTRIES);
        return false;
    }
    countries[Key(c.c_str())] = SeenStat{ TodayEpochDay(), 0 };
    dirty = true;
    return true;
}

bool Logbook::NoteAirport(const String& airportCode)
{
    if (!has(StAirports))
        return false; // its saved half has not been read: see loadedParts
    const String a = normAirport(airportCode);
    if (a.isEmpty())
        return false;
    if (airports.count(Key(a.c_str())))
        return false;
    if (airports.size() >= MAX_AIRPORTS && !evictOneSeen(airports, StAirports)) {
        noteFull(StAirports, "airports", MAX_AIRPORTS);
        return false;
    }
    airports[Key(a.c_str())] = SeenStat{ TodayEpochDay(), 0 };
    dirty = true;
    return true;
}

// ---- claiming ---------------------------------------------------------------
// A claim only ever transitions unclaimed -> claimed, and only for something
// already in the book. Claiming something unseen is silently ignored rather than
// inserted: the seen list is the evidence the aircraft was really overhead, and a
// claim that could create its own evidence would make the two numbers meaningless.
//
// v5 gave that principle a second half, and the two are the same idea read from
// opposite ends. A claim cannot come into existence without a sighting to stand
// on -- and, now that the book evicts, a claim cannot be taken away by one
// either. Eviction only ever removes unclaimed entries (see evictOneType /
// evictOneSeen above), so the sky can add to what a customer owns and can never
// subtract from it.
//
// That asymmetry is what makes the claimed count worth anything. "Seen" is
// produced by whatever happened to fly past and is replaceable; a claim is the
// one thing the owner did deliberately, and it is the half the device promises
// to keep. A cap that could delete a claim to store another sighting would be
// spending the irreplaceable half to hold the replaceable one.

bool Logbook::IsTypeClaimed(const String& typeCode) const
{
    String t = typeCode;
    t.trim();
    const auto it = types.find(Key(t.c_str()));
    return it != types.end() && it->second.claimDay != 0;
}

// THE BADGE PREDICATE, and the reason it is not simply !IsTypeClaimed().
//
// The two questions differ only on a type that is ABSENT from the book, and they
// used to answer it opposite ways: IsTypeClaimed() says "not claimed" (so the
// badge said claimable), while ClaimType() below refuses to claim something never
// seen. Below capacity that disagreement is unreachable, because every call site
// runs NoteType() first and the insert always succeeds. AT capacity NoteType()
// inserts nothing, so every new type is absent and the disagreement is the only
// outcome: a permanent gold NEW ring on an aircraft whose claim silently fails,
// with no toast and no latch, on every reopen forever. Observed on a bench board
// with 220/220 types, tapping an LJ31 (2026-08-08).
//
// Asking one question instead of two makes the two answers unable to differ. An
// unrecordable type now simply carries no badge -- the collection stops growing,
// which it had already done, but it stops advertising that it hasn't.
bool Logbook::IsTypeClaimable(const String& typeCode) const
{
    String t = typeCode;
    t.trim();
    const auto it = types.find(Key(t.c_str()));
    return it != types.end() && it->second.claimDay == 0;
}

bool Logbook::ClaimType(const String& typeCode)
{
    String t = typeCode;
    t.trim();
    if (t.isEmpty())
        return false;
    auto it = types.find(Key(t.c_str()));
    if (it == types.end() || it->second.claimDay != 0)
        return false;
    // A claim before NTP lands would stamp day 0, which reads back as unclaimed
    // and would be re-claimable forever. Stamp 1 ("claimed, date unknown") so the
    // claim is durable even though the date is not.
    const uint16_t today = TodayEpochDay();
    it->second.claimDay = today != 0 ? today : 1;
    ++claimedTypes;
    dirty = true;
    return true;
}

// The three riders. Same shape, and each is a no-op when the thing was never
// seen or is already claimed, so calling them on every card open is free.
bool Logbook::ClaimOperator(const String& operatorName)
{
    const String op = normOperator(operatorName, MAX_OP_LEN);
    auto it = operators.find(Key(op.c_str()));
    if (op.isEmpty() || it == operators.end() || it->second.claimDay != 0)
        return false;
    const uint16_t today = TodayEpochDay();
    it->second.claimDay = today != 0 ? today : 1;
    ++claimedOperators;
    dirty = true;
    return true;
}

bool Logbook::ClaimCountry(const String& country)
{
    const String c = normCountry(country, MAX_CN_LEN);
    auto it = countries.find(Key(c.c_str()));
    if (c.isEmpty() || it == countries.end() || it->second.claimDay != 0)
        return false;
    const uint16_t today = TodayEpochDay();
    it->second.claimDay = today != 0 ? today : 1;
    ++claimedCountries;
    dirty = true;
    return true;
}

bool Logbook::ClaimAirport(const String& airportCode)
{
    const String a = normAirport(airportCode);
    auto it = airports.find(Key(a.c_str()));
    if (a.isEmpty() || it == airports.end() || it->second.claimDay != 0)
        return false;
    const uint16_t today = TodayEpochDay();
    it->second.claimDay = today != 0 ? today : 1;
    ++claimedAirports;
    dirty = true;
    return true;
}

void Logbook::NoteContact()
{
    if (!has(StCount))
        return;
    ++contacts;
    dirty = true;
}

bool Logbook::offerRecord(Record& r, const String& cs, float value, bool smallerWins)
{
    const bool beats = !r.set || (smallerWins ? value < r.value : value > r.value);
    if (!beats)
        return false;
    String holder = cs;
    if (holder.length() != cs.length())
        return false; // no memory for the name: keep the record that stands
    r.callsign = std::move(holder);
    r.value = value;
    r.day = TodayEpochDay();
    r.set = true;
    dirty = true;
    return true;
}

void Logbook::NoteBest(const String& callsign, float altFt, float speedKt, float distKm)
{
    if (callsign.isEmpty() || !has(StCount))
        return;
    if (altFt > 0.0f) offerRecord(recHigh, callsign, altFt, false);
    if (speedKt > 0.0f) offerRecord(recFast, callsign, speedKt, false);
    if (distKm > 0.0f) offerRecord(recNear, callsign, distKm, true);
}

namespace {
// One entry of a seen-list store, as JSON. `keyName` differs per store only so
// the browser can render "code" vs "name" without guessing.
String seenEntryJson(const String& rec, const char* keyName, uint32_t& seen, uint32_t& claimed)
{
    String f[3];
    const int n = splitFields(rec, f, 3);
    if (f[0].isEmpty())
        return String();
    const uint16_t claimDay = n >= 3 ? (uint16_t)f[2].toInt() : 0;
    ++seen;
    if (claimDay != 0) ++claimed;
    String out;
    out.reserve(rec.length() + 72);
    out += "{\"";
    out += keyName;
    out += "\":\"" + jsonEscape(f[0]) + "\"";
    out += ",\"first\":\"" + dayToIso(n >= 2 ? (uint16_t)f[1].toInt() : 0) + "\"";
    out += ",\"claimed\":";
    out += claimDay != 0 ? "true" : "false";
    // claimDay 1 is the "claimed before NTP" sentinel: a real claim with no
    // trustworthy date, so report it claimed with an empty date rather than
    // printing 1970-01-02 at somebody.
    out += ",\"claimedOn\":\"" + (claimDay > 1 ? dayToIso(claimDay) : String()) + "\"}";
    return out;
}
} // namespace

Logbook::JsonStream::JsonStream()
{
    open = p.begin("logbook", true); // read-only; absent namespace = empty logbook
    partial = !open && !provenAbsent("types"); // any other failure to open it is not an empty one
}

Logbook::JsonStream::~JsonStream()
{
    if (open)
        p.end();
}

// Append the next piece of the document to `pending`. One call emits either a
// fixed separator or ONE record, so no single step can balloon the buffer.
bool Logbook::JsonStream::Produce()
{
    // Store order matches the phase numbering: 1 types, 3 airlines, 5 countries,
    // 7 airports. Each odd phase walks `blob`; each even phase is punctuation
    // that also loads the next store.
    static const char* const STORE[4] = { "types", "operators", "countries", "airports" };
    static const char* const KEYNAME[4] = { "code", "name", "name", "code" };

    const auto loadStore = [&](int i) {
        Block text;
        blob = String();
        if (open && !readText(p, STORE[i], text)) partial = true;
        if (text) {
            blob = text.get();
            if (blob.length() != strlen(text.get())) { partial = true; blob = String(); }
        }
        pos = 0;
        firstEl = true;
    };

    switch (phase) {
        case 0:
            pending += "{\"v\":4,\"types\":[";
            loadStore(0);
            phase = 1;
            return true;

        case 1: case 3: case 5: case 7: {
            const int store = phase / 2;
            // Next non-empty record in the blob, or move on.
            while (pos < blob.length()) {
                int end = blob.indexOf(SEP, pos);
                if (end < 0) end = blob.length();
                const String rec = blob.substring(pos, end);
                pos = end + 1;
                if (rec.isEmpty())
                    continue;
                String entry;
                if (store == 0) {
                    // types carry the sighting count as well
                    String f[4];
                    const int n = splitFields(rec, f, 4);
                    if (f[0].isEmpty())
                        continue;
                    const uint16_t claimDay = n >= 4 ? (uint16_t)f[3].toInt() : 0;
                    ++nSeen[0];
                    if (claimDay != 0) ++nClaimed[0];
                    entry = "{\"code\":\"" + jsonEscape(f[0]) + "\"";
                    entry += ",\"first\":\"" + dayToIso(n >= 2 ? (uint16_t)f[1].toInt() : 0) + "\"";
                    entry += ",\"count\":" + String(n >= 3 ? f[2].toInt() : 1);
                    entry += ",\"claimed\":";
                    entry += claimDay != 0 ? "true" : "false";
                    entry += ",\"claimedOn\":\"" + (claimDay > 1 ? dayToIso(claimDay) : String()) + "\"}";
                } else {
                    entry = seenEntryJson(rec, KEYNAME[store], nSeen[store], nClaimed[store]);
                    if (entry.isEmpty())
                        continue;
                }
                if (!firstEl) pending += ',';
                firstEl = false;
                pending += entry;
                return true;
            }
            blob = String(); // release the store before the next one is read
            ++phase;
            return true;
        }

        case 2: pending += "],\"airlines\":[";  loadStore(1); phase = 3; return true;
        case 4: pending += "],\"countries\":["; loadStore(2); phase = 5; return true;
        case 6: pending += "],\"airports\":[";  loadStore(3); phase = 7; return true;

        case 8: {
            // The records block and the totals are both small and fixed-size, so
            // they go out in one step. Totals come LAST because they are counted
            // while streaming -- key order is not significant to any JSON parser.
            pending += "],\"records\":{";
            const struct { const char* key; const char* name; const char* unit; } recs[3] = {
                { "rec-high", "high", "ft" }, { "rec-fast", "fast", "kt" }, { "rec-near", "near", "km" },
            };
            bool first = true;
            for (const auto& r : recs) {
                if (!open) continue;
                if (!p.isKey(r.key)) { if (!provenAbsent(r.key)) partial = true; continue; }
                String f[3];
                const String text = p.getString(r.key, "");
                if (text.isEmpty()) partial = true; // it is there, and was never saved empty
                if (splitFields(text, f, 3) != 3 || f[0].isEmpty()) continue;
                if (!first) pending += ',';
                first = false;
                pending += "\"" + String(r.name) + "\":{\"callsign\":\"" + jsonEscape(f[0]) + "\"";
                pending += ",\"value\":" + String(f[1].toFloat(), 1);
                pending += ",\"unit\":\"" + String(r.unit) + "\"";
                pending += ",\"date\":\"" + dayToIso((uint16_t)f[2].toInt()) + "\"}";
            }
            pending += "},\"contacts\":" + String(open ? p.getUInt("contacts", 0) : 0);
            pending += ",\"counts\":{\"types\":" + String(nSeen[0]) +
                       ",\"airlines\":" + String(nSeen[1]) +
                       ",\"countries\":" + String(nSeen[2]) +
                       ",\"airports\":" + String(nSeen[3]) + "}";
            pending += ",\"claimed\":{\"types\":" + String(nClaimed[0]) +
                       ",\"airlines\":" + String(nClaimed[1]) +
                       ",\"countries\":" + String(nClaimed[2]) +
                       ",\"airports\":" + String(nClaimed[3]) + "}";
            if (partial) pending += ",\"partial\":true";
            pending += "}";
            phase = 9;
            return true;
        }

        default:
            return false; // phase 9: complete
    }
}

size_t Logbook::JsonStream::Read(uint8_t* out, size_t maxLen)
{
    if (maxLen == 0)
        return 0;
    while (pending.length() < maxLen && Produce()) {
        // keep producing until we can fill this chunk or the document ends
    }
    const size_t n = pending.length() < maxLen ? pending.length() : maxLen;
    if (n == 0)
        return 0; // nothing pending and nothing left to produce: end of response
    memcpy(out, pending.c_str(), n);
    pending.remove(0, n);
    return n;
}

// Three entry points, three different gates, ONE writer (persist(), below).
//
// They exist because "when may we write flash?" has three different right
// answers, and collapsing them is what produced a Collection page that showed
// an empty book on a device that was actively logging.

void Logbook::MaybePersist()
{
    if (started && loadedParts != ALL_PARTS && millis() - lastLoadTry >= LOAD_RETRY_MS)
        loadMissing();
    if (!dirty)
        return;
    const unsigned long now = millis();

    // FIRST WRITE AFTER BOOT IS IMMEDIATE, and this is the bug fix rather than a
    // tuning choice. lastPersist starts at 0, so `now - 0 < PERSIST_INTERVAL_MS`
    // held for the whole first TEN MINUTES of uptime -- and /logbook.json is
    // served from NVS (JsonStream::Produce reads the store, not the live maps,
    // because it runs on the async task and reading the maps would race the loop
    // task that writes them).
    //
    // So a factory-fresh device logged and claimed happily in RAM while its
    // Collection page read an empty namespace and said "Nothing logged yet".
    // Observed on COM119 2026-08-21: 24 types and 9 claims in RAM, {} on the page.
    //
    // One extra write per boot, worst case, and only when something was actually
    // logged. The debounce then resumes for the rest of the session, so the flash
    // wear budget is unchanged in steady state.
    const bool neverPersisted = (lastPersist == 0);
    if (!neverPersisted && now - lastPersist < PERSIST_INTERVAL_MS)
        return;
    persist();
}

/**
 * Flush now, whatever the debounce says. For the moments where NOT writing
 * loses data rather than merely delaying it -- today that is the logbook being
 * switched OFF, which used to strand every unflushed change in RAM forever
 * because MaybePersist() is gated on the same flag that was just cleared.
 */
void Logbook::PersistNow()
{
    if (!dirty)
        return;
    persist();
}

/**
 * Flush because someone is READING the Collection page.
 *
 * Rate-limited independently of the main debounce and never unconditional:
 * flash wear is a product-lifetime budget, and a page a customer can refresh is
 * an unbounded write trigger. Dirty-only, so an idle book costs nothing however
 * often it is fetched.
 *
 * HONEST LIMIT: this cannot help the request that triggered it. The handler runs
 * on the async task and the write must happen on the loop task, so the flush
 * lands a frame or two later and it is the NEXT read that sees it. The
 * first-write-after-boot rule above is what fixes the first-run case; this keeps
 * a long-running device's page from being up to ten minutes stale.
 */
void Logbook::MaybePersistForFetch()
{
    if (!dirty)
        return;
    const unsigned long now = millis();
    if (lastFetchPersist != 0 && now - lastFetchPersist < FETCH_PERSIST_MIN_MS)
        return;
    lastFetchPersist = now;
    persist();
}

void Logbook::persist()
{
    const unsigned long now = millis();
    // Serialize each store, honoring the MAX_BLOB safety ceiling (the per-store
    // caps keep us short of it; legacy over-cap lists truncate at the tail).
    // The ceilings are per-store now, and they are a safety net rather than a
    // working limit: the count caps bind first, so a break here means a record got
    // longer than its worst case was believed to be. Say so instead of truncating
    // in silence -- tail-truncation drops the alphabetically-last entries, which
    // come back as unclaimed NEW and read as a scoring bug.
    if (!prefs.begin("logbook", false)) {
        Serial.println("[logbook] PERSIST FAILED: cannot open the NVS namespace");
        lastPersist = now; // don't spin; retry on the next debounce with dirty still set
        return;
    }

    // A STORE IS WRITTEN WHOLE OR NOT AT ALL. The text used to grow in a String, which drops an addition it has no memory for
    // and carries on, so a short store could be saved as if it were the whole one. Now the length is added up first, one
    // block of that size is asked for, and without it the saved bytes stay as they are and the book stays dirty.
    //
    // Stores go in as BLOBs, not strings. An NVS string must fit CONTIGUOUSLY
    // inside one 4 KB page, so at ~86 airlines the operators store (~2.6 KB, ~82
    // of a page's 126 entries) needed an 82-entry run in a single page -- and once
    // the 20 KB partition's pages are fragmented by ten-minute rewrites, no such
    // run exists and nvs_set_str returns NOT_ENOUGH_SPACE while the partition
    // still has plenty of free entries. Blobs are chunked across pages by NVS
    // itself, so they only need the space, not the contiguity. Observed failing
    // 2026-07-31 on the bench s3-128 ("nvs_set_str fail: operators
    // NOT_ENOUGH_SPACE") -- silently, because nobody read the return values.
    int failed = 0;
    size_t clipped = 0, written = 0;
    const auto put = [&](Store s, const char* key, const auto& src, size_t ceiling, const auto& tail) {
        if (!has(s))
            return; // never read, so never written
        char nums[24];
        size_t n = 0;
        auto end = src.begin();
        for (; end != src.end(); ++end) {
            const size_t rec = end->first.size() + tail(nums, sizeof(nums), end->second);
            if (n + rec + 1 > ceiling) { ++clipped; break; }
            n += rec + (n != 0 ? 1 : 0);
        }
        if (n == 0)
            return; // NVS stores no empty blob
        Block text = newBlock(n + 1);
        size_t at = 0;
        if (text) {
            for (auto it = src.begin(); it != end; ++it) {
                if (at != 0) text.get()[at++] = SEP;
                memcpy(text.get() + at, it->first.data(), it->first.size());
                at += it->first.size();
                const size_t t = tail(nums, sizeof(nums), it->second);
                memcpy(text.get() + at, nums, t);
                at += t;
            }
        }
        if (at == n && prefs.putBytes(key, text.get(), n) == n) {
            written += n;
            return;
        }
        ++failed;
        Serial.printf("[logbook] PERSIST FAILED: key=%s bytes=%u built=%u freeEntries=%u\n",
                      key, (unsigned)n, (unsigned)at, (unsigned)prefs.freeEntries());
    };
    const auto typeTail = [](char* out, size_t max, const TypeStat& st) {
        return (size_t)snprintf(out, max, "%c%u%c%u%c%u", FIELD, (unsigned)st.firstDay, FIELD, (unsigned)st.count,
                                FIELD, (unsigned)st.claimDay);
    };
    const auto seenTail = [](char* out, size_t max, const SeenStat& st) {
        return (size_t)snprintf(out, max, "%c%u%c%u", FIELD, (unsigned)st.firstDay, FIELD, (unsigned)st.claimDay);
    };
    put(StTypes, "types", types, MAX_BLOB_TYPES, typeTail);
    put(StOperators, "operators", operators, MAX_BLOB_OPERATORS, seenTail);
    put(StCountries, "countries", countries, MAX_BLOB_COUNTRIES, seenTail);
    put(StAirports, "airports", airports, MAX_BLOB_AIRPORTS, seenTail);
    if (clipped)
        Serial.printf("[logbook] BUG: %u store(s) hit the byte ceiling before the count cap. "
                      "Entries were dropped from the tail. A record is longer than "
                      "Logbook.h's worst case assumes.\n", (unsigned)clipped);

    if (has(StCount)) {
        prefs.putUInt("contacts", contacts);
        if (!saveRecord("rec-high", recHigh)) ++failed;
        if (!saveRecord("rec-fast", recFast)) ++failed;
        if (!saveRecord("rec-near", recNear)) ++failed;
    }
    const size_t freeLeft = prefs.freeEntries();
    prefs.end();

    lastPersist = now;
    // Only clear `dirty` when everything landed -- a partial write must be retried
    // on the next debounce, not forgotten. The old code cleared it unconditionally
    // and printed "persisted", so a full NVS lost entries with no trace.
    if (failed == 0)
        dirty = false;
    Serial.printf("[logbook] %s (%u/%u types claimed, %u airlines, %u countries, %u contacts; %u B blobs, %u NVS entries free)\n",
                  failed == 0 ? "persisted" : "PARTIALLY persisted",
                  (unsigned)claimedTypes, (unsigned)types.size(), (unsigned)operators.size(),
                  (unsigned)countries.size(), (unsigned)contacts,
                  (unsigned)written,
                  (unsigned)freeLeft);
    // A second line ONLY when something was refused, so a healthy device's log is
    // unchanged. These counts are since boot, and they are the input to any
    // decision about the caps: store sizes pinned at their cap say a store filled,
    // never how fast, so the growth rate cannot be recovered from them afterwards.
    if (rejected[StTypes] || rejected[StOperators] || rejected[StCountries] || rejected[StAirports])
        Serial.printf("[logbook] REFUSED since boot: %u types, %u airlines/owners, %u countries, "
                      "%u airports  (stores %u/%u, %u/%u, %u/%u, %u/%u)\n",
                      (unsigned)rejected[StTypes], (unsigned)rejected[StOperators],
                      (unsigned)rejected[StCountries], (unsigned)rejected[StAirports],
                      (unsigned)types.size(), (unsigned)MAX_TYPES,
                      (unsigned)operators.size(), (unsigned)MAX_OPERATORS,
                      (unsigned)countries.size(), (unsigned)MAX_COUNTRIES,
                      (unsigned)airports.size(), (unsigned)MAX_AIRPORTS);
    // And a third ONLY when something was forgotten. Kept separate from REFUSED on
    // purpose: these are the two different things a full store can do, and a single
    // combined number would make "the book is growing and shedding its dullest
    // entries" indistinguishable from "the book has stopped". The first is the
    // design working; the second means every entry is claimed.
    if (evicted[StTypes] || evicted[StOperators] || evicted[StCountries] || evicted[StAirports])
        Serial.printf("[logbook] EVICTED since boot: %u types, %u airlines/owners, %u countries, "
                      "%u airports (unclaimed only -- a claim is never evictable)\n",
                      (unsigned)evicted[StTypes], (unsigned)evicted[StOperators],
                      (unsigned)evicted[StCountries], (unsigned)evicted[StAirports]);
}

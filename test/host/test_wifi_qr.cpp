// Host test for the setup screen's Wi-Fi QR (include/SetupQr.h, v15 item 6).
//
// The panel can show ONE name on ONE board. This sweeps every edition's name
// against every panel size, because "the name fits" is a population claim and a
// name that silently shrinks to nothing is invisible on the glass by construction.
//
// Inputs are taken from the OTHER side, not transcribed: the product names are
// parsed out of include/DeviceIdentity.h, the panel sizes out of
// include/variants/*.h, and the FreeSans glyph widths out of LovyanGFX's own font
// headers (argv[2], found by run.sh under .pio/libdeps). Missing fonts = BLIND,
// never a skip: an easy skip is a hole in the one check that grades the layout.
//
// The measurers here are the fonts' own tables; on the device PickNameRank gets
// LovyanGFX's textWidth/fontHeight. Same rule, two measurers -- and where they
// disagreed once (the 5x7 font at 1.75: 168 px here, 160 on the glass) the model
// was fixed to match the device, never the other way round.
//
// Explicit classes ("[ \t]", "[0-9]") rather than \s / \d: this MinGW libstdc++'s std::regex matches
// NOTHING with those classes (found when the BLIND control fired on a 0-row parse).
//
// NOT named test_setup_*: Windows' installer detection demands elevation for an
// unmanifested 32-bit exe with "setup" in its name, so the MinGW binary refused to
// start ("Permission denied" from bash) and the rig looked like a failing test.
//
// THE TITLE LINE (SetupTitle.h, v21). Every string the chooser can return is swept, not a
// constant transcribed here: the titles are collected by ASKING setuptitle::Text for every
// (saved, reason) pair, so a longer wording -- for the can't-reach line or a new failure
// cause -- is placed against every panel with the name in its real font and fails the
// build, not the glass. CONTROL: the full sentence first proposed for that line ("Can't
// reach your Wi-Fi? Scan to choose a new one") is shown to fail on the 1.28".
//
// Usage: test_wifi_qr <repo root> <LovyanGFX GFXFF font dir>
// Exit:  0 ok, 1 a check failed, 2 blind.
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "../../include/SetupQr.h"
#include "../../include/SetupTitle.h"

static int failures = 0;
static void check(bool ok, const std::string& what)
{
    if (!ok) { std::printf("  FAIL: %s\n", what.c_str()); ++failures; }
}

static std::string slurp(const std::string& p)
{
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// Byte-mode capacity at ECC LOW, versions 1..3, from the QR spec -- the same
// numbers QrRender.h uses. Transcribed ON PURPOSE for the claim being tested
// ("always version 3, never beyond the renderer's cap"); a drift in QrRender.h
// shows up on the glass as a REFUSED line in the serial log.
static int VersionFor(size_t len)
{
    const size_t cap[] = { 17, 32, 53 };
    for (int v = 1; v <= 3; ++v) if (len <= cap[v - 1]) return v;
    return 0;
}

// One GFX font's metrics, from its LovyanGFX header: xAdvance per glyph 0x20..0x7E
// (GFXglyph = {bitmapOffset, width, height, xAdvance, xOffset, yOffset}) and the
// height LovyanGFX's fontHeight() reports.
//
// THE HEIGHT IS NOT yAdvance. The first version of this model used yAdvance (22 for
// FreeSansBold9pt7b); the device logged fontHeight() = 18 and a raise of 8, not 12.
// LovyanGFX derives it in GFXfont::getDefaultMetric (lgfx_fonts.cpp): the tallest
// ascent (-yOffset) plus the deepest descent (height - ascent) over glyphs
// first..last-1 -- the loop runs c < last - first, so '~' is not included.
struct GfxMetrics { std::vector<int> adv; int height = 0; };

static bool LoadGfx(const std::string& path, GfxMetrics& m)
{
    const std::string src = slurp(path);
    if (src.empty()) return false;
    std::regex g("\\{[ \t]*([0-9]+),[ \t]*([0-9]+),[ \t]*([0-9]+),[ \t]*([0-9]+),[ \t]*(-?[0-9]+),[ \t]*(-?[0-9]+)[ \t]*\\}");
    int ab = 0, bb = 0, i = 0;
    for (std::sregex_iterator it(src.begin(), src.end(), g), end; it != end; ++it, ++i) {
        m.adv.push_back(std::stoi((*it)[4]));
        if (i >= 94) continue;                         // LovyanGFX's loop stops before '~'
        const int a = -std::stoi((*it)[6]);            // above the baseline
        const int b = std::stoi((*it)[3]) - a;         // below it
        if (a > ab) ab = a;
        if (b > bb) bb = b;
    }
    m.height = ab + bb;
    return m.adv.size() == 95 && m.height > 0;         // ' '..'~', and a line height
}

static std::map<setupqr::NameStyle, GfxMetrics> gfx;

// Width/height of `s` in style `st`: the fonts' own tables for FreeSans, and the
// 5x7 font's whole-pixel advance (floor(6 * scale) per glyph) for the GLCD rungs.
static void Measure(const std::string& s, setupqr::NameStyle st, int* w, int* h)
{
    float glcd = 0.0f;
    switch (st) {
        case setupqr::NameStyle::Glcd175: glcd = 1.75f; break;
        case setupqr::NameStyle::Glcd15:  glcd = 1.5f;  break;
        case setupqr::NameStyle::Glcd125: glcd = 1.25f; break;
        case setupqr::NameStyle::Glcd1:   glcd = 1.0f;  break;
        default: break;
    }
    if (glcd > 0.0f) {
        *w = (int)s.size() * (int)(6.0f * glcd) + setupqr::DashPadPx(s.c_str());
        *h = (int)(8.0f * glcd);
        return;
    }
    const GfxMetrics& m = gfx[st];
    int sum = 0;
    for (char c : s) sum += m.adv[(unsigned char)c - 0x20];
    *w = sum + setupqr::DashPadPx(s.c_str());
    *h = m.height;
}

struct MeasureOf {
    std::string s;
    void operator()(setupqr::NameStyle st, int* w, int* h) const { Measure(s, st, w, h); }
};

int main(int argc, char** argv)
{
    if (argc < 3) { std::printf("usage: test_wifi_qr <repo root> <GFXFF font dir>\n"); return 2; }
    const std::string root = argv[1], fontDir = argv[2];
    std::printf("setup screen Wi-Fi QR\n");

    // ---- the payload ----------------------------------------------------------
    char buf[96];
    size_t n = setupqr::WifiPayload("Blipscope-A1B2C3", buf, sizeof(buf));
    // T:nopass is REQUIRED: without it an iPhone camera join dropped 5 of 5 times
    // (2026-09-25). This assertion is what stops someone trimming it to save a version.
    check(std::string(buf, n) == "WIFI:T:nopass;S:Blipscope-A1B2C3;;", "the payload, exactly -- T:nopass kept");
    check(n == 34, "34 bytes");
    check(VersionFor(n) == 3, "version 3 at ECC LOW -- the 148 px symbol");

    n = setupqr::WifiPayload("a;b,c:d\\e\"f", buf, sizeof(buf));
    check(std::string(buf, n) == "WIFI:T:nopass;S:a\\;b\\,c\\:d\\\\e\\\"f;;", "specials are escaped");

    // Never a truncated payload: half an SSID is a DIFFERENT network.
    char tiny[20];
    check(setupqr::WifiPayload("Blipscope-A1B2C3", tiny, sizeof(tiny)) == 0, "too small a buffer -> 0");
    check(setupqr::WifiPayload("", buf, sizeof(buf)) == 0, "empty SSID -> 0");

    // ---- the ladder's order is what Rank() assumes ------------------------------
    for (int i = 0; i < setupqr::NAME_STYLE_COUNT; ++i)
        check(setupqr::Rank(setupqr::NAME_STYLES[i]) == i, "NAME_STYLES is in enum order");

    // ---- the title chooser (SetupTitle.h) -----------------------------------------
    // Graded before the fonts are needed, so a BLIND run still grades the choice.
    {
        using setuptitle::Kind;
        const uint8_t typo = joinfail::R_AUTH_FAIL;   // a password rejected at the setup page
        check(setuptitle::Choose(false, 0) == Kind::Setup, "first setup (nothing saved, no failure) -> SETUP");
        check(setuptitle::Choose(true, 0) == Kind::CantReach,
              "saved Wi-Fi, nothing typed at the setup page -> can't reach (it used to say SETUP)");
        check(setuptitle::Choose(true, typo) == Kind::LastFailure, "saved Wi-Fi + a failure at the setup page -> that failure");
        check(setuptitle::Choose(false, typo) == Kind::LastFailure, "a failure with nothing saved -> that failure");
        check(std::string(setuptitle::Text(Kind::Setup, 0)) == "SETUP", "first setup reads SETUP");
        check(std::string(setuptitle::Text(Kind::CantReach, 0)) == setuptitle::CANT_REACH, "can't reach reads CANT_REACH");
        check(std::string(setuptitle::Text(setuptitle::Choose(true, typo), typo)) == "WRONG PASSWORD",
              "saved + a rejected password reads WRONG PASSWORD, not the can't-reach line");
        check(!setuptitle::Amber(Kind::Setup) && setuptitle::Amber(Kind::CantReach) &&
              setuptitle::Amber(Kind::LastFailure), "amber whenever something went wrong, green for first setup");
        // CONTROL: the new line says something. An empty title fits every panel.
        check(setuptitle::CANT_REACH[0] != '\0', "CONTROL: the can't-reach line is not empty");
    }

    // ---- the title while the portal is up (SetupTitle.h Current; the owner's fix 2, 2026-12-22) ----
    // A password typed at the setup page that fails used to change nothing on the screen: WiFiManager
    // keeps the portal open and calls nothing on a failed join. Now the first join-failure reason
    // recorded AFTER a Save replaces the title; a reason from before the Save never does.
    {
        using setuptitle::Current;
        const uint8_t pw = joinfail::R_4WAY_HANDSHAKE_TIMEOUT;   // 15: what a wrong WPA2 password produces
        const uint8_t gone = joinfail::R_NO_AP_FOUND;            // 201
        const uint8_t weak = joinfail::R_HANDSHAKE_TIMEOUT;      // 204
        auto is = [](const setuptitle::Shown& s, const char* t, bool amber, bool failed) {
            return std::string(s.title) == t && s.amber == amber && s.failedSinceSave == failed;
        };
        check(is(Current(true, 0, false, 3, 4, gone), setuptitle::CANT_REACH, true, false),
              "W1 saved Wi-Fi, a background reason with no Save: CAN'T REACH WI-FI stays");
        check(is(Current(false, 0, false, 0, 1, pw), "SETUP", false, false),
              "W2 first setup, a reason with no Save: SETUP stays");
        check(is(Current(false, 0, true, 5, 5, pw), "SETUP", false, false),
              "W3 a Save, and the last reason came BEFORE it: SETUP stays");
        check(is(Current(false, 0, true, 5, 6, pw), "WRONG PASSWORD", true, true),
              "W4 first setup, Save, then reason 15: WRONG PASSWORD, amber");
        check(is(Current(false, 0, true, 5, 6, gone), "NETWORK NOT FOUND", true, true),
              "W5 Save, then reason 201: NETWORK NOT FOUND");
        check(is(Current(false, 0, true, 5, 6, weak), "WEAK SIGNAL", true, true),
              "W6 Save, then reason 204: WEAK SIGNAL");
        check(is(Current(true, 0, true, 5, 9, pw), "WRONG PASSWORD", true, true),
              "W7 saved Wi-Fi, Save, then 15: WRONG PASSWORD replaces CAN'T REACH WI-FI");
        check(is(Current(false, 0, true, 0xFFFFFFFFu, 0, pw), "WRONG PASSWORD", true, true),
              "W8 the sequence wrapping past 0 still counts as a new reason");
        check(is(Current(false, 0, false, 0, 0, 0), "SETUP", false, false),
              "W9 CONTROL: nothing happened -> SETUP, green");
        const uint32_t s0 = joinfail::ReasonSeq();
        joinfail::RecordReason(pw);
        check(joinfail::ReasonSeq() == s0 + 1 && joinfail::LastReason() == pw,
              "W10 every recorded reason moves the sequence by exactly one");
        // The wiring, read from the firmware: the Save is marked, and the watcher asks Current(). Comments are
        // stripped first, so a call that has been commented out does not count.
        const std::string raw = slurp(root + "/include/WiFiManagerHelpers.h");
        std::string wmh;
        for (size_t i = 0; i < raw.size();) {
            if (raw.compare(i, 2, "/*") == 0) { const size_t e = raw.find("*/", i + 2); i = e == std::string::npos ? raw.size() : e + 2; }
            else if (raw.compare(i, 2, "//") == 0) { const size_t e = raw.find('\n', i); i = e == std::string::npos ? raw.size() : e; }
            else wmh += raw[i++];
        }
        auto count = [&](const std::string& needle) {
            int c = 0;
            for (size_t at = wmh.find(needle); at != std::string::npos; at = wmh.find(needle, at + 1)) ++c;
            return c;
        };
        check(!wmh.empty() && count("wm.setPreSaveConfigCallback(") == 1 && count("setuptitle::Current(") == 1,
              "W11 the wiring: the Save is marked once and the setup watcher asks setuptitle::Current once (" +
                  std::to_string(count("wm.setPreSaveConfigCallback(")) + ", " +
                  std::to_string(count("setuptitle::Current(")) + ")");

        // THE LATCH (screen's review of bb503802). A rejected password is followed by our own disconnects --
        // arduino-esp32's one retry and WiFiManager's failure path both call WiFi.disconnect() -- and each records
        // ASSOC_LEAVE (8), which classifies as nothing. Naming the LATEST reason ended a mistyped password on
        // COULD NOT CONNECT and persisted it. The first CLASSIFIED reason since the Save now holds, and it is held where
        // every reason is recorded, because a 15 and an 8 can land inside one 100 ms watcher poll.
        const uint8_t leave = 8;   // WIFI_REASON_ASSOC_LEAVE: classifies as Unknown
        auto afterSave = [&](std::initializer_list<uint8_t> reasons) {
            joinfail::MarkSave();
            const uint32_t at = joinfail::ReasonSeq();
            for (uint8_t r : reasons) joinfail::RecordReason(r);
            return Current(false, 0, true, at, joinfail::ReasonSeq(), joinfail::HeldReason());
        };
        check(is(afterSave({ pw, leave }), "WRONG PASSWORD", true, true),
              "W12 Save, 15, then our own disconnect's 8: WRONG PASSWORD stays");
        check(is(afterSave({ leave, pw }), "WRONG PASSWORD", true, true),
              "W13 Save, 8, then 15: an unclassified first reason does not latch");
        check(is(afterSave({ pw, weak }), "WRONG PASSWORD", true, true),
              "W14 Save, 15, then 204: the FIRST classified cause holds");
        afterSave({ pw });
        check(is(afterSave({ gone }), "NETWORK NOT FOUND", true, true),
              "W15 a second Save releases the latch: Save, 15; Save, 201 -> NETWORK NOT FOUND");
        check(is(Current(false, 0, true, 5, 6, 0), "SETUP", false, false),
              "W16 a reason counted since the Save but none held for it: the pre-save title stays");
        check(count("joinfail::MarkSave(") == 1 && count("joinfail::HeldReason(") == 1 &&
                  count("joinfail::LastReason(") == 0,
              "W17 the latch's wiring: the Save calls joinfail::MarkSave once, the watcher names joinfail::HeldReason "
              "once and LastReason never (" + std::to_string(count("joinfail::MarkSave(")) + ", " +
                  std::to_string(count("joinfail::HeldReason(")) + ", " +
                  std::to_string(count("joinfail::LastReason(")) + ")");
    }

    // ---- inputs from the other side ---------------------------------------------
    std::vector<std::string> products;
    {
        const std::string src = slurp(root + "/include/DeviceIdentity.h");
        std::regex re("define[ \t]+DEVICE_PRODUCT_NAME[ \t]+\"([^\"]+)\"");
        for (std::sregex_iterator it(src.begin(), src.end(), re), end; it != end; ++it)
            products.push_back((*it)[1]);
    }
    std::set<int> sizes;
    for (const char* v : { "s3_128", "s3_146", "s3_175_amoled", "s3_21" }) {
        const std::string src = slurp(root + "/include/variants/" + v + ".h");
        std::smatch m;
        if (std::regex_search(src, m, std::regex("SCREEN_SIZE[ \t]*=[ \t]*([0-9]+)")))
            sizes.insert(std::stoi(m[1]));
    }
    const bool fontsOk = LoadGfx(fontDir + "/FreeSansBold12pt7b.h", gfx[setupqr::NameStyle::SansBold12]) &&
                         LoadGfx(fontDir + "/FreeSansBold9pt7b.h",  gfx[setupqr::NameStyle::SansBold9]) &&
                         LoadGfx(fontDir + "/FreeSans9pt7b.h",      gfx[setupqr::NameStyle::Sans9]);
    // CONTROL: the parse saw what it sweeps. An empty sweep passes everything.
    if (products.size() < 8 || sizes.size() < 4 || !fontsOk ||
        std::find(products.begin(), products.end(), "Blipscope") == products.end()) {
        std::printf("  BLIND: parsed %zu product names, %zu panel sizes, fonts %s (%s)\n",
                    products.size(), sizes.size(), fontsOk ? "ok" : "MISSING", fontDir.c_str());
        return 2;
    }
    std::printf("  swept %zu editions x %zu panels\n", products.size(), sizes.size());

    // ---- the titles, from the chooser itself ---------------------------------------------
    // Every string SetupTitle.h can put on the line, collected by asking it for every
    // (saved, reason) pair -- not a list typed here, which is how a new wording would
    // escape the sweep. The 5x7 font is fixed-pitch, 6 px a character at scale 1.
    std::set<std::string> titles;
    for (int s = 0; s <= 1; ++s)
        for (int r = 0; r <= 255; ++r)
            titles.insert(setuptitle::Text(setuptitle::Choose(s != 0, (uint8_t)r), (uint8_t)r));
    size_t widest = 0;
    for (const std::string& t : titles) widest = std::max(widest, t.size());
    // CONTROL: the collection saw the lines it exists for.
    check(titles.size() >= 6 && titles.count("SETUP") && titles.count(setuptitle::CANT_REACH) &&
              titles.count("WRONG PASSWORD"),
          "CONTROL: the chooser yields SETUP, the can't-reach line and every failure line (" +
              std::to_string(titles.size()) + " titles)");
    const int TITLE_H = 8;
    const int TITLE_W = (int)widest * 6;   // the widest real title; the bench and shipping checks below use it
    std::printf("  %zu titles, widest %zu characters (%d px)\n", titles.size(), widest, TITLE_W);

    // ---- the sweep ------------------------------------------------------------------
    // Every title x every edition x every panel: the title above the QR, the name in its
    // real font under it.
    const int target = setupqr::Rank(setupqr::NAME_STYLE_240);
    int placed = 0, refused = 0, atTarget = 0, glcdOnly = 0;
    std::set<std::string> noted;
    for (const std::string& title : titles) {
        const int tw = (int)title.size() * 6;
        for (const std::string& p : products) {
            const std::string name = p + "-FFFFFF";                 // a widest-case suffix
            n = setupqr::WifiPayload(name.c_str(), buf, sizeof(buf));
            check(VersionFor(n) == 3, name + ": version 3 (" + std::to_string(n) + " B)");
            for (int size : sizes) {
                const std::string at = name + " @" + std::to_string(size);
                const std::string tat = "\"" + title + "\" + " + at;
                const int side = 37 * setupqr::ModulePx(size);        // version 3 + quiet zone
                check(side <= (int)(size * 0.7071f), at + ": QR inside the inscribed square");
                const setupqr::Placement pl = setupqr::Place(size, side, tw, TITLE_H, MeasureOf{name});
                check(setupqr::CornersOnGlass(size, side, pl.raise), tat + ": raised QR keeps its corners on the glass");
                check(pl.titleY >= 0 && tw <= discgeom::ChordWidthPx(pl.titleY, TITLE_H, size),
                      tat + ": the title fits above the QR");
                check(pl.nameY == pl.cy + side / 2 + setupqr::GAP_PX, tat + ": the name sits under the QR");
                if (pl.nameRank >= 0) ++placed; else ++refused;
                if (pl.nameRank >= 0 && pl.nameRank <= target) ++atTarget;
                if (pl.nameRank >= setupqr::Rank(setupqr::NameStyle::Glcd175)) {
                    ++glcdOnly;
                    const std::string note = at + " falls back to " +
                                             setupqr::StyleName(setupqr::NAME_STYLES[pl.nameRank]);
                    if (noted.insert(note).second) std::printf("  note: %s\n", note.c_str());
                }
                check(pl.nameRank >= 0, tat + ": the name fits under the QR");
                // The fallback screen: the title two 5x7 lines (+10 px each) above the
                // centre, the name at the centre row. Both must fit there too.
                const int fallbackTitleY = size / 2 - 2 * (TITLE_H + 10);
                check(tw <= discgeom::ChordWidthPx(fallbackTitleY, TITLE_H, size),
                      tat + ": the title fits on the fallback screen");
                check(setupqr::PickNameRank(MeasureOf{name}, size / 2, size) >= 0,
                      at + ": the name fits on the fallback screen");
            }
        }
    }
    std::printf("  title x name placements %d, refused %d; at %s or better: %d; on a 5x7 rung: %d\n",
                placed, refused, setupqr::StyleName(setupqr::NAME_STYLE_240), atTarget, glcdOnly);

    // ---- the shipping pairs: every edition that exists on the 240 panel ------------
    // Blipscope and Missileer ship on the 1.28" board; both must get a REAL font there,
    // because the 5x7 font's 'c' and 'o' differ by one pixel. Under EVERY title.
    const int side240 = 37 * setupqr::ModulePx(240);
    for (const std::string& title : titles) {
        for (const char* p : { "Blipscope", "Missileer" }) {
            const std::string name = std::string(p) + "-FFFFFF";
            const setupqr::Placement pl =
                setupqr::Place(240, side240, (int)title.size() * 6, TITLE_H, MeasureOf{name});
            check(pl.nameRank >= 0 && pl.nameRank <= target, "\"" + title + "\" + " + name + " @240: in " +
                  setupqr::StyleName(setupqr::NAME_STYLE_240) + " or better, never the 5x7 font");
        }
    }

    // CONTROL: the sweep can refuse a title. The full sentence first proposed for the
    // can't-reach line, on the 1.28" with the Blipscope name: it must FAIL one of the
    // checks the sweep makes, or the sweep would pass any wording at all.
    {
        const std::string sentence = "Can't reach your Wi-Fi? Scan to choose a new one";
        const int sw = (int)sentence.size() * 6;
        const std::string name = std::string("Blipscope") + "-FFFFFF";   // built, as the sweep builds it
        const setupqr::Placement pl = setupqr::Place(240, side240, sw, TITLE_H, MeasureOf{name});
        const bool fitsAbove = pl.titleY >= 0 && sw <= discgeom::ChordWidthPx(pl.titleY, TITLE_H, 240);
        const bool nameOk = pl.nameRank >= 0 && pl.nameRank <= target;
        std::printf("  control: the %zu-character sentence is %d px; fits above the QR @240: %s; name in %s or better: %s\n",
                    sentence.size(), sw, fitsAbove ? "yes" : "no",
                    setupqr::StyleName(setupqr::NAME_STYLE_240), nameOk ? "yes" : "no");
        check(!(fitsAbove && nameOk), "CONTROL: the full sentence fails the 1.28\" (the sweep can say no)");
    }

    // ---- the unit on the bench -------------------------------------------------------
    // Device, before the dash padding: "raise 8, ... name 154 px (h 18), chord 155 px"
    // (predicted raise 12 / h 22 from yAdvance -- a miss, and the model was fixed).
    // With DASH_PAD_PX (dash-pad-predictions): name 156 px, raise 9, chord 157 px.
    // "Blipscope-00E000" has the bench name's widths: FreeSans digits share one advance.
    check(side240 == 148, "240 px: 148 px QR at 4 px/module");
    const std::string bench = "Blipscope-00E000";
    int dw0 = 0, dw8 = 0, dh = 0;
    Measure("0", setupqr::NameStyle::SansBold9, &dw0, &dh);
    Measure("8", setupqr::NameStyle::SansBold9, &dw8, &dh);
    check(dw0 == dw8, "CONTROL: FreeSansBold9pt7b digits share one advance (the stand-in is exact)");
    int bw = 0, bh = 0;
    Measure(bench, setupqr::NameStyle::SansBold9, &bw, &bh);
    const setupqr::Placement b = setupqr::Place(240, side240, TITLE_W, TITLE_H, MeasureOf{bench});
    const int benchChord = discgeom::ChordWidthPx(b.nameY, bh, 240);
    const int centredChord = discgeom::ChordWidthPx(120 + side240 / 2 + setupqr::GAP_PX, bh, 240);
    std::printf("  bench name: %s, %d px (h %d); centred chord %d px; raised %d px -> chord %d px\n",
                setupqr::StyleName(b.nameRank >= 0 ? setupqr::NAME_STYLES[b.nameRank] : setupqr::NameStyle::Glcd1),
                bw, bh, centredChord, b.raise, benchChord);
    check(bw == 156, "bench name is 156 px in FreeSansBold9pt7b (154 + the dash's 2)");
    check(centredChord < bw, "CONTROL: centred, it does not fit -- the reason the QR is raised");
    check(b.nameRank == setupqr::Rank(setupqr::NameStyle::SansBold9), "bench name in FreeSansBold9pt7b");
    check(bh == 18, "bench name: fontHeight 18, as the device logged");
    check(b.raise == 9, "bench name: raised 9 px");
    check(benchChord == 157, "bench name: chord 157 px");

    // The 5x7 rung still agrees with what the device measured on 2026-09-25.
    int w175 = 0, h175 = 0;
    Measure("Blipscope-A1B2C3", setupqr::NameStyle::Glcd175, &w175, &h175);
    check(w175 == 160 + setupqr::DASH_PAD_PX, "the 5x7 model agrees with the device: 160 px at 1.75, + the dash's room");

    // CONTROL: the picker can refuse. A rule that has never said no is untested.
    check(setupqr::PickNameRank(MeasureOf{std::string(40, 'W')}, b.nameY, 240) == -1,
          "CONTROL: a 40-character name reports 'nothing fits'");
    // CONTROL: the corner proof can refuse.
    check(!setupqr::CornersOnGlass(240, side240, 60), "CONTROL: a 60 px raise puts a corner off the glass");

    std::printf(failures ? "FAILED (%d)\n" : "ok\n", failures);
    return failures ? 1 : 0;
}

// REG-STALE-CAP: the owner's NAMED EXCEPTION to the 2.0 mm capitals limit -- the STALE line only, about 3 mm on the
// bigger screens (2026-12-08 22:48Z and 22:55Z). This test PRINTS each panel's value from the formula itself
// (include/UiScale.h's StaleCapPx), so the numbers come from the code and are never typed into it.
//
// The 2.1 is read from its own variant (SCREEN_SIZE, PANEL_MM): ui::kCapPx and ui::kStaleCapPx as the device builds
// them. The 2.8 and the 4-inch are not variants on this branch, so their panels are TRANSCRIBED here -- 480 px over
// 70.64 mm and 720 px over 102.12 mm, the owner's final diameters. That is the weaker form, and it is stated: when
// those variants join, their envs' StaleFont() static_assert checks them at build time as the 2.1's does today.
//
// Built by test/host/run.sh with -DBLIPSCOPE_VARIANT_S3_21 -DSHARP_SCALE=2 -DBLIPSCOPE_WEB_RENDERER (the sharp-text
// gate off, so no LovyanGFX) and its own -std=c++17: UiScale.h's rules need C++14, SharpMonoFont.h's arrays C++17.
#include <cstdint>
#include <cstdio>

#include "Layout.h"
#include "UiScale.h"
#include "SharpMonoFont.h"

static int fails = 0;
static void check(bool ok, const char* what)
{
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

// The SharpMono arrays by cap, as SharpFont() and StaleFont() choose them. 0 = no font at that cap.
static unsigned FontBytes(int cap)
{
    switch (cap) {
        case 13: return sizeof ui::kSharpMonoCap13;
        case 14: return sizeof ui::kSharpMono2;
        case 18: return sizeof ui::kSharpMonoCap18;
        case 20: return sizeof ui::kSharpMonoCap20;
        case 21: return sizeof ui::kSharpMono3;
        case 26: return sizeof ui::kSharpMonoCap26;
        default: return 0;
    }
}

struct Panel {
    const char* name;
    int screen;
    double mm;
    int wantTag, wantStale;
};

int main()
{
    std::printf("STALE cap: the owner's %.1f mm exception (the text step's limit is %.1f mm)\n", ui::kStaleCapMaxMm,
                ui::kTextSteps[ui::kTextStep].capMaxMm);

    // The 2.1 as the device builds it, from its variant.
    const double pm21 = SCREEN_SIZE / variant::PANEL_MM;
    std::printf("2.1 (variant): SCREEN_SIZE %d, PANEL_MM %.2f -> kCapPx %d, kStaleCapPx %d (%.2f mm), cell %dx%d\n",
                (int)SCREEN_SIZE, variant::PANEL_MM, ui::kCapPx, ui::kStaleCapPx, ui::kStaleCapPx / pm21,
                ui::kStaleCellW, ui::kStaleCellH);
    check(ui::kCapPx == 14, "2.1: the tags' cap is 14 px (REG-SHARP-STEP1's value)");
    check(ui::kStaleCapPx == 26, "2.1: the STALE cap is 26 px");
    check(ui::StaleCapPx(pm21) == ui::kStaleCapPx, "2.1: the constant is the formula at the variant's panel");
    check(FontBytes(ui::kStaleCapPx) > 0, "2.1: a SharpMono font exists at the STALE cap");

    const Panel panels[] = {
        {"2.1", 480, 54.08, 14, 26},
        {"2.8", 480, 70.64, 13, 20},     // transcribed (no variant on this branch)
        {"4-inch", 720, 102.12, 14, 21}, // transcribed (no variant on this branch)
    };
    for (const Panel& p : panels) {
        const double pm = p.screen / p.mm;
        const int tag = ui::CapPx(p.screen, pm, ui::kTextSteps[ui::kTextStep].capMaxMm);
        const int stale = ui::StaleCapPx(pm);
        std::printf("%-6s %d px / %.2f mm = %.3f px/mm: tags %d px (%.2f mm); STALE %d px (%.2f mm, %.2f x the tags); "
                    "font %u B\n",
                    p.name, p.screen, p.mm, pm, tag, tag / pm, stale, stale / pm, (double)stale / tag, FontBytes(stale));
        char what[160];
        std::snprintf(what, sizeof what, "%s: tags %d px, STALE %d px", p.name, p.wantTag, p.wantStale);
        check(tag == p.wantTag && stale == p.wantStale, what);
        std::snprintf(what, sizeof what, "%s: STALE larger than the tags, at %.2f mm in (2.9, 3.0]", p.name, stale / pm);
        check(stale > tag && stale / pm > 2.9 && stale / pm <= ui::kStaleCapMaxMm, what);
        std::snprintf(what, sizeof what, "%s: a SharpMono font exists at %d px", p.name, stale);
        check(FontBytes(stale) > 0, what);
    }

    // CONTROL: the exception must change the value. With the text step's own limit in its place, the 2.1's STALE cap
    // would come out at 17 px, not 26 -- so this test can tell the exception from its absence.
    const int without = (int)(ui::kTextSteps[ui::kTextStep].capMaxMm * pm21);
    std::printf("CONTROL: the 2.1 at the text step's %.1f mm through the same floor: %d px\n",
                ui::kTextSteps[ui::kTextStep].capMaxMm, without);
    check(without != ui::kStaleCapPx && without == 17, "CONTROL: without the exception the 2.1 reads 17 px, not 26");

    if (fails) std::printf("STALE CAP: %d FAILED\n", fails);
    else std::printf("STALE CAP: all as the owner ruled\n");
    return fails ? 1 : 0;
}

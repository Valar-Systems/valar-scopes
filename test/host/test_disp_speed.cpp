// The screen-speed switch's pure part (include/DispSpeed.h; DISP_SPEED_SWITCH_REGISTRATION 1ad0fe2dd1ee S3/S4 and its
// amendment 1, c1df0b66eb72). Every row is one named check; a plant (test/host/sabotage_disp_speed.py) is graded by the
// whole set of row names it turns red, never by a count.
//   H1-*   the key's stored value -> the boot clock and the boot line's label. The three members map as S3; absent reads
//          "auto" (the image's default: the fast clock); anything else is "invalid" and boots STANDARD (the safe clock),
//          never coerced to fast
//   H2-*   the save: a changed value writes and reboots once; the same value writes and does not reboot; a value outside
//          the three is refused (nothing written); a field absent from the POST writes nothing. H2a: absent compared as
//          "auto" (amendment A1), so the first save of a never-saved board does not reboot
//   H3-*   the page: a never-saved board shows "auto", and saving that page writes it without a reboot; an unreadable
//          stored value shows "standard" (what the board runs), never "auto" (H3a)
// Prints "ok   [ID] ..." / "FAIL [ID] ..." per row, then "N ok, M failed". Exit 0 all ok, 1 a row red.
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "DispSpeed.h"

static int oks = 0, fails = 0;

static void Row(bool ok, const char* id, const char* what)
{
    std::printf("%s [%s] %s\n", ok ? "ok  " : "FAIL", id, what);
    if (ok)
        ++oks;
    else
        ++fails;
}

static bool Eq(const char* a, const char* b) { return a != nullptr && b != nullptr && std::strcmp(a, b) == 0; }

static const uint32_t kStd = 40000000u, kFast = 80000000u;   // s3_128.h's clock and the env's BLIPSCOPE_DISP_FAST_HZ

// One H1 row: the stored value (present or not) boots at `hz` and the boot line names it `label`.
static void H1(const char* id, bool present, const char* v, uint32_t hz, const char* label, const char* what)
{
    const dispspeed::Stored s = dispspeed::Classify(present, v);
    Row(dispspeed::ClockHz(s, kStd, kFast) == hz && Eq(dispspeed::Name(s), label), id, what);
}

// One save row: the decision, and whether it writes and reboots.
static void Sv(const char* id, dispspeed::Save got, dispspeed::Save want, bool writes, bool reboots, const char* what)
{
    Row(got == want && dispspeed::Writes(got) == writes && dispspeed::Reboots(got) == reboots, id, what);
}

int main()
{
    using dispspeed::Save;

    H1("H1-absent", false, nullptr, kFast, "absent", "absent: the image's default, the fast clock");
    H1("H1-auto", true, "auto", kFast, "auto", "\"auto\": the fast clock");
    H1("H1-standard", true, "standard", kStd, "standard", "\"standard\": 40 MHz");
    H1("H1-fast", true, "fast", kFast, "fast", "\"fast\": 80 MHz");
    H1("H1-empty", true, "", kStd, "invalid", "\"\": invalid, boots standard");
    H1("H1-Fast", true, "Fast", kStd, "invalid", "\"Fast\" (case): invalid, boots standard");
    H1("H1-fastsp", true, "fast ", kStd, "invalid", "\"fast \" (a space): invalid, boots standard");
    H1("H1-80", true, "80", kStd, "invalid", "\"80\": invalid, boots standard");

    Sv("H2-changed", dispspeed::Decide("standard", true, "auto"), Save::Changed, true, true,
       "auto -> standard: written, ONE reboot");
    Sv("H2-same", dispspeed::Decide("standard", true, "standard"), Save::Unchanged, true, false,
       "standard -> standard: written, no reboot");
    Sv("H2-refused", dispspeed::Decide("Fast", true, "auto"), Save::Refused, false, false,
       "a posted value outside the three: refused, the stored value unchanged");
    Sv("H2-notposted", dispspeed::Decide(nullptr, true, "fast"), Save::NotPosted, false, false,
       "the field absent from the POST: nothing written, no reboot");
    Sv("H2-fromgarbage", dispspeed::Decide("standard", true, "garbage"), Save::Changed, true, true,
       "a stored value outside the three, then \"standard\": a change, ONE reboot");
    Sv("H2a", dispspeed::Decide("auto", false, nullptr), Save::Unchanged, true, false,
       "never saved, then \"auto\": written, NO reboot (absent reads as auto, A1)");

    Row(Eq(dispspeed::PageValue(false, nullptr), "auto"), "H3-page", "a never-saved board's page shows \"auto\"");
    Sv("H3-save", dispspeed::Decide(dispspeed::PageValue(false, nullptr), false, nullptr), Save::Unchanged, true, false,
       "saving that page as shown: written, no reboot");
    Row(Eq(dispspeed::PageValue(true, "garbage"), "standard"), "H3a",
        "an unreadable stored value shows \"standard\", what the board runs");
    Row(Eq(dispspeed::PageValue(true, "auto"), "auto") && Eq(dispspeed::PageValue(true, "standard"), "standard") &&
            Eq(dispspeed::PageValue(true, "fast"), "fast"),
        "H3-members", "each member shows itself");

    std::printf("test_disp_speed: %d ok, %d failed\n", oks, fails);
    return fails ? 1 : 0;
}

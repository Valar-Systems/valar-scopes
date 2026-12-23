// REG-P4-TOUCHSCALE T-C4, T6, T7: a tap on the Connect screen's Reset row, as the arithmetic the radar does.
//
// The panel reports a touch in its own pixels. ReadTouch (include/TouchPoll.h) converts it with touchscale::ToUi
// (include/TouchScale.h); the radar hit-tests the Reset row in UI pixels, the box DrawConnect writes:
// [RESET_Y - RESET_HIT_ABOVE, RESET_Y + lineH] (include/ConnectLayout.h; lineH 8, Font0 at text size 1).
//
// T-C4  for k = 1, 2, 3, every panel row of the DRAWN row (RESET_Y*k .. (RESET_Y + lineH)*k - 1) lands in the box
//       through ToUi: a tap on the row opens the menu at every scale.
// T6    RED FIRST: the radar's OLD path (the driver's panel pixels, no conversion) misses on every row at k = 2 and 3,
//       and hits at k = 1 (the 1.28 was never affected). That is the 4-inch's Sitting 1 fault.
// T7    the test can fail: run T-C4's assertion with a conversion that drops the divide, and it reports failure at
//       exactly k = 2 and 3.
//
// HONEST LIMIT: AircraftManager.cpp itself is not reachable here (Arduino, LovyanGFX, WiFi, the whole app); that the
// radar reads touch through ReadTouch is proven by scripts/check_touch_reads.py, and the glass by his taps, traced.
#include "TouchScale.h"
#include "ConnectLayout.h"
#include <stdio.h>

static int fails = 0;
static void check(bool ok, const char* what)
{
    printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++fails;
}

static const int kLineH = 8;   // DrawConnect: setTextSize(1); Font0's fontHeight() is 8

static bool InResetBox(int uiY)
{
    return uiY >= connectlayout::RESET_Y - connectlayout::RESET_HIT_ABOVE && uiY <= connectlayout::RESET_Y + kLineH;
}

static int Converted(int py, int k) { return (int)touchscale::ToUi(py, k); }
static int OldPath(int py, int) { return py; }            // the radar before the fix: the driver's panel pixels
static int DropsDivide(int py, int) { return py; }        // a broken ToUi, for T7

// How many panel rows of the drawn Reset row hit the box through `conv`, at scale k.
static int Hits(int k, int (*conv)(int, int), int& rows)
{
    rows = 0;
    int hits = 0;
    for (int py = connectlayout::RESET_Y * k; py < (connectlayout::RESET_Y + kLineH) * k; ++py) {
        ++rows;
        hits += InResetBox(conv(py, k)) ? 1 : 0;
    }
    return hits;
}

// T-C4's assertion for one scale: every row hits.
static bool EveryRowHits(int k, int (*conv)(int, int))
{
    int rows = 0;
    return Hits(k, conv, rows) == rows;
}

int main()
{
    char buf[200];
    printf("touch scale: the Reset row (RESET_Y %d, box %d..%d in UI px)\n", connectlayout::RESET_Y,
           connectlayout::RESET_Y - connectlayout::RESET_HIT_ABOVE, connectlayout::RESET_Y + kLineH);

    for (int k = 1; k <= 3; ++k) {
        int rows = 0;
        const int hits = Hits(k, Converted, rows);
        snprintf(buf, sizeof buf, "T-C4 x%d: the drawn row's panel rows through ToUi: %d of %d hit", k, hits, rows);
        check(hits == rows && rows == kLineH * k, buf);
    }

    for (int k = 1; k <= 3; ++k) {
        int rows = 0;
        const int hits = Hits(k, OldPath, rows);
        const int want = (k == 1) ? rows : 0;
        snprintf(buf, sizeof buf, "T6 x%d, RED FIRST: the old path (no conversion): %d of %d hit (want %d)", k, hits,
                 rows, want);
        check(hits == want, buf);
    }

    int wouldFail = 0, at2 = 0, at3 = 0;
    for (int k = 1; k <= 3; ++k)
        if (!EveryRowHits(k, DropsDivide)) {
            ++wouldFail;
            at2 += k == 2;
            at3 += k == 3;
        }
    snprintf(buf, sizeof buf, "T7 CONTROL: with a conversion that drops the divide, T-C4 fails at %d scale(s) (want 2: x2, x3)",
             wouldFail);
    check(wouldFail == 2 && at2 == 1 && at3 == 1, buf);

    if (fails) printf("TOUCH SCALE: %d check(s) failed\n", fails);
    else printf("TOUCH SCALE: all checks passed\n");
    return fails ? 1 : 0;
}

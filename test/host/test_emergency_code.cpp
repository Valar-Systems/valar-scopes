// When a transponder code becomes an emergency (include/EmergencyCode.h). Every "no alert" case sits beside one that
// must alert, so a rule that never fires cannot pass the file. check_emergency_wired.py proves the firmware asks it.
#include "../../include/EmergencyCode.h"
#include <cstdio>
#include <cstring>
static int checks = 0, failures = 0;
static void ck(bool ok, const char* w) { ++checks; if (!ok) { ++failures; std::printf("  FAIL  %s\n", w); } }
using namespace emergencycode;

// One aircraft on one board, in the firmware's order: is the picture new, then seen, or nothing at all when the aircraft
// is not in the answer. Every step is `sec` seconds after the one before, and Frame() is the pass that runs each frame.
struct Board {
    Watch w; uint32_t last = 0, ms; uint8_t needs;
    explicit Board(uint8_t n = ANSWERS_NEEDED, uint32_t start = 1000) : ms(start), needs(n) {}
    bool Answer(uint32_t mark, const char* code, uint32_t sec = 5)   // nullptr: the aircraft is not in this answer
    {
        ms += sec * 1000u;
        const bool fresh = NewPicture(mark, last);
        last = mark;
        if (code) Seen(w, code, fresh, needs, ms);
        return Frame();
    }
    bool Frame(uint32_t sec = 0) { ms += sec * 1000u; Expire(w, ms); return w.on; }
};

int main()
{
    std::printf("== emergency codes: two reports in a row ==\n");
    ck(KindOf("7500") == Hijack && KindOf("7600") == Radio && KindOf("7700") == General, "C1 7500, 7600 and 7700 are emergencies, each its own kind");
    ck(!KindOf("7100") && !KindOf("7400") && !KindOf("7701") && !KindOf("7710") && !KindOf("1200") && !KindOf("0000"), "C2 their neighbours are not");
    ck(!KindOf("") && !KindOf(nullptr) && !KindOf("770") && !KindOf("77000") && !KindOf("7700 "), "C3 nothing, too short, too long or padded is not");
    ck(WellFormed("1200") && WellFormed("0000") && WellFormed("7777"), "C4 four octal digits are a code");
    ck(!WellFormed("1280") && !WellFormed("12a0") && !WellFormed("") && !WellFormed("12000") && !WellFormed(nullptr),
       "C5 anything else is dropped");

    { Board b; ck(!b.Answer(100, "7700"), "A1 one report: no alert"); }
    { Board b; b.Answer(100, "7700"); ck(b.Answer(105, "7700"), "A2 two reports in a row: alert"); }
    { Board b; b.Answer(100, "7600"); ck(b.Answer(105, "7700"), "A3 7600 then 7700: both are emergencies, alert"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "1200"); ck(!b.Answer(110, "7700"), "A4 emergency, normal, emergency: no alert"); }
    { Board b; b.Answer(100, "7700"); const bool blank = b.Answer(105, ""); ck(!blank && b.Answer(110, "7700"),
      "A5 emergency, blank, emergency: the blank neither counts nor resets, alert at the second report"); }
    { Board b; b.Answer(100, "7700"); const bool gone = b.Answer(105, nullptr); ck(!gone && b.Answer(110, "7700"),
      "A6 seen, missed, seen: the miss neither counts nor resets, alert at the second report"); }

    { Board b; bool on = false; for (int i = 0; i < 5; ++i) on = b.Answer(100, "7700") || on;
      ck(!on, "P1 the same picture merged five times is one report: no alert"); }
    { Board b; b.Answer(100, "7700"); b.Answer(100, "7700"); ck(b.Answer(105, "7700"), "P2 ...and the next picture makes two: alert"); }
    { Board b; b.Answer(0, "7700"); ck(b.Answer(0, "7700"), "P3 a source that gives no time: every answer counts, alert"); }
    { Board b; b.Answer(105, "7700"); ck(b.Answer(100, "7700"), "P4 a mark that changes either way is another picture"); }

    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); ck(b.Answer(110, nullptr), "E1 an emergency stays on through a missed report"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); ck(!b.Answer(110, "1200"), "E2 a normal code ends it at once"); }
    { Board b; b.Answer(100, "7600"); b.Answer(105, "7600"); ck(b.Answer(110, "") && b.w.kind == Radio && !std::strcmp(CodeText(b.w.kind), "7600"),
      "E3 a blank one does not, and the label keeps its code"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); b.Answer(110, "1200"); ck(!b.Answer(115, "7700"),
      "E4 after it ends, one report is again not enough"); }

    // THE 5 MINUTES, from both sides of the edge each time.
    { Board b; b.Answer(100, "7700"); ck(b.Answer(400, "7700", 300), "T1 two reports exactly 5 minutes apart are in a row: alert"); }
    { Board b; b.Answer(100, "7700"); ck(!b.Answer(401, "7700", 301), "T2 a second more and they are not: no alert"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); ck(b.Frame(300), "T3 an emergency nobody repeats is still on at 5 minutes"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); ck(!b.Frame(301), "T4 ...and has ended a second later, with no answer arriving at all"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); bool on = true; for (uint32_t i = 1; i <= 61; ++i) on = b.Answer(105 + i, "");
      ck(!on, "T5 blanks do not keep it up: 61 of them, 5 s apart, and it has ended"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); bool on = true; for (uint32_t i = 1; i <= 61; ++i) on = b.Answer(105, "7700");
      ck(!on, "T6 nor does one old picture sent again and again"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); b.Frame(301); const bool one = b.Answer(500, "7700"); ck(!one && b.Answer(505, "7700"),
      "T7 after the 5 minutes, two reports are needed again: none at one, alert at two"); }
    { Board b(ANSWERS_NEEDED, 0xFFFFFFFFu - 6000u); b.Answer(100, "7700"); ck(b.Answer(105, "7700") && b.Frame(299) && !b.Frame(3),
      "T8 the board's clock wrapping between two reports changes nothing: on, still on at 299 s, ended after 5 minutes"); }

    { Board b(ANSWERS_NEEDED_OPENSKY_ANON); ck(b.Answer(100, "7700"), "O1 OpenSky without an account: one report alerts"); }
    { Board b(ANSWERS_NEEDED_OPENSKY_ANON); ck(!b.Answer(100, "1200"), "O2 ...but a normal code still does not"); }

    { Board b; for (uint32_t i = 1; i <= 600; ++i) b.Answer(i, "7700"); ck(b.w.on && b.w.answers == 31 && b.w.kind == General,
      "L1 the count stops at 31 and never spills into the rest of its byte"); }

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

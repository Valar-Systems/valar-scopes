// When a transponder code becomes an emergency (include/EmergencyCode.h). Every "no alert" case sits beside one that
// must alert, so a rule that never fires cannot pass the file. check_emergency_wired.py proves the firmware asks it.
#include "../../include/EmergencyCode.h"
#include <cstdio>
static int checks = 0, failures = 0;
static void ck(bool ok, const char* w) { ++checks; if (!ok) { ++failures; std::printf("  FAIL  %s\n", w); } }
using namespace emergencycode;

// One aircraft on one board, in ConsumeFetchResult's order: is the picture new, then seen or missed.
struct Board {
    Watch w; uint32_t last = 0; uint8_t needs;
    explicit Board(uint8_t n = ANSWERS_NEEDED) : needs(n) {}
    bool Answer(uint32_t mark, const char* code)   // nullptr: the aircraft is not in this answer
    {
        const bool fresh = NewPicture(mark, last);
        last = mark;
        if (code) Seen(w, IsEmergency(code), fresh, needs); else Missed(w, fresh);
        return w.on;
    }
};

int main()
{
    std::printf("== emergency codes: two answers in a row ==\n");
    ck(IsEmergency("7500") && IsEmergency("7600") && IsEmergency("7700"), "C1 7500, 7600 and 7700 are emergencies");
    ck(!IsEmergency("7400") && !IsEmergency("7701") && !IsEmergency("7710") && !IsEmergency("1200") && !IsEmergency("0000"),
       "C2 their neighbours are not");
    ck(!IsEmergency("") && !IsEmergency(nullptr) && !IsEmergency("770") && !IsEmergency("77000") && !IsEmergency("7700 "),
       "C3 nothing, too short, too long or padded is not");
    ck(WellFormed("1200") && WellFormed("0000") && WellFormed("7777"), "C4 four octal digits are a code");
    ck(!WellFormed("1280") && !WellFormed("12a0") && !WellFormed("") && !WellFormed("12000") && !WellFormed(nullptr),
       "C5 anything else is dropped");

    { Board b; const bool one = b.Answer(100, "7700"); ck(!one, "A1 one answer: no alert"); }
    { Board b; b.Answer(100, "7700"); ck(b.Answer(105, "7700"), "A2 two answers in a row: alert"); }
    { Board b; b.Answer(100, "7600"); ck(b.Answer(105, "7700"), "A3 7600 then 7700: both are emergencies, alert"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "1200"); ck(!b.Answer(110, "7700"), "A4 emergency, normal, emergency: no alert"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, ""); ck(!b.Answer(110, "7700"), "A5 emergency, blank, emergency: no alert"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, nullptr); ck(!b.Answer(110, "7700"), "A6 seen, missed, seen: no alert"); }

    { Board b; bool on = false; for (int i = 0; i < 5; ++i) on = b.Answer(100, "7700") || on;
      ck(!on, "P1 the same picture merged five times is one answer: no alert"); }
    { Board b; b.Answer(100, "7700"); b.Answer(100, "7700"); ck(b.Answer(105, "7700"), "P2 ...and the next picture makes two: alert"); }
    { Board b; b.Answer(0, "7700"); ck(b.Answer(0, "7700"), "P3 a source that gives no time: every answer counts, alert"); }
    { Board b; b.Answer(105, "7700"); ck(b.Answer(100, "7700"), "P4 a mark that changes either way is another picture"); }

    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); ck(b.Answer(110, nullptr), "E1 an emergency stays on through one missed report"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); ck(!b.Answer(110, "1200"), "E2 a normal code ends it at once"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); ck(!b.Answer(105, ""), "E3 so does a blank one, in the same picture too"); }
    { Board b; b.Answer(100, "7700"); b.Answer(105, "7700"); b.Answer(110, "1200"); ck(!b.Answer(115, "7700"),
      "E4 after it ends, one answer is again not enough"); }

    { Board b(ANSWERS_NEEDED_OPENSKY_ANON); ck(b.Answer(100, "7700"), "O1 OpenSky without an account: one answer alerts"); }
    { Board b(ANSWERS_NEEDED_OPENSKY_ANON); ck(!b.Answer(100, "1200"), "O2 ...but a normal code still does not"); }

    { Board b; for (uint32_t i = 1; i <= 600; ++i) b.Answer(i, "7700"); ck(b.w.on && b.w.answers == 255, "L1 the count stops at 255 and never wraps"); }

    std::printf("%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

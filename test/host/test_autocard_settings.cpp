// The auto card's switch (#427) is ON for existing owners WITHOUT a ConfigMigration step -- proved here, not asserted
// in a comment. A firmware default reaches only a key that was never written (include/ConfigMigration.h), so the claim
// rests on two facts, each checked against its source:
//   1. no older page can write lookup-card: a pre-v20 page sends no cfg-toggles vocabulary at all, and the v20 page's
//      vocabulary (read from the v20 TAG by gen_v20_form_checkboxes.py, never typed here) does not name it, and
//      SaveToggle writes "false" only for a declared name;
//   2. an unwritten key resolves ON through the same ResolveToggle the device and the page both use.
// Usage: test_autocard_settings <path to test/host/fixtures/v20_form_checkboxes.txt>   (exit 2 if unreadable)
#include "../../include/AutoCard.h"
#include "../../include/ConfigMigration.h"
#include "../../include/ConfigVocabulary.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <fstream>
static int checks = 0, failures = 0;
static void ck(bool ok, const char* w) { ++checks; if (!ok) { ++failures; std::printf("  FAIL  %s\n", w); } }
using configmigration::ResolveToggle;
using cfgvocab::Declares;

int main(int argc, char** argv)
{
    std::printf("== auto card switch: on for existing owners ==\n");
    if (argc < 2) { std::printf("  RIG: no fixture path given\n"); return 2; }
    std::ifstream in(argv[1]);
    if (!in) { std::printf("  RIG: cannot read %s\n", argv[1]); return 2; }
    std::string vocab, line;
    int names = 0;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        if (!vocab.empty()) vocab += ',';
        vocab += line;
        ++names;
    }
    std::printf("  v20 form: %d checkbox names\n", names);

    std::printf("  ---- M1: never written resolves ON\n");
    ck(ResolveToggle(nullptr, autocard::DEFAULT_ON), "M1 key absent (nullptr): ON");
    ck(ResolveToggle("", autocard::DEFAULT_ON),      "M1 key absent (empty string): ON");

    std::printf("  ---- M0/M2: no older page can write it\n");
    ck(!Declares(nullptr, "lookup-card"),            "M0 a pre-v20 page sends no vocabulary: lookup-card is never written false");
    ck(names >= 10 && Declares(vocab.c_str(), "map-layer"),
       "M2 CONTROL: the fixture holds the v20 page (>= 10 names, map-layer among them)");
    ck(Declares(vocab.c_str(), "lookup-alert"),      "M2 CONTROL: the v20 vocabulary declares lookup-alert");
    ck(!Declares(vocab.c_str(), "lookup-card"),      "M2 the v20 vocabulary does not declare lookup-card");
    ck(!Declares(vocab.c_str(), "lookup-car") && !Declares(vocab.c_str(), "lookup-card2"),
       "M2 ... and no near-miss name stands in for it");

    std::printf("  ---- M3/M4: the new page's box decides\n");
    ck(!ResolveToggle("false", autocard::DEFAULT_ON), "M3 an unticked box (written \"false\"): OFF");
    ck( ResolveToggle("true",  autocard::DEFAULT_ON), "M4 a ticked box (written \"true\"): ON");

    std::printf("\n%d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}

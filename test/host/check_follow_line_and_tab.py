#!/usr/bin/env python3
"""Two texts an owner should not see (docs/follow-line-and-tab.md), read from the source.

  T1  the bench's timing line stays on the bench: DrawFollowHud appears in code (AircraftManager.cpp and .h, comments
      removed) only inside #ifdef FOLLOW_BENCH.
  T2  the leaderboard's sentence says where its switch is: "Turn on the spotting leaderboard below", no string in
      ConfigurationWebServer.cpp's code says "Location &amp; Radar", and %LB_STANDING% comes before the lb-enabled switch
      with no other data-sec section between them.

CONTROLS: DrawFollowHud is found in both files, the sentence's stem is found, and so are both ends of the page's order, so a
check that reads nothing cannot pass by finding nothing.

    python -I test/host/check_follow_line_and_tab.py <repo root>   exit 0 both hold; 1 a row is off; 2 the rig
"""
import re
import sys

NAME = "DrawFollowHud"
STEM = "Turn on the spotting leaderboard"


def code_only(s):
    """Comments removed, strings and line count kept."""
    keep = re.compile(r'"(?:\\.|[^"\\\n])*"|/\*.*?\*/|//[^\n]*', re.S)
    return keep.sub(lambda m: m.group(0) if m.group(0)[0] == '"' else "\n" * m.group(0).count("\n"), s)


def uses(src):
    """(guarded, unguarded) lines naming NAME, by the preprocessor nesting they sit in."""
    stack, inside, outside = [], 0, 0
    for line in code_only(src).split("\n"):
        d = re.match(r"\s*#\s*(ifdef|ifndef|if|elif|else|endif)\b\s*(.*)", line)
        if d:
            word, rest = d.group(1), d.group(2).strip()
            if word in ("ifdef", "ifndef", "if"):
                stack.append(word == "ifdef" and rest == "FOLLOW_BENCH")
            elif word == "endif":
                stack.pop()
            else:
                stack[-1] = False   # the other branch is not the bench's
        elif NAME in line:
            if any(stack):
                inside += 1
            else:
                outside += 1
    return inside, outside


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    text = {}
    for rel in ("src/AircraftManager.cpp", "src/AircraftManager.h", "src/ConfigurationWebServer.cpp"):
        try:
            text[rel] = open(f"{sys.argv[1]}/{rel}", encoding="utf-8").read()
        except OSError as e:
            print(f"RIG: cannot read {rel} ({type(e).__name__})")
            return 2
    try:
        cpp, hdr = uses(text["src/AircraftManager.cpp"]), uses(text["src/AircraftManager.h"])
    except IndexError:
        print("RIG: the preprocessor lines do not nest")
        return 2
    if sum(cpp) < 2 or sum(hdr) < 1:
        print(f"RIG: CONTROL blind: {NAME} found {sum(cpp)} times in the source and {sum(hdr)} in the header")
        return 2
    print(f"T1 the timing line is the bench's alone (outside FOLLOW_BENCH: source {cpp[1]}, header {hdr[1]}): "
          f"{cpp[1] == 0 and hdr[1] == 0}")

    page = text["src/ConfigurationWebServer.cpp"]
    said = re.sub(r'"\s*"', "", code_only(page))   # adjacent string literals are one string
    at, switch = page.find("%LB_STANDING%"), page.find('name="lb-enabled"')
    if said.count(STEM) != 1 or at < 0 or switch < 0:
        print(f"RIG: CONTROL blind: the sentence found {said.count(STEM)} times, its place at {at}, the switch at {switch}")
        return 2
    below = (said.count(STEM + " below to compare") == 1 and "Location &amp; Radar" not in said
             and at < switch and "data-sec=" not in page[at:switch])
    print(f"T2 the leaderboard's sentence says where its switch is: {below}")
    return 0 if cpp[1] == 0 and hdr[1] == 0 and below else 1


if __name__ == "__main__":
    sys.exit(main())

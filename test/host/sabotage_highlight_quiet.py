"""T-A1's sabotages (HIGHLIGHT_FINAL a5; registration REG_HIGHLIGHT, H2). Each plants ONE change into a copy of
src/AircraftManager.cpp or src/MqttPublisher.cpp and requires scripts/check_highlight_quiet.py to answer with exactly the
exit and the findings named, no fewer and no more. The tree itself is never touched: both files' sha256 are read before
and after, and a change is the RIG.

  Q1  ProcessAlerts' flyover test gains || MatchesHighlight(tracked)       -> 1, SYM ProcessAlerts
  Q2  PublishMqttEvents' watchlist event gains || MatchesHighlight(tracked) -> 1, SYM PublishMqttEvents
  Q3  the tone block's Specific arm gains || MatchesHighlight(...)          -> 1, SYM ConsumeFetchResult
  Q4  a new SendHighlightNotification calls QueueNtfyPost                   -> 1, SET +SendHighlightNotification
  Q5  flyoverEnabled widened with no highlight symbol in it                 -> 1, FLY
  Q6  MqttPublisher::Publish gains a "hl-list" string                       -> 1, SYM MqttPublisher.cpp
  Q7  QueueNtfyPost renamed everywhere: the walker loses every ntfy path    -> 2, BLIND ProcessAlerts
  Q8  NEGATIVE: DrawList uses hlList and MatchesHighlight, where H3 puts them -> 0, nothing

    python -I sabotage_highlight_quiet.py [<repo-root> <c++ compiler>]   exit 0 every sabotage as predicted, 1 otherwise,
                                                                          2 the rig
(The compiler argument is accepted for run.sh's calling convention and unused: the check reads source.)
"""
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sabotage_common as sc   # the --anchors and --control passes, and Rigs

if not (sc.wants_anchors() or sc.wants_control()) and sys.argv[1:]:
    ROOT = sys.argv[1]
else:
    ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

MANAGER = os.path.join("src", "AircraftManager.cpp")
PUBLISHER = os.path.join("src", "MqttPublisher.cpp")
SOURCES = (MANAGER, PUBLISHER)
CHECK = os.path.join("scripts", "check_highlight_quiet.py")

NEW_SENDER = ("bool AircraftManager::SendHighlightNotification(const TrackedAircraft& tracked)\n"
              "{\n"
              "    return QueueNtfyPost(ntfypost::Kind::Flyover, \"Blipscope highlight\", \"star\", tracked.state.callsign);\n"
              "}\n\n")
NTFY_DEF = ("bool AircraftManager::QueueNtfyPost(ntfypost::Kind kind, const String& title, const String& tags, "
            "const String& body)\n")

# (label, file, anchor, new text for the anchor (None: Q7's rename-all), (want exit, want findings))
PLANTS = [
    ("Q1 the flyover test", MANAGER,
     "            if (military || MatchesWatchlist(tracked)) {\n",
     "            if (military || MatchesWatchlist(tracked) || MatchesHighlight(tracked)) {\n",
     (1, {"SYM ProcessAlerts"})),
    ("Q2 the MQTT watchlist event", MANAGER,
     "        if (MatchesWatchlist(tracked))\n            fire(tracked, 0, \"watchlist\");\n",
     "        if (MatchesWatchlist(tracked) || MatchesHighlight(tracked))\n            fire(tracked, 0, \"watchlist\");\n",
     (1, {"SYM PublishMqttEvents"})),
    ("Q3 the tone block", MANAGER,
     "                        else if (wc == WatchClass::Specific)\n",
     "                        else if (wc == WatchClass::Specific || MatchesHighlight(emplaced.first->second))\n",
     (1, {"SYM ConsumeFetchResult"})),
    ("Q4 a new ntfy sender", MANAGER,
     "void AircraftManager::PublishMqttEvents()\n",
     NEW_SENDER + "void AircraftManager::PublishMqttEvents()\n",
     (1, {"SET +SendHighlightNotification"})),
    ("Q5 flyoverEnabled widened", MANAGER,
     "    const bool flyoverEnabled = !watchlist.empty() || alertMilitary;\n",
     "    const bool flyoverEnabled = !watchlist.empty() || alertMilitary || alertOverhead;\n",
     (1, {"FLY"})),
    ("Q6 MqttPublisher names a key", PUBLISHER,
     "    if (publishQueue == nullptr)\n        return;\n",
     "    if (publishQueue == nullptr)\n        return;\n    if (topic.endsWith(\"hl-list\")) return;\n",
     (1, {"SYM MqttPublisher.cpp"})),
    ("Q7 the ntfy sink renamed", MANAGER, NTFY_DEF, None,
     (2, {"BLIND ProcessAlerts"})),
    ("Q8 NEGATIVE: DrawList (H3's site)", MANAGER,
     "void AircraftManager::DrawList(BandCanvas& backbuffer)\n{\n",
     "void AircraftManager::DrawList(BandCanvas& backbuffer)\n{\n"
     "    const bool hlOn = hlList != nullptr && MatchesHighlight(trackedAircraft.begin()->second);\n"
     "    (void)hlOn;\n",
     (0, set())),
]


def findings(output):
    got = {m.group(1) for m in re.finditer(r"^\s*FAIL (SET [+-]\w+|SYM [\w.]+|FLY)\b", output, re.M)}
    got |= {"BLIND " + m.group(1) for m in re.finditer(r"^\s*BLIND CONTROL (\w+):", output, re.M)}
    return got


def run_check(root):
    return subprocess.run([sys.executable, "-I", "-B", os.path.join(ROOT, CHECK), root], capture_output=True, text=True)


def shas():
    return {rel: hashlib.sha256(open(os.path.join(ROOT, rel), "rb").read()).hexdigest() for rel in SOURCES}


def plant(i, label, rel, anchor, new, want, tmp):
    """One plant into a copy; True when the check answers exactly `want`. Raises sc.Rig when it cannot be graded."""
    original = open(os.path.join(ROOT, rel), encoding="utf-8", newline="").read()
    if original.count(anchor) != 1:
        print(f"  RIG {label}: the anchor occurs {original.count(anchor)} times: {anchor.strip()[:70]!r}")
        raise sc.Rig()
    planted = original.replace("QueueNtfyPost", "QueueNtfyPostRenamed") if new is None else original.replace(anchor, new)
    root = os.path.join(tmp, f"q{i}")
    os.makedirs(os.path.join(root, "src"))
    for other in SOURCES:
        shutil.copy(os.path.join(ROOT, other), os.path.join(root, other))
    target = os.path.join(root, rel)
    open(target, "w", encoding="utf-8", newline="").write(planted)
    if open(target, encoding="utf-8", newline="").read() == original:
        print(f"  RIG {label}: the plant did not apply")
        raise sc.Rig()
    r = run_check(root)
    if "HIGHLIGHT QUIET:" not in r.stdout:
        print(f"  RIG {label}: the check did not run (exit {r.returncode})\n{r.stdout[-400:]}{r.stderr[-400:]}")
        raise sc.Rig()
    got = findings(r.stdout)
    ok = (r.returncode, got) == want
    print(f"  {'ok  ' if ok else 'FAIL'} {label}: exit {r.returncode}, {sorted(got)} "
          f"(want exit {want[0]}, {sorted(want[1])})")
    return ok


def main():
    before = shas()
    rigs = sc.Rigs()
    tmp = tempfile.mkdtemp(prefix="hq-sab-")
    bad = 0
    try:
        r0 = run_check(ROOT)
        if r0.returncode != 0:
            print(f"  RIG: the check on the tree did not pass (exit {r0.returncode})\n{r0.stdout[-600:]}")
            return 2
        print("  control: check_highlight_quiet.py on the tree, exit 0")
        for i, (label, rel, anchor, new, want) in enumerate(PLANTS):
            ok = rigs.run(label, plant, i, label, rel, anchor, new, want, tmp)
            if ok is False:
                bad += 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    if shas() != before:
        print("  RIG: a tree file's bytes changed during the run")
        return 2
    print("  the tree's AircraftManager.cpp and MqttPublisher.cpp: the same bytes after as before")
    print("HIGHLIGHT QUIET SABOTAGES AS PREDICTED" if bad == 0 and not rigs.names
          else f"HIGHLIGHT QUIET SABOTAGES: {bad} NOT AS PREDICTED")
    return rigs.close(0 if bad == 0 else 1)


def anchor_entries():
    """Every plant's anchor in the file it plants, for run.sh's --anchors pass (no plant runs)."""
    return [(label, rel, sc.read(os.path.join(ROOT, rel)), anchor) for label, rel, anchor, _, _ in PLANTS]


# --control: this driver's unplanted run alone, nothing planted.
CONTROL_TABLE = {"check_highlight_quiet.py": ("exit", 0)}


def control():
    run_check(ROOT)


if __name__ == "__main__":
    if sc.wants_control():
        sys.exit(sc.control_mode(os.path.basename(__file__), control, CONTROL_TABLE))
    if sc.wants_anchors():
        sys.exit(sc.anchors_mode(os.path.basename(__file__), anchor_entries()))
    sys.exit(main())

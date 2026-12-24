#!/usr/bin/env python3
"""S1 (#427): the auto card's open path is SILENT and is not the owner's action.

AircraftManager::AutoOpenCard() must call none of the things a tap-open or an alert does: no logbook claim, no usage
count (both are the owner's actions; a usage change would also need the README + support-page disclosure), no tone,
no ntfy, no MQTT, no NVS write (it changes no saved setting). Read from the source, by brace matching.

CONTROL: the same extractor must find ClaimTappedAircraft in HandleTap()'s body, so an extractor that reads nothing
cannot pass S1 by finding nothing.

S3: Update()'s 3-minute idle close leaves an UNTOUCHED auto card alone. That close runs before UpdateAutoCard and
measures from the last touch, and an auto card opens only after a quiet spell, so without the exclusion it would shut
every auto card on its first frame. The condition holding CARD_IDLE_CLOSE_MS must name autoCardOpen. CONTROL: that
condition is found. (There is no S2: it guarded a Follow path that cannot run while a card is open. Registration,
the 08:02Z append.)

S4: the card follows "Look up!"'s age rule. UpdateAutoCard asks PictureFreshForAlert once, in the candidate row, for that
contact. Only there: an open card is never shut by this rule. CONTROL: the candidate row is found.

THE OWNER, STRICTER (2026-12-10). S5: the gate's staleLine is StaleLineShows(), asked once. S6: that is the line the radar
paints: StaleLineShows asks NeedsReverify() and the stage, and StaleBanner's only "return false" is the one behind it, so
the line and the card cannot disagree. S7: the gate's cloudSource is useCloudSource, and the gate starts at all false, so a
build without the cloud feed opens no card. CONTROL: the three bodies and the gate are found.

THE OWNER, THE PHOTO ONLY (2026-12-10). S8: AutoOpenCard is called once, behind the choice's open, so a card opens only for a
photo that is ready. S9: the candidate row's photo state is AutoCardPhoto(), whose one Ready comes from PhotoHeld(), and the
card's draw and the tap ask that same PhotoHeld(), so a card that opens by itself draws the photo page on its first frame.
S10 (his "B"): behind a card, Update() runs ProcessAlerts() and nothing else, and only for an untouched auto card. S11: the
seconds in the texts are DWELL_MS: the settings page takes them from the constant, and the release note in docs/autocard.md
says the same number. README.md is public text, so its auto-card lines come in their own full-lane change: until then it may
say nothing, and any number it says is the same. CONTROL: ProcessAlerts is called in Update(), and the constant is found.

S12: every tracked contact is a candidate. The loop that fills the list has no way out (no break, continue, return or goto) and
no count in it, the list is emptied before it, and Pick is given all of it. More contacts can be tracked than one answer's
MAX_AIRCRAFT, because a contact that has left the feed is kept for a while: 75 on 2026-12-07. A loop that stopped at 60 left
out whichever came last by address, the nearest among them. CONTROL: the loop is found, and the candidate row is inside it.

THE OWNER, THE CAPTION (2026-12-10, evening). S13: the photo page's caption names the type in the PICTURE: photocaption::Write on
the photo's own address, drawn only for a library photo. S14: the settings page and the release note say "a photo of its
type", and none of them, nor README.md, says "its photo shows". S15: the address is the server's: the key and the path are built as the board
reads them, and every type in the library's manifest is 2 to 4 of A-Z and 0-9. CONTROL: the manifest has rows.

THE OWNER, ONE WORD ON BOTH PAGES (2026-12-10, night). S16: both pages caption the photo behind one decision, photocaption::
Shows() on the library flag and the plane's type code, asked once; the flag itself is read nowhere else in the draw, and the
feed sets it only for pk "type". So Santa's picture, sent with no type code, is captioned on neither page. S17: both pages
take their words from include/PhotoCaption.h: the details page draws photocaption::PLAIN, and the card's code holds neither
phrase as text of its own. CONTROL: the details page's caption row (cardlayout::DATA_CAPTION_Y) is drawn.

THE OWNER, THE 1.28's FAST MEMORY (2026-12-12, the running sum). S18: the candidate list is one PSRAM block
(heap_caps_malloc with MALLOC_CAP_SPIRAM), never a std::vector of candidates: a vector reserved at 2 x MAX_AIRCRAFT was
960 B, under ALWAYSINTERNAL's 4,096 B, so internal, held for good. S12 now also asks that the block is grown to hold every
contact the map holds (trackedAircraft.size() > candCap -> std::max(trackedAircraft.size(), ...)).
S19: the radar's eight per-frame lists take include/PsramAllocator.h (RadarList), none is a plain vector, and that allocator
asks for MALLOC_CAP_SPIRAM first. Six of them were under 4,096 B each, about 12.8 KB of fast memory held for good.

ONLY A TOUCH MAKES IT THE OWNER'S (docs/autocard-save.md). S20: UpdateAutoCard goes by the mark autoCardGlass, not by the touch
clock, which a settings save also stamps. The mark is set in NoteTouch and nowhere else, ProcessTouchSample calls that first
for a touched sample, AutoOpenCard clears it, and Initialise neither sets it nor calls NoteTouch. CONTROL: Initialise's own
stamp of the touch clock is found.

    python -I test/host/check_autocard_open.py <repo root>   exit 0 pass; 1 a forbidden call, or S3 to S20 off; 2 the rig (a
                                                             function or condition not found, a control blind)
"""
import re
import sys

FORBIDDEN = ("ClaimTappedAircraft", "usageStore.CardOpened", "PlayTone", "QueueNtfyPost", "mqtt.", "prefs.put",
             "putString")


def body(src, name):
    m = re.search(r"\n[A-Za-z_][\w:<>,\s\*&]*\bAircraftManager::" + re.escape(name) + r"\s*\((?:[^()]|\([^()]*\))*\)\s*(const\s*)?\{",
                  src)
    if not m:
        return None
    return block(src, m.end() - 1)


def block(src, i):
    """The braces that open at src[i], with what they hold."""
    depth = 0
    for j in range(i, len(src)):
        if src[j] == "{":
            depth += 1
        elif src[j] == "}":
            depth -= 1
            if depth == 0:
                return src[i:j + 1]
    return None


def strip_comments(s):
    s = re.sub(r"/\*.*?\*/", "", s, flags=re.S)
    return re.sub(r"//[^\n]*", "", s)


def words(s):
    """A document's text on one line: no quote marks, no line breaks."""
    return re.sub(r"\s+", " ", re.sub(r"(?m)^>\s?", "", s))


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    text = {}
    for rel in ("src/AircraftManager.cpp", "src/CloudFeed.cpp", "src/ConfigurationWebServer.cpp", "include/AutoCard.h", "include/PsramAllocator.h",
                "README.md", "docs/autocard.md",
                "proxy/photos/manifest.json", "proxy/src/photolicense.ts", "proxy/src/enrich.ts"):
        try:
            text[rel] = open(f"{sys.argv[1]}/{rel}", encoding="utf-8").read()
        except OSError as e:
            print(f"RIG: cannot read {rel} ({type(e).__name__})")
            return 2
    src = text["src/AircraftManager.cpp"]
    tap = body(src, "HandleTap")
    if tap is None or "ClaimTappedAircraft" not in strip_comments(tap):
        print("RIG: CONTROL blind: HandleTap's body was not found, or holds no ClaimTappedAircraft")
        return 2
    print("CONTROL: HandleTap's body found, and it claims (ClaimTappedAircraft): True")
    auto = body(src, "AutoOpenCard")
    if auto is None:
        print("RIG: AircraftManager::AutoOpenCard() not found")
        return 2
    code = strip_comments(auto)
    hits = [f for f in FORBIDDEN if f in code]
    print(f"S1 AutoOpenCard(): {code.count(chr(10)) + 1} lines read; forbidden calls found: "
          f"{', '.join(hits) if hits else 'none'}")
    # S3: the idle close's condition, from "if (inDetail" up to the "{" that opens its body, must name autoCardOpen.
    upd = body(src, "Update")
    if upd is None:
        print("RIG: AircraftManager::Update() not found")
        return 2
    ucode = strip_comments(upd)
    m = re.search(r"if \(inDetail\b[^{]*?CARD_IDLE_CLOSE_MS[^{]*\{", ucode)
    if m is None:
        print("RIG: CONTROL blind: Update()'s idle-close condition (inDetail ... CARD_IDLE_CLOSE_MS) was not found")
        return 2
    spares = "autoCardOpen" in m.group(0) and "autoCard.touched" in m.group(0)
    print(f"S3 Update() idle close: condition found: True; it spares an untouched auto card: {spares}")
    uac = body(src, "UpdateAutoCard")
    uac = strip_comments(uac) if uac else ""
    row = re.search(r"cand(?:\[n\+\+\] = |\.push_back\()\{[^;]*\}\)?;", uac)
    if row is None:
        print("RIG: CONTROL blind: UpdateAutoCard's candidate row (cand[n++] = {...};) was not found")
        return 2
    asks = uac.count("PictureFreshForAlert") == 1 and "!PictureFreshForAlert(kv.second)" in row.group(0)
    print(f"S4 UpdateAutoCard's candidate row: found: True; it asks the Look up! age rule: {asks}")
    shows, banner = body(src, "StaleLineShows"), body(src, "StaleBanner")
    if shows is None or banner is None or "autocard::Gate g" not in uac:
        print("RIG: CONTROL blind: StaleLineShows(), StaleBanner() or UpdateAutoCard's gate was not found")
        return 2
    shows, banner = strip_comments(shows), strip_comments(banner)
    line = (uac.count("StaleLineShows()") == 1
            and re.search(r"g\.staleLine = StaleLineShows\(\);", uac) is not None)
    print(f"S5 the gate's staleLine is StaleLineShows(): {line}")
    same = ("NeedsReverify()" in shows and "CurrentStaleStage() != StaleStage::Live" in shows
            and banner.count("return false") == 1
            and re.search(r"if \(!StaleLineShows\(\)\)\s*return false;", banner) is not None)
    print(f"S6 it is the line the radar paints (StaleBanner asks it, and nothing else hides the line): {same}")
    cloud = ("autocard::Gate g{};" in uac and uac.count("g.cloudSource") == 1
             and re.search(r"g\.cloudSource = useCloudSource;", uac) is not None)
    print(f"S7 the gate's cloudSource is useCloudSource, from all false: {cloud}")
    opens = (len(re.findall(r"(?<!::)\bAutoOpenCard\(", strip_comments(src))) == 1
             and re.search(r"if \(choice\.open\)\s*AutoOpenCard\(", uac) is not None)
    print(f"S8 a card opens by itself only behind the choice's open: {opens}")
    state, held = body(src, "AutoCardPhoto"), body(src, "PhotoHeld")
    state, held = strip_comments(state or ""), strip_comments(held or "")
    draw = strip_comments(body(src, "DrawDetailCard") or "")
    asked = "const bool hasPhoto = PhotoHeld(selectedIcao);"
    photo = ("AutoCardPhoto(kv.first, kv.second)" in row.group(0)
             and state.count("Photo::Ready") == 1
             and re.search(r"if \(PhotoHeld\(icao\)\)\s*return autocard::Photo::Ready;", state) is not None
             and all(t in held for t in ("photoReady", "photoIcao == icao", "photoSprite.getBuffer() != nullptr"))
             and asked in draw and asked in strip_comments(tap))
    print(f"S9 ready means the photo the card will draw: {photo}")
    if ucode.count("ProcessAlerts();") < 1:
        print("RIG: CONTROL blind: Update() holds no ProcessAlerts() call")
        return 2
    behind = (ucode.count("ProcessAlerts();") == 2
              and re.search(r"if \(inDetail\) \{\s*if \(autoCardOpen && !autoCard\.touched\)\s*ProcessAlerts\(\);\s*"
                            r"return;\s*\}", ucode) is not None)
    print(f"S10 the phone alerts, and nothing else, carry on behind an untouched auto card: {behind}")
    dwell = re.search(r"constexpr uint32_t DWELL_MS = (\d+);", text["include/AutoCard.h"])
    if dwell is None:
        print("RIG: CONTROL blind: include/AutoCard.h's DWELL_MS was not found")
        return 2
    ms, page = int(dwell.group(1)), text["src/ConfigurationWebServer.cpp"]
    said = {rel: re.findall(r"a photo of its type shows for about (\d+) seconds", words(text[rel])) for rel in ("README.md", "docs/autocard.md")}
    secs = {str(ms // 1000)}
    texts = (ms % 1000 == 0
             and page.count("a photo of its type shows for about %LOOKUP_CARD_S% seconds") == 1
             and page.count('if (var == "LOOKUP_CARD_S")  return String(autocard::DWELL_MS / 1000);') == 1
             and bool(said["docs/autocard.md"]) and set(said["docs/autocard.md"]) == secs
             and (not said["README.md"] or set(said["README.md"]) == secs))
    print(f"S11 the texts' seconds are DWELL_MS ({ms} ms; README.md {said['README.md']}, docs {said['docs/autocard.md']}): {texts}")
    loops = list(re.finditer(r"for \(const auto& kv : trackedAircraft\) (?=\{)", uac))
    inside = block(uac, loops[0].end()) if len(loops) == 1 else None
    if inside is None or row.group(0) not in inside:
        print("RIG: CONTROL blind: UpdateAutoCard's one loop over trackedAircraft, with the candidate row in it, was not found")
        return 2
    out = re.findall(r"\b(?:break|continue|return|goto|MAX_AIRCRAFT)\b", inside)
    given = (re.search(r"[;{}]\s*int n = 0;\s*(?:int loading = -1;\s*)?$", uac[:loops[0].start()]) is not None
             and uac.count("autocard::Pick(g, cand, n, ") == 1)
    holds = (uac.count("if (trackedAircraft.size() > candCap) {") == 1
             and uac.count("const size_t cap = std::max(trackedAircraft.size(), (size_t)(2 * MAX_AIRCRAFT));") == 1
             and uac.count("candCap = cap;") == 1)
    every = not out and given and holds
    print(f"S12 every tracked contact is a candidate (a way out or a count in the loop: {', '.join(out) or 'none'}; "
          f"counted from 0, and all of it given: {'yes' if given else 'no'}; the block grown to hold the map: "
          f"{'yes' if holds else 'no'}): {every}")
    caption = (draw.count("photocaption::Write(") == 1
               and re.search(r"photocaption::Write\(stock, tracked\.photoUrl\.c_str\(\)\);\s*"
                             r"centered\(stockPhoto \? CaptionForDisc\(backbuffer, stock, photocaption::PLAIN\) : "
                             r'"tap: details",', draw) is not None)
    print(f"S13 the photo page's caption names the type in the photo's own address, for a library photo only: {caption}")
    old = [rel for rel in ("README.md", "docs/autocard.md", "src/ConfigurationWebServer.cpp") if "its photo shows" in words(text[rel])]
    print(f"S14 no text says \"its photo shows\" (found in: {', '.join(old) or 'none'}): {not old}")
    targets = re.findall(r'"target": "([^"]*)"', text["proxy/photos/manifest.json"])
    if not targets:
        print("RIG: CONTROL blind: proxy/photos/manifest.json holds no target")
        return 2
    odd = [t for t in targets if not re.fullmatch(r"[A-Z0-9]{2,4}", t)]
    served = (text["proxy/src/photolicense.ts"].count("return `photo:${target}-${hash8}`;") == 1
              and text["proxy/src/enrich.ts"].count("body.p = `/api/v1/blipscope/photo/${photo.key}`;") == 1 and not odd)
    print(f"S15 the address is the server's, and its {len(targets)} library types all read (odd: {', '.join(odd) or 'none'}): {served}")
    feed = strip_comments(text["src/CloudFeed.cpp"])
    if draw.count("cardlayout::DATA_CAPTION_Y);") < 1:
        print("RIG: CONTROL blind: DrawDetailCard draws nothing at cardlayout::DATA_CAPTION_Y")
        return 2
    decided = (draw.count("const bool stockPhoto = photocaption::Shows(tracked.photoRepresentative, tracked.typeCode.c_str());") == 1
               and draw.count("photoRepresentative") == 1 and draw.count("stockPhoto") == 3
               and re.findall(r"photoRepresentative = ([^;]*);", feed) == ['(doc["pk"].as<String>() == "type")'])
    print(f"S16 both pages caption a library photo of a known type, and nothing else: {decided}")
    one = (re.search(r"if \(stockPhoto\) \{[^{}]*centered\(photocaption::PLAIN, cardlayout::DATA_CAPTION_Y\);", draw) is not None
           and not re.search(r'"[^"\n]*(?:stock|representative) photo', strip_comments(src)))
    print(f"S17 both pages take the words from include/PhotoCaption.h: {one}")
    psram = (uac.count("heap_caps_malloc(cap * sizeof(autocard::Candidate), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)") == 1
             and uac.count("heap_caps_malloc(") == 1 and "std::vector<autocard::Candidate>" not in uac
             and uac.count("static autocard::Candidate* cand = nullptr;") == 1)
    print(f"S18 the candidate list is one PSRAM block, never a vector in fast memory: {psram}")
    glass, init = body(src, "ProcessTouchSample"), body(src, "Initialise")
    glass, init = strip_comments(glass or ""), strip_comments(init or "")
    if "touchLastX = tx;" not in glass or "lastTouchActivityMs = millis();" not in init:
        print("RIG: CONTROL blind: ProcessTouchSample's body, or Initialise's stamp of the touch clock, was not found")
        return 2
    note, every_line = strip_comments(body(src, "NoteTouch") or ""), strip_comments(src)
    ours = (re.search(r"if \(!autoCard\.touched && autoCardGlass\) \{\s*autoCard\.touched = true;", uac) is not None
            and uac.count("autoCard.touched = true;") == 1 and uac.count("lastTouchActivityMs") == 1
            and "g.lastTouchMs = (uint32_t)lastTouchActivityMs;" in uac
            and "lastTouchActivityMs = now;" in note and "if (autoCardOpen) autoCardGlass = true;" in note
            and every_line.count("autoCardGlass = true;") == 1 and "autoCardGlass = false;" in code
            and re.search(r"if \(touched\) \{\s*NoteTouch\(now\);", glass) is not None
            and "NoteTouch(" not in init and "autoCardGlass" not in init)
    print(f"S20 only a touched sample makes an auto card the owner's, never a settings save: {ours}")
    lists = ("gRadarContacts", "gBadgeContacts", "gBadgeAt", "gBadgeOrder", "gBadgeObstacles", "gBadgeLabels", "gBadgeHold",
             "gBadgeHoldNext")
    code = strip_comments(src)
    decl = {m.group(2): m.group(1) for m in re.finditer(r"\nstatic (\w[\w:]*)<[^;\n]*>\s+(g\w+)[^;\n]*;", code)}
    decl.update({n: m.group(1) for m in re.finditer(r"\nstatic (\w[\w:]*)<[^;\n]*>\s+(g\w+(?:,\s*g\w+)+);", code)
                 for n in re.split(r",\s*", m.group(2))})
    missing = [n for n in lists if n not in decl]
    if missing:
        print(f"RIG: S19 found no declaration of {', '.join(missing)}")
        return 2
    plain = [n for n in lists if decl[n] != "RadarList"]
    alloc = strip_comments(text["include/PsramAllocator.h"])
    first = re.search(r"heap_caps_malloc\(([^;]*)\);", alloc)
    radar = (not plain and code.count("template <typename T> using RadarList = std::vector<T, PsramAllocator<T>>;") == 1
             and first is not None and "MALLOC_CAP_SPIRAM" in first.group(1))
    print(f"S19 the radar's {len(lists)} lists live in PSRAM (plain vectors: {', '.join(plain) or 'none'}): {radar}")
    ok = (not hits and spares and asks and line and same and cloud and opens and photo and behind and texts and every
          and caption and not old and served and decided and one and psram and radar and ours)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())

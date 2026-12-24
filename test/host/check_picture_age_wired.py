#!/usr/bin/env python3
"""The ghosts rule is WIRED (include/PictureAge.h; registration REG_GHOSTS, B2). test_picture_age.cpp proves the
arithmetic; this proves AircraftManager asks it, at both places that decide, read from the source by brace matching.

  W1  ConsumeFetchResult refuses a picture older than the newest merged -- `if (res->ok && pictureage::RefuseOlder(`
      whose block sets `res->ok = false` (the keep path) -- BEFORE its first trackedAircraft.emplace.
  W2  IsOverhead returns false unless PictureFreshForAlert(tracked), BEFORE it reads CentreDistanceKm. Every
      overhead claim (the LOOK UP ring, the tone, ntfy, MQTT's flag and its event) goes through IsOverhead.
  W3  ConsumeFetchResult stores each merged contact's picture lag: `.pictureLagMs = dataLagAtMergeMs;` exactly twice
      (the new contact and the updated one).
  W4  ConsumeFetchResult moves the newest-merged mark only by pictureage::Advance.
  W5  ConsumeFetchResult takes the lag from pictureage::LagMs (it saturates; the old arithmetic wraps).
  W6  ConsumeFetchResult refuses a picture older than the merge limit on arrival -- `if (res->ok &&
      pictureage::RefuseTooOld(` whose block sets `res->ok = false` -- BEFORE its first trackedAircraft.emplace.
  W7  the marks belong to a place. Initialise() moves placeSeq on; RequestFetch's cloud request takes it; RunFetchTask
      copies it to the answer; and ConsumeFetchResult passes both marks (newestPictureT, and StaleLook.h's mergedEpoch)
      through pictureage::MarkFor and then stores the answer's place, in that order, BEFORE RefuseOlder is asked.
  W8  the picture's time is asked for, once: RunFetchTask's /blips GetJson passes `true` for wantServedTime and no
      other GetJson call in src/ does; the answer brings servedEpoch and servedAtMs back (H74).
  W9  no picture is judged by the board's clock: ParseBlips, and in ConsumeFetchResult RefuseTooOld, LagMs and Advance,
      all take pictureNow, which each function makes once, by pictureage::NowFor from that reply's servedEpoch.
  W10 the time can arrive: GetJsonImpl (HttpRequestManager.cpp) lists Date LAST, collects the whole list for a caller that
      asked and all but the last for one that did not, and reads servedEpoch and servedAtMs before the body. A count left
      at the old number would collect no Date, fall back to the board's clock, and nothing would fail.

CONTROLS: ConsumeFetchResult's body holds graceMs, IsOverhead's holds CentreDistanceKm, Initialise's holds lastFetch,
RequestFetch's holds rangeKmCfg and RunFetchTask's holds ParseBlips, so an extractor that reads nothing cannot pass by
finding nothing.

    python -I test/host/check_picture_age_wired.py <repo root>   exit 0 wired; 1 a rule not wired; 2 the rig
"""
import glob
import os
import re
import sys


def body(src, name):
    m = re.search(r"\n[A-Za-z_][\w:<>,\s\*&]*\bAircraftManager::" + re.escape(name) + r"\s*\([^)]*\)\s*(const\s*)?\{",
                  src)
    if not m:
        return None
    i = m.end() - 1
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


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    try:
        src = open(f"{sys.argv[1]}/src/AircraftManager.cpp", encoding="utf-8").read()
    except OSError as e:
        print(f"RIG: cannot read src/AircraftManager.cpp ({type(e).__name__})")
        return 2
    merge = body(src, "ConsumeFetchResult")
    ovh = body(src, "IsOverhead")
    if merge is None or "graceMs" not in strip_comments(merge):
        print("RIG: CONTROL blind: ConsumeFetchResult's body was not found, or holds no graceMs")
        return 2
    if ovh is None or "CentreDistanceKm" not in strip_comments(ovh):
        print("RIG: CONTROL blind: IsOverhead's body was not found, or holds no CentreDistanceKm")
        return 2
    other = {}
    for name, word in (("Initialise", "lastFetch"), ("RequestFetch", "rangeKmCfg"), ("RunFetchTask", "ParseBlips")):
        b = body(src, name)
        if b is None or word not in strip_comments(b):
            print(f"RIG: CONTROL blind: {name}'s body was not found, or holds no {word}")
            return 2
        other[name] = strip_comments(b)
    print("CONTROLS: ConsumeFetchResult holds graceMs, IsOverhead holds CentreDistanceKm, Initialise holds lastFetch, "
          "RequestFetch holds rangeKmCfg, RunFetchTask holds ParseBlips: True")
    m = strip_comments(merge)
    o = strip_comments(ovh)

    emplace = m.find("trackedAircraft.emplace(")
    r = re.search(r"if \(res->ok && pictureage::RefuseOlder\([^;{]*\)\)\s*\{[^}]*?res->ok = false;", m)
    w1 = r is not None and emplace >= 0 and r.start() < emplace
    g = re.search(r"if \(!PictureFreshForAlert\(tracked\)\)\s*return false;", o)
    w2 = g is not None and g.start() < o.find("CentreDistanceKm")
    w3 = m.count(".pictureLagMs = dataLagAtMergeMs;") == 2
    w4 = re.search(r"newestPictureT = pictureage::Advance\(", m) is not None
    w5 = re.search(r"dataLagAtMergeMs = pictureage::LagMs\(", m) is not None
    t = re.search(r"if \(res->ok && pictureage::RefuseTooOld\([^;{]*\)\)\s*\{[^}]*?res->ok = false;", m)
    w6 = t is not None and emplace >= 0 and t.start() < emplace
    at = [m.find(x) for x in ("newestPictureT = pictureage::MarkFor(newestPictureT, mergedPlace, res->place);",
                              "mergedEpoch = pictureage::MarkFor(mergedEpoch, mergedPlace, res->place);",
                              "mergedPlace = res->place;", "pictureage::RefuseOlder(")]
    w7 = (other["Initialise"].count("++placeSeq;") == 1 and other["RequestFetch"].count("req->place = placeSeq;") == 1
          and other["RunFetchTask"].count("res->place = req->place;") == 1
          and at[0] >= 0 and at[1] >= 0 and max(at[0], at[1]) < at[2] < at[3])
    # Every GetJson statement in src/, comments stripped (one of them holds a ';'), that passes `true` last.
    asks = []
    for path in glob.glob(os.path.join(sys.argv[1], "src", "**", "*.cpp"), recursive=True):
        code = strip_comments(open(path, encoding="utf-8").read())
        asks += [c for c in re.findall(r"\.GetJson\([^;]*;", code) if re.search(r",\s*true\);$", c)]
    w8 = (len(asks) == 1 and "CloudFeed::BlipsUrl(" in asks[0]
          and other["RunFetchTask"].count("res->servedEpoch = result.servedEpoch;") == 1
          and other["RunFetchTask"].count("res->servedAtMs = result.servedAtMs;") == 1)
    flat_run, flat_m = " ".join(other["RunFetchTask"].split()), " ".join(m.split())
    now_run = ("const long pictureNow = pictureage::NowFor(result.servedEpoch, millis() - result.servedAtMs, "
               "(long)time(nullptr));")
    now_m = "const long pictureNow = pictureage::NowFor(res->servedEpoch, millis() - res->servedAtMs, (long)time(nullptr));"
    lags = re.findall(r"pictureage::LagMs\(([^,]*),", flat_m)
    w9 = (flat_run.count(now_run) == 1 and flat_m.count(now_m) == 1
          and "CloudFeed::ParseBlips(doc, res->aircraft, res->dataEpoch, pictureNow)" in flat_run
          and len(lags) >= 3 and set(lags) == {"pictureNow"}
          and "pictureage::Advance(newestPictureT, res->dataEpoch, pictureNow)" in flat_m)
    try:
        http = " ".join(strip_comments(open(f"{sys.argv[1]}/src/HttpRequestManager.cpp", encoding="utf-8").read()).split())
    except OSError as e:
        print(f"RIG: cannot read src/HttpRequestManager.cpp ({type(e).__name__})")
        return 2
    impl = http[http.find("HttpResult HttpRequestManager::GetJsonImpl("):]
    impl = impl[:impl.find("HttpResult HttpRequestManager::GetJson(")]
    if "deserializeJson(doc" not in impl:
        print("RIG: CONTROL blind: GetJsonImpl's body was not found, or parses nothing")
        return 2
    order = [impl.find(x) for x in ('"Date" };', "const size_t collectAll = sizeof(kCollectHeaders) / sizeof(kCollectHeaders[0]);",
                                    "const size_t collectCount = wantServedTime ? collectAll : collectAll - 1;",
                                    "http.collectHeaders(kCollectHeaders, collectCount);", "responseCode = http.GET();",
                                    'result.servedEpoch = httpdate::Parse(http.header("Date").c_str());',
                                    "result.servedAtMs = result.servedEpoch != 0 ? millis() : 0;", "deserializeJson(doc")]
    w10 = min(order) >= 0 and order == sorted(order)
    for name, ok in (("W1 the merge refuses an older picture onto the keep path, before any emplace", w1),
                     ("W2 IsOverhead asks PictureFreshForAlert before it reads a position", w2),
                     ("W3 each merged contact stores its picture's lag (twice)", w3),
                     ("W4 the newest-merged mark moves only by Advance", w4),
                     ("W5 the lag comes from LagMs", w5),
                     ("W6 the merge refuses a picture over the merge limit onto the keep path, before any emplace", w6),
                     ("W7 the marks belong to a place: the save, the request, the answer and the merge carry it", w7),
                     ("W8 the picture poll, and nothing else, asks for the reply's time and brings it back", w8),
                     ("W9 every age is judged by pictureNow, made from the reply's own time", w9),
                     ("W10 the reply's time is collected for the caller that asks, and read before the body", w10)):
        print(f"{name}: {ok}")
    return 0 if (w1 and w2 and w3 and w4 and w5 and w6 and w7 and w8 and w9 and w10) else 1


if __name__ == "__main__":
    sys.exit(main())

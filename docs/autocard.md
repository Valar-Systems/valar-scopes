# The auto card (#427)

**Status: on a branch (`map-client/427-autocard`), not merged, not released.** The owner's ruling of 2026-12-07 is
the spec. The registration, which freezes the predictions, assumptions and sizing method, lives outside the repo:
`_handoffs/map-client/427-autocard-20261208/REGISTRATION_427_AUTOCARD.txt`. This file supersedes
[v17-overhead-card.md](v17-overhead-card.md).

## What the owner sees

When a plane passes within the Look up! distance (`lookup-dist`, default 3 in the radar's unit), its card opens by
itself, silently, with a photo of the plane's type filling the screen. The photo stays for 15 seconds, whether or not the plane has
left the distance by then, and the screen it covered comes back. A tap on the photo turns to the card's details, and from
then on it is an ordinary card, as if the owner had tapped the plane.

**No photo, no card.** The board knows before it opens anything. The details Blipscope Cloud sends for a plane say whether
the library has a photo of it. If so, the board fetches the photo in the background, while the screen stays as it is, and
opens the card only once the photo is decoded and in memory. A photo that does not arrive, or does not decode, counts as
none for that pass, and the next nearest plane gets its turn. A library photo of the plane's type counts as its photo; the
card captions it with the type, "stock photo: B739" (include/PhotoCaption.h), so an Alaska flight over a photo of a Delta jet
reads as a picture of that type of plane. The library doesn't record the airline in a photo, and holds one photo per type.
About 1 plane in 15 has none: 6.5 % of lookups in the week to 2026-11-12
([card-nophoto-fix.md](card-nophoto-fix.md), Q1).

It never opens:

- at night (solar night at the radar centre), or before the clock has synced;
- within 15 s of a touch;
- over another card, the reset menu, the Follow face or the Connect (set-up) screen;
- while an emergency or military alert is showing;
- within the minimum gap after the last auto card closed;
- for a plane "Look up!" may not fire for: its picture was over 60 s old when it arrived, or the board has had no data
  for 75 s. The owner ruled on 2026-12-08 that the card follows Look up!'s own rule
  ([PictureAge.h](../include/PictureAge.h));
- while the STALE line shows, in any of its wordings (`STALE DATA`, `STALE 2m`, `NO DATA`, `NEEDS VERIFY`), on whatever
  screen the board is. By day that is from 45 s of data age, earlier than Look up!'s 75 s;
- on a board fed by its own receiver or by OpenSky, in v21. Those two have no freshness rule for the card yet; that is on
  the v22 list.

The last two are the owner's, 2026-12-10: "auto card: stricter. Shut while the STALE line shows, and shut on own-receiver
and OpenSky boards for v21." They stop a card from opening; a card already open keeps its own end. A tap opens a card on
every board, as before, and Look up!'s ring, tone and alerts keep their own rule.

It opens at most once per plane per pass, closest plane first. While one plane's photo is loading, that plane is kept even
if another comes nearer, as long as it still qualifies; everything in the list above is asked again when the card opens.

The photo, the 15 seconds and the tap are the owner's, 2026-12-10: "The auto card shows only the photo page, not the text
page. It stays for 15 seconds, counted from when the photo is on the screen. ... No photo for that plane: no card opens."

**On by default, existing owners included.** Its own switch, "Open the card by itself", sits under Look up! on the
settings page (key `lookup-card`, default on). It is independent of the Look up! ring and its phone alert, which stay
off by default. It changes no other setting, and it plays no sound, posts no phone alert and publishes no MQTT event.

## Where the code is

| piece | where |
|---|---|
| the rule: which contact, when it opens, when it closes | `include/AutoCard.h` (pure; `test/host/test_autocard.cpp`) |
| the distance (shared with the ring, tone and phone alert) | `AircraftManager::CentreDistanceKm`; `IsOverhead` calls it |
| the age rule (shared with them too) | `AircraftManager::PictureFreshForAlert`, asked per contact in `UpdateAutoCard` (`check_autocard_open.py`, S4) |
| the STALE line's rule | `AircraftManager::StaleLineShows`, the same question the banner asks before it paints (S5, S6) |
| the source's rule | `Gate::cloudSource`, from `useCloudSource` (S7) |
| the photo's state: ready, none, or to be loaded | `AircraftManager::AutoCardPhoto`; ready is `PhotoHeld`, the test the card draws its photo page by (S8, S9) |
| the lookups, the same ones a tapped card makes | `AircraftManager::LoadDetails`, called for the open card and for the plane whose photo is wanted |
| the 15 seconds, one value | `autocard::DWELL_MS`; the settings page prints it, and S11 holds README.md and the release note below to it |
| the phone alerts carry on behind an untouched auto card | `Update()`, at its `inDetail` return (S10) |
| each rule broken once, on purpose | `test/host/sabotage_autocard.py`, run by `run.sh` |
| inputs, open and close | `AircraftManager::UpdateAutoCard`, before `Update()`'s `inDetail` return |
| the open itself: no claim, no count, no tone, no ntfy, no MQTT, no NVS | `AircraftManager::AutoOpenCard`, held by `test/host/check_autocard_open.py` (S1) |
| the gap starts whoever closes it | `ExitDetail`, plus `UpdateAutoCard` for a card closed by another path (`OpenFollowFromCard`) |
| the 3-minute idle close leaves an untouched auto card alone (it would otherwise shut it on its first frame) | `Update()`, held by `check_autocard_open.py` (S3) |

**Follow.** A card, auto or tapped, never drops Follow's takeoff or landing surface. The surface runs inside
`ConsumeFetchResult`, which `Update()` skips while any card is open, so the transition fires when the card closes: for
an untouched auto card, at most `DWELL_MS` late.
| the switch | `ConfigurationWebServer.cpp` (`%LOOKUP_CARD%`, `SaveToggle("lookup-card")`) and `AircraftManager` config load, both through `configmigration::ResolveToggle(stored, autocard::DEFAULT_ON)` |

**No settings migration.** A firmware default reaches only a key that was never written
([ConfigMigration.h](../include/ConfigMigration.h)). No release image has ever written `lookup-card`: 0 of the 20
v-tags name it in `src/` or `include/` (control: 17 name `lookup-alert`). And a save from an older page cannot write
it, because `SaveToggle` writes "false" only for names the page's `cfg-toggles` vocabulary declares.
`test/host/test_autocard_settings.cpp` proves both, against the v20 page's own checkbox list
(`test/host/fixtures/v20_form_checkboxes.txt`, generated from the v20 tag by `gen_v20_form_checkboxes.py`). **Changing
`DEFAULT_ON` later needs a ConfigMigration entry.**

## The phone alert carries on behind the card

The card and the Look up! phone alert share a trigger, and `Update()` stops at an open card before it sends phone alerts. So
the card held the alert back, or lost it. Simulated before this was changed, with one plane crossing the 3 km circle, 8
start times each and a card of 30 seconds:

| | plane inside for 44 s | plane inside for 12 s |
|---|---|---|
| card off | alert within 2 s, 8 of 8 | alert within 2 s, 8 of 8 |
| card on | alert 30 s late, 8 of 8 | never sent, 8 of 8 |

The owner chose on 2026-12-10 that the phone alerts carry on behind the card. So behind a card that opened by itself, until
it is touched, `Update()` sends the phone alerts and nothing else. No new pictures are merged there, so a plane that first
reports while the card is up alerts after it closes. A card the owner tapped, or touched, still holds the alerts back, as
it always has.

Simulated again after the change, the same 32 runs with a photo that takes 0.6 s: the alert goes out 1.1 to 3.0 s after the
plane comes within the distance, in all 16 runs with the card on. With the card off nothing changed. The photo and the alert
share the one network worker, so a slow photo holds the alert for as long as it loads: 7 s with a photo that takes 5 s.

## The sizing (decided by the owner, 2026-12-08)

**Decided by the owner 2026-12-08: distance 3 / 30 s / 2 min; web and kiosk on** ("auto card: as proposed" and "auto
card on the web and kiosk: on"). The 30 s became 15 s on 2026-12-10. The shares of time below were worked out with 30 s, so
with 15 s cards take less of the day. The distance is 3 in the radar's own unit, the Look up! default (`lookup-dist` is
entered in the radar's unit): 3 km on a km radar, 3 mi on a mile one. The count below measured 3 km.

Real passes were counted through Blipscope Cloud on 2026-12-08, 04:56-13:45Z, at three public places in UK daylight,
by rules frozen before any daylight data existed. A pass is one aircraft's run of positions with no gap over 10
minutes; it counts at a distance if its closest approach (taken along each segment between positions) is within it.
Daylight is the device's own night rule. Passes per complete daylight hour, mean:

| place | 3 km | 5 km | 8 km | daylight hours |
|---|---|---|---|---|
| a big airport (Heathrow) | 80.0 | 81.2 | 87.0 | 5 |
| a suburb (Watford) | 23.4 | 32.4 | 47.8 | 5 |
| a country town (Hay-on-Wye) | 0.5 | 1.2 | 3.2 | 4 |

The presence check (at least 20 airport passes at 3 km in every hour) held in all 5 hours; no answer failed, none was
capped, and the data was a median 1.3 s old. Two predictions missed: the suburb at 3 km (23.4 against 2-15) and at 5 km
(32.4 against 5-30) carries far more traffic than expected.

The proposals, by those frozen rules, which the owner took as proposed:

- **Distance: 3** (unchanged). Moving to 5 needed both a quiet town (0.5 < 1: yes) and a quiet suburb (32.4 <= 12: no).
- **Card time (`DWELL_MS`): 30 s**, then **15 s** by the owner on 2026-12-10. A suburban pass spends a median 41.8 s inside
  3 km (117 passes); rounded to 40 and held to the registered 10-30 s.
- **Gap (`GAP_MS`): 120 s**, the smallest of 30/60/120/180/300/600 s at which cards fill at most 20% of a daylight hour
  next to the airport (16.5%; 24.3% at 60 s). At 120 s the gap skips 299 of 400 airport passes, 55 of 117 suburban
  ones and none of the town's 2; an owner near the airport sees about 20 cards a daylight hour, in the suburb about 12.

`TOUCH_QUIET_MS` (15 s) is not sized: it is about the hand, not the sky.

## Decided by the owner

- **Altitude.** The 2026-10-08 review said a card that is on for everyone should come with an altitude filter or
  ceiling, so cruise traffic does not trigger it. The 12-07 ruling says "same trigger, same distance", so this card has
  no altitude term, exactly like the ring.
- **Website and kiosk: on** (2026-12-08). The web build is this firmware compiled to WebAssembly: it compiles this
  code, and its config map (`tools/web-renderer/web/web_config.cpp`) leaves `lookup-card` unset, so `DEFAULT_ON`
  applies. `tools/web-renderer/check_autocard_on.mjs`, run by `build.sh` with its selftest before anything compiles,
  refuses a config entry that turns it off, a web data source other than the cloud (the card opens nowhere else), and
  `DEFAULT_ON` becoming false. **But no card opens there yet:** the web build fetches no photos
  (`tools/web-renderer/web/web_http.cpp`), and since 2026-12-10 there is no card without one. The switch stays on, with
  one condition (the owner, 2026-12-10): **when photos come to the website or the kiosk, the owner is asked before the card
  starts opening there.** The same check holds it: with the switch on, it fails with "ask the owner first" as soon as that
  build can get a photo or its code names one. Not covered by it: a page passing
  `lookup-card` at runtime (`web_config_set`); the website's page code lives in another repo.
- **Lookups.** An auto card makes the lookups a tapped card makes (its photo, and `/enrich` for a contact not yet
  enriched), before it opens: at most one photo request per plane per pass unless the loading is interrupted, and only while
  every rule above would let a card open. At most 3600 / (GAP + DWELL) cards per daylight hour.

## Release note (draft)

> **New: the card opens by itself.** When a plane passes within your Look up! distance, a photo of its type shows for about 15
> seconds, silently, then your screen comes back. Want more? Tap the photo for the plane's details. It never opens at night,
> while you're using the screen, while your planes are out of date or for a plane whose type has no photo, and shows each plane
> only once per pass. It's on for every Blipscope that gets its planes from Blipscope Cloud; it doesn't open yet if yours uses your own
> receiver or OpenSky. To turn it off: open your Blipscope's settings page, find **Look up!**, untick **Open the card by
> itself**, and save.

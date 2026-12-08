# The auto card (#427)

**Status: on a branch (`map-client/427-autocard`), not merged, not released.** The owner's ruling of 2026-12-07 is
the spec. The registration, which freezes the predictions, assumptions and sizing method, lives outside the repo:
`_handoffs/map-client/427-autocard-20261208/REGISTRATION_427_AUTOCARD.txt`. This file supersedes
[v17-overhead-card.md](v17-overhead-card.md).

## What the owner sees

When a plane passes within the Look up! distance (`lookup-dist`, default 3 in the radar's unit), its card opens by
itself, silently. It closes after a set time, or sooner when the plane leaves the distance, and the screen it covered
comes back. Touching it keeps it open: it is then an ordinary card.

It never opens:

- at night (solar night at the radar centre), or before the clock has synced;
- within 15 s of a touch;
- over another card, the reset menu, the Follow face or the Connect (set-up) screen;
- while an emergency or military alert is showing;
- within the minimum gap after the last auto card closed.

It opens at most once per plane per pass, closest plane first, and it works with no photo.

**On for everyone, existing owners included.** Its own switch, "Open the card by itself", sits under Look up! on the
settings page (key `lookup-card`, default on). It is independent of the Look up! ring and its phone alert, which stay
off by default. It changes no other setting, and it plays no sound, posts no phone alert and publishes no MQTT event.

## Where the code is

| piece | where |
|---|---|
| the rule: which contact, when it opens, when it closes | `include/AutoCard.h` (pure; `test/host/test_autocard.cpp`) |
| the distance (shared with the ring, tone and phone alert) | `AircraftManager::CentreDistanceKm`; `IsOverhead` calls it |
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

## Provisional values

`DWELL_MS` (20 s, how long an untouched card stays) and `GAP_MS` (120 s, the minimum gap) are provisional. They come
from a count of real passes at 3, 5 and 8 km through Blipscope Cloud, by the rules frozen in the registration
(section 4.5). `TOUCH_QUIET_MS` (15 s) is not sized: it is about the hand, not the sky.

## For the owner (listed, not decided on the branch)

- **Altitude.** The 2026-10-08 review said a card that is on for everyone should come with an altitude filter or
  ceiling, so cruise traffic does not trigger it. The 12-07 ruling says "same trigger, same distance", so this card has
  no altitude term, exactly like the ring.
- **Website and kiosk.** The web build is this firmware compiled to WebAssembly, so the card travels with it and
  would be on there too. Whether it should be is his call; nothing under `tools/web-renderer` changed.
- **Lookups.** An auto card makes the lookups a tapped card makes (its photo, and `/enrich` for a contact not yet
  enriched): at most one photo request per card shown, and at most 3600 / (GAP + DWELL) cards per daylight hour.

## Release note (draft)

> **New: the card opens by itself.** When a plane passes within your Look up! distance, its card now opens for a few
> seconds, silently, then your screen comes back. Touch it to keep it open. It never opens at night or while you're
> using the screen, and shows each plane only once per pass. It's on for everyone. To turn it off: open your
> Blipscope's settings page, find **Look up!**, untick **Open the card by itself**, and save.

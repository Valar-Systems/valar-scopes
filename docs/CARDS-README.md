# Print cards

**The card design lives in Canva; the cards in this repo (`docs/*card*.html`) are the fallback and the source of truth for the wording only** — `scripts/check-print-cards.mjs` asserts two sentences **exactly** in CI — the data note, and step 2's join instruction (*"Point your phone's camera at the screen and tap Join. No prompt? Join the Wi-Fi network named on the screen. After you tap Join, the setup page takes a few seconds to appear."*, since v15's Wi-Fi QR setup screen) — so Canva and the repo cannot drift on copy.

## The Quick Start card since December 2026

- **Black only**, for a black-and-white printer: no green line, no grays, black dots.
- **Zoom, on the front:** *"Swipe up on the radar to zoom in, down to zoom out. Press and hold it to zoom in close, and
  again to zoom back out."* Swipe zoom came with v16 (PR #374), press and hold with v17
  (`docs/v17-long-press-zoom.md`). This replaces the two lines that were pending here.
- **The QR code is real** (valarsystems.com/blipscope) instead of an empty box. Scan it from a paper proof before a print
  run.
- **"Then redo step 2, and step 3 if you moved."** is its own paragraph in the file, run on in the same line:
  `scripts/check-card-gestures.mjs` compares the reset sentence before it with the firmware, word for word.
- The Canva design needs the same changes before anything is printed from it.

## Pending: next release (specs only; not built, not on any card)

Moved out of v17 on 2026-10-14: v17 ships only what was already in main.

- **Overhead card** (`docs/v17-overhead-card.md`): *"When a plane passes overhead, a card shows it
  for a few seconds. Tap it for details."* The wording depends on the default decided in that spec.
  If the card sits behind "Look up!", the line begins *"With Look up! on, ..."*.
- **What's new** (`docs/v17-whats-new.md`): *"After an update, tap 'What's new' on the radar to see
  what changed."*

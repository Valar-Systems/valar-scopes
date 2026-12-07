# DIY Kit build guide renders

The step pictures in [`docs/images/build-guide-v5/`](../../docs/images/build-guide-v5) are
highlighted CAD views rendered from the Fusion model **Blipscope V5** (Blipscope project,
Hardware folder). The support page's "Building a DIY Kit" section
([`proxy/pages/support.html`](../../proxy/pages/support.html)) shows them, and
[`make_pdf.py`](make_pdf.py) turns that same section into the printable
[`docs/Blipscope-Build-Guide.pdf`](../../docs/Blipscope-Build-Guide.pdf).

Colours: blue is the part added in the step, red the screws, orange the nuts; parts
already in place keep their own colour or go neutral gray.

| File | Runs in | Role |
| --- | --- | --- |
| `v5_steps.py` | (data) | Every step's parts, roles and camera (`STEPS`), and how each published image is made from them (`IMAGES`). |
| `stage.py` | Fusion | Shows only a step's parts, colours them by role and points the camera. The first run saves the model's look to a temp file named after the document. |
| `restore.py` | Fusion | Puts the model's visibility, appearances, opacity and camera back and deletes that file. Run it when you're done, before saving the model. |
| `finish.py` | local | Composites the transparent screenshot on white and crops it. |
| `label.py` | local | `finish.py` plus text labels with leader lines. |
| `pair.py` | local | Two finished images side by side, with captions. |
| `make_pdf.py` | local | The printable PDF from the support page's kit section (headless Chrome or Edge). |

The pipeline came from the Ropener repo (`tools/build-guide/` there); this copy names the
state file after the document, and adds `hide` / `hide_bodies` to a step.

## Re-rendering an image

1. In Fusion, with **Blipscope V5** active and no command dialog open, run a loader
   through the Fusion MCP with the step name:

   ```python
   import os
   D = r'C:\path\to\valar-scopes\tools\build-guide'
   NAME = '01-weights'

   def run(context):
       s = {}
       exec(compile(open(os.path.join(D, 'v5_steps.py'), encoding='utf-8').read(), 'v5_steps', 'exec'), s)
       g = {'__name__': 'stage', 'STEP': s['STEPS'][NAME]}
       exec(compile(open(os.path.join(D, 'stage.py'), encoding='utf-8').read(), 'stage', 'exec'), g)
       g['run'](context)
   ```

2. Take a transparent screenshot at the size `IMAGES` gives (Fusion MCP read,
   `queryType: screenshot`, `direction: current`, `transparentBackground: true`).
3. Post-process as `IMAGES` says, from the repo root:

   ```sh
   py -3.13 tools/build-guide/finish.py shot.png docs/images/build-guide-v5/01-weights.png
   py -3.13 tools/build-guide/pair.py a.png b.png "caption a" "caption b" docs/images/build-guide-v5/03-board-bezel.png
   py -3.13 tools/build-guide/label.py shot.png docs/images/build-guide-v5/07-usb-lead.png '<spec as JSON>'
   ```

4. Run `restore.py` the same way (no `STEP`), then rebuild the PDF:
   `py -3.13 tools/build-guide/make_pdf.py`.
5. CI's binary-strings check allows a PDF only by its exact hash, so a rebuilt PDF fails it until
   `scripts/binary-allow.txt` is re-pinned. `make_pdf.py` ends with the text read that allowlist
   records and prints the replacement line; use it only when every count it prints is zero.

The support page loads the pictures from `raw.githubusercontent.com/.../main/...`, so new
or changed pictures only show there once they are on `main`, and the page itself only
changes after the proxy Worker is deployed.

## Gotchas

- All the case screws (bezel, bottom, back plate) are one Fusion component, and a colour
  applies to the component's body, so every instance takes the same colour. Each view
  keeps the screws it doesn't highlight out of sight (see the comments in `v5_steps.py`).
- The camera needs `viewExtents` set as well as eye and target: left at this document's
  stale 0.4 cm, Fusion put the eye metres away. `stage.py` sets it.
- The base used to take four screws; the front pair (`...Screws for Plastic:10` and `:11`,
  under the front pads) was dropped from the design and the model on 2026-12-02.

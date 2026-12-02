# Fusion scripts

Scripts that change the Fusion model **Blipscope V5** (Blipscope project, Hardware
folder). Every script that edits the model is kept here so it can be re-run or adapted.

| Script | What it does |
| --- | --- |
| `v5_pads.py` | Adds the four non-slip pads (Ø8 × 2 mm, `Rubber - Soft`) in the round recesses under the bottom housing, found from the model's geometry. Deletes and rebuilds the `pads` component, then checks for clashes. |

Run a script through the Fusion MCP with a loader, so the file in the repo is what runs:

```python
PATH = r'C:\path\to\valar-scopes\tools\fusion\v5_pads.py'

def run(context):
    g = {'__name__': 'v5_pads'}
    exec(compile(open(PATH, encoding='utf-8').read(), PATH, 'exec'), g)
    g['run'](context)
```

A script that raises is rolled back by Fusion. None of them save the model; save it in
Fusion afterwards.

# Santa's picture

The owner supplies the picture (Santa registration D7, by Fri 11 Dec). It becomes four files here:

| file | size | which boards get it |
|---|---|---|
| `legacy.jpg` | 150x100 | any board `squareSizeFor()` gives no square (FW below 7, or an unknown model) |
| `240.jpg` | 240x240 | full-bleed 240 panels |
| `412.jpg` | 412x412 | full-bleed 412 panels |
| `480.jpg` | 480x480 | full-bleed 480 panels |

1. Render the files with `npx tsx scripts/render-santa-picture.ts <his picture>`. It uses the photo library's own
   renders (baseline JPEG, q82, EXIF stripped).
2. Look at all four before going on. Check the 240 in the disc.
3. Embed them with `npx tsx scripts/embed-santa-picture.ts`. It writes `src/santa/picture-keys.generated.ts` and
   `src/santa/picture-bytes.generated.ts`. CI runs `--check` against this folder.

The folder holds all four files or none. Until the picture lands it holds none, and his card has no `p`.

The files go into the Worker's bundle, so this adds no KV write.

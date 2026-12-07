// Santa's picture on the device Worker's photo route (the Santa registration, section 5; correction 8). His keys are
// answered from the bundle before the library's KV read; every other key falls through to handlePhoto unchanged.
//
// Imported by index.ts alone. santa.ts is on the screen service's path (details.ts -> enrich.ts -> santa.ts) and needs
// only the keys, so the bytes live in their own module and stay out of that bundle (D6: boards only).
//
// What handlePhoto establishes before its KV read, and how this path stands on each: the key's shape (BLOB_KEY_RE) --
// an exact lookup in a table whose keys are deriveBlobKey("SANTA", bytes), the library's own derivation, so only a
// well-formed key can match (P02 asserts it); auth and rate limiting -- the router applies both before either
// runs; the 200's headers -- the same jpegResponse().
import { jpegResponse } from "../photos";
import { SANTA_PICTURE_BYTES } from "./picture-bytes.generated";

export function santaPhoto(key: string): Response | null {
  const bytes = SANTA_PICTURE_BYTES.get(key);
  return bytes ? jpegResponse(bytes) : null;
}

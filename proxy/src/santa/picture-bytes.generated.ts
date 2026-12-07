// GENERATED FILE -- DO NOT EDIT. Source: proxy/santa-picture/*.jpg, by `npx tsx scripts/embed-santa-picture.ts`;
// CI fails if it is stale. Santa's picture bytes, by key: imported by src/santa/picture.ts alone, which only the
// device Worker's photo route calls, so the screen service's bundle never carries them. Decoded once at module scope.

const B64: Record<string, string> = {
};

function decode(b64: string): Uint8Array {
  const bin = atob(b64);
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
}

export const SANTA_PICTURE_BYTES: ReadonlyMap<string, Uint8Array> = new Map(
  Object.entries(B64).map(([k, v]): [string, Uint8Array] => [k, decode(v)]),
);

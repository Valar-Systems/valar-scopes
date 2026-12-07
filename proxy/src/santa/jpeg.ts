// A JPEG's pixel size, read from its baseline (SOF0) or extended-sequential (SOF1) frame header: [width, height], or
// null when there is no such header before the scan data (a progressive file has SOF2 and gets null, which is the
// refusal the on-device decoder needs). Pure and dependency-free, so the embed script (Node) and the picture tests
// (the Worker pool) read sizes with the same function. Santa's picture only (the Santa registration, section 5).
export function jpegSize(buf: Uint8Array): [number, number] | null {
  if (buf[0] !== 0xff || buf[1] !== 0xd8) return null; // no SOI
  let i = 2;
  // A segment is FF, marker, then a big-endian length that counts itself; SOF0/SOF1 carry precision (1 byte), then
  // height (2) and width (2).
  while (i + 8 < buf.length) {
    if (buf[i] !== 0xff) return null; // lost the segment chain: refuse rather than guess
    const m = buf[i + 1] as number;
    if (m === 0xc0 || m === 0xc1) {
      const h = ((buf[i + 5] as number) << 8) | (buf[i + 6] as number);
      const w = ((buf[i + 7] as number) << 8) | (buf[i + 8] as number);
      return [w, h];
    }
    if (m === 0xda) return null; // scan data before a baseline frame header
    const len = ((buf[i + 2] as number) << 8) | (buf[i + 3] as number);
    if (len < 2) return null;
    i += 2 + len;
  }
  return null;
}

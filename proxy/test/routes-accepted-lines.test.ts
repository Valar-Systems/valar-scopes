// routes-accepted-lines.test.ts -- every count of writes KV ACCEPTED says so, so it never reads as a count read back
// (_handoffs/uk-data/routes-full-ingest-label-registration-20261209.frozen.md). #885 labelled the key-level writer's
// `wrote N ...; deleted M` line and restore's `re-put N` line; the full ingest's `wrote N` line was the one left. The
// input is the writer's own source, read as text: no run can reach the full ingest's write path without a live KV.
import { describe, expect, it } from "vitest";
import src from "../scripts/ingest-routes.ts?raw";

const LABEL = "(accepted by KV, not read back)";
/** A console.log template that prints a count of accepted writes: `wrote ${n} ...` or `restore: re-put ${n} ...`. */
const COUNT = /console\.log\(`(?:wrote \$\{|restore: re-put \$\{)/;
const countLines = (text: string) => text.split("\n").filter((l) => COUNT.test(l)).map((l) => l.trim());
const unlabelled = (text: string) => countLines(text).filter((l) => !l.includes(LABEL));

describe("the route writer's counts of accepted writes", () => {
  it("AL1: each one says it was accepted by KV, not read back", () => {
    expect(unlabelled(src)).toEqual([]);
  });
  it("AL2 (control): a count line whose label is removed is found", () => {
    const labelled = countLines(src).find((l) => l.includes(LABEL)) as string;
    const bare = labelled.replace(` ${LABEL}`, "");
    const planted = src.replace(labelled, bare);
    expect(planted).not.toBe(src);
    expect(unlabelled(planted).filter((l) => !unlabelled(src).includes(l))).toEqual([bare]);
  });
  it("AL3 (anchor): there are exactly three such lines, so a new one has to be looked at", () => {
    expect(countLines(src)).toHaveLength(3);
  });
});

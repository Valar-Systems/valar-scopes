// The snapshot's CLOSE config: proxy/snapshot.close.wrangler.toml is proxy/snapshot.wrangler.toml with exactly one line
// different, `SNAP_RUN = "0"`. Production is switched off by deploying it, so the repo at the deployed commit says what is
// running and no value is ever set on the command line. This fails if deploying the close config would NOT stop the run, or if
// it differs from the main config in any other line: a drifted close config would deploy something other than the code it is
// meant to stop.
import { describe, it, expect } from "vitest";
import mainText from "../snapshot.wrangler.toml?raw";
import closeText from "../snapshot.close.wrangler.toml?raw";

const lines = (t: string) => t.replace(/\r\n/g, "\n").split("\n");
const RUN = /^SNAP_RUN\s*=/;

describe("the snapshot's close config", () => {
  const main = lines(mainText);
  const close = lines(closeText);

  it("CONTROL: both files were read, and the main one is the snapshot Worker's", () => {
    expect(main.length).toBeGreaterThan(20);
    expect(main).toContain('name = "blipscope-snapshot"');
    expect(main.filter((l) => RUN.test(l))).toHaveLength(1);
  });

  it('its SNAP_RUN line reads exactly SNAP_RUN = "0", so deploying it stops the run', () => {
    const run = close.filter((l) => RUN.test(l));
    expect(run, "the close config must hold exactly one SNAP_RUN line").toHaveLength(1);
    expect(run[0], 'the close config\'s SNAP_RUN line must read SNAP_RUN = "0"').toBe('SNAP_RUN = "0"');
  });

  it("every other line equals the main config's, line for line", () => {
    expect(close.length, "the two files must have the same number of lines").toBe(main.length);
    const other = main
      .map((m, i) => ({ n: i + 1, main: m, close: close[i] }))
      .filter((x) => !RUN.test(x.main) && x.main !== x.close);
    const named = other.map((x) => `line ${x.n}: main "${x.main}" / close "${x.close}"`).join("; ");
    expect(other, `lines that differ besides SNAP_RUN: ${named}`).toEqual([]);
  });

  it("the SNAP_RUN line sits at the same place in both", () => {
    expect(close.findIndex((l) => RUN.test(l))).toBe(main.findIndex((l) => RUN.test(l)));
  });
});

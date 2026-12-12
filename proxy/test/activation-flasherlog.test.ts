import { describe, expect, it } from "vitest";
import * as lib from "../scripts/activation-lib";

/* ===========================================================================
 * FL / VF (docs/device-activation.md, "The flasher's log"): the activation tool reads the
 * flasher's own log (a CSV with a MAC column), and `verify` counts what the list holds for a
 * file's ids. The MACs here are made up: 02: is the locally administered prefix, which no
 * factory board carries. The ids are the allowlisted fakes.
 * ======================================================================== */

const HEX16 = /[0-9a-f]{16}/i;
const MAC_SHAPE = /[0-9a-f]{2}([:-][0-9a-f]{2}){5}/i;
const A = "1111222233334444", B = "aaaabbbbccccdddd", C = "0123456789abcdef", D = "ffffffffffffffff";

describe("FL: parseImport reads the flasher's log", () => {
  it("a flasher log: MACs come from its MAC column only, deduplicated, and MAC-shaped text in other columns is ignored", () => {
    const log = [
      "ts,product,board,mac,port,result,firmware,notes,operator,duration",
      "2026-10-14T10:00:00Z,Blipscope,s3-128,02:00:00:00:00:01,COM5,ok,v18,first,bench,12",
      "2026-10-14T10:05:00Z,Blipscope,s3-128,02-00-00-00-00-02,COM5,ok,v18,02:00:00:00:00:99,bench,12",
      "2026-10-14T10:09:00Z,Blipscope,s3-128,02:00:00:00:00:01,COM5,ok,v18,reflash,bench,12",
    ].join("\n");
    expect(lib.parseImport(log)).toEqual({
      mode: "csv", macs: ["02:00:00:00:00:01", "02:00:00:00:00:02"], badLines: [], noMacLines: [],
    });
  });

  it("an empty MAC cell is a no-MAC line, not a bad line; a non-MAC cell and a wrong cell count are bad lines, by number", () => {
    const log = "when,mac,result\n2026-10-14,02:00:00:00:00:01,ok\n2026-10-14,,failed\n2026-10-14,not-a-mac,ok\n"
      + "2026-10-14,02:00:00:00:00:03\n\n2026-10-15,02:00:00:00:00:04,ok\n";
    const p = lib.parseImport(log);
    expect(p.mode).toBe("csv");
    expect(p.macs).toEqual(["02:00:00:00:00:01", "02:00:00:00:00:04"]);
    expect(p.noMacLines).toEqual([3]);
    expect(p.badLines).toEqual([4, 5]);
    expect(JSON.stringify(p)).not.toContain("not-a-mac");
  });

  it("a quoted cell holding a comma keeps the columns aligned", () => {
    const log = 'ts,notes,mac\n2026-10-14,"flashed, then reset",02:00:00:00:00:05\n2026-10-14,plain,"02:00:00:00:00:06"\n';
    expect(lib.parseImport(log)).toEqual({
      mode: "csv", macs: ["02:00:00:00:00:05", "02:00:00:00:00:06"], badLines: [], noMacLines: [],
    });
  });

  it("every input the old modes accept parses to exactly the object it did", () => {
    const list = "# batch 1\n02:00:00:00:00:01\n\n02-00-00-00-00-02\r\n020000000003\n02:00:00:00:00:01\n";
    expect(lib.parseImport(list)).toEqual({
      macs: ["02:00:00:00:00:01", "02:00:00:00:00:02", "02:00:00:00:00:03"], badLines: [], mode: "list",
    });
    const withBad = "02:00:00:00:00:01\nunit 7, seven\n02:00:00:00:00:02\n";
    expect(lib.parseImport(withBad)).toEqual({ macs: ["02:00:00:00:00:01", "02:00:00:00:00:02"], badLines: [2], mode: "list" });
    const log = "esptool v5.3.0\nChip type:          ESP32-S3 (QFN56) (revision v0.2)\nMAC:                02:00:00:00:00:0a\nMAC: 02:00:00:00:00:0B\n";
    expect(lib.parseImport(log)).toEqual({ macs: ["02:00:00:00:00:0a", "02:00:00:00:00:0b"], badLines: [], mode: "log" });
    const k8 = "02000000000A\n02:00:00:00:00:0b\n02:00:00:00:00:0a\n";
    expect(lib.parseImport(k8)).toEqual({ macs: ["02:00:00:00:00:0a", "02:00:00:00:00:0b"], badLines: [], mode: "list" });
    expect(lib.parseRecords(k8)).toEqual({ mode: "macs", ids: [], macs: ["02:00:00:00:00:0a", "02:00:00:00:00:0b"], badLines: [] });
  });

  it("a header with two columns containing mac, neither an exact name, is not csv: it is refused as a list", () => {
    const p = lib.parseImport("ts,mac_a,mac_b\n2026-10-14,02:00:00:00:00:01,02:00:00:00:00:02\n");
    expect(p.mode).toBe("list");
    expect(p.macs).toEqual([]);
    expect(p.badLines).toEqual([1, 2]);
  });

  it("the exact-name rule picks mac over machine", () => {
    expect(lib.parseImport("machine,mac,result\nbench-pc,02:00:00:00:00:07,ok\n")).toEqual({
      mode: "csv", macs: ["02:00:00:00:00:07"], badLines: [], noMacLines: [],
    });
  });

  it("parseRecords reads a flasher log as macs mode, with its no-MAC lines; a device_id CSV is still csv mode", () => {
    expect(lib.parseRecords("date,mac,status\n2026-10-14,02:00:00:00:00:08,ok\n2026-10-14,,fail\n")).toEqual({
      mode: "macs", ids: [], macs: ["02:00:00:00:00:08"], badLines: [], noMacLines: [3],
    });
    const byId = lib.parseRecords(`ts,device_id,mac\n2026-10-14,${A},02:00:00:00:00:01\n`);
    expect(byId.mode).toBe("csv");
    expect(byId.ids).toEqual([A]);
  });
});

describe("VF: verify counts what the list holds for a file's ids", () => {
  const states = new Map<string, string>([[A, "listed"], [B, "activated"], [C, "something-else"]]);

  it("verifyReport counts listed, activated, other and none, each id once", () => {
    const r = lib.verifyReport([A, B, C, D, A], states, [], [], "production");
    expect(r.counts).toEqual({ ids: 4, listed: 1, activated: 1, other: 1, none: 1 });
  });

  it("verifyReport's line prints counts and no id", () => {
    const r = lib.verifyReport([A, B, C, D], states, [7, 9], [], "production");
    expect(r.line).not.toMatch(HEX16);
    expect(r.line).not.toMatch(MAC_SHAPE);
    // CONTROL: it said something, and it is the counts.
    expect(r.line).toContain("ids 4");
    expect(r.line).toContain("none 1");
  });

  it("INCOMPLETE whenever an id has no row or a line is bad; COMPLETE only when neither", () => {
    const all = new Map<string, string>([[A, "listed"], [B, "activated"]]);
    const done = lib.verifyReport([A, B], all, [3, 4, 5], [], "production");
    expect(done.complete).toBe(true);
    expect(done.line).toContain(": COMPLETE");
    const missing = lib.verifyReport([A, B, D], all, [], [], "production");
    expect(missing.complete).toBe(false);
    expect(missing.line).toContain(": INCOMPLETE");
    const bad = lib.verifyReport([A, B], all, [], [2], "production");
    expect(bad.complete).toBe(false);
    expect(bad.line).toContain(": INCOMPLETE");
  });
});

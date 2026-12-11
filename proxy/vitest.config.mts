import { existsSync, mkdtempSync, readdirSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, relative } from "node:path";
import { fileURLToPath } from "node:url";
import ts from "typescript";
import { defineWorkersConfig } from "@cloudflare/vitest-pool-workers/config";

// Wrangler's debug log (docs/wrangler-run.md). vitest-pool-workers loads wrangler's config to build miniflare. With no
// WRANGLER_LOG_PATH, wrangler appends to ~/.wrangler/logs, so three test runs on 2026-11-13 left files there. Point it
// at a temp dir made for THIS run and removed at exit, as scripts/wrangler-run.mjs does for every wrangler call. A
// caller's own WRANGLER_LOG_PATH is respected.
if (!process.env.WRANGLER_LOG_PATH) {
  const wranglerLogDir = mkdtempSync(join(tmpdir(), "vitest-wrangler-log-"));
  process.env.WRANGLER_LOG_PATH = join(wranglerLogDir, "wrangler.log");
  process.on("exit", () => {
    try { rmSync(wranglerLogDir, { recursive: true, force: true }); } catch { /* best effort: the OS clears tmp */ }
  });
}

// BMPK fixtures are binary (docs/basemap-route.md, MV/ME/MG). A test imports one as a Uint8Array of the file's exact
// bytes: read here, in Node, at transform time, so the bytes never pass through a text decoder. Tests only --
// wrangler.toml and the deployed Worker are untouched.
const bmpkBytes = {
  name: "bmpk-bytes",
  load(id: string) {
    if (!id.endsWith(".bmpk")) return null;
    const b64 = readFileSync(id).toString("base64");
    return `const s = atob(${JSON.stringify(b64)}); const b = new Uint8Array(s.length);\n`
      + `for (let i = 0; i < s.length; i++) b[i] = s.charCodeAt(i);\nexport default b;\n`;
  },
};

// The committed proxy/photos/credits.html as its exact text, `import x from "virtual:committed-credits"`
// (docs/credits-correctness.md, Q-C1: the committed file against the render). A virtual module, because an .html import
// never reaches a plugin under vitest-pool-workers: `?raw` and a `?text` query both failed to load. Tests only.
const CREDITS_HTML = fileURLToPath(new URL("./photos/credits.html", import.meta.url));
const committedCredits = {
  name: "committed-credits",
  resolveId(source: string) {
    return source === "virtual:committed-credits" ? "\0virtual:committed-credits" : null;
  },
  load(id: string) {
    if (id !== "\0virtual:committed-credits") return null;
    return `export default ${JSON.stringify(readFileSync(CREDITS_HTML, "utf8"))};\n`;
  },
};

// The production ingest tomls (cref's, and the OPERA products' since the code stage) as their exact text, `import t from "virtual:wx-ingest-tomls"` (docs/wx-opuk-split.md,
// FX: no two deploy targets check the same product -- read from what deploys, not restated). Tests only.
const INGEST_TOMLS = ["wx-ingest.wrangler.toml", "wx-ingest-opera.wrangler.toml"];
const wxIngestTomls = {
  name: "wx-ingest-tomls",
  resolveId(source: string) {
    return source === "virtual:wx-ingest-tomls" ? "\0virtual:wx-ingest-tomls" : null;
  },
  load(id: string) {
    if (id !== "\0virtual:wx-ingest-tomls") return null;
    const files = Object.fromEntries(INGEST_TOMLS.map((f) => [f, readFileSync(fileURLToPath(new URL(`./${f}`, import.meta.url)), "utf8")]));
    return `export default ${JSON.stringify(files)};\n`;
  },
};

// The one transcribed copy of OPERA_UA, tools/wx/opera_fixture.py, as its exact text, `import t from
// "virtual:opera-fixture-py"` (docs/wx-opera-backup-fallback.md, UA3: the copy is held byte-equal to the constant).
// Tests only, the same pattern as virtual:wx-ingest-tomls.
const OPERA_FIXTURE_PY = fileURLToPath(new URL("../tools/wx/opera_fixture.py", import.meta.url));
const operaFixturePy = {
  name: "opera-fixture-py",
  resolveId(source: string) {
    return source === "virtual:opera-fixture-py" ? "\0virtual:opera-fixture-py" : null;
  },
  load(id: string) {
    if (id !== "\0virtual:opera-fixture-py") return null;
    return `export default ${JSON.stringify(readFileSync(OPERA_FIXTURE_PY, "utf8"))};\n`;
  },
};

// Santa's other sides, as their exact text, `import s from "virtual:santa-sources"` (the Santa registration, section 7:
// each identity test reads the other side's source, never a restated copy). The firmware's baked airports, military and
// non-ICAO tables, country table and overhead test; wrangler.toml; and, for W13's walk, every file under src/ with the
// modules it imports at run time. Tests only. Every text is handed over as LF: the checkout here is CRLF
// (core.autocrlf), CI's is LF, and a test that looked for "\n}\n" in a CRLF file once measured most of
// AircraftManager.cpp instead of one function.
const SANTA_FILES: Record<string, string> = {
  airportsH: "../include/Airports.h",
  specialCpp: "../src/SpecialAircraft.cpp",
  countryCpp: "../src/IcaoCountry.cpp",
  aircraftManagerCpp: "../src/AircraftManager.cpp",
  wranglerToml: "./wrangler.toml",
};
function filesUnder(dir: string): string[] {
  const root = fileURLToPath(new URL(dir, import.meta.url));
  return readdirSync(root, { recursive: true, withFileTypes: true })
    .filter((e) => e.isFile() && e.name.endsWith(".ts"))
    .map((e) => join(e.parentPath ?? (e as unknown as { path: string }).path, e.name));
}
const lf = (t: string) => t.replace(/\r\n/g, "\n");
/** What a file imports AT RUN TIME, read from its syntax tree rather than its text: `import`/`export ... from`, a bare
 *  `import "..."` and `import("...")`. Only `import type` and `export type` are left out, because they are erased; an
 *  `import { type X }` stays in, which can only make W13 stricter. An import() whose argument is not a plain string is
 *  returned as "<computed>", so W13 fails on it instead of not seeing it. */
function runtimeImports(name: string, text: string): string[] {
  const out: string[] = [];
  const visit = (n: ts.Node): void => {
    if (ts.isImportDeclaration(n) && !n.importClause?.isTypeOnly) out.push((n.moduleSpecifier as ts.StringLiteral).text);
    else if (ts.isExportDeclaration(n) && n.moduleSpecifier && !n.isTypeOnly) out.push((n.moduleSpecifier as ts.StringLiteral).text);
    else if (ts.isCallExpression(n) && n.expression.kind === ts.SyntaxKind.ImportKeyword) {
      const a = n.arguments[0];
      out.push(a && ts.isStringLiteralLike(a) ? a.text : "<computed>");
    }
    ts.forEachChild(n, visit);
  };
  visit(ts.createSourceFile(name, text, ts.ScriptTarget.Latest, false, ts.ScriptKind.TS));
  return out;
}
const santaSources = {
  name: "santa-sources",
  resolveId(source: string) {
    return source === "virtual:santa-sources" ? "\0virtual:santa-sources" : null;
  },
  load(id: string) {
    if (id !== "\0virtual:santa-sources") return null;
    const out: Record<string, unknown> = {};
    for (const [k, rel] of Object.entries(SANTA_FILES)) out[k] = lf(readFileSync(fileURLToPath(new URL(rel, import.meta.url)), "utf8"));
    const here = fileURLToPath(new URL(".", import.meta.url));
    const srcTs: Record<string, string> = {};
    const imports: Record<string, string[]> = {};
    for (const f of filesUnder("./src")) {
      const rel = relative(here, f).replace(/\\/g, "/");
      const text = lf(readFileSync(f, "utf8"));
      imports[rel] = runtimeImports(rel, text);
      if (!rel.endsWith(".generated.ts")) srcTs[rel] = text;
    }
    out.srcTs = srcTs;
    out.imports = imports;
    return `export default ${JSON.stringify(out)};\n`;
  },
};

// Santa's picture files as base64 by file name, `import files from "virtual:santa-picture-files"` (the Santa
// registration, section 5 and correction 8: P00-P03). Read from santa-picture/ here, independently of the generated
// modules, so a byte-exact check compares what is served with the source and not with a copy of itself. None before
// the picture lands. Tests only.
const santaPictureFiles = {
  name: "santa-picture-files",
  resolveId(source: string) {
    return source === "virtual:santa-picture-files" ? "\0virtual:santa-picture-files" : null;
  },
  load(id: string) {
    if (id !== "\0virtual:santa-picture-files") return null;
    const dir = fileURLToPath(new URL("./santa-picture/", import.meta.url));
    const out: Record<string, string> = {};
    if (existsSync(dir)) {
      for (const f of readdirSync(dir).filter((n) => /\.jpe?g$/i.test(n)).sort()) out[f] = readFileSync(join(dir, f)).toString("base64");
    }
    return `export default ${JSON.stringify(out)};\n`;
  },
};

export default defineWorkersConfig({
  plugins: [bmpkBytes, committedCredits, wxIngestTomls, operaFixturePy, santaSources, santaPictureFiles],
  test: {
    poolOptions: {
      workers: {
        // Tests run against the TOP-LEVEL wrangler.toml config (no rate-limit
        // bindings there -- those are staging/production-only "unsafe" bindings
        // miniflare can't emulate; the code treats them as optional).
        wrangler: { configPath: "./wrangler.toml" },
        miniflare: {
          // Secrets aren't in wrangler.toml; give tests deterministic values.
          bindings: {
            BLIP_KEYS: "test-key",
            // Santa's clock, one year back, so a suite that says nothing about him never meets him: on 24-25 Dec 2026
            // he would otherwise be one row too many in any test that counts a /blips answer over a place he is
            // passing (seen: blips.test.ts at 2026-12-25T00:01Z). His own tests pass their own offset.
            SANTA_CLOCK_OFFSET_S: String(-365 * 86400),
            UPSTREAM_TIMEOUT_MS: "300",
            UPSTREAM_RETRY_DELAY_MS: "10",
            // K1 (docs/basemap-name-key.md): a synthetic name key, so A1's rows run as they do with a real one.
            BASEMAP_NAME_KEY: "ab".repeat(32),
            // MD2 only (scripts/basemap-md2.ts): the Node half's sha256 list; empty, and MD2 skipped, in every other run
            MD2_NODE_SHAS: process.env.MD2_NODE_SHAS ?? ""
          }
        }
      }
    }
  }
});

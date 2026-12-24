import { describe, expect, it } from "vitest";
import { call } from "./helpers";
import { enrollHtml } from "../src/enrollpage";
import { locateHtml } from "../src/locatepage";

// Third-party scripts stay off the activation page and the location page.
//
// The network in front of this Worker can add its own analytics script to any HTML
// answer on the way out. The markup here never contained it, so no test of the markup
// can see it. The documented way to refuse is `no-transform` on the answer itself, so
// that header is what is tested. The live proof is a read of the deployed page.
const noTransform = (res: Response): boolean =>
  (res.headers.get("Cache-Control") ?? "").split(",").map((d) => d.trim()).includes("no-transform");

const get = (path: string) => call(new Request(`https://proxy.test${path}`));
const post = (path: string) =>
  call(new Request(`https://proxy.test${path}`, { method: "POST", headers: { "content-type": "application/json" }, body: "{}" }));

describe("answers nothing may be added to", () => {
  for (const [path, title] of [
    ["/blipscope/enroll", "Verify your device - Blipscope"],
    ["/blipscope/locate", null],
  ] as const) {
    it(`GET ${path} says no-transform, and is still cacheable, whole HTML`, async () => {
      const res = await get(path);
      expect(res.status).toBe(200);
      expect(res.headers.get("Content-Type")).toBe("text/html; charset=utf-8");
      expect(res.headers.get("Cache-Control")).toBe("public, max-age=300, no-transform");
      const body = await res.text();
      expect(Number(res.headers.get("Content-Length"))).toBe(new TextEncoder().encode(body).byteLength);
      if (title) expect(body).toContain(`<title>${title}</title>`);
    });
  }

  for (const path of ["/blipscope/enroll", "/blipscope/provision", "/blipscope/activation"]) {
    it(`POST ${path} says no-store and no-transform`, async () => {
      const res = await post(path);
      await res.text();
      expect(res.headers.get("Cache-Control")).toBe("no-store, no-transform");
    });
  }

  it("CONTROL: the support page does not say it, so the check can tell the two apart", async () => {
    const res = await get("/blipscope/support");
    await res.text();
    expect(res.status).toBe(200);
    expect(noTransform(res)).toBe(false);
  });

  it("the activation page's only external script is its own check, and the location page has none", () => {
    const srcs = (html: string) => [...html.matchAll(/<script[^>]*\ssrc="([^"]+)"/g)].map((m) => m[1]);
    expect(srcs(enrollHtml("test-sitekey"))).toEqual(["https://challenges.cloudflare.com/turnstile/v0/api.js"]);
    expect(srcs(locateHtml())).toEqual([]);
  });
});

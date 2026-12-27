// Workers Rate Limiting binding (beta; not in @cloudflare/workers-types yet).
export interface RateLimit {
  limit(options: { key: string }): Promise<{ success: boolean }>;
}

export interface Env {
  ENRICH_KV: KVNamespace;
  METRICS?: AnalyticsEngineDataset;
  // Weather frames, written by the separate ingest Worker (src/wx/ingest-worker.ts) and only READ here.
  // Optional: absent in staging/production until Daniel binds the bucket; /wx then answers 503 not_configured.
  WX?: R2Bucket;
  // The builder Worker `blipscope-basemap` (docs/basemap-route.md §2.1). Unbound until D3; the route answers 503 not_configured.
  BASEMAP?: Fetcher;
  // A1's stored packages (docs/basemap-a1.md): bound in the proxy only, never in the builder. Unbound, /basemap behaves
  // exactly as before A1 (MS9).
  BASEMAP_PKG?: R2Bucket;
  // K1 (docs/basemap-name-key.md): the secret keying every stored name, 64 lowercase hex. A bucket without a valid one is
  // treated as no bucket (NK4), so A1 needs both; /healthz's `basemap.keyed` reports it.
  BASEMAP_NAME_KEY?: string;
  // STAGING ONLY: the longest in-line wait a /basemap request may ask for with x-basemap-sync-wait-ms (a measurement aid,
  // basemap/handler.ts SYNC_WAIT_HEADER). Absent, as in production, the header is refused with a 400.
  BASEMAP_SYNC_WAIT_MAX_MS?: string;

  // Optional: absent in `wrangler dev`/tests (miniflare can't emulate the beta
  // binding), enforced in staging/production.
  RL_IP?: RateLimit;
  RL_KEY?: RateLimit;

  // Secrets.
  // NOTE: BLIP_KEYS (the shared fleet key) was removed 2026-08-13. Deliberately
  // NOT left here as an optional field: a declared-but-unread binding is how a
  // secret gets quietly re-set later and silently does nothing, and TypeScript
  // will now reject any code that reaches for it.
  DEVICE_KEY_SECRET?: string; // HMAC secret for per-device keys -- now the ONLY way in
  PROVISION_TOKEN?: string; // bench auth for POST /blipscope/provision (src/provision.ts); unset = every mint refused
  REFUSE_FAKE_DEVICE_IDS?: string; // "true" in production ONLY: 403 for ids on the repo's fake-id allowlist (src/fakeids.ts)
  // The activation gate's mode (docs/device-activation.md): "watch" counts would-be refusals and still mints; anything
  // else, including absent, ENFORCES. Production starts on "watch", staging "enforce".
  ACTIVATION_GATE?: string;
  TURNSTILE_SITEKEY?: string;    // PUBLIC. Rendered into the enrol page; empty renders the page's
                                 // "cannot verify" state, which is the same state a blocked
                                 // network produces and is therefore already handled.
  TURNSTILE_SECRET_KEY?: string; // Turnstile siteverify secret. WITHOUT IT /enroll refuses to mint
                                 // (503 not_configured) rather than minting unverified -- an
                                 // unverified key is indistinguishable from one an attacker asked for.
  ADSB_LOL_API_KEY?: string; // optional feeder key, once adsb.lol issues them
  RELAY_KEY?: string;        // X-Relay-Key: authenticates the Worker to our egress relay (see relay/)

  // Vars.
  UPSTREAM_ADSB_LOL_BASE?: string;          // relay-a base URL; unset -> api.adsb.lol direct (dev/test)
  UPSTREAM_ADSB_LOL_BASE_B?: string;        // relay-b base URL; unset -> the secondary feed is disabled
  UPSTREAM_ADSB_FI_ENABLED?: string;        // "true" in staging + production: adsb.fi is the chain PRIMARY (adsb_fi.ts)
  UPSTREAM_ADSB_FI_BASE?: string;           // adsb.fi via relay-a (/fi prefix); unset -> opendata.adsb.fi direct (dev/test)
  UPSTREAM_ADSB_FI_BASE_B?: string;         // adsb.fi via relay-b; unset -> the secondary feed is disabled
  UPSTREAM_ADSB_FI_DATA_BASE?: string;      // adsb.fi's paid Data API base; with ADSBFI_API_KEY -> data mode (adsb_fi.ts)
  ADSBFI_API_KEY?: string;                  // SECRET: the owner's adsb.fi key, sent as `Authorization: Key <key>`; never logged
  UPSTREAM_FEED_ORDER?: string;             // ROLLBACK KNOB, e.g. "adsb_lol,adsb_lol_b" -- moves those feeds to
                                            // the front of both chains; unlisted feeds keep their default order
  UPSTREAM_AIRPLANES_LIVE_ENABLED?: string; // DEAD no-op: airplanes.live is prohibited by operator (see airplanes_live.ts)
  ROUTE_ADSBDB_ENABLED?: string;            // adsbdb ROUTE fallback: OFF unless exactly "true" (docs/adsbdb-off-by-default.md)
  TYPE_ADSBDB_ENABLED?: string;             // adsbdb TYPE backfill: OFF unless exactly "true"; PlaneBase-derived, personal
                                            // use only per its terms -- the owner ruled it out on 2026-11-16
  MISSILEER_ORIGIN?: string;                // valar-eam-feed base URL; unset -> /missileer/* answers 503, not 404
                                            // (503 says "not wired yet"; 404 would say "no such product")

  // Tunables with baked defaults; overridable per-env (and by tests).
  UPSTREAM_TIMEOUT_MS?: string;       // default 8000 (bounds background fetches)
  UPSTREAM_RETRY_DELAY_MS?: string;   // default 400 (pause before the single 429/5xx retry)
  BLIPS_FRESH_TTL_MS?: string;        // default 3000
  BLIPS_SERVE_DEADLINE_MS?: string;   // default 3500 (cold-miss wait cap; see blips.ts)
  BLIPS_STALE_SERVE_MS?: string;      // default 12000 (in-band refresh past this age; see blips.ts)
  BLIPS_MAX_PICTURE_AGE_S?: string;   // default MAX_PICTURE_AGE_S (pictureage.ts): the oldest picture served
  // Santa's staging rehearsal only: whole seconds added to "now" for his window and schedule. Never in production
  // (test/santa-wire.test.ts W12 reads wrangler.toml; smoke-prod.sh FAILs a non-zero /healthz santa.offsetS).
  SANTA_CLOCK_OFFSET_S?: string;
  BLIPS_FEED_MAX_AGE_MS?: string;     // default 45000; a feed answering 200 with a picture older
                                      // than this is DEGRADED -> try the next feed (chain.ts).
                                      // Must stay >= 2 x the relay CACHE_TTL + 25s.
  ENRICH_SERVE_DEADLINE_MS?: string;  // default 2500 (cold-lookup wait cap; see enrich.ts)

  // The Bend site feed (src/sitefeed/bend.ts, docs/bend-site-feed.md) -- removable; see README "Bend site feed".
  SITE_FEED_BEND?: string;                  // "on" enables it; anything else = off (no DO call from the device path)
  SITE_FEED_BEND_ASK?: string;              // "on": a reader makes the feed ask adsb.fi's Data API itself (sitefeed/bend.ts); else never
  BEND_SNAPSHOT?: DurableObjectNamespace;   // the one BendSnapshotDO instance
}

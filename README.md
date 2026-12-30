<h1 align=center>
  🔭 Valar Scopes
</h1>
<h6 align=center>
  a tiny desk display that turns a stream of live data into something you can glance at
</h6>
<p align=center>
  <a href="#get-a-blipscope">GET A BLIPSCOPE</a> - <a href="#assembly">ASSEMBLY</a> - <a href="#setup--usage">SETUP</a> - <a href="#thanks">THANKS</a>
</p>

<p align="center"><img src="docs/images/blipscope-front.jpg" alt="Blipscope desk radar showing live aircraft on its round screen" width="480"></p>
> **About this repository**
>
> Blipscope's source code is no longer published here. This repository stays the home of Blipscope's releases, wiki, build guide and case files.
>
> Your Blipscope keeps updating itself over Wi-Fi; you don't need to do anything.
>
> The build guide (PDF), the printable case files and every firmware release stay here, free to download.
>
> Questions: support@valarsystems.com


**Valar Scopes** is a line of small gadgets for your desk: an ESP32-S3 driving a round touchscreen.

## 📡 Blipscope (Aviation)

The original Valar Scope: a small flight radar that sits on your desk and shows live aircraft around your location in real time — pulled from public ADS-B data — so you can glance over and see what's in the sky above you, where it came from, and where it's headed.

| | | |
|:-:|:-:|:-:|
| <img src="docs/images/blipscope-three-quarter.jpg" alt="Blipscope, three-quarter view" width="260"> | <img src="docs/images/blipscope-profile.jpg" alt="Blipscope in profile, showing the angled body and weighted base" width="260"> | <img src="docs/images/blipscope-rear.jpg" alt="Rear of Blipscope with the debossed logo and USB-C port" width="260"> |
| <img src="docs/images/blipscope-radar-closeup.jpg" alt="Radar screen with a military contact flagged MIL and nearest/highest/fastest highlights" width="260"> | <img src="docs/images/blipscope-photo-card.jpg" alt="Aircraft photo card for a military Beech King Air" width="260"> | <img src="docs/images/blipscope-detail-card.jpg" alt="Detail card: type, operator, distance, registration and altitude" width="260"> |
| | <img src="docs/images/blipscope-route-map.jpg" alt="Route map tracking a flight from Los Angeles to Vancouver" width="260"> | |

Aircraft photo on the card: [Beechcraft Super King Air 200 N888HT](https://commons.wikimedia.org/wiki/File:Beechcraft_Super_King_Air_200_N888HT_C-N_BB444_%285470180368%29.jpg) by Tomás Del Coro, [CC BY-SA 2.0](https://creativecommons.org/licenses/by-sa/2.0/), cropped and darkened. All photo credits: [scopes.valarsystems.com/credits](https://scopes.valarsystems.com/credits).

- **Live radar view** — aircraft plotted around your location, with fading trails, type-aware heading markers (helicopters, gliders, and heavies each draw differently), and altitude-based colour coding.
- **Tap to inspect** — touch an aircraft to open a detail card with callsign, type, operator, registration, route, altitude, speed, and a photo. Pin one to keep tracking it.
- **List & stats screens** — swipe between the radar, a list of everything in range, and at-a-glance statistics.
- **Spotting logbook** — an optional persistent "lifelist" that tallies every unique aircraft type, airline, and country you've ever seen overhead, shown on the Stats screen, with a gold "NEW" flag on the three nearest aircraft whose type you haven't claimed.
- **Tail-number watchlist** — get a phone notification (via [ntfy](https://ntfy.sh)) whenever a specific aircraft flies over.
- **Emergency squawk alerts** — highlights aircraft broadcasting 7500/7600/7700.
- **"Look up!" overhead alert** — flashes a cyan ring when an aircraft passes within a set distance of your location, so you can glance up and spot it for real, with an optional phone alert.
- **Special-aircraft detection** — flags military (orange "MIL", from the ICAO address), helicopters (violet "HELI", from the ADS-B category), and distinctive callsigns such as rescue/police/test flights (blue "SPC") — all worked out offline with no account or lookup needed, plus an optional phone alert when a military aircraft flies over.
- **NTP clock & auto-dim** — keeps accurate time and dims itself at night based on your local sunrise/sunset.
- **Home Assistant / MQTT** — optionally publishes a live summary (aircraft count, nearest flight, and overhead/military flags) to your MQTT broker, with auto-discovery so Home Assistant creates the sensors for you.
- **Over-the-air updates** — pulls new firmware automatically from GitHub Releases, so it stays current without plugging in.
- **Configurable range & display** — set your centre point and scan radius in km or miles, and toggle the on-screen elements you want.

The [Setup & Usage](#setup--usage) section below — including the OpenSky and "run your own receiver" guides — covers Blipscope in full.

---

## Get a Blipscope

It comes assembled and tested, with the firmware already on it.

### 👉 [Buy a Blipscope](https://valarsystems.com/products/blipscope)

Buying one is also the best way to support continued development of the project. Thank you 🙏

## Assembly

The Valar Scopes enclosure has been completely redesigned, so the build steps live in the project wiki rather than here in the README:

### 📖 [Assembly guide → Valar Scopes Wiki](https://github.com/Valar-Systems/valar-scopes/wiki)

The wiki walks through the full build with photos. We recommend skimming the [Setup & Usage](#setup--usage) section below before you start, so you can test the hardware before everything is closed up.

## Setup & Usage

### First boot

On first boot, your Valar Scope broadcasts its own WiFi hotspot. Each device has a unique name like `Blipscope-A1B2C3` — the exact name is shown on the screen during setup. Connect to that hotspot from your phone or laptop and a configuration page appears automatically (open a browser if it doesn't). Enter your WiFi credentials and hit save; the device restarts and joins your network.

If the hotspot doesn't appear straight away, give it a moment. If it still hasn't shown up after 30 seconds, leave the WiFi settings on your device and go back in to force a refresh.

### Moving it, or a router that comes back slowly

Your scope remembers your Wi-Fi. If it boots and your network isn't there yet,
after a power cut or a router reboot, it does **not** forget your details and it
does **not** need setting up again.

It falls back to showing its setup hotspot, but it keeps retrying your saved
network in the background, roughly every five minutes. As soon as your network
is back it joins on its own, with nothing for you to do.

**So if you plug it in somewhere and it shows the setup screen, give it up to
five minutes before doing anything.** Most of the time it sorts itself out.

**Do you have a new router, did you replace or remove one unit of a mesh system,
or have you taken your scope to another house?** Then don't wait, even if the
network name and password are the same. Unplug your scope and plug it back in. Within
about two minutes its setup hotspot comes up: connect to it and enter your Wi-Fi
again. If the hotspot goes away before you connect, wait about two minutes and it
comes back.

You also need to go through setup again if your Wi-Fi has a new name or a new
password.

### Configuration

Once it's on your network, the config page is reachable from any device on the same network at the address shown on screen — `http://<device-name>.local` (for example `http://blipscope-a1b2c3.local`).

On **Blipscope** you can set:

- **Location** (latitude and longitude) — the centre point of your radar.
- **Radar radius** — how far the scan extends, in km or miles (capped at ~222 km / 138 mi to stay within data rate limits).
- **Data source** — pull flight data from the OpenSky Network (the cloud default) or from your own ADS-B receiver on the local network (see below).
- **Display options** — toggle the on-screen elements and aircraft info fields.
- **Watchlist & alerts** — tail numbers to watch and the ntfy topic to notify, plus toggles to highlight military aircraft, helicopters, and special flights, and to alert when a military aircraft flies over.
- **OpenSky credentials** — your client ID and secret (optional, but recommended).
- **Home Assistant / MQTT** — broker address and port, optional username/password, base topic, and an auto-discovery toggle. When enabled, Blipscope publishes a retained `<base>/summary` (and, with discovery on, the Home Assistant config so an "Aircraft in range" count, a "Nearest aircraft" sensor, and "Aircraft overhead" / "Military aircraft in range" binary sensors appear automatically). It also fires **device-trigger events** on `<base>/event` the moment a watchlist, emergency-squawk, military, or overhead contact first appears — so you can build automations that trigger on the *event* (with the aircraft's callsign, type, operator, and altitude attached), not just poll the retained sensors. These show up in Home Assistant's automation UI under the Blipscope device.

The config page is available any time the device is on WiFi, so you can tweak settings whenever you like.

### A note on OpenSky

Blipscope uses [OpenSky Network's](https://opensky-network.org) free API for flight data. It works without an account, but making one (it's free) raises your daily request limit from 400 to 4000 — which lets Blipscope poll roughly every 22 seconds instead of every ~3.5 minutes, so the live view is far more accurate.

OpenSky moved to OAuth2 credentials in 2026, so you need a **client ID** and **client secret** (not your account username/password). To get them:

1. Create a free account or log in at [opensky-network.org](https://opensky-network.org).
2. Open your **Account** page (top-right username menu → Account).
3. Create a new **API client**.
4. Note the two values:
   - **Client ID** — shown on the account page.
   - **Client Secret** — *not* shown on the page. A `credentials.json` file is downloaded to your computer containing both the client ID and secret. Open it in any text editor to copy them out.
5. Enter both into the **OpenSkyAPI Client ID** and **Client Secret** fields on Blipscope's config page.

The secret only ever exists in that downloaded file — if you lose it, use **Reset Credential** on your OpenSky account page to generate a new one (this invalidates the old secret). Keep `credentials.json` private; treat it like a password.

### Using your own ADS-B receiver

If you run your own ADS-B receiver — a Raspberry Pi with [dump1090-fa](https://github.com/flightaware/dump1090), [readsb](https://github.com/wiedehopf/readsb), [PiAware](https://www.flightaware.com/adsb/piaware/), [tar1090](https://github.com/wiedehopf/tar1090), or an ADS-B Exchange feeder image — Blipscope can read directly from it instead of OpenSky. Local data has **no rate limits** and refreshes about once a second, so the radar is smoother and more accurate, and works even if OpenSky is down.

#### Don't have a receiver yet?

A receiver is three things: an **SDR USB dongle**, a **1090 MHz antenna**, and **decoder software** on a Raspberry Pi (any Pi 2 or newer — even a Pi Zero 2 W — is plenty; the decoder is light).

- **Recommended starter:** a [Nooelec NESDR SMArt v5](https://www.nooelec.com/store/nesdr-smart-sdr.html) dongle plus a [Nooelec 1090 MHz ADS-B antenna](https://www.nooelec.com/store/sdr/sdr-addons/1090mhz-ads-b-antenna-5dbi-sma.html). Both ends are SMA, so they screw straight together with no adapter, and the pair runs well under the price of an all-in-one kit. In an RF-noisy spot you can add a [1090 MHz band-pass filter](https://www.nooelec.com/store/sdr/sdr-addons/) later, but try without one first.
- **If you can find one — better filtering:** a [FlightAware Pro Stick Plus](https://www.flightaware.com/adsb/prostick/) has a 1090 MHz filter + amp built in, so it shrugs off nearby noise. Pair it with the same SMA antenna above (no adapter needed). It's frequently out of stock, so don't wait on it if the Nooelec combo is available.

> Avoid the **RTL-SDR Blog V4** kit — its tuner chip was discontinued, so remaining stock sells at inflated prices. The **RTL-SDR Blog V3** (still in production) is a fine dongle if you already have one, but you'd still need to add a 1090 MHz antenna.

> The biggest factor for range is **antenna height and sky view**, not the dongle — a cheap antenna in an attic or upstairs window beats an expensive one on a desk.

For software, the quickest path is to flash the **[PiAware](https://www.flightaware.com/adsb/piaware/) SD-card image**: it bundles `dump1090-fa`, which serves exactly the feed Blipscope reads, and it earns you a free FlightAware account for feeding. Once it's running, check the receiver's map in a browser at `http://<pi-ip>:8080/` to confirm it's seeing aircraft.

#### Pointing Blipscope at it

On the config page, set **Data source** to *My own ADS-B receiver* and enter your receiver's address in **Receiver URL**. You can type just the device's IP (for example `192.168.1.50`) and Blipscope will assume the conventional `/data/aircraft.json` path, or paste the full URL if your setup serves it elsewhere (e.g. `http://192.168.1.50/tar1090/data/aircraft.json`). The receiver must be reachable on the same network as Blipscope.

PiAware / dump1090-fa serve the data on **port 8080**, so enter `http://<pi-ip>:8080` for those — Blipscope appends `/data/aircraft.json` to give `http://<pi-ip>:8080/data/aircraft.json`. If in doubt, open the receiver's map in a browser and use whatever base address it serves from, with `/data/aircraft.json` on the end.

> Altitudes and speeds in the receiver's feed are reported in feet and knots; Blipscope converts them so the display matches the OpenSky readings (metres and m/s). Aircraft outside your configured radius are filtered out the same way OpenSky bounds its results.

That's it — once configured, you'll have a live view of everything flying over your location. Enjoy ✈️

## Privacy & telemetry

Blipscope Cloud collects **operational telemetry and feature-use counts**, both described below: what it needs to keep the fleet's firmware updates honest, and to know which features get used.

**What's sent.** After the device attempts a firmware update, its next check-in — a request it was already making — carries one extra header summarising that attempt: the firmware version it came from and went to, the largest free memory block before and after, whether the update succeeded, and, on current firmware, why the device last restarted. That's it: **heap numbers, firmware versions, a result code and a restart reason.** It's sent once per update attempt and never retried; if it doesn't arrive, it's simply lost. Separately, on its first check-in after each restart, the device reports why it restarted (a short code, such as a power-on), once per restart, so we can tell a fleet-wide restart problem from one board's.

**What isn't.** No identifiers beyond the headers the device already has to send to be served at all: its device identifier, API key, hardware model and firmware version. Both reports are kept against that identifier. The device identifier is a fixed code made from the device's hardware address (never the address itself), the same one the leaderboard uses. No location, no aircraft you've watched, no configuration, no serial number. The report rides the connection that cloud mode fundamentally requires to function — it adds no new connection, no new endpoint, and no extra traffic.

**Why it exists.** We can prove on the bench that an update works on a freshly-booted device. We can't reproduce, on a bench, the fragmented memory a device actually reaches after weeks of running — and that's exactly the state real updates happen in. Those few numbers are the only honest way to know that firmware updates keep working on devices in the field rather than only in the lab.

**We collect usage counts for each device, and we do not collect what they were about.** Since firmware 9 the device reports, at most once an hour on a request it was already making, a short line of numbers: how many times a detail card was opened, how many times each screen was switched to, how many logbook claims, whether Follow is switched on (a yes/no, never the aircraft), and how long the device has been running. From v19 the firmware adds one health number: how many seconds in that hour the device couldn't open a secure connection, which is how we find devices whose memory has become too fragmented to fetch photos and details. It describes the device, not you or anything you looked at. That is the whole payload — nine numbers separated by commas (firmware before v19 sends the first eight). The usage counts tell us which features get used so we know what to improve. Each report is kept against the device's identifier, so the counts are tied to the device that sent them.

**What it cannot contain.** Not which aircraft you opened, not the callsign or tail number, not the aircraft you follow, not your location, not your configuration, not a timestamp per action. This is enforced by construction rather than by care: the code that builds the report takes only integers, so there is no parameter through which a name could reach it, and the test suite asserts the payload is digits and commas and nothing else. The server rejects anything of another shape.

**This is a change, and we would rather say so than reword it quietly.** Earlier firmware collected none of this, and this section used to say we never would. We changed our minds: at fleet scale we could not tell a feature nobody wanted from a feature nobody could find, and asking ten owners does not scale past ten. What has not changed, and will not, is the line between counting *that* a feature was used and recording *what* it was used on. If you would rather send us nothing at all, run the device against your own receiver with **Aircraft details** set to **Off** — then it never talks to us.

What we *can* see is the shape of the traffic a cloud device has to send anyway — that it checked in, from which model, on which firmware, and how many aircraft were in each radar answer we sent it (a number, never which ones). We use that to notice a device that has stopped talking or a firmware update that didn't land. That is a consequence of serving you data, not a measurement of you. Our server also keeps request logs, so we can tell a regional network fault from a problem with the service. A logged request may include the identifier of the device that sent it or a short label derived from it, its model and firmware version, which Cloudflare data centre answered, and the request itself, including exactly what it asked for: for the radar, the area it asked about, rounded to about 1 km; for an aircraft's details, the aircraft's code, its callsign, its position at the time (rounded the same way) and the direction it was heading; for a photo, which photo. It does not include the network address it came from. Activating a Blipscope no longer records the country or network Cloudflare reports. Those recorded before this change stay in the request log for up to seven days, and a Blipscope last activated before it still has them in our records until we delete them. Requests logged before this changed on 23 November also held the address and Cloudflare's estimate of its location, and the last of those are deleted by 1 December. Your browser's visits to our pages are logged too. Cloudflare keeps these logs for up to seven days, the [Workers Logs retention](https://developers.cloudflare.com/workers/observability/logs/workers-logs/) on our plan. The traffic records above also name the device, and are kept for three months, the [Analytics Engine retention](https://developers.cloudflare.com/analytics/analytics-engine/limits/). Neither ever holds the device's key. When we have no details for an aircraft, we keep its code for three months so the gap can be filled, never with your Blipscope's identifier. When we don't have its route yet, we ask adsb.lol, sending its callsign and position and nothing about your Blipscope.

**The opt-out is architectural, not a toggle — with one thing to know if you run your own receiver.** If you run Blipscope against **your own ADS-B receiver** (above) or your own self-hosted proxy, the radar itself never talks to our servers: every aircraft position comes off your hardware, and that isn't a setting we promise to honour, it's a mode where the path doesn't exist.

**Where your location goes.** To draw the radar, a Blipscope Cloud device asks for the aircraft around it (and the airports nearby), and those requests carry its location **rounded to two decimal places — about 1 km**, so they name a neighbourhood, not a house. The device keeps the precise value (four decimal places, about 11 m) for its own maths — the radar, the "Look up!" overhead alert — and never sends it. When you tap an aircraft, its position is rounded the same way. A Blipscope Cloud device also looks up details such as type and airline for the aircraft in view, without you opening a card, and rounds their positions the same way too. From firmware 21, when an aircraft passes close to you, it also fetches a photo of that aircraft's type by itself, unless you turn off **Open the card by itself**. With OpenSky, the search box sent to OpenSky is built from that same rounded location. With your own receiver, the radar sends no location at all. And **"Use my location"** on the config page hands your browser's position to your device's settings page only — it never reaches us. *(Since firmware 15.)*

**Detail cards are the exception, and you choose — there's no default.** Your receiver reports positions, but not what an aircraft *is* — type, airline, route, photo. That has to come from somewhere, so local-receiver setups make you pick an **Aircraft details** setting up front. It ships unselected, and until you choose, details stay off. We don't change this setting for you, with one exception that we should have told you about at the time (see "If you chose adsbdb direct", below):

- **Blipscope Cloud** — for each aircraft in view (nearest first, at most one every five seconds, and straight away for one you tap before its turn) we're sent its ICAO hex, its callsign, its position rounded to about 1 km and the direction it's heading, along with your device's identifier, model, firmware version and access key. Opening a card also asks us for a photo of that aircraft's type. Our request log keeps these requests for up to seven days (see above). **Not** your receiver's address, and **not** your configured location. Be aware, though, that an aircraft in view is by definition near you — treat this as coarse location rather than none. Heap/update telemetry is *not* sent on this path; it rides only the cloud-feed connection, which you don't have. In exchange you get cached routes, proper type names and the photo library.
- **Off** — we're never contacted. The card shows only what your own receiver reported.

Pick **Off** and nothing reaches our servers, by construction. What still leaves the device is the update check (to GitHub), the clock (pool.ntp.org), and anything you switched on yourself: phone alerts (ntfy.sh) and MQTT (your own broker).

**If you chose "adsbdb direct".** Until firmware 9, Aircraft details offered a third choice, "adsbdb direct", which
asked a public aircraft database instead of us, and we said it never contacted us. When we stopped using that
database, firmware 9 moved every Blipscope that had chosen it to "Blipscope Cloud". Since that update, those Blipscopes
have asked our server about the aircraft they can see, as described above. You didn't choose that, and we should have
told you when it happened. To stop it:

1. Open your Blipscope's config page, at the address shown on its screen (`http://<device-name>.local`).
2. Go to **Network**.
3. Set **Aircraft details** to **Off — receiver data only**.
4. Press **Save**.

Cards then show only what your receiver reports, and nothing reaches us.

One consequence worth knowing: a local-receiver device never asks us for its settings either, so fleet-wide tuning we push to cloud devices simply doesn't reach it. Yours behaves the same tomorrow as today unless *you* change it or install a firmware update.

**The spotting leaderboard is separate, opt-in, and off by default.** If — and only if — you turn on the leaderboard on the config page, an opted-in device sends, once an hour, a tiny submission: a salted hash of its MAC (never the raw MAC), your chosen spotter name, and your Logbook **counts** — how many unique aircraft types, airlines, countries, and route airports you've logged — plus the **list of ICAO type codes** you've seen (needed to score rarer types higher). That's everything. It never sends your location, the specific flights or tail numbers you've watched, timestamps of sightings, or the airline/country/airport *lists* (those could hint at where you are — only the type list, which can't, is sent). What you submit is kept, with no expiry, and your spotter name and counts are shown publicly on the board. Leave the toggle off and none of this happens; the reporting path, like the telemetry above, simply isn't exercised.

## Software by others

The Blipscope firmware contains software written by others. Three parts are under the GNU LGPL: ESPAsyncWebServer, AsyncTCP and the Arduino core for the ESP32. You may change those parts and run your version on your own Blipscope; the next newer release replaces it over Wi-Fi. All parts, their authors and their licenses are in [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt). The source of every release up to v20 is at [its tag](https://github.com/Valar-Systems/valar-scopes/tags).

## Thanks

Valar Scopes is built on the wonderful **[Micro Radar](https://github.com/AnthonySturdy/micro-radar)** project by **[Anthony Sturdy](https://github.com/AnthonySturdy)**. Anthony designed and open-sourced the original device — the concept, the enclosure, and the firmware this project grew from. None of this would exist without his work, and we're hugely grateful he shared it with the world. Go give the [original repo](https://github.com/AnthonySturdy/micro-radar) a star. 🌟

The original Micro Radar was itself inspired by [therealhacksaw](https://www.instagram.com/therealhacksaw/)'s desk radar.

Valar Scopes is maintained by [Valar Systems](https://valarsystems.com).

## License

Valar Scopes is released under the **Open Community License (OCL v1)** — see [LICENSE](LICENSE) for the full text. In short: as a non-commercial user you're free to use, copy, modify, and hack it however you like, and to share derivatives under the same share-alike terms. Commercial replication requires a separate business or repair license. The aim is to keep the project open and repairable while preventing straight commercial cloning. Learn more about the OCL [here](https://github.com/OpenCommunityLicence/OpenCommunityLicence).

<!--
What's new, for customers. The single source for:
  - the changes page (its address is the url: line below);
  - the 2-4 line summary a notify: yes image shows after an update (compiled in).
Spec: docs/v17-whats-new.md.

One section per firmware version, newest first:
  ## v<N>
  notify: yes|no     yes = updating to this version shows the tag and the config banner.
                     no  = nothing customer-noticeable: a changes-page entry only.
  summary:           1-4 lines, each at most 24 characters (refs not counted), ending at the
  - ... (refs: ...)  first blank line. ONLY changes customers will notice; quiet fixes go in the
                     page text only.
  (then the page text: plain language, no jargon, no internal names)

refs: #NNN (a PR merged on main) or spec:<doc> (a spec whose status names its merged PR).
"pending" is allowed only for versions other than the one being cut. The release gate refuses a cut
whose lines do not all map to merged work, so a slipped item's line is removed before the cut.

Who decides: Code proposes the entry, the notify flag and the lines; Daniel approves them in the
FW_VERSION bump PR, before the cut (the summary is compiled into the image). The page text may still
change at promote.
-->
url: https://scopes.valarsystems.com/blipscope/changes

## v20
notify: yes
summary:
- Weather on the radar  (refs: #829)
- A map under the radar  (refs: #772, #829)
- Fuller aircraft cards  (refs: #674)
- New screen speed option  (refs: #852)

### Weather on the radar
Rain and snow near you now show on the radar, under the aircraft, by how heavy they are. It doesn't tell rain from snow,
and the lightest precipitation isn't drawn. Weather is on after the update, and you can switch it off on the settings
page.
Where it covers: the lower 48 US states; the UK and Ireland while Europe's radar network is running (while it's
down, the radar shows no weather there); anywhere else, the radar says No weather coverage.

### A map under the radar
A map of your area now sits under the radar: land and water, rivers and roads, with shading for hills. It shows when
the radar covers 100 miles or less; on a wider view the map steps aside. The map is on after the update, even if you
have saved your settings before. Town names are off unless you turn them on; they and the shading each have their own
setting ("Town names" and "Terrain shading").
After an update or the nightly restart, the map can take up to about two hours to appear.

### Aircraft without a photo
When an aircraft has no photo, or while its photo is still loading, its card now shows the route, the aircraft type and
the airline. Before, those cards showed little more than the callsign.

### Screen speed
A new Screen speed setting. Automatic, the default, runs the screen at its faster speed. Standard is the speed Blipscope
used before. Changing it restarts Blipscope once.
If the picture ever looks damaged after this update, choose Standard.

### Smaller changes
- The sweep's afterglow is a little shorter.
- On a new Blipscope, aircraft labels start with just the aircraft type, and every other detail is one tick away in
  settings. If you have saved your settings before, your labels stay exactly as you set them.
- The settings page now says exactly what Blipscope Cloud is sent when it looks up an aircraft.

## v19
notify: no
summary:
- Safer updates  (refs: #552)

### Updates check what they install
Before it installs an update, Blipscope now checks that the update was made for it. An update meant for any other
model is turned away before anything is written, and Blipscope carries on exactly as it was.

### Smaller fixes
- When Blipscope is plugged into a computer, writing its log can no longer slow the radar down.

## v18
notify: no
summary:
- Claims show right away  (refs: #387)

### Claims show up straight away
A plane you claim now shows in your Collection straight away.

## v17
notify: yes
summary:
- Hold to zoom in  (refs: #388, #411)
- Smaller fixes  (refs: #405, #386)

### Press and hold to zoom
Press and hold anywhere on the radar to jump in close. Hold again to go back to your usual range. A
band fills around the edge of the screen while you hold; let go early and nothing changes. Swiping up
and down to zoom works exactly as before.

### Smaller fixes
- During setup, "Use my location" now ticks off the location step straight away.
- The night clock's digits look cleaner, without small gaps at some sizes.

## v16
notify: yes
summary:
- Swipe up/down to zoom  (refs: #374)
- Touch problem notice  (refs: #376)

### Zoom in on the radar
Swipe up to zoom in and down to zoom out. A small ZOOM tag shows while you're zoomed in, and the
radar goes back to your usual range by itself after 10 minutes.

### If the touchscreen stops responding
Blipscope now notices and tries to fix it by restarting, at most three times and only when nobody
is using it. If that doesn't work, it shows a "Touch unavailable" note at the top of the screen
with our support address and your device ID. The radar keeps working the whole time.

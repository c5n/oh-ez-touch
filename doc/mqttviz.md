# The MQTT visualizer (mqttviz/)

A canvas view of every OhEzTouch panel on the broker: one Python script,
one page on localhost, nothing but Python 3 installed -- the same rules
the [device manager](devmgr.md) plays by, applied to the other half of
the panel's remote interface. Where devmgr talks to the REST API over HTTP,
mqttviz subscribes to the broker and watches what the panels publish.
The record of how the topology view came to be is in
[mqttviz-notes.md](mqttviz-notes.md).

    python3 mqttviz/mqttviz.py            # then open http://localhost:8089

Each panel found under `<base topic>/<hostname>/` becomes one box on a
canvas: a live picture of its MQTT data, and -- where the panel has
relays, LEDs or sounds -- a remote control for them. The page draws
three pictures of the same facts, the classic mesh, the topology of
broker, access points and panels, and the [space view](#the-space-view):
the house in 3D, imported from SweetHome3D, with the network placed in
it; the switch in the top bar says which.

| Option          | Default | Meaning                                            |
| --------------- | ------- | -------------------------------------------------- |
| `--port`        | 8089    | Where the page is served                           |
| `--data-dir`    | `data/` | Keep the state elsewhere -- how a second instance or a test run avoids touching the live configuration |
| `--mqtt-host`   | profile | The broker to watch (default `localhost`)          |
| `--mqtt-port`   | profile | The broker's port (default 1883)                   |
| `--user`        | profile | The broker username, if any                        |
| `--password`    | profile | The broker password, if any                        |
| `--base`        | profile | The base topic to watch (default `oheztouch`)     |
| `--host`        | 0.0.0.0 | Address to listen on                               |
| `--read-only`   | off     | Never publish: the page watches, but refuses to switch relays, LEDs, sounds or panel settings (HTTP 403) |
| `--no-mqtt`     | off     | Start without connecting to the broker             |

Command line arguments are written into the settings -- into the profile
the tool is connected to, that is -- so what was typed once is what the
next start remembers.

## Trying it without panels

`mqttviz/demo/` runs the real visualizer with a fleet of its own: four
made-up panels on two access points and two beacons wandering between
them, fed into the registry the way the broker would, in a data
directory of its own so the live configuration is never touched. It is
how the pictures in this guide were taken.

    python3 mqttviz/demo/demo.py                     # http://localhost:8089
    python3 mqttviz/demo/demo_house.py demo.sh3d     # a two-storey house
    mqttviz/demo/make-screenshots.sh                 # every picture below

`demo_house.py` writes a small SweetHome3D file for the
[space view](#the-space-view) -- import it with the *Model* panel.
`make-screenshots.sh` starts the demo on a port of its own, arranges
it, and takes the pictures into `doc/img/mqttviz_*.png` with a headless
Chromium (it needs Node 22 and a Chromium besides Python 3).

## What it knows, and where it keeps it

Everything the visualizer persists lives in `mqttviz/data/mqttviz.json`
(kept out of the repository, because it contains your broker passwords),
and the arrangement of the canvas has a file of its own beside it,
`mqttviz/data/layouts.json` -- a human-readable backup, rewritten on
every change:

* **Settings** -- the broker profiles and which of them is in use,
  whether the connection is on at all, and how verbosely incoming
  messages are logged.
* **Devices** -- every panel that has ever published under the base
  topic, keyed by its hostname, with the newest value of every topic it
  publishes. A panel whose last will arrived is drawn greyed-out with its
  last-seen time, and stays in the list until you remove it. The picture
  holds the recent: a topic nobody has heard from for an hour is not
  listed any more, and a panel silent for a day is out of the picture
  -- the registry keeps them both, and they are back the moment they
  speak again.
* **Beacons** -- every BLE advertiser the panels report, keyed by its
  address, kept in memory only: radio contacts are rebuilt from the
  broker's retained messages on every start, and an advertiser the
  firmware cleared is gone from the list the moment the empty publish
  arrives.
* **Positions** -- the places the topology view has been told to keep
  (see below), keyed by `broker`, `ap:<bssid>` or `panel:<hostname>`, as
  fractions of the workspace so they survive a different window size.
* **Places in the house** -- where the space view has been told the
  broker, the access points and the panels are: metres in the house,
  the direction of the wall or floor they sit on, and the level, under
  the same keys as the positions (`positions3d`).
* **The house** -- `mqttviz/data/house.json`, what the space view drew
  from the last SweetHome3D import: walls, rooms, levels, doors and
  windows, in metres. The previous one is kept as `house.json.bak`.
* **Layouts** -- whole arrangements kept under a name: the places of
  both the topology and the space view, and the picture they belong to,
  to be brought back whole (see below).
* **The layout backup file** -- `mqttviz/data/layouts.json` holds the
  live arrangement as it stands, every layout the page has saved, and
  what the canvas looked like right before the last layout was
  restored, so trying a layout on never costs the arrangement that was
  there. Whatever a later write corrupts in the state file, the places
  found by hand are still in this one, readable, and the page's
  *Layouts* dialog writes the same content to a file of your own --
  which can be read back in, adding, never wiping.

## Brokers

Any number of broker profiles can be kept: each one is a name, a host,
port, credentials and its own base topic -- a complete world of panels.
The list is alphabetical everywhere it is shown, and the entry being
connected follows its profile through renames and re-sorts rather than
its position. The selector in the top bar switches between profiles,
which reconnects with the chosen one; the config dialog (*Config*)
manages the list itself: add a broker, remove one, edit any of them,
and one save makes it all true. The passwords are masked the way devmgr
masks its secrets, and a mask sent back means "leave it alone".

Switching brokers switches worlds honestly: the panels of the broker
being left stay in the list with their last values but go grey -- they
are not known to be online anywhere the tool can see -- and their
beacons are dropped, because radio contacts heard through them are not
facts on the new broker either. The new connection's retained messages
paint the new world at once, exactly as they do at startup.

## The page

![The mesh: four panels around the broker, two beacons on their leashes](img/mqttviz_mesh.png)

* **Boxes on a canvas, held by their own network** -- one per panel.
  The layout is not a plan the boxes obey, it is the links: every line
  drawn on the canvas is a spring, the broker is the hub, and the mesh
  finds its own shape. The panels make a ring around the broker, each
  hanging on its line; every beacon is held by a line to each panel
  that hears it, a strong hearing a short leash and a weak one a long
  one -- so the mesh says what the radio says. Boxes that touch ooze
  apart, a slow convection keeps the whole thing breathing, and all of
  it moves in thick oil: nothing overshoots or oscillates, a shoved box
  oozes rather than glides, and a thrown one is gathered back by its
  links. Every message a panel publishes becomes a particle flowing
  along its line. (This is the mesh picture's way of laying out; the
  topology view lays out by the network's own hierarchy, further down.)
* **Lines under gravity** -- the links hang below the straight path
  between their ends, the way cables do: more slack the longer the
  line, taut for short hops. The particles ride the hanging line, a
  busy link a bundle of threads rather than one.
* **Present MQTT data, preset into the box** -- status, board and version
  in the header; uptime, heap and FPS as chips; the station address and a
  signal bar; night mode, backlight, activity and brightness as chips
  that light up; the BME280 readings with a temperature sparkline drawn
  from their history; and the relay and LED states on the boards that
  have them. A field glows briefly when its topic changes.
* **The BLE mesh** -- every beacon is a box of its own, a smaller card in
  the teal of the radio, one however many panels hear it. It floats just
  beyond the panels that hear it, tethered to each by a line whose
  strength is the strength of the hearing: -40 dBm is a fat, bright,
  pulsing stroke, -90 dBm a thread that is barely there. The card shows
  the name, kind and address, a hearing bar with the distance estimate,
  a sparkline of how the hearing has been going, and whatever telemetry
  the beacon carried along (battery, temperature, power). A beacon
  nobody has heard for a while is drawn asleep, grey, until it
  advertises again. A line whose panel has not reported the beacon for
  the line timeout (a beacon physics slider, 30 to 300 s, 90 s as
  shipped) is gone, and so is a line whose signal is weaker than the
  minimum signal (another one, -100 to -30 dBm, everything as shipped);
  a beacon left with no lines at all leaves the canvas -- the mesh says
  what the radio says, and a radio nobody reports is no radio. Click it
  for every field it advertised and which panel hears it how well.
![The topology view: the panels pinned above their two access points, the broker below, the beacons between](img/mqttviz_topology.png)

* **Three pictures of the same facts** -- the *Mesh*/*Topology*/*3D*
  switch in
  the top bar. The mesh is the classic view: every panel on its line to
  the broker, the beacons on their leashes. The topology view is the
  network as it is: one access point box per BSSID the panels report
  (drawn from their `system/bssid` and `system/ssid` topics), the
  access points on LAN lines to the broker, the panels on WLAN lines to
  their access point -- the line thicker and brighter the stronger the
  panel's `system/rssi` -- and the beacons placed by their distance
  estimates, metres scaled to pixels. A panel that reports no access
  point hangs on the broker directly. The switch is kept with the
  settings, and switching is a morph: the boxes keep their places and
  the springs move them to the other picture's layout. The third
  picture, the house in 3D, has [a section of its own](#the-space-view).
  * **The flag rails, and a memory per view** -- the stage's controls
    sit on its edges, both of them. The right edge carries the five
    (Physics, Objects, FX, Layouts, Config), each button the console
    button's twin exactly -- the same orange pill, horizontal, hemmed
    where it hangs at the panel -- clustered at the top of the edge
    instead of running down it. The left edge carries the view's own
    two: *View*, the looking itself -- the topology's zoom, the 3D
    view's cube with its camera buttons -- and *Model*, the house the
    3D view hangs its facts on: its floors, its walls' solidity, and
    the file it came from. The mesh view has neither -- its picture
    is fixed and houseless, so its left rail stays bare. Closed, the
    flags rest flush at the stage's edges; opened, they ride out with
    their drawers and stand beside them, one drawer at a time on
    each edge. The
    whole assembly is the work of one finger: a button slides its
    drawer out and back on one springing curve, and a sweep works too
    -- the panel follows the hand live, a rubber band at the ends, and
    settles by position or by the speed of the hand, whichever says
    more; the canvas keeps moving behind it all the while. The console
    button on the bottom bar answers the same way, its console sliding
    up -- or a finger that leaves the bar upward -- and a sweep down
    the console's head closes it. Every view keeps its own
    settings, each of the three an entry of its own: what it draws (the
    objects switches), how lit it is (the fx switches), how it moves
    (the physics sliders), and which of its drawers stood open, on which
    tab, on either edge. Coming back to a view finds it as it was
    left -- the drawer slides out again on its own. A drawer only
    offers what its view
    has: the access points are a switch of the topology and the 3D
    alone, the trail and the ambient light belong to the 2D pictures,
    and the space view's physics is the beacons' leash alone. The
    broker profiles, the language and the GUI size are the one tool's,
    not a view's.
 * **Places, kept** -- the stationary objects of the topology view (the
   broker, the access points, the panels) can be pinned: drag one where
   it belongs and let go, and the place is kept -- saved as a fraction of
   the workspace with the settings, so it survives a restart and a resize. A
   pinned box carries a small reticle; click it to let the box float on
   its links again (the detail panel has the same button). Beacons are
   never pinned -- they are mobile, and the radio says where they sit.
 * **The workspace and the zoom** -- the topology view lays out in a
   workspace of four times the canvas's area, twice each way, with the
    canvas's picture in its middle: the switch to it changes nothing the
    eye can see. The *wheel* zooms (the point under the cursor stays
    under the cursor; a trackpad pinch works too), *dragging the empty
    space* moves the workspace, and the buttons in the *View* panel on
    the stage's left answer: a step in, a step out, and *home* -- a glide
    back to the classic picture at 100%. At half zoom the whole workspace
    is on the
    screen at once; the camera is kept with the settings, so the page
    comes up looking where it was left. The mesh view is its own fixed
    picture: zoomed to home always, nothing to move.
  * **Arrangements, named** -- the *Layouts* button on the stage's rail
    slides a drawer out that keeps whole arrangements: *save current*
    writes the places as they stand, and the picture they belong to,
    under a name (the same name twice is the newer arrangement
    winning); *restore*
    brings one back whole -- the springs move the boxes to the places it
    kept, the way a view switch does -- and *delete* forgets one. The
    drawer writes the same content to a file of your own and reads such
    files back in: names the file carries win over the same names here,
    names only here live on -- an import adds, it never wipes. Restoring
    remembers what stood before: the layout backup file
    (`mqttviz/data/layouts.json`) holds it, so trying a layout on costs
    nothing that cannot be taken back.
  * **The light** -- the *FX* button on the rail slides a drawer out with
   the effects layer of the current view: a master switch for the whole
   layer, and a row for each kind of light it is made of -- the ambient
   background (the drifting dot grid and vignette, the radar sweep
   around the hub), the glow (the pulsing core and rotating ring of the
   broker, the breathing halos under every box, the light on the lines),
   the beacon trails, and the motion (the particles with their additive
   tails and the flash where they arrive, the waves on arrival and
   pinning, the current of dashes walking the WLAN and LAN lines toward
   the broker, the ghosts a dying link leaves behind). A view offers
   only the kinds it has. The physics is the same either way; off is
   for the machine that has to, on is the shipped default.
![The Layouts dialog with one saved arrangement](img/mqttviz_layouts.png)

* **Controls that publish back** -- the relay badges answer a click with
  `relay/<n>/set` (a toggle, so a push-button that does not know the
  state works too), the LED sliders publish `led/<name>/set`, and the
  detail panel plays any of the eighteen themed sounds through
  `sound/set`. See [MQTT](mqtt.md) for the payloads.
* **Detail** (click a box) -- every topic the panel has published
  within the last hour, with its value, retain flag and age, plus the
  controls and a way to remove a
  device from the list. An access point answers the click with its own
  panel: which panels are on it and how well it hears each of them --
  an access point is listened to, not talked to. A panel's or an access
  point's detail carries the pin button of the topology view, saying
  what the box is and doing the other thing.
![A panel's detail: its relays, a sound to play, and every topic it publishes](img/mqttviz_detail.png)

* **Config** -- the *Config* button on the rail slides a drawer out
  holding the broker profile list: add a
  broker, remove one, edit any of them (name, host, port, credentials,
  base topic), and one save makes it all true. Saving does not switch
  the connection -- the selector in the top bar does that. The passwords
  are masked the way devmgr masks them, and a mask sent back means
  "leave it alone". The drawer also holds the *GUI size* slider (70 to
  160 per cent): one scale for the whole chrome -- the bars, the
  buttons, the panels, the space view's cube and labels -- while the
  canvases keep the resolution the window gives them. It acts at once
  and is kept with the settings.
* **Console** -- the console button on the bottom bar slides the
  console up from behind it, showing what the visualizer is
  doing: broker connects and drops, devices appearing, going offline and
  coming back, beacons appearing and clearing, every published command,
  and -- switched on in the config drawer -- every message that arrives.
* **Objects** -- the *Objects* button on the rail slides a drawer out
  with one switch per kind of thing the current view draws: the broker
  node, the panels, the access points (topology and 3D only), and the
  BLE beacons. The switches are view
  switches, not stop buttons:
  the devices keep tracking and the beacons keep learning behind them,
  and everything is back exactly as it was when a switch flips back.
* **Physics** -- the *Physics* button on the rail slides the physics
  drawer out at the right
  edge with the sliders that say how the network moves and the lines
  hang. The panels, the access points, the beacons and the broker are
  set apart: four tabs -- *Panels*, *Access Points*, *Beacons* and
  *Broker* -- each with its own sliders, because the kinds of things in
  the picture deserve physics of their own. (The *Access Points* tab is
  offered in the topology view, which is the one that has them; the
  space view keeps only the beacons' line timeout, the one slider that
  reaches into it.) The
  kinds that float each have
  viscosity (drag), the link spring (how hard every line holds the
  length it wants), the link length (the radius of the ring around the
  broker, and how far the beacons sit from their panels), the home
  pull, the convection and its speed, the firmness of the shove, the
  wall spring, the gravity sag of the lines, and a gravity of each
  object's own: every box pulls on every other box -- positive
  attracts, negative repels -- fading with distance, so a fleet with
  gravity on leans together like a clump held on strings, and the
  springs keep it a clump, not a collapse. The broker never moves, so
  it has the one setting that can act from a standstill: its own
  gravity, positive gathering the whole mesh toward the hub, negative
  blowing it outward, and every line answering. The beacons add four
  sliders of their own: the signal pull, how much a line's hearing
  shortens its leash (at zero every line wants the same length, at full
  the radio alone places the beacon), the minimum signal, the weakest
  hearing a line may carry before it is gone (-100 dBm, the default,
  keeps every line), the line timeout, how long a panel's last
  hearing keeps its line alive before the line -- and with the last of
  them the beacon -- is gone, and the metre scale, how many pixels a
  reported metre is worth in the topology view (10 to 200, 60 as
  shipped) -- a beacon's `distance` estimate becomes a leash of metres
  scaled to this, and a beacon that reports no distance keeps
  following its signal strength. The panel never blocks
  the canvas -- the
  fleet keeps moving while the sliders are dragged, and when the device
  detail is open, the physics panel steps to its left. Every slider
  acts on the canvas the moment it is touched -- the feel is the thing
  being edited, and it has to be felt -- the readout prints the
   constant the canvas is really using, and the hover of a row explains
   in plain words what its slider does. One save keeps the feel of all
   four, for the view the drawer was opened in -- every view has a feel
   of its own; closing without saving puts it back; *defaults* returns to
   the thick oil the canvas ships with. The sliders are the whole truth:
   nothing hidden blends underneath them.
![The physics panel, its four tabs and the panels' sliders](img/mqttviz_physics.png)

* **Language** -- the page speaks English and German, chosen in the
  config dialog and kept with the settings, so every browser that opens
  the tool starts in the right one; the browser remembers its own last
  choice too, and the first poll reconciles the two. Everything the page
  says is translated -- the chrome, the canvas, the detail and physics
  panels, the toasts and the help texts. The console's log entries stay
  as the server wrote them.

## The space view

The *3D* switch in the top bar shows the network inside the house: the
walls drawn as a half-transparent laser projection -- light, not
matter, brighter where they are seen edge-on, swept by a band of light
rising from the floor -- with the rooms' floors and names, and the
doors and windows as frames of orange light.

![The space view: the demo house in both levels, the panels on its walls, the access points on the floors, the broker upstairs, the beacons between](img/mqttviz_space.png)

 * **The house comes from SweetHome3D.** *import SweetHome3D…* in the
   view's *Model* panel takes a `.sh3d` file; the server reads its `Home.xml`
   entry (walls, rooms, levels, doors and windows; nothing of the
   furniture, the textures or the models) and keeps the result in
   `mqttviz/data/house.json`. SweetHome3D has written `Home.xml` since
   version 5.3: an older file is refused with that word, and opening it
   in a newer SweetHome3D and saving it again is the cure. *replace
   house…* imports another, *remove house* forgets it -- the places in
   it stay, so a new import of the same home finds them where they were.
   The converter also runs on its own: `python3 mqttviz/sh3d.py
   home.sh3d > house.json`.

  ![Before the first import: the dock, the projector's ring and the way in](img/mqttviz_space_empty.png)
* **Units and axes.** Everything is metres. SweetHome3D's plan x is x,
  its plan y (down the screen) is the depth, and up is up. A round wall
  is drawn as straight pieces of ten degrees.
* **Placing things.** Everything that does not move -- the broker, the
  access points, the panels -- waits in a row in front of the house
  until it is dragged in. A drag moves over the plan of the floor in
  view, *through* the walls, and near a wall the object sticks to it on
  the side the pointer is on: a panel flat against the wall at 1.4 m,
  an access point at 2.1 m, the broker at 1.6 m. Away from the walls it
  stands on the floor. *Shift+drag* or *Shift+wheel* over a placed
  object changes its height. Let go and the place is kept; a click
  without a drag opens the detail panel, whose *take out of the house*
  puts the object back in the row.
 * **Levels.** With more than one level, the *Model* panel picks which
   one is
   looked at: that one whole, the ones below it dimmed, the ones above
   not at all -- the roof lifted off, and with it everything placed up
   there. With *all* shown a drag lands on the highest floor under the
   pointer; pick a level to reach the ones below. Levels that
   SweetHome3D keeps at one elevation -- a storey and a second layer of
   it for the furniture, told apart by their elevation index -- are one
   level here, named after the first, and a level SweetHome3D hides is
   left out. A house taller than its plan is wide is framed whole.

  ![The ground floor alone: the upper floor, the broker and the bedroom's panel lifted off with the roof](img/mqttviz_space_ground.png)
* **Beacons find their own places.** A beacon heard by two or more
  placed panels sits where its distances to them come closest to the
  ones they report -- multilateration, in the plane of the floor, at
  1.2 m -- with the hearings weighted the way they deserve: a panel
  two metres away says where the beacon is, one thirty metres and two
  floors away says only that it is somewhere far, so every hearing
  counts with the weight of 1/d². The best point is looked for on a
  coarse sweep over the house's plan first, because two readings'
  circles cross twice and the near readings' crossing is the one that
  is meant. A fading trail follows it, and a line to every panel that
  hears it.
  Heard by one placed panel only, it circles that panel at the reported
  distance; heard by none, it is not drawn. The distance estimates read
  short (see [ble.md](ble.md)), and it shows.
* **The lines tell how long they are.** Every line -- panel to access
  point, access point to broker, beacon to each panel that hears it --
  carries its length in metres at its middle, turned to lie along it
  and flipped upright when it would run upside-down: the house is in
  metres, so are the lines.
 * **The view cube.** In the *View* panel sits a small cube of the
   camera's ways to look, turning with it so that the face the house is
   seen from is the one that faces the eye. Tap a face -- front, back,
   left, right, top, bottom -- for a smooth flight to the view straight
   along its axis; tap one of the bevels for the diagonals: an edge's
   for the view between two axes, a corner's for the isometric view
   between three. A drag on the cube is the orbit's -- the hand swings
   the view. Under it sit three buttons: a step in, a step out, and the
   whole house framed again. The cube rides the panel: it slides out
   with the drawer and back, wherever the slide holds it.
 * **The rest is the canvas's.** The lines run panel → access point →
   broker, and a message is a spark running up them; the *Objects* and
   *FX* drawers switch the same things as in the other views (the space
   view's glow is the bloom, its pulses the motion). The camera -- left drag turns, right drag pans, the wheel
   zooms, and it may look from below the
   house as well -- is kept with
   the settings, and the slider in the *Model* panel sets how solid the
   walls are drawn.

The 3D drawing is [three.js](https://threejs.org), vendored as one
bundle in `mqttviz/web/vendor/` (see its README): nothing to install,
nothing fetched from the internet, and `vendor/build.sh` rebuilds it.

## The visualizer's own API

The page is a client of a small JSON API, which scripts may use too:

| Route | Purpose |
| ----- | ------- |
| `GET /api/state` | Settings, broker profiles, broker status, devices, beacons |
| `POST /api/settings` | Logging, language (`en`/`de`), the GUI size (`gui_scale`, 70..160), the view mode (`view_mode`, `mesh`/`topology`/`space`), the topology view's camera (`cam`, `{zoom: 0.5..2.5, x/y: 0..1}` as fractions of the workspace), the space view's camera (`cam3d`, `{px, py, pz, tx, ty, tz}` in metres) and wall opacity (`holo_opacity`, 5..100), and `view_settings`: the settings each of the three views keeps separately -- the object switches (`show_broker`, `show_panels`, `show_aps`, `show_beacons`), the effects switches (`show_fx`, `fx_ambient`, `fx_glow`, `fx_trails`, `fx_motion`), the physics of each kind (`phys_nodes`, `phys_aps`, `phys_beacons`, `phys_broker`), the drawer state of the right edge (`drawer`, one of `physics`/`objects`/`fx`/`layouts`/`config` or empty) and of the left (`ldrawer`, `view` for the topology and the 3D, `model` for the 3D alone, or empty) with the physics tab (`phys_kind`) -- sent as `{"view_settings": {"<mode>": {...}}}`, merged per view. Also the profile list (`brokers`), and the active profile (`broker_index`) |
| `POST /api/position` | `{"key": "panel:<host>", "x": 0..1, "y": 0..1}` -- pin one object of the topology view (`broker`, `ap:<bssid>`, `panel:<host>`) |
| `POST /api/position/delete` | `{"key": ...}` -- unpin it again |
| `POST /api/position3d` | `{"key": ..., "x", "y", "z": metres, "nx", "ny", "nz": the surface's normal, "yaw": radians, "level": id}` -- place one object in the space view |
| `POST /api/position3d/delete` | `{"key": ...}` -- take it out of the house again |
| `GET /api/house` | The house the space view draws, or `{}` |
| `POST /api/house/import` | The raw bytes of a `.sh3d` file (`application/octet-stream`, at most 64 MB; `X-Filename` names it) -- becomes the house |
| `POST /api/house/delete` | Forget the house (kept as `house.json.bak`) |
| `POST /api/layout/save` | `{"name": ...}` -- keep the arrangement as it stands under a name |
| `POST /api/layout/load` | `{"name": ...}` -- bring a saved arrangement back whole (places and picture); what stood before is remembered in the layout backup file |
| `POST /api/layout/delete` | `{"name": ...}` -- forget one saved arrangement |
| `POST /api/layout/import` | `{"layouts": {...}}` -- read layouts in from a file, adding, never wiping |
| `POST /api/publish` | `{"device": host, "suffix": "relay/1/set", "payload": "TOGGLE"}` |
| `GET /api/log?since=N` | Console entries after cursor N |
| `POST /api/log/clear` | Clear the console |
| `POST /api/device/<host>/delete` | Remove a device from the list |

The `beacons` in `/api/state` carry the address, name, kind and fields
with their ages, the strongest hearing as `rssi`, and a `devices` list
per panel that hears it with that panel's RSSI and, where the beacon
reports one, its distance estimate in metres. Removing a device takes
its beacons' word with it: a beacon nobody reports any more is no
beacon at all.

Publishing is guarded: only the topics the firmware subscribes to
(`relay/<n>/set`, `led/<name>/set`, `sound/set`, `config/<setting>/set`)
can be written, and only to a device that is in the list.

## Rules worth knowing

* **The MQTT client is built in.** A minimal MQTT 3.1.1 implementation
  (`mqttviz/mqtt_client.py`) speaks connect, subscribe, publish and
  keepalive over plain TCP -- which is the whole of what the firmware
  speaks (QoS 0, no TLS). Nothing to install.
* **The device list is written by the broker's retained messages.** A
  fresh start replays every panel's state at once; a panel that never
  came back stays in the list, greyed out, until you remove it.
* **The visualizer never writes settings on its own.** Everything it
  publishes comes from a click on the page -- and the settings the page
  writes without a save button are the ones the hand makes: dropping a
  stationary box in the topology view or placing it in the house keeps
  the place it was given, and a camera that has settled is kept where
  it looks. The drop is the button.

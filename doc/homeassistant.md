# Home Assistant

A Home Assistant build of the firmware shows a Lovelace dashboard of Home
Assistant instead of an openHAB sitemap. This document describes how to set
up the server, how the panel turns a dashboard into tiles, and what it does
not support. How to build the firmware is in
[Building](building.md#home-assistant-builds), how the connector works inside
in [Architecture](architecture.md#the-connector-boundary).

## Setup

1. Build and flash a Home Assistant target, for example `arduitouch_ha`.
2. In Home Assistant, open your user profile, tab **Security**, and create a
   **long-lived access token**. Copy it; Home Assistant shows it only once.
3. Create a dashboard for the panel: **Settings > Dashboards > Add
   dashboard**, "New dashboard from scratch". Note its URL, for example
   `ohez-panel` in `http://homeassistant:8123/ohez-panel`.
4. On the panel or in its web interface, open the **Home Assistant** section
   and set:

   | Setting | Value |
   | --- | --- |
   | Host | the address of Home Assistant, digits recommended (`192.168.1.10`) |
   | Port | `8123` |
   | Access token | the token from step 2 |
   | Dashboard | the URL part from step 3, empty for the default dashboard |

The panel connects to `ws://<host>:<port>/api/websocket`. It uses plain HTTP
only: a Home Assistant that is reachable through HTTPS only (for example
through Nabu Casa) does not work. The ESP32 has no heap for TLS next to the
display.

The default dashboard works only after it was edited once ("take control"):
while Home Assistant generates it itself, it keeps no configuration, and the
panel logs "Home Assistant has no configuration for dashboard". A separate
small dashboard for the panel is recommended in any case.

The panel itself appears in Home Assistant as a device, with its sensors,
relays, LEDs, beeper and a firmware update entity, when MQTT is on and Home
Assistant's MQTT integration uses the same broker. See
[Home Assistant discovery](mqtt.md#home-assistant-discovery).

Home Assistant can also show messages on the panel, wake its display, and
read what the panel senses: a touch, a known BLE beacon nearby, the light
level on the Cheap Yellow Display. See
[Messages and presence](notify-presence.md).

### Changing a panel from openHAB to Home Assistant, or back

A panel keeps its settings in `config.json`. A Home Assistant build reads
and writes the `homeassistant` section, an openHAB build the `openhab`
section. Each build writes `config.json` without the other build's section
when it saves the settings (from the panel, the web interface, the REST API
or MQTT). An openHAB build flashed back onto such a panel starts with the
openHAB defaults: the server, the port, the sitemap and the doorbell
settings are lost. The other settings (WLAN, MQTT, theme, BLE) stay.

Before you change the connector of a panel, save its settings: the web
interface, or `GET /api/config`. `tools/batchupdate.py` and the device
manager refuse to put an image of the other connector on a panel; flash it
over the serial port, or post it to `/update`.

## From a dashboard to tiles

A page shows at most six tiles. Each view of the dashboard is one page. The
first view is the home page.

The panel reads the cards of a view in their order and makes tiles until six
are full:

| Card | Tiles |
| --- | --- |
| `tile`, `button`, `entity`, `light`, `thermostat`, `media-control`, `picture-entity` and every other card with an `entity` | one tile for the entity |
| `entities`, `glance` | one tile per row that names an entity |
| `picture-glance` | one tile for its `camera_image`, named by the card's `title`, then one tile per row as for `glance` |
| `vertical-stack`, `horizontal-stack`, `grid` | the cards inside it, two levels deep |
| `conditional` | its `card`, while its `conditions` hold (see [Visibility conditions](#visibility-conditions)) |
| a card with `tap_action: navigate` and no entity | a link tile to that view |
| `heading`, `markdown` and other cards without an entity | none |

A view of type `sections` works the same way: the cards of all sections, in
order.

A card's `name` replaces the entity's friendly name on the tile.

On the home page, an `entities` or `glance` card whose title is the
**Clock frame** setting (default `Clock`) gives the clock items (up to three)
instead of tiles, as the clock frame of an openHAB sitemap does.

The home page links to the other views in the room the cards leave free. A
view marked as **subview** gets no link there; reach it with a button
(`tap_action: navigate`). Every page below the home page starts with a back
tile.

Example:

```yaml
title: Panel
views:
  - title: Home
    path: home
    cards:
      - type: tile
        entity: light.ceiling_lights
      - type: button
        entity: switch.decorative_lights
        name: Deko
      - type: entities
        title: Clock
        entities: [sensor.outside_temperature, sensor.outside_humidity]
      - type: tile
        entity: cover.living_room_window
      - type: thermostat
        entity: climate.heatpump
      - type: button
        name: Media
        tap_action:
          action: navigate
          navigation_path: /ohez-panel/media
  - title: Media
    path: media
    subview: true
    cards:
      - type: media-control
        entity: media_player.living_room
      - type: tile
        entity: select.speed
```

The home view of this example on the panel (the simulator, theme Material).
The clock items are on the clock screen, not on the page:

<img src="img/ha_home.png" width="320" alt="The home view of the example: Ceiling Lights, Deko, Living Room Window, HeatPump and a link tile to Media">

### Visibility conditions

A card is left out while its conditions do not hold: it gives no tile and
takes no place, and the next card moves up. These conditions apply:

- the `visibility` of a card, of a stack (for all cards in it) and of a
  section;
- the `conditions` of a `conditional` card and of a `conditional` row in an
  `entities` card.

The panel evaluates them as the Home Assistant frontend does:

| Condition | Holds when |
| --- | --- |
| `state` with `state` | the entity's state is the value or one of the list. A value that is an entity id also matches that entity's state. An entity that Home Assistant does not have has the state `unknown`. |
| `state` with `state_not` | the state is none of the values |
| `numeric_state` | the state is a number, greater than `above` and less than `below`. A bound can be an entity id; then that entity's state is the bound. A bound that is no number is left out. |
| `screen` | the `media_query` matches the panel's screen: 320x240, or 240x320 in portrait. The frontend's choice "Mobile" holds, "Tablet", "Desktop" and "Wide" do not. |
| `user` | the user of the panel's access token is in `users` |
| `and`, `or` | all, one of its `conditions` |
| `not` | not all of its `conditions` hold |
| `time`, `location`, `view_columns` | always (the panel does not evaluate them) |
| a condition with `attribute` | always (the panel does not keep attributes for conditions) |
| old format without `condition` | `numeric_state` with `above` or `below`, else `state` |

The media queries the panel understands: `min-width`, `max-width`,
`width`, the same for `height` (in `px` or `em`), `orientation`, `hover`
and `pointer` (a touch screen: `hover: none`, `pointer: coarse`), joined
with `and`, several queries separated by commas, `not`, `only`, `all`,
`screen`. A query with any other feature does not match, as in a browser.

The panel subscribes to the states of the entities that the conditions read,
together with the page's entities. When a state change gives a condition
another result, so that a card comes or goes, the panel loads the page
again. A state change that changes no result loads nothing. The clock items
have no conditions.

When a view is opened for the first time, the panel does not know the states
yet: it builds the page with all cards and removes the hidden tiles when the
states arrive. If the six tiles were full, it then loads the page once
more, so that the cards after the hidden ones move up. The panel keeps the
states of the last six condition entities; a page that is opened again is
built right the first time.

## Entities

The entity's domain and attributes decide the tile type:

| Domain | Tile | A tap or control sends |
| --- | --- | --- |
| `light` with colour | colour picker | `light.turn_on` with `hs_color` and `brightness_pct`, `light.turn_off` |
| `light` that dims | slider (0–100 %) | `light.turn_on` with `brightness_pct`, `light.turn_off` at 0 |
| `light` that only switches, `switch`, `input_boolean`, `fan`, `siren`, `humidifier`, `automation`, `remote` | switch | `turn_on`, `turn_off` |
| `lock` | switch (on = locked) | `lock.lock`, `lock.unlock` |
| `valve` | switch (on = open) | `valve.open_valve`, `valve.close_valve` |
| `scene`, `script` | switch, always off | `turn_on` |
| `button`, `input_button` | switch, always off | `press` |
| `cover` | rollershutter | `open_cover`, `close_cover`, `stop_cover`, `set_cover_position` |
| `climate`, `water_heater` | setpoint (range and step from the entity) | `set_temperature` |
| `number`, `input_number` | slider, or setpoint in mode `box` | `set_value` |
| `select`, `input_select` | selection | `select_option` |
| `media_player` | player | `media_play`, `media_pause`, `media_next_track`, `media_previous_track` |
| `sensor` with a number | number with the unit, read only | nothing |
| `camera`, `image` | picture: the tile shows "View", a tap opens the picture (see [Pictures](#pictures-cameras-and-image-entities)) | nothing |
| everything else (`binary_sensor`, text sensors, `person`, `weather`, ...) | text, read only | nothing |

A rollershutter tile counts as openHAB does: 0 is open, 100 is closed. Home
Assistant's position is the other way round; the panel converts it.

A `binary_sensor` reads "Open"/"Closed" for doors and windows,
"Detected"/"Clear" for motion and presence, and "On"/"Off" otherwise.

States are pushed: the panel subscribes to the entities of the page on screen
(`subscribe_entities`) and shows a change when Home Assistant reports it. A
change of the panel's dashboard in Home Assistant reloads the page. A change
of another dashboard does not.

## Pictures: cameras and image entities

A tile of a `camera` or an `image` entity works as an openHAB Image item's
tile does (see [Image](sitemap.md#image-a-doorbell-or-a-camera)): it shows
the name and "View", and a tap opens the picture as large as the screen
allows. A tap on the picture fetches it again.

The panel fetches the picture over plain HTTP, next to the WebSocket, with
the access token as the bearer token:

| Entity | Request |
| --- | --- |
| `camera` | `GET /api/camera_proxy/<entity>?width=<w>&height=<h>` |
| `image` | `GET /api/image_proxy/<entity>` |

The panel decodes the picture while it arrives and shrinks it to half the
screen's size or less (about 160x92 in landscape), the same way as in an
openHAB build. When the largest free heap block is too small for that, the
panel asks for a smaller picture: on the ArduiTouch with BLE and MQTT on,
the box is 120x69 or 90x51. The picture fills one side of that box: a
150x103 picture is shown at 74x51 in the smallest box. A baseline JPEG is
shown best. A progressive JPEG and a PNG are shown with the limits that
[Image](sitemap.md#image-a-doorbell-or-a-camera) describes: a progressive
JPEG at an eighth of its size at most, a PNG only when up to 32 KB of heap
are free. When a picture cannot be shown, the tile shows "No picture", and
the serial console names the reason.

- **Camera**: `width` and `height` make Home Assistant scale the camera's
  JPEG down before it sends it. Home Assistant uses its scaling factors from
  7/8 to 1/8 and keeps the picture at least as large as the requested size.
  The scaled picture is a new baseline JPEG, also when the camera sends a
  progressive one. The demo camera's 600x410 progressive JPEG (44 KB)
  arrives as a 225x154 baseline JPEG (11 KB). A picture that is smaller than
  8/7 of the requested size is not scaled and arrives as the camera sends
  it. A PNG camera is never scaled.
- **Image entity**: Home Assistant sends the picture as it is stored. A
  baseline JPEG is the best choice.

An open camera picture is fetched again every 10 seconds, as Home
Assistant's own picture cards do. An image entity's state is the time of its
last picture, so its picture is fetched again when that state changes.

While the panel fetches a picture, the connector reads no WebSocket
message. The messages wait in the socket until the picture is done, and a
ring that arrives meanwhile is shown after it. The time depends on the
picture's pixels, not on its file size: see
[Resources on the panel](#resources-on-the-panel). Give an image entity a
picture of camera size, not a photograph of several megapixels.

## Doorbell

When the ring entity rings, the panel wakes up, chimes and shows the picture
of the camera or image entity over whatever is on screen, as in an openHAB
build (see [Doorbell](configuration.md#doorbell)). A second ring while the
picture is up fetches the picture again. A touch keeps the picture up.

| Setting | Default | Description |
| --- | --- | --- |
| Ring entity | | The entity that rings. Empty turns the doorbell off. |
| Camera entity | | The `camera` or `image` entity with the doorbell's picture. |
| Show picture for | 30 | Seconds until the picture goes away again. 0 keeps it up until the back bar. |

On the panel these are in the **Home Assistant** section, below the server's
fields. `config.json` stores them as `doorbell_ring`, `doorbell_image` and
`doorbell_show` in the `homeassistant` section.

What a ring is depends on the domain of the ring entity:

| Domain | A ring is |
| --- | --- |
| `event` (for example `event.front_door_ding` with device class `doorbell`) | every new state. The state is the time of the last event. |
| `button`, `input_button` | every new state. The state is the time of the last press. |
| `binary_sensor`, `input_boolean`, `switch` and every other domain | the change to `on`. An entity that stays `on` rings once. |

A change to `unavailable` or `unknown` never rings. An `event` entity that
comes back from `unavailable` with its old time (after a restart of Home
Assistant) does not ring either.

The ring entity does not have to be on the dashboard. The panel subscribes to
it with a `subscribe_entities` of its own, on the one WebSocket connection,
for as long as a ring entity is set. It needs no second connection and no
buffer of its own. A ring while the panel has no connection to Home
Assistant is lost.

## Icons

Home Assistant serves no icon pictures. The panel draws the icons of its
built-in set (see [Icon set](icon-set.md)): by the entity's domain and device
class (a light, a temperature sensor, a garage door), with the state where the
set has variants (a light on or off, a dimmer's level, a shutter's position).
A card's `icon` is used when it is one of the common `mdi:` names the panel
knows (`mdi:lightbulb`, `mdi:television`, `mdi:sofa`, ...). Without a built-in
set, the tiles show the placeholder icon.

## Limits

- Plain HTTP and WebSocket only, no TLS.
- Six tiles per page, three clock items. Cards past the sixth tile are not
  shown.
- Pictures: at most half the screen's size. A progressive JPEG is shown at
  an eighth of its size at most, a PNG needs up to 32 KB of free heap, an
  interlaced PNG is not shown. No live stream.
- Visibility conditions: at most 24 condition nodes, 384 bytes of entity
  ids and values, 16 followed cards and 6 entities per page, `and`, `or`,
  `not` nested at most 4 levels. A condition past these limits holds: its
  card is shown. The panel logs `visibility: ... N over the limits` when
  this happens. The view property `visible` (users) is not read.
- Card features (such as a brightness slider inside a `tile` card) and card
  colours are not read.
- At most eight views give link tiles on the home page.
- Objects and arrays nested deeper than ten levels are left out, counted
  from the view: for example the `target` of an action in a tile card inside
  two stacks in a section. The panel logs `dashboard view N: K values deeper
  than 10 levels left out` and shows the rest of the view.
- A view can have any number of cards: the panel reads a view one card at
  a time. One card of the view, with the cards inside it, must fit the
  panel's JSON pool. A card that does not fit fails the page: the panel
  shows the failed-page box and logs `a card does not fit the pool` and
  `dashboard view 0: NoMemory`. This is a stack or grid of many cards, or an
  `entities` card of very many rows; on the ArduiTouch a whole view of 45
  `tile` cards was what the pool held. Split such a card.
- The failed-page box still says "SITEMAP ACCESS FAILED", as in an openHAB
  build.

## Resources on the panel

Each page load writes one log line on the serial console:

```text
I (15286) connector: page "ha:ohez-panel": 6 tiles, stack low water 2220, pool peak 1980 of 7601
```

- **stack low water**: the fewest bytes the connector task's stack has had
  free since boot. The stack is 6144 bytes.
- **pool peak**: the most the JSON pool held while the page loaded, against
  the pool's size. The pool is the part of the 12 KB work buffer the page
  leaves free. The pool takes one card of the view at a time, and then the
  states of the page's entities, so the largest of these decides the peak.

Measured on an ArduiTouch 2.4" (commit 8bb8b2f, Home Assistant 2026.11.1
with the demo integration, over WLAN, BLE scan active, MQTT on):

| Measurement | Value |
| --- | --- |
| Stack low water after page loads | 2044 to 2220 bytes free of 6144 |
| Free heap, idle | 41 KB, largest block 37 KB |
| Free heap over 30 minutes idle (every 5 s) | 38.0 to 41.6 KB, largest block at least 34.8 KB |
| Free heap during a page load (lowest sample) | 32.4 KB, largest block 24.6 KB |
| Pool peak: a view with 7 cards / 24 cards / 45 cards, read as a whole view | 1980 / 4872 / 6564 bytes of 7601 (no longer so: see the table for reading a card at a time below) |
| Dashboard of 5 views with 120 tiles, `lovelace/config` 17.2 KB | loads |
| Last view of a 17.3 KB dashboard, after four views of 30 cards | loads |

The heap values come from `GET /api/status` polled every 100 ms. A page
load costs about 9 KB of heap for a moment. Without MQTT the panel has
about 8 KB more free heap, without BLE about 20 KB more.

Pictures and the doorbell, measured on the same panel (this change before
its rebase onto `next` with the review fixes;
dashboard `ohez-door` of the bench, each picture opened by a ring of
`input_boolean.doorbell`):

| Picture | Arrives as | Shown at | Ring to picture |
| --- | --- | --- | --- |
| `camera.demo_camera`, progressive JPEG 600x410 | 150x103 baseline (scaled by Home Assistant) | 50x35 to 75x51 | 0.2 to 0.3 s |
| generic camera, JPEG 4000x3000 (1.6 MB) | 500x375 baseline (scaled by Home Assistant) | 84x63 | 0.5 s |
| image entity, baseline JPEG 640x480 (14 KB) | as stored | 92x69 | 0.4 s |
| image entity, baseline JPEG 1920x1080 (39 KB) | as stored | 67x38 | 1.5 s |
| image entity, baseline JPEG 4000x3000 (1.6 MB) | as stored | 91x69 | 20 s |
| PNG camera, progressive image entity | | "No picture" | |

The sizes are those of whole factors, which this measurement still had: the
150x103 picture in a 90x51 box came out 50x35, a factor of three. A picture
now shrinks by any factor, and the same box gives 74x51 (computed, not
measured on the panel). A PNG and a progressive JPEG are decoded now as
well. Neither has been measured on the panel.

This table is from the firmware that reduced a picture by whole factors only
and read baseline JPEG only. The sizes in "Shown at" are larger now, and the
last row no longer holds. Neither has been measured on a panel yet.

| Measurement | Value |
| --- | --- |
| Stack low water after page loads and picture requests | 2140 bytes free of 6144 (a picture request is not deeper than a page load) |
| Free heap while a picture is decoded (lowest sample) | 11.2 KB, largest block 7.4 KB |
| Free heap idle after the tests | 36.7 to 40.0 KB, largest block 32.8 to 36.9 KB |
| A ring during a page load, a page load during a ring | both done; the ring's event is read during the page load |
| `event`, `input_boolean` as ring entity | ring |

Repeated after the rebase onto `next` (23e865d; MQTT discovery off,
else the same configuration):

| Measurement | Value |
| --- | --- |
| `event`, `input_boolean`, `input_button` as ring entity | ring; a change of ring entity follows the new one |
| Image entity, baseline JPEG 640x480, by a ring | shown at 64x48, ring to picture 0.35 s |
| Free heap while a picture is decoded (lowest sample) | 20.2 KB, largest block 15.9 KB |
| Free heap idle | 38.5 to 40.0 KB, largest block 28.7 to 32.8 KB |
| A ring during a dashboard change | both done |
| Dashboard `ohez-deep` (a card 11 levels deep) | loads with 4 tiles, one value left out |
| Stack low water after all of the above | 1948 bytes free of 6144 (after the `ohez-deep` view) |

The box of a picture follows the largest heap block, so the smaller
largest block gives a smaller picture than in the first run.

Visibility conditions, measured on the same panel (5f550d6, MQTT and
discovery on, BLE scan active; dashboard `ohez-cond` of the bench, whose
conditions read an `input_boolean` and an `input_number`). The states
were changed from Home Assistant six times; heap from `GET /api/status`
every 100 ms:

| Measurement | Value |
| --- | --- |
| First load of the view | 6 tiles built, 3 left after the states, loaded again: 6 tiles, 0.17 s later |
| State changes / reloads | 6 / 5: the change that changed no result (60 to 55 above 50) loaded nothing |
| Change to new page on screen | 0.1 to 0.85 s |
| Stack low water | 1964 bytes free of 6144 |
| Pool peak | 3316 bytes of 7601 |
| Free heap idle, dashboard without conditions | 36.5 KB, largest block 34.8 KB |
| Free heap idle, `ohez-cond` (condition table allocated) | 35.4 to 36.0 KB, largest block 32.8 KB |
| Free heap during the reloads (lowest sample) | 27.2 KB, largest block 24.6 KB |

Reading a view one card at a time, measured on an ArduiTouch 2.4" (this
change on 8952d47, compared with the firmware before it on the same panel;
MQTT and discovery on, BLE scan active, each value from one page load
after a restart). The views of 7 to 1000 `tile` cards come from a stand-in
for Home Assistant's WebSocket API, the bench dashboards from Home
Assistant 2026.11.1:

| Measurement | Before | Now |
| --- | --- | --- |
| View of 7 `tile` cards: pool peak | 1828 bytes of 7601 | 1456 |
| View of 45 / 200 `tile` cards | NoMemory (pool 7576 of 7601) | loads, pool peak 1456 |
| View of 1000 `tile` cards, `lovelace/config` 135 KB | not run | loads in 3 s more than 200 cards, pool peak 1456 |
| Dashboard of 5 views, four of them with 200 cards | not run | loads |
| Section of 112 cards whose `visibility` follows its `cards` | not run | loads, pool peak 1508 |
| An `entities` card with 300 rows | not run | NoMemory: `a card does not fit the pool (7572 of 7601)` |
| Stack low water, 7 `tile` cards | 2220 bytes free of 6144 | 2124 |
| Stack low water, `ohez-panel` | 2108 | 1996 to 2012 |
| Stack low water, `ohez-cond` | 2076 | 1900 |
| Stack low water, `ohez-deep` (a card 11 levels deep) | 1836 | 1692 |
| Pool peak, `ohez-cond` | 3316 bytes of 7601 | 1820 |

Reading a card at a time costs 100 to 180 bytes of stack. The pool peak
of a view no longer follows the number of its cards; what is left is the
largest card and the states of the page's entities.

The other boards (ArduiTouch 2.8", Lanbon L8, Cheap Yellow Display) have
not run the Home Assistant build on a panel yet.


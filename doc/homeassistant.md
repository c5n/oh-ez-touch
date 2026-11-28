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
| `vertical-stack`, `horizontal-stack`, `grid` | the cards inside it, two levels deep |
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
| everything else (`binary_sensor`, text sensors, `person`, `weather`, ...) | text, read only | nothing |

A rollershutter tile counts as openHAB does: 0 is open, 100 is closed. Home
Assistant's position is the other way round; the panel converts it.

A `binary_sensor` reads "Open"/"Closed" for doors and windows,
"Detected"/"Clear" for motion and presence, and "On"/"Off" otherwise.

States are pushed: the panel subscribes to the entities of the page on screen
(`subscribe_entities`) and shows a change when Home Assistant reports it. A
change of the panel's dashboard in Home Assistant reloads the page. A change
of another dashboard does not.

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
- No picture of a `camera` or `image` entity, and no doorbell.
- No conditional cards and no visibility rules: a card is shown whether its
  conditions hold or not.
- Card features (such as a brightness slider inside a `tile` card) and card
  colours are not read.
- At most eight views give link tiles on the home page.
- Objects and arrays nested deeper than ten levels are left out, counted
  from the view: for example the `target` of an action in a tile card inside
  two stacks in a section. The panel logs `dashboard view N: K values deeper
  than 10 levels left out` and shows the rest of the view.
- A view must fit the panel's JSON pool. The panel reads all cards of the
  view, also the cards past the sixth tile. On the ArduiTouch, a view of 45
  `tile` cards loads and a view of 50 does not: the panel shows the
  failed-page box and logs `dashboard view 0: NoMemory`. Give the panel
  views with few cards.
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
  leaves free. The pool takes one view at a time, so the largest view
  decides the peak.

Measured on an ArduiTouch 2.4" (commit 8bb8b2f, Home Assistant 2026.11.1
with the demo integration, over WLAN, BLE scan active, MQTT on):

| Measurement | Value |
| --- | --- |
| Stack low water after page loads | 2044 to 2220 bytes free of 6144 |
| Free heap, idle | 41 KB, largest block 37 KB |
| Free heap over 30 minutes idle (every 5 s) | 38.0 to 41.6 KB, largest block at least 34.8 KB |
| Free heap during a page load (lowest sample) | 32.4 KB, largest block 24.6 KB |
| Pool peak: a view with 7 cards / 24 cards / 45 cards | 1980 / 4872 / 6564 bytes of 7601 |
| Dashboard of 5 views with 120 tiles, `lovelace/config` 17.2 KB | loads |
| Last view of a 17.3 KB dashboard, after four views of 30 cards | loads |

The heap values come from `GET /api/status` polled every 100 ms. A page
load costs about 9 KB of heap for a moment. Without MQTT the panel has
about 8 KB more free heap, without BLE about 20 KB more.

The other boards (ArduiTouch 2.8", Lanbon L8, Cheap Yellow Display) have
not run the Home Assistant build on a panel yet.


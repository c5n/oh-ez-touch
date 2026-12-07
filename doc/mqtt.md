# MQTT

The client publishes what the panel knows about itself. It subscribes to:

- one wildcard through which every setting can be written,
- one topic that plays a sound,
- on a board that has them, the topics that drive the relays and the
  LEDs,
- and, with Home Assistant discovery on, the firmware update's install
  command and release announcement. See
  [Home Assistant discovery](#home-assistant-discovery).
- In a Home Assistant build, the message for the screen, its clear command
  and the display wake. See [Messages and presence](notify-presence.md).

MQTT is off by default. The settings are on the `MQTT` page of the settings
screen and in the web interface.

Every topic starts with `<base topic>/<hostname>`. With the defaults that is
`oheztouch/oheztouch-new`. The hostname is part of the prefix so that a
second new panel does not publish over the first.

> **WARNING:** There is no authentication in front of the MQTT interface.
> The same is true for the web interface. Use both on trusted networks only.

## TLS

A standard build connects to the broker over plain TCP. A build with
`sdkconfig.defaults.mqtt_tls` can connect over TLS. See
[Builds with MQTT over TLS](building.md#builds-with-mqtt-over-tls). Such a
build has two more settings in the `MQTT Broker` section:

| Setting | Name | Default | Meaning |
| --- | --- | --- | --- |
| Use TLS | `mqtt_tls` | off | Connect over TLS. Set the port to the broker's TLS port as well, usually 8883. |
| Verify the broker's certificate | `mqtt_tls_verify` | on | Check the broker's certificate against the CA certificate stored on the panel, and the name in it against the `Host` setting. |

With **Verify the broker's certificate** on, the panel needs the CA
certificate that signed the broker's certificate, or a self-signed broker
certificate itself. Send it to the panel as PEM text:

```bash
curl --data-binary @ca.pem http://<panel>/api/mqtt_ca
```

The answer is `{"stored":true,"bytes":<n>}`. The panel stores the file as
`mqtt_ca.pem` beside `config.json` and reconnects with it. It can be 4096
bytes at most. `GET /api/mqtt_ca` reports whether a certificate is stored. A
`POST` with an empty body removes it. The certificate is not part of the
settings: a firmware update keeps it, and the web form does not show it.

- Without a stored certificate the panel does not connect. The serial
  console says `no certificate stored as mqtt_ca.pem`.
- The `Host` setting must be a name or an address that the broker's
  certificate lists. A certificate made for `mosquitto.lan` does not match
  the broker's IP address.
- With **Verify the broker's certificate** off, the connection is encrypted,
  but the panel accepts any certificate. Somebody who can redirect the
  connection can read and change everything, including the broker password.

> **WARNING:** `POST /api/mqtt_ca` is as open as the rest of the web
> interface. Anybody on the network can replace the certificate.

A TLS handshake needs much more heap than the plain connection, and the
handshake runs again after every loss of the connection. This has been tested
in the simulator only. On a panel with little free heap the handshake can
fail; the serial console then shows `transport error`.

## Published topics

| Topic | Published | Value |
| --- | --- | --- |
| `status` | on connect | `online`, and `offline` as the last will and when the client is switched off. Always retained. |
| `system/name` | on connect | The hostname |
| `system/target` | on connect | Which board this firmware is for, e.g. `ArduiTouch` |
| `system/version` | on connect | e.g. `0.20` |
| `system/build` | on connect | Compiler date and time |
| `system/git` | on connect | The commit this firmware was built from |
| `system/uptime` | every interval | Seconds since boot |
| `system/heap` | every interval | Free heap in bytes |
| `system/heapblock` | every interval | The largest single free block, in bytes. Absent where the target cannot answer it. Well below `system/heap` means a fragmented heap. |
| `system/fps` | every interval | Frames per second, one decimal. Absent until the screen has drawn. |
| `system/render_us` | every interval | Of a frame, microseconds in the software renderer |
| `system/wait_us` | every interval | Of a frame, microseconds waiting for the panel. See [Where the frame time goes](architecture.md#where-the-frame-time-goes). |
| `system/ip` | every interval | The station address |
| `system/ssid` | every interval | The network, or the interface name on the simulator |
| `system/bssid` | every interval | The access point's MAC, or the own one where there is no radio |
| `system/rssi` | every interval | dBm. Absent where there is no radio. |
| `system/quality` | every interval | The same as a percentage, on the scale the status bar uses |
| `system/wlan_channel` | every interval | The channel of the access point. Absent where there is no radio. |
| `system/wlan_online` | every interval | Seconds the station has been online without a break |
| `system/wlan_disconnects` | every interval | How often the station lost its access point since boot |
| `system/wlan_reason` | every interval | The 802.11 reason code of the last loss (ESP-IDF `wifi_err_reason_t`), 0 when there was none |
| `system/wlan_roams` | every interval | How often the station moved to a stronger access point since boot |
| `ui/night` | every interval | `ON` while the night variant is in effect |
| `ui/backlight` | on change, and every interval | `ON` while the display is awake, `OFF` while dimmed |
| `ui/brightness` | on change, and every interval | `0` to `100`, the level in effect now |
| `ui/activity` | on change, and every interval | `ON` while somebody is using the panel. See [Backlight and interaction](#backlight-and-interaction). |
| `sensor/temperature` | on each reading | Degrees Celsius |
| `sensor/humidity` | on each reading | Percent relative humidity |
| `sensor/pressure` | on each reading | hPa |
| `sensor/ds18b20/<code>` | on each reading | °C, three decimals. One topic per DS18B20 sensor, named after its ROM code. See [DS18B20 sensors](configuration.md#ds18b20-sensors). |
| `config/<setting>` | on connect, and after every save | One topic per setting |
| `relay/<n>` | on change, and on connect | `ON` or `OFF`. Only on a board with relays. |
| `led/<name>` | on change, and on connect | `0` to `100`. Only on a board with LEDs. |
| `ble/...` | on discovery, and every window | One group of topics per BLE advertiser in range. See [Bluetooth LE beacons](ble.md). Needs **Scan for BLE beacons** turned on. |
| `sensor/light` | every interval | Raw ADC value of the light sensor, 0 to 4095. Cheap Yellow Display only, Home Assistant build only. See [Messages and presence](notify-presence.md#light-sensor). |
| `ble/near` | every window | `ON` while a beacon of **Presence beacons** is near. Home Assistant build only. See [Known BLE beacons](notify-presence.md#known-ble-beacons). |
| `message/shown` | on change, and on connect | `ON` while a message from Home Assistant is on the screen. Home Assistant build only. |
| `message/event` | when a message is closed on the panel | `{"event_type":"dismissed","id":"..."}`, never retained. Home Assistant build only. |
| `update/state` | on connect, on change, during an install | The state of the firmware update entity, JSON. Needs **Publish discovery and updates** turned on. See [Home Assistant discovery](#home-assistant-discovery). |

Everything is published at QoS 0. Everything is retained unless **Retain
published values** is turned off. Every topic carries the current value of
something. A subscriber that missed an update wants the newest value, not the
missed one. That is what retain gives it. The `status` topic is always
retained, whatever the setting says. Its last will `offline` is retained,
so an unretained `online` would leave `offline` on the broker for every
subscriber that connects later.

The sensor topics need **Use BME280 sensor** or **Use DS18B20 sensors**
turned on. They are the only place a reading goes. The relay and LED topics need a board that has the
hardware. See [Relays and LEDs](#relays-and-leds).

## Backlight and interaction

Three topics say what the panel itself is doing, as against what it is
showing.

`ui/backlight` and `ui/brightness` follow the dim timeout. The panel wakes to
**Normal brightness** when it is touched and falls back to **Dim brightness**
after **Activity timeout** seconds. `ui/brightness` is the level being driven,
not a reading off the pin: a fade is walked by the hardware and this is where
it is going.

With the clock screen on, both directions pass through black. `ui/brightness`
then reports `0` in the middle of a dim or a wake. `ui/backlight` turns `OFF`
when the panel is dark and the clock screen goes up, not when the fade
starts. It turns `ON` again when the clock screen comes down, 0.1 s after the
touch.

`ui/activity` is a window, not an event. It opens on the first touch and
closes ten seconds after the last one:

```
touch  touch touch                    touch
  |      |     |                        |
  ON ---------------------------------------------- OFF
                                             10 s ->
```

So a finger walking a settings list is one `ON`, not thirty. This is what a
rule that wants to know somebody is standing at the panel subscribes to --
turn the hall light on, stop a slideshow, unmute an intercom -- and the ten
seconds are what stops a pause between two taps from closing it.

A touch is a touch on the panel: the touch controller on a device, the mouse
or the control interface in the simulator. The web interface and MQTT itself
are not interaction, because nobody is standing there.

Both are published the moment they change, rather than on the publish
interval. A backlight that comes up when somebody walks over to the panel is
no use reported a minute later. The interval still repeats them, as it repeats
every other row in the table above, which is what keeps the retained copies
fresh.

Neither is settable. The brightness *levels* are settings and are written
through `config/bl_normal/set` and `config/bl_dim/set`, as is the timeout
through `config/bl_timeout/set`.

## Writing a setting

`config/<setting>/set` writes the setting and saves it. The `<setting>` names
are the POST argument names in `main/config/config_fields.cpp`: `theme`,
`night_mode`, `bl_normal`, `oh_host` and so on. This is the same list the web
form posts.

```bash
mosquitto_pub -t oheztouch/oheztouch-new/config/theme/set -m LCARS
mosquitto_pub -t oheztouch/oheztouch-new/config/night_mode/set -m auto
mosquitto_pub -t oheztouch/oheztouch-new/config/bl_dim/set -m 20
```

A colour setting (`clock_day_fg`, `clock_day_bg`, `clock_night_fg`,
`clock_night_bg`) is published and written as `#rrggbb`. Anything else is
dropped.

```bash
mosquitto_pub -t oheztouch/oheztouch-new/config/clock_night_fg/set -m '#ffb000'
```

The ranges, the character rules and the option names are the ones the
settings screen and the web form enforce. A number outside its range is
clamped. A hostname with `/` or `:` is dropped. An unknown option name
selects the first option. A checkbox takes `ON`, `true`, `yes` or `1`.
Anything else is off.

Two exceptions:

- The broker password is never published and cannot be set this way.
- A setting marked `*` (read at boot only) is stored, but takes effect after
  a restart.

Nothing is written to flash when the value did not change. A broker that
replays a retained command on every reconnect costs nothing.

## Playing a sound

`sound/set` plays one sound of the theme in force. The payload is the sound's
name. The eighteen names are the vocabulary in `main/ui/ui_beep.hpp`:

```
press        tick         tick_back    toggle_on    toggle_off   change
accept       cancel       link         link_back    screen       screen_out
notify       warning      error        boot         wake         door_chime
```

```bash
mosquitto_pub -t oheztouch/oheztouch-new/sound/set -m door_chime
mosquitto_pub -t oheztouch/oheztouch-new/sound/set -m notify
mosquitto_pub -t oheztouch/oheztouch-new/sound/set -m error
```

The name is matched case-insensitively. An empty payload plays nothing. Any
other unknown name is logged and ignored. What a name sounds like is the
theme's decision. `notify` on a Material panel and `notify` on an LCARS panel
are two different sounds.

`door_chime` is the one sound nothing on the panel plays by itself. No
gesture on a touchscreen means "somebody is at the door". Wire the topic to a
doorbell and the panel answers it in the voice of the active theme.

Two things to know:

- **This topic is an event, not a state.** A *retained* `sound/set` message
  is dropped. Everything else is replayed by the broker after a reconnect on
  purpose. A panel that beeped every time the broker restarted would be a
  panel somebody unplugs. Publish without `-r`.
- **It obeys the beeper settings.** A panel with the beeper off, or the
  volume at zero, stays quiet.

## Relays and LEDs

The [Lanbon L8](hardware/lanbon.md) has three mains relays and an RGB mood
light. The [Cheap Yellow Display](hardware/cyd.md) has the green and blue
channels of its RGB LED. Both are driven over MQTT and nothing else. There is
no setting, no widget on the screen and no openHAB item. A relay answers a
topic. That is the whole interface.

Nothing appears on a board that does not have the hardware. The ArduiTouch
boards publish and subscribe to none of it.

| Topic | Direction | Value |
| --- | --- | --- |
| `relay/<n>/set` | in | `ON`, `OFF` or `TOGGLE` |
| `relay/<n>` | out | `ON` or `OFF`, the state now |
| `led/<name>/set` | in | `0` to `100`, or `ON` / `OFF` |
| `led/<name>` | out | `0` to `100`, the brightness now |

The relays are numbered from 1, as they are on the wall plate: `relay/1` to
`relay/3` on an L8-HS. The LEDs are named: `led/red`, `led/green` and
`led/blue`. They are three independent brightnesses, not one colour. What to
mix from them is a decision for whatever is publishing.

```bash
mosquitto_pub -t oheztouch/oheztouch-new/relay/1/set -m ON
mosquitto_pub -t oheztouch/oheztouch-new/relay/2/set -m TOGGLE
mosquitto_pub -t oheztouch/oheztouch-new/led/red/set -m 100
mosquitto_pub -t oheztouch/oheztouch-new/led/green/set -m 40
```

A `relay/<n>/set` payload is `ON`, `OFF`, `TRUE`, `FALSE`, `YES`, `NO`, `1`
or `0`, case-insensitive, plus `TOGGLE` for a push-button that does not know
the current state. Anything unrecognized is off. That is the direction a
mains switch should fail in.

A `led/<name>/set` payload is a number from 0 to 100 (an openHAB Dimmer
percentage), or `ON` and `OFF` for the two ends. Where the two readings could
disagree, the number wins: `1` is one percent, not "on".

Nothing is saved. The outputs come up off after a reboot. The broker's
retained `set` messages put them back a second after the connection. The
state topics are published on every change and again after a reconnect.

To use a relay or LED from openHAB, bind it as an MQTT Thing channel:

```
Type switch : hallLight "Hall light" [ stateTopic="oheztouch/oheztouch-new/relay/1",
                                       commandTopic="oheztouch/oheztouch-new/relay/1/set" ]
Type dimmer : moodRed    "Mood red"   [ stateTopic="oheztouch/oheztouch-new/led/red",
                                        commandTopic="oheztouch/oheztouch-new/led/red/set" ]
```

Put that item in the sitemap and the panel draws a switch for it like any
other. That is why there is no built-in widget for the local relay.

The simulator has neither relays nor LEDs by default. `OHEZ_OUTPUTS=1` gives
it three relays and a three-channel mood light that exist only as log lines.
See [Simulator](simulator.md#environment-overrides).

## Home Assistant discovery

With **Publish discovery and updates** on, the panel publishes a Home
Assistant [MQTT discovery](https://www.home-assistant.io/integrations/mqtt/#mqtt-discovery)
config for each thing it has. Home Assistant then shows the panel as a
device with its entities. No YAML is necessary.

Discovery and the update entity exist in a Home Assistant build only, and the
setting is on by default there. An openHAB build compiles neither the setting
nor the code: nothing, not the web form and not `config/mqtt_ha/set`, can
switch it on there, and it costs an openHAB panel no memory. MQTT itself
stays off until it is turned on.

### The configs

Each config goes to
`<discovery prefix>/<component>/<node>/<object>/config`, retained, whatever
**Retain published values** says. A config that is not retained is lost when
Home Assistant restarts. `<node>` is `oheztouch_` and the twelve hex digits
of the panel's MAC, for example `oheztouch_246f28a1b2c3`. It is also the
device's identifier and the start of every `unique_id`. A new hostname
therefore keeps every entity, with its name, area and history: the configs
stay on their topics and only the topics inside them change. Where the
panel cannot read its MAC, `<node>` is the hostname, with every character
other than `A-Z`, `a-z`, `0-9`, `_` and `-` replaced by `_`.

| Entity | Component | Topics | Present when |
| --- | --- | --- | --- |
| Temperature, Humidity, Pressure | `sensor` | `sensor/...` | **Use BME280 sensor** is on |
| DS18B20 `<last four digits of the code>` | `sensor` | `sensor/ds18b20/<code>` | per DS18B20 sensor found at startup |
| BLE devices | `sensor` | `ble/count` | **Scan for BLE beacons** is on |
| Wi-Fi signal | `sensor` (diagnostic) | `system/rssi` | the panel has a radio |
| Free heap | `sensor` (diagnostic) | `system/heap` | always |
| Uptime | `sensor` (diagnostic) | `system/uptime` | always |
| Relay `<n>` | `switch` | `relay/<n>`, `relay/<n>/set` | per relay |
| LED `<name>` | `light`, brightness 0 to 100 | `led/<name>`, `led/<name>/set` | per LED |
| Door chime | `button` | `sound/set`, payload `door_chime` | the board has a buzzer |
| Sound | `notify` | `sound/set`, the message is the sound's name | the board has a buzzer |
| Message, Clear messages, Message shown, Message closed | `notify`, `button`, `binary_sensor`, `event` | `message/...` | always. See [Messages and presence](notify-presence.md). |
| Activity | `binary_sensor`, occupancy | `ui/activity` | always |
| Wake display | `button` | `display/wake` | always |
| Beacon near | `binary_sensor`, presence | `ble/near` | **Scan for BLE beacons** is on and **Presence beacons** is not empty |
| Light sensor | `sensor` (diagnostic) | `sensor/light` | the board has a light sensor (CYD) |
| Firmware | `update` | `update/state`, `update/install` | always |

The BLE count is one entity, not one per beacon. A beacon that passes by
would otherwise leave an entity behind for good. The per-beacon topics are
there for whoever wants one.

Every entity names `status` as its availability topic. The panel's last will
makes all of them unavailable when it drops off. The device block carries
the hostname, the target as the model, the firmware version and the web
interface as the configuration URL.

The panel publishes the configs on every connect. After a save of the
settings it publishes them only if something in them changed. An entity the
panel does not have now gets an empty config:
that is how Home Assistant is told to remove it. Turning **Use BME280 sensor**
off removes the three sensor entities. When Home Assistant publishes `online`
on `<discovery prefix>/status`, which it does when it starts, the panel
publishes its configs and its state again.

Turning the setting off removes all configs and clears `update/state`. So
does a new discovery prefix, before the panel publishes under the new one.
Any other change keeps them. Removing a config removes the entity in Home
Assistant, and with it its name, area and history settings.

The panel removes the configs only while it is connected. Turned off while
the broker is unreachable, or with MQTT already off, the configs stay on the
broker and the entities stay in Home Assistant as unavailable. The same is
true for the old broker when the panel moves to another one. Delete such a
device in Home Assistant, or clear its retained configs on the broker.

### The firmware update entity

The `update` entity shows the installed firmware and, when a release step has
announced a newer one, offers it. **Install** in Home Assistant makes the
panel download the image and install it. The panel restarts with the new
firmware, and the entity shows the new version.

| Topic | Direction | Value |
| --- | --- | --- |
| `<base topic>/release/<target>/latest` | in | The release announcement, retained JSON. One per target, for all panels of that target. |
| `update/state` | out | `installed_version`, `latest_version`, `title`, `release_summary`, `in_progress` and `update_percentage` |
| `update/install` | in | `install`, from Home Assistant's install button |
| `update/stack_free`, `update/heap_min`, `update/block_min` | out | After each install: the least stack the download task left unused, the least free heap and the smallest largest free block during the download, in bytes. Diagnostics, no entities. |

`<target>` is the name the firmware reports in `system/target`, e.g.
`ArduiTouch-HA`. A panel subscribes to its own target's announcement only.
The announcement is published by `tools/release_announce.py` or by
`tools/build_release.py --announce`:

```json
{"version": "0.97", "git": "<commit>", "target": "ArduiTouch-HA",
 "url": "http://host:8000/oh-ez-touch-0.97-arduitouch_ha.bin",
 "sha256": "<64 hex digits>", "size": 1234567}
```

A version is shown as the release number and the commit: `0.96 (23e865d)`.
The release number is not changed for every build, and two images of 0.96
from different commits are different firmware. The panel decides whether
the announced release is newer, not Home Assistant:

- A higher release number is newer.
- A lower release number is never offered.
- The same release number from another commit is newer. A release replaces a
  development build of the same number. That is also true for an older
  commit: within one release number, the announcement decides.
- A commit in the announcement shorter than seven hex digits is ignored, and
  the release number alone decides.

`update_percentage` follows the download in steps of 5 %. A failure ends the
install with `in_progress` false. Its reason is shown as the release summary,
for example *The last install failed: SHA-256 differs from the
announcement*. The panel keeps running the old firmware.

The install command is an event: a retained `update/install` is ignored, as a
retained `sound/set` is. See [Updates from Home Assistant](update.md#updates-from-home-assistant)
for the checks an image must pass and how to announce a release.


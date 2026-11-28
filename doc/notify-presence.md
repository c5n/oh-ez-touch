# Messages and presence

A Home Assistant build can show messages from Home Assistant on the panel,
and it tells Home Assistant what the panel senses: a touch, a known BLE
beacon nearby and, on the Cheap Yellow Display, the light level. Everything
here goes through [MQTT discovery](mqtt.md#home-assistant-discovery), so the
entities appear on the panel's device in Home Assistant without YAML.

An openHAB build compiles none of this.

## Messages on the panel

A message is a box over whatever page is up. The title bar has the colour of
the priority: the theme's header colour for info, the warning colour, or the
error colour for an alarm. An icon of the built-in icon set can stand above
the text. The check mark in the title bar closes the message. The panel makes
the theme's sound for the priority, and wakes the display.

### Entities

| Entity | Component | Topic | Use |
| --- | --- | --- | --- |
| Message | `notify` | `message/set` | Show a message. |
| Clear messages | `button` | `message/clear`, payload `all` | Remove all messages. |
| Message shown | `binary_sensor` | `message/shown` | `on` while a message is on the screen. |
| Message closed | `event`, type `dismissed` | `message/event` | Somebody closed a message on the panel. The attribute `id` is the message's id. |

### Sending a message

The simplest way is the notify entity. Home Assistant's MQTT notify sends the
message text only, not a title:

```yaml
action: notify.send_message
target:
  entity_id: notify.hallway_panel_message
data:
  message: "Post ist da"
```

For a title, a priority, an icon or a duration, publish JSON to
`message/set`:

```yaml
action: mqtt.publish
data:
  topic: oheztouch/hallway-panel/message/set
  payload: >-
    {{ {"title": "Haus-Doktor", "message": "Wasser im Keller",
        "id": "doctor", "priority": "alarm", "icon": "mdi:water-alert"} | tojson }}
```

| Member | Type | Default | Meaning |
| --- | --- | --- | --- |
| `message` or `text` | string | required | The text. Up to 199 bytes; a longer text is cut at a character boundary. |
| `title` | string | `Home Assistant` | Up to 39 bytes. |
| `id` or `tag` | string | none | A message with the id of a waiting or shown message replaces it. `[A-Za-z0-9_.-]`, up to 15 characters. |
| `priority` | `info`, `warning`, `alarm` | `info` | Also `low`, `normal`, `high`, `critical`, `error`, or `0` to `2`. |
| `duration` or `timeout` | seconds | `0` | The message goes away after this time, counted from its arrival. `0`: until it is closed or cleared. At most one day. |
| `beep` | bool or sound name | `true` | `false`: no sound. A name from [the sound list](mqtt.md#playing-a-sound), for example `door_chime`, plays that sound instead of the priority's sound. |
| `icon` | string | none | A name of the built-in icon set (`washingmachine`, `siren`) or one of the `mdi:` names the panel knows (`mdi:water-alert`, `mdi:washing-machine`, `mdi:bell`). An unknown name shows no icon. |
| `wake` | bool | `true` | `false`: show the message without waking the display. |
| `clear` | bool | `false` | `true`: remove the message with `id`, or all messages without `id`. No text needed. |

A payload that does not start with `{` is the text of an info message. A
payload that starts with `{` and is not valid JSON, or has no text, is
ignored. Unknown members are ignored.

To take a message down from Home Assistant, publish its id to
`message/clear`, or `all`:

```yaml
action: mqtt.publish
data:
  topic: oheztouch/hallway-panel/message/clear
  payload: doctor
```

To act when somebody closes a message on the panel, trigger on the event
entity:

```yaml
triggers:
  - trigger: state
    entity_id: event.hallway_panel_message_closed
conditions:
  - condition: template
    value_template: "{{ trigger.to_state.attributes.id == 'doctor' }}"
```

The panel ignores a retained message on `message/set`, `message/clear` and
`display/wake`. A message from yesterday does not come back after a
reconnect. Publish without retain.

### Queue and limits

The panel keeps three messages. The box shows the one with the highest
priority, and of those the newest. The title shows how many wait behind it:
`Post (+1)`. When the shown message is closed, cleared or expires, the next
one comes up.

With three messages in the queue, a new message takes the place of the
oldest message of the lowest priority. A new message with a lower priority
than all three is dropped.

Many messages in a short time cannot block the panel:

- The MQTT client keeps one message for the screen at a time. A burst that
  arrives between two loop cycles reaches the queue as its last message.
- The box is made again at most every 0.5 s. A new message of the same or a
  lower priority waits until the shown one has been up for 2 s.
- The panel makes at most one sound every 2 s.
- A payload is at most 511 bytes. The client drops a longer one.
- Dropped and invalid messages are counted and logged at most every 5 s.

Measured on an ArduiTouch with BLE scanning on: the feature costs 2.1 KB of
free heap at steady state (39.8 KB before, 37.7 KB after, 60 to 180 s after
boot), of which 1.5 KB are the static queue and the second message slot. A
message on the screen takes about 2.5 KB more while it is up. The loop task
had 2600 of its 8192 bytes of stack unused after the first message.

A flood of 2000 messages (650 KB at line rate) made the MQTT client drop the
connection in about half of the runs. It connected again within 15 s, and
the panel kept running. The same amount of data on `sound/set` did not cause
this. The cause is not known.

## Presence

### Activity

**Activity** (`binary_sensor`, device class `occupancy`) is `on` while
somebody uses the panel: from the first touch until 10 s after the last one.
It is the `ui/activity` topic, see
[Backlight and interaction](mqtt.md#backlight-and-interaction). Home
Assistant records the time of each change, so the last touch is the time of
the last change to `on`.

### Waking the display

The display wakes on a touch, as before. It also wakes, without a sound and
without counting as activity:

- on a new message, unless the message has `"wake": false`;
- on **Wake display** (`button`, topic `display/wake`). Use it with a motion
  sensor of Home Assistant to wake the panel when somebody comes near;
- when a known BLE beacon comes near, if **Wake display when one comes near**
  is on.

### Known BLE beacons

With **Scan for BLE beacons** on and a list in **Presence beacons**, the
panel publishes `ble/near` and Home Assistant shows **Beacon near**
(`binary_sensor`, device class `presence`).

| Setting | Default | Meaning |
| --- | --- | --- |
| Presence beacons (address or id) | empty | Addresses (`aa:bb:cc:dd:ee:ff` or `aabbccddeeff`) or beacon ids as `ble/<addr>/id` shows them, separated by commas or blanks. An iBeacon UUID alone matches every major and minor under it. Empty: no presence sensor. |
| Near at or above | -70 dBm | A beacon is near when the mean RSSI of a scan window is at or above this value. |
| Wake display when one comes near | off | Wake the display when the sensor changes to `on`. |

The sensor changes to `on` at the end of the first scan window that heard a
listed beacon near. It changes to `off` **Forget after** seconds (default
120) after the last such window. It is not fast: a window opens every
**Scan every** seconds (default 30), and no window opens while somebody
touches the panel. Use it for "somebody is in the room", not for "somebody
walks up to the panel".

A beacon that changes its address (most phones, many tags) can be listed
only by its beacon id. A phone without a beacon app has no id and cannot be
listed.

### Light sensor

On the Cheap Yellow Display, **Light sensor** (`sensor`, diagnostic) is the
raw 12-bit ADC value (0 to 4095) of the light-dependent resistor on GPIO 34,
averaged over 8 samples and published every **Publish interval**. It is not
lux. According to the board's published examples, the value is low in bright
light and high in the dark. This was not verified on a board.

## What each board can do

| Function | ArduiTouch 2.4" | ArduiTouch 2.8" | Lanbon L8 | Cheap Yellow Display |
| --- | --- | --- | --- | --- |
| Messages | yes | yes | yes | yes |
| Sound with a message | yes (piezo) | yes (piezo) | no (no buzzer) | with a speaker on the connector |
| Activity (touch) | yes | yes | yes | yes |
| Wake display | yes | yes | yes | yes |
| Known BLE beacons | yes | yes | yes | yes |
| Ambient light | no sensor | no sensor | no sensor | LDR, raw value |
| Proximity or motion sensor | none | none | none | none |

No board has a proximity, motion or radar sensor. The display cannot wake
before a touch from anything on the board itself. Use a BLE beacon or a
motion sensor of Home Assistant with **Wake display** for that.

Tested on the ArduiTouch 2.4" (`arduitouch_ha`) and in the simulator
(`linux_ha`). The other three boards are built, not run.

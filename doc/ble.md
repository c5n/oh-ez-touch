# Bluetooth LE beacons

Off by default. With **Scan for BLE beacons** turned on, the panel listens
for BLE advertisements and publishes what it hears to the MQTT broker, under
a `ble/` subtree. The panel is a receiver only. It advertises nothing,
connects to nothing and cannot pair.

Turning the scanner on needs a restart. The Bluetooth controller claims tens
of kilobytes of RAM at startup. Stopping it does not give the RAM back. A
panel that is not scanning must never have started the controller.

## Topics

The topics sit under the MQTT prefix. With the defaults they read
`oheztouch/oheztouch-new/ble/...`. The key is the advertiser's hardware
address, lower case hex, no separators.

| Topic | Published | Value |
| --- | --- | --- |
| `count` | every window | How many advertisers are currently published |
| `dropped` | every window | Reports lost to a full queue since boot. Normally 0. |
| `<addr>/type` | on discovery | `iBeacon`, `Eddystone-UID`, `Eddystone-URL` or `device` |
| `<addr>/id` | on discovery | The beacon's own identity, or empty for a device that has none |
| `<addr>/name` | on discovery | The advertised name, when there is one |
| `<addr>/addrtype` | on discovery | `public` or `random`. A random address is rotated, and cannot be tracked. |
| `<addr>/uuids` | on discovery | The service UUIDs the device advertises, comma-separated hex. What a device *is* tends to live here. |
| `<addr>/manufacturer` | on discovery | Manufacturer data as hex (company first), when the device sends any that is not an iBeacon |
| `<addr>/service` | on discovery | Service data as hex (UUID first), when the device sends any that is not Eddystone |
| `<addr>/power` | on discovery | dBm: the power at one metre a beacon declares, or a plain device's transmit power |
| `<addr>/rssi` | every window | dBm, averaged over the window |
| `<addr>/distance` | every window | Metres, estimated. Beacons only. See below. Without a calibrated power the topic is cleared once, not in every window. |
| `<addr>/battery` | every window | mV, Eddystone-TLM only |
| `<addr>/temperature` | every window | Degrees Celsius, Eddystone-TLM only |

The "on discovery" rows are published once and again only when they change.
The identity of an advertiser is not telemetry.

Three formats are recognized:

- **iBeacon**: the identity is the proximity UUID, the major and the minor.
- **Eddystone-UID**: a namespace and an instance.
- **Eddystone-URL**.

**Eddystone-TLM** is not an identity but telemetry. Beacons interleave it
between their identity frames. Its battery and temperature are merged onto
the entry the identity frames built.

Anything else in range (a phone, a watch, a thermostat) is a `device`. It is
published with its advertised name, transmit power, service UUIDs and
manufacturer data, and only when **Publish non-beacon devices** is on.

The panel tracks at most 16 advertisers at a time. When the table is full, a
new advertiser takes the place of the weakest entry only if it ranks higher:
a beacon ranks above a device, and between two of the same kind the stronger
signal wins. The **Ignore weaker than** setting is the better way to keep the
table to the room.

## Active scan

Off by default. With it off, the panel listens passively: it hears the
advertise packet and nothing else, and most devices put everything interesting
— the name, above all — in the *scan response*, which is only sent to a radio
that asks. A passive scan therefore tends to publish a stream of addresses and
RSSI values with no data attached to them.

With **Active scan (request scan responses)** on, the panel asks scannable
advertisers for their response, and the name and whatever else the response
carries is merged onto the entry the advertise packet built. The ask costs a
little transmit airtime per scannable advertiser per window, which the
WiFi/Bluetooth coexistence arbiter takes out of the openHAB traffic's share —
hence off by default. The setting is live: it is read at the start of each
scan window, so a change takes effect on the next one.

Real iBeacon and Eddystone hardware carries its frames in the advertise packet
itself, precisely so that passive-only receivers can read it: beacons do not
need the setting. Phones, watches and software beacons usually do.

When an advertiser has not been heard for **Forget after** seconds, all of
its topics are cleared with a zero-length retained publish. That is how a
retained message is removed. Without this, a beacon carried out of the
building would stay in the broker at its last RSSI forever.

## Two things to know before wiring it up

**The address is the key, and the identity is a value.** This is the other
way round from how it is usually drawn. It has to be this way. An iBeacon's
UUID is shared on purpose: a shop's hundred tags carry one UUID and differ
only in the minor. The UUID is not unique. The address always is. A beacon
that randomizes its address (most phones and many tags do, for privacy) comes
and goes under a new key every few minutes. A beacon meant to be tracked
advertises a stable address.

**The distance is an estimate and reads short.** It is the log-distance path
loss model with the exponent at 2.0, which is free space. Indoors the
exponent is nearer 3. Walls and furniture make the estimate optimistic. The
value is published because "about two metres or about twenty" is useful and a
raw RSSI is not. Do not read it more precisely than that. Distance is
published *only* for beacons. Only a beacon states a power calibrated at a
known distance. A plain device's transmit power says how loudly its radio
speaks, not how loud it is a metre away.

## What it costs

Bluetooth is NimBLE in observer role, with the roles trimmed. It costs about
185 KB of flash. The WiFi library's hot paths are moved out of IRAM to make
room for the controller. Without that, IRAM would be 98.4 % full. The
controller's RAM is claimed at startup, and only when the setting is on.

The connection plumbing is trimmed to what an observer uses: the build sizes
NimBLE for a device that connects — MSYS pools, transport ACL buffers,
controller RAM for three connections — and this panel never does, so those
are cut to their minimums (two blocks, one connection slot) in
`sdkconfig.defaults.esp32`, worth about 17 KB of statically reserved RAM.
The central role stays compiled: removing it pulls a symbol the link still
references, and the role costs nothing at runtime.

The radio is shared with WiFi. Software coexistence interleaves them. Neither
stops working, but a scan takes airtime from the openHAB traffic and the web
interface while it runs. That is why the scan is a window every thirty
seconds, not a continuous scan. A beacon advertises several times a second.
Five seconds is many reports from everything in range.

Two exceptions shape the duty cycle further, and both are about the heap an
open window holds. The first window of a boot is delayed fifteen seconds,
because the boot's page load decodes every icon on the first page at once and
a scan window opening underneath it takes the heap the decodes need. And
while somebody is using the panel, no window starts and an open one stops
early — interaction is when the panel decodes icons, an open window is when
the radio holds the most heap, and somebody touching the panel has already
answered the question the scanner exists for. What a shortened window heard
is averaged and published like any other.

## Presence of known beacons

In a Home Assistant build, the setting **Presence beacons** turns the scanner
into a presence sensor: `ble/near` is `ON` while a listed beacon is near, and
it can wake the display. See
[Known BLE beacons](notify-presence.md#known-ble-beacons).

## ESPresense output

Off by default. With **Publish ESPresense topics** on, the panel also
publishes each iBeacon and Eddystone-UID in the format of the
[ESPresense](https://espresense.com) project, next to its own `ble/` topics.
A solver that reads that format can then place a beacon from the readings of
several panels. ESPresense-companion is one: it trilaterates on a floor plan
and reports the room to Home Assistant.

| Topic | Published | Value |
| --- | --- | --- |
| `espresense/devices/<id>/<hostname>` | every window, not retained | JSON: `id`, `mac`, `name` (when there is one), `rssi@1m`, `rssi`, `raw`, `distance` |
| `espresense/rooms/<hostname>/status` | once per MQTT session, retained | `online` |

The topics are outside the MQTT prefix, because the ESPresense project fixes
them. The node is the panel's host name.

`<id>` is spelled as the ESPresense firmware spells it:
`iBeacon:<uuid>-<major>-<minor>` and `eddy:<namespace>-<instance>`. A
solver therefore sees one device whether a panel or an ESPresense node heard
it. Eddystone-URL and plain devices get no id and are not published in this
format: a URL is not an identity, and most plain devices rotate their address.

`rssi` is the mean over the window, as in the `rssi` topic. `distance` (and
`raw`, the same number) uses a path loss exponent of 2.7, the default of
ESPresense, and not the 2.0 of the panel's own `distance` topic: a solver
needs a distance meant for indoors.

Two differences from an ESPresense node:

- One report per window (every 30 s by default), not a filtered stream. Raise
  the timeouts of the solver above the scan interval (ESPresense-companion:
  `timeout` above 30).
- The status topic has no last will, because the panel's one will is its own
  `status` topic. A panel that is switched off stays `online` there; the
  solver times its devices out instead.

The panel does not read the ESPresense settings topics
(`espresense/rooms/<node>/<setting>/set`).

## On the panel

The last page of **Settings > Info > Systeminfo**, `Beacons`, lists what the
scanner hears:

```
Scan:      3 in range
iBeacon    -67 dBm   2.5 m  f7826da6 1000/42
Eddy UID   -79 dBm   7.1 m  000000000001
Device     -55 dBm          5c:31:7b:aa:bb:cc
```

The columns are the kind, the average signal of the last scan window, the
distance if the beacon is calibrated, and a label. The label is the
advertised name. A beacon without a name shows the part of its identity that
tells two beacons apart: for an iBeacon the first eight digits of the UUID
with major and minor, for an Eddystone-UID the instance, for an
Eddystone-URL the URL. A plain device without a name shows its address.

The page has room for seven advertisers. Beacons come before plain devices,
and a stronger signal before a weaker one. The first line says how many are
in range in total. Plain devices are listed here even when **Publish
non-beacon devices** is off. That setting only decides what goes to the broker.

The page updates itself. It checks the list once per second and redraws
when an advertiser has come or gone or a value has changed. The values
change at the end of a scan window. An advertiser appears after the first
scan window that heard it has ended. The first window starts 15 seconds
after startup. When **Scan for BLE beacons** is off, the page shows
`Scan: off`.

## Testing without hardware

The simulator can serve the compiled-in advertisement fixtures — an iBeacon,
an Eddystone-UID and its TLM frame, and a plain device whose name arrives as
a scan response, so that the active scan setting makes a visible difference.
See [Simulator](simulator.md#environment-overrides), `OHEZ_BLE_FIXTURE`.

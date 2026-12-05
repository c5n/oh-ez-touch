# The device manager (devmgr/)

A web-based management tool for a fleet of OhEzTouch panels: one Python
script, one page on localhost, nothing but Python 3 installed. It finds
devices, watches them, configures them one at a time or in batches, updates
their firmware with a progress display, and plays a panel's door chime when
the panel's position is the thing you have forgotten.

    python3 devmgr/devmgr.py            # then open http://localhost:8088

Devices are managed over the firmware's REST API, so they must run **0.91 or
later**. Older firmware has no API to manage; update it first, the way
tools/batchupdate.py always did it.

| Option          | Default | Meaning                                              |
| --------------- | ------- | ---------------------------------------------------- |
| `--port`        | 8088    | Where the manager's page is served                   |
| `--device-port` | 80      | Where devices serve their API. The Linux simulator uses 8780, which is why this option exists. |
| `--host`        | 127.0.0.1 | Address to listen on. `0.0.0.0` serves the whole network; the manager has no login, so only do that on a trusted LAN |
| `--read-only`   | off     | Never change a device: config saves, firmware updates, uploads, restarts, chimes, comments and deletes answer 403. Scan, refresh, settings and the fleet log still work. |

## What it knows, and where it keeps it

Everything the manager persists lives in `devmgr/data/devmgr.json` (kept out
of the repository by .gitignore, because it contains your real addresses):

* **Settings** -- the subnet to scan, the refresh interval (10 s default,
  5/10/30/60 s in the settings panel), whether the regular refresh runs at
  all (off by default; scanning and the manual refresh work regardless), and
  the log level.
* **Devices** -- every device ever found, keyed by its **MAC**, the one
  property DHCP cannot change. A device that answers a refresh is online and
  its address, hostname, version, signal strength and uptime are re-learnt;
  one that does not is shown greyed-out with its last-seen time, and stays
  in the list until you remove it. Vanished must not mean forgotten.

## The page

* **Scan** -- probes every address of the configured subnet with one
  `GET /api/status` each, in parallel, two seconds of patience per answer.
  A scan runs in the background; the progress bar is live. Devices that
  answer are merged into the list by MAC, so a re-scan updates rather than
  duplicates.
* **Refresh** -- the scheduler re-reads every known device's status at the
  configured interval. Transitions are what matter: "went offline" and "is
  back" are logged, a device that is simply still there is not.
* **Configure** (per device, gear button) -- reads the device's own
  `GET /api/config`, which carries every setting with label, kind, current
  value and range or options (a `color` setting gets the browser's colour
  picker), grouped into the same tabs the touch screen
  uses (Device, Time, Theme, Audio, openHAB, MQTT, Sensors). Only the fields
  you actually change are sent; the Save button stays grey until there is
  something to send. Secret fields (the MQTT password) arrive masked as
  `***` and are only re-sent if you type a new value.
* **Bulk edit** (select devices, then "Bulk edit") -- the same form, with a
  checkbox per field opting it into the change. The changed fields are sent
  to every selected device in parallel, and the result is reported per
  device.
* **Firmware update** -- per device or for a selection. The image is either
  picked automatically per target (newest `release/X.Y/oh-ez-touch-X.Y-
  <target>.bin`, falling back to the build tree) or uploaded as a `.bin`,
  which then goes to every selected device. Each update is checked, streamed
  with a live percent, and -- the part that matters -- **verified** after
  the reboot: the device must answer `/api/status` with the expected version
  and target. A 200 from the upload alone proves nothing; the old firmware
  answers 200 even when the flash failed.
* **Chime** (bell button) -- plays the device's door chime *forced*, past a
  muted beeper, because the panel you are looking for is exactly the one
  whose settings you do not know. The mute setting itself is not touched;
  the chime after yours is quiet again.
* **Restart** -- per device or for a selection.
* **Comment and delete** -- the pencil attaches a note ("hallway, 2.8
  inch") that survives restarts; the cross removes a device from the list.
* **Console** -- the drawer at the bottom shows what the manager is doing in
  the background: scans, refreshes, every request to a device with its
  outcome, saves, update phases. Filterable by level and source, pausable,
  copyable for bug reports. While it is closed, a badge on the Console
  button counts warnings and errors you have not seen.

Deep links: `http://localhost:8088/#config=<mac>` opens a device's settings
dialog directly.

## The fleet log

`http://localhost:8088/fleet`, or the **Fleet log** button, shows the
history of every panel. It is for questions such as "which panel drops off,
when, and why?".

**Recording.** Set the MQTT broker with the ⚙ button on that page (host,
port, topic prefix, check interval). Then the manager records two things:

* Every message the panels publish under `<prefix>/#`: the system values,
  the last-will topic `<prefix>/+/status`, and also `ui/`, `config/`,
  sensors, BLE and relays (see [MQTT](mqtt.md)). All of it goes to the
  files. The page keeps the numeric system values as series and the changes
  of everything else. The panels push these, so recording costs them
  nothing.
* Every check interval (60 s by default), one `GET /api/status` and one ping
  per panel. A panel that still publishes but does not answer HTTP is
  visible only here.

Each record is one JSON line in `devmgr/data/history/YYYY-MM-DD.jsonl`. The
files are never rewritten or deleted, so they can be analysed later with any
tool. `devmgr/data/history/devices.json` lists every panel ever seen, with
its last address, board, firmware and access point. The page keeps the last
3 days in memory. An empty broker host stops the recording.

**The overview** shows all panels at once, in four views. A click on a
panel opens its detail view. `#ov=heap`, `#ov=wlan` or `#ov=perf` in the
address opens the page on that view.

* **Timeline:** one row per panel on one time axis. The bar is the MQTT
  status: green online, red offline. Orange and red marks over it are HTTP
  checks without an answer (orange: the ping still answers). Markers show
  restarts (red line), firmware changes (blue diamond), lost WLAN
  connections (yellow dot, the reason code in the tooltip) and roams.
* **Heap:** one small chart per panel, all on one scale: free heap and
  largest free block, with the 3 KB limit as a dashed line. The source is
  selectable. *HTTP /api/status* is the default: those values are taken
  outside any request. The MQTT `heapblock` value is taken during the
  publish and reads low.
* **WLAN:** RSSI per panel, with lost connections and roams as lines, and
  the access point as a band below.
* **Performance:** fps, render time or wait time per panel, on one scale.

**The table** has one row per panel, worst first:

* Status, with a word: `Offline`, `Silent` (no message for 5 minutes),
  `No HTTP`, `No ping`, `MQTT down`, `Low heap` (largest free block under
  3 KB), `Weak signal` (under −75 dBm), `Restarted` or `OK`.
* Uptime, restarts in the selected range, free heap, largest free block and
  its trend.
* RSSI, access point (numbered by BSSID, with the channel), WLAN connections
  lost since boot with the last reason code, and roams.
* MQTT offline events, the share of HTTP checks answered, and the time since
  the last message.

**The detail view** (click a row): RSSI, heap (free and largest block) and
uptime as charts, with restarts as dashed lines, plus bands for the MQTT
status, the HTTP and ping checks and the access point. One crosshair moves
over all charts and shows every value at that time. Below are the events
(restarts, offline, AP changes, lost connections with the reason name,
roams, firmware changes) and the last `/api/status` answer.

Run the manager as a service to record all the time, for example as a
systemd user unit:

```ini
[Unit]
Description=OhEzTouch device manager and fleet log

[Service]
ExecStart=/usr/bin/python3 /path/to/oh-ez-touch/devmgr/devmgr.py
Restart=on-failure

[Install]
WantedBy=default.target
```

## The manager's own API

The page is a client of a small JSON API, which scripts may use too:

| Route | Purpose |
| ----- | ------- |
| `GET /api/state` | Settings, devices, scan progress, update progress |
| `POST /api/settings` | Change subnet / interval / refresh / log level, and the fleet log's `mqtt_host`, `mqtt_port`, `mqtt_prefix`, `history_probe_s` (persisted) |
| `POST /api/scan` | Start a background scan: `{"subnet": "192.168.1.0/24"}` |
| `POST /api/refresh` | Refresh all devices now |
| `GET /api/log?since=N&level=L` | Console entries after cursor N |
| `POST /api/log/clear` | Clear the console |
| `GET /api/device/<mac>/config` | The device's settings schema and values (proxied) |
| `POST /api/device/<mac>/config` | Save changed fields to one device |
| `POST /api/devices/config` | Bulk save: `{"macs": [...], "fields": {...}}`, per-device results |
| `POST /api/device/<mac>/restart` | Restart a device |
| `POST /api/device/<mac>/chime` | Play the door chime, forced |
| `POST /api/device/<mac>/comment` | Set the note |
| `POST /api/device/<mac>/delete` | Remove from the list |
| `GET /api/update/images` | The images available per target |
| `POST /api/update/upload` | Store a `.bin` for the next run (raw body, `X-Filename` header) |
| `POST /api/update` | Start updates: `{"macs": [...], "image": "auto"}` or `{"image": "upload", "name": "x.bin"}` |
| `GET /api/fleet?hours=H` | The fleet log's table: per panel the last values and the counts over the last H hours |
| `GET /api/fleet/device?dev=<name>&hours=H` | One panel's series, changes, HTTP checks and restarts over the last H hours |
| `GET /api/fleet/overview?hours=H` | Every panel seen in the last H hours, for the overview: heap, RSSI and performance series (240 points each), status, firmware and access point changes, restarts, HTTP check runs, lost WLAN connections and roams |

## Rules worth knowing

* **Absent means untouched.** The device's `POST /api/config` applies only
  the fields it is given, and one rejected value rolls the whole request
  back -- nothing is persisted, on that device, for that request. This is
  deliberately unlike the device's web form (`/save`), where an unchecked
  checkbox is simply absent from the body and would read as "off".
* **Secrets are write-only.** `GET /api/config` masks them as `***`; sending
  the mask back is a no-op, sending a real value sets it.
* **Forced chimes are one-shot.** The force flag travels with the single
  queued sound and is gone with it; the panel's mute setting is never
  changed.
* **The console logs the manager, not the panels.** What a device says on
  its own serial line does not travel over HTTP; the console shows every
  request the manager makes and what came back, which is the part that is
  otherwise invisible.

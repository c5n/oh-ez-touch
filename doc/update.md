# Updating devices

Devices are updated over the air. `tools/batchupdate.py` updates one or more
devices. It needs nothing but Python 3.

An update changes neither the settings nor the WLAN credentials. OTA writes
only the inactive app partition. `config.json` on the SPIFFS partition and
the credentials in NVS are left alone.

A device updated from firmware older than 0.90 keeps its look and its sensor
settings:

- A `config.json` without a `ui` section gets the Classic theme.
- The BME280 settings are read from their old place under `openhab.sensors`.
- The AutoConnect WLAN credentials are migrated on first boot.

## The device list

The devices are named in a JSON list file. Each entry has the build target
its hardware needs. The target cannot be asked for remotely, and a fleet is
usually mixed. The target is the name of a build directory under `build/`.

Example `myOhEzTouchDevices.json` (see `tools/devices.example.json`):

```json
{
  "devices": [
    { "host": "oheztouch-01", "target": "arduitouch" },
    { "host": "oheztouch-02", "target": "arduitouch28", "comment": "hallway, 2.8 inch" },
    { "host": "192.168.1.50", "target": "lanbon" }
  ]
}
```

The old PlatformIO target names (`ArduiTouch`, `ArduiTouch28`, `Lanbon`) from
pre-0.90 list files are accepted as aliases.

A panel with the Home Assistant connector has a target of its own: the board
name with `_ha` appended (`arduitouch_ha`, `arduitouch28_ha`, `lanbon_ha`,
`cyd_ha`). Its firmware reports the target name with `-HA` appended, and the
update tool and the device manager refuse to put an image of the other
connector on it. See [Building](building.md#home-assistant-builds).

### Discovering devices

`tools/discover.py` scans a subnet for devices and prints what it finds as a
table. With `-o` the result is written in the list file format:

```bash
./tools/discover.py 192.168.1.0/24                      # just look
./tools/discover.py 192.168.1.0/24 -o myOhEzTouchDevices.json
```

Devices on 0.90 or later answer with their version and target. Their entries
come out complete. Devices on older firmware are recognized by their
AutoConnect pages, but they can tell neither version nor target over HTTP.
Their entries come out with `"target": null`. This is deliberate:
`batchupdate.py` refuses such a file until a person has filled in which board
each device is. The target decides which image the device gets. A pre-0.90
device does tell its configured hostname: the scanner reads it from the
device's openhab_settings page into the entry's `"comment"`.

The recorded `"version"` is used too. A device already running the expected
version is skipped. Re-scanning after a partial rollout yields a list that
updates only what is left.

## Usage

```
Usage:
    ./tools/batchupdate.py myOhEzTouchDevices.json [options]
    ./tools/batchupdate.py -t <target> <hostname1> <hostname2> ...

    -p, --parallel N    update N devices at once (default 1)
    -i, --interactive   ask before every device: yes, skip or abort
    --minimal           flash the board-independent recovery image instead
    --release X.Y       take images from release/X.Y (default: the latest)
    --timeout S         per-device reboot and verify wait (default 120)
    --retries N         upload attempts per device (default 1)
    --dry-run           validate the list, the images and reachability only
    -o, --retry-file F  where failed devices are written (default retry.json)
```

For each device the script:

1. Checks that the firmware image exists.
2. Checks that the device answers HTTP.
3. POSTs the image to `/update`.
4. Waits for the device to come back.
5. Reads its status page. The version and the target must match.

Step 5 is necessary because the pre-0.90 firmware answers HTTP 200 even when
the flash write failed. A successful POST proves nothing. Only a device back
up with the expected firmware counts as a success.

While the script runs, a terminal shows one live line per device in flight
(checking, uploading with a percentage, waiting for the reboot, verifying)
above a progress bar. Piped into a file, each state change is a plain line.

Failed devices are written to the retry file in the same JSON format. A re-run
is just `./tools/batchupdate.py retry.json`. The exit code is the number of
failed devices.

## Release builds

One command builds all hardware targets clean and collects the images,
version-labelled, under `release/<version>/`:

```bash
./tools/build_release.py
```

The build stays incremental and in place with `--dirty`. `-t` builds a
subset. Of the Home Assistant targets, a default run builds `arduitouch_ha`,
the one that has run on a panel. The others are built only when `-t` names
them (`-t lanbon_ha`).

The update tool takes images from the latest release by default. `--release
X.Y` pins an older one. A target missing from the release falls back to its
build directory under `build/`. The source of every image is printed before
anything is flashed.

The release directory also gets a file `GIT` with the commit the release was
built from. `--announce` tells the panels about the release after a complete
build. See [Updates from Home Assistant](#updates-from-home-assistant).

## Rollout procedure

1. Check that everything is reachable and every image is built. Flash
   nothing:

   ```bash
   ./tools/batchupdate.py --dry-run myOhEzTouchDevices.json
   ```

2. Update one device per target type first:

   ```bash
   ./tools/batchupdate.py -t <target> <hostname1> <hostname2> ...
   ```

3. Update the rest in parallel:

   ```bash
   ./tools/batchupdate.py -p 4 myOhEzTouchDevices.json
   ```

An alternative is the interactive mode. Each device asks before anything is
sent: yes updates it, skip leaves it for the retry file, abort stops the run.

```bash
./tools/batchupdate.py -i myOhEzTouchDevices.json
```

## Updates from Home Assistant

A panel with a Home Assistant build and **Publish discovery and updates**
on has a firmware `update` entity in Home Assistant (see
[Home Assistant discovery](mqtt.md#home-assistant-discovery)). It offers a
release when a release step has announced one on MQTT. **Install** makes
the panel fetch the image over HTTP and install it. No PC pushes anything to
the panel.

### Announcing a release

1. Build the release:

   ```bash
   ./tools/build_release.py
   ```

2. Serve the release directory over plain HTTP, from a host the panels
   reach. The panel has no certificate store, so `https://` is refused:

   ```bash
   python3 -m http.server -d release/0.97 8000
   ```

3. Announce it on the broker the panels use:

   ```bash
   ./tools/release_announce.py --broker mqtt.local --url-base http://host:8000
   ```

Steps 1 and 3 in one: `./tools/build_release.py --announce mqtt.local
--url-base http://host:8000`.

`release_announce.py` publishes one retained message per OTA image of the
release, on `<base topic>/release/<target>/latest`: the version, the commit
from `GIT`, the target, the URL, the SHA-256 and the size. `--broker` takes
`host:port`; `--user`, `--password` and `--topic` match the panels' broker
settings. `-t` announces a subset, `--release X.Y` an older release.
`--withdraw` clears the announcements: the entities show "up to date" again.
`--image` with `--target-name`, `--version` and `--url` announces a single
image outside a release directory, for example a test build.

The release directory must stay served until the panels have updated. Each
panel downloads its image when somebody presses **Install**, not when the
release is announced.

### What the panel checks

The panel listens to the announcement of its own target only. It starts the
download only when its heap has at least 28 KB free with a free block of at
least 8 KB. The download needs some 20 KB while it runs (see the figures
below); an allocation that fails half way fails in the display or the
network, not in the download. Otherwise the install is refused with *too
little free memory* as the release summary.

It installs the image only when all of these are true:

- The announcement names the panel's own target.
- The announced release is newer than the running firmware (see
  [The firmware update entity](mqtt.md#the-firmware-update-entity)).
- The download has the announced size and SHA-256.
- The image header is for the panel's chip and the application is
  `oh-ez-touch`.
- The image contains the target marker of the panel's own target. Every
  image carries exactly one, with the target name the firmware reports. An
  image for another board, or for the other connector, has another one. So
  an install from Home Assistant never changes the board or the connector.
- ESP-IDF's own image validation accepts it.

If a check fails, the panel aborts the write, keeps running the old firmware
and shows the reason as the entity's release summary.

An image built before this feature has no target marker. Install it with
`batchupdate.py` or over a serial port instead.

The web upload (`/update`) answers 503 while an install from Home Assistant
runs, and until the panel has restarted after one: both would write the same
partition.

### A firmware that keeps crashing

There is no ESP-IDF rollback. It lives in the bootloader
(`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`), and an update over the air never
replaces the bootloader: the panels in the field would need a serial flash
first. The application has a guard of its own instead
(`main/ota/ota_guard.cpp`):

- Before it restarts into a firmware installed from Home Assistant, the panel
  records in NVS which app partition it ran from.
- Each boot after a crash (panic or watchdog) of the new firmware is counted.
  After the third, before the new firmware has run for 120 seconds, the panel
  boots the recorded partition again: the firmware it had before.
- After 120 seconds without a crash, the new firmware is kept and the record
  is erased.

The guard does not help when the new firmware crashes before the NVS store
comes up (the first lines of `ohez_setup()`), or when it runs without
crashing but does not work (no WLAN, no MQTT). An image that the bootloader
refuses is not booted at all: the bootloader falls back by itself. A power
cycle is not counted. The web upload does not arm the guard: it is the way to
repair a panel. So update one panel per target first, as in
[Rollout procedure](#rollout-procedure), also from Home Assistant.

### Memory of the download

After each install the panel publishes what the download left over:
`update/stack_free`, `update/heap_min` and `update/block_min`
(see [MQTT](mqtt.md#the-firmware-update-entity)). Measured on an ArduiTouch
2.4" (Home Assistant build, BLE scan on) on 2026-11-28, 1.83 MB in 41 s:
3168 bytes of the 6144 byte stack unused, at least 22416 bytes heap free and
a largest free block of 19456 bytes in the task's samples. `system/heap`
fell from 40748 bytes before the download to 20884 bytes at its start.

The install command is as unauthenticated as `/update` and the rest of the
MQTT interface. Anybody who can publish on the broker can announce a release.
The SHA-256 then only proves that the download is the announced file. Use
both on trusted networks only.

## The minimal recovery firmware

A fifth build, `minimal`, is the OTA rescue path. It is not a panel. It has
no display, no touch, no openHAB, no MQTT, no sensors and no sound. It has
only WLAN (the stored credentials, or the setup access point), a small status
page and the `/update` upload.

It drives nothing board-specific. **One image fits every board.** At roughly
40 % of the full image's size, it is the fast way onto a device whose old
firmware writes an upload to flash a byte at a time. From there, the full
image goes up at the fixed firmware's speed.

Build it like a hardware target:

```bash
idf.py -B build/minimal -DSDKCONFIG=build/minimal/sdkconfig \
       -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.defaults.esp32;sdkconfig.defaults.minimal" \
       set-target esp32
idf.py -B build/minimal build
```

`tools/build_release.py` builds it alongside the hardware targets.
`tools/batchupdate.py --minimal` flashes it to every selected device.
Verification expects the recovery build's own target name (`Minimal`). A
device that comes back on its old firmware still fails the run.

The typical rescue procedure:

1. Flash the recovery image with `--minimal`.
2. Run again without `--minimal` for the full image.

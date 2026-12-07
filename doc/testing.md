# Testing

## Host unit tests

The unit tests are an ESP-IDF project of their own, on the same `linux`
target as the simulator:

```bash
cd test/host
idf.py --preview set-target linux
idf.py build && ./build/oh-ez-touch-host-test.elf
```

The binary exits with the number of failures. It can be used in a script.

With AddressSanitizer, in a build directory of its own:

```bash
cd test/host
idf.py -B build_asan -DOHEZ_HOST_ASAN=ON --preview set-target linux
idf.py -B build_asan build
ASAN_OPTIONS=detect_leaks=0 ./build_asan/oh-ez-touch-host-test.elf
```

`detect_leaks=0`: the config tests create a `Config` per test and never
destroy it, and LeakSanitizer reports its mutex.

Every file linked out of `main/` into the tests touches neither LVGL nor the
network. This is deliberate. The beacon parsers get raw advertisement bytes
from the port layer (`main/port/port_ble.h`), and the multipart scanner is a
sink, so both can be tested on the host.

### Test suites

- **test_item_setters**: the string setters of `Item`. They copy labels,
  states, patterns and mappings of unknown length from the sitemap JSON. The
  copies must truncate cleanly. A canary after the object catches one that
  does not.
- **test_ui_theme**: the theme name lookups in `main/ui/ui_theme.hpp`. The
  fallback must hold for a typo, an empty string and NULL. It also holds for
  `Default`, the old name of the Material theme. A `config.json` written by
  an older firmware keeps its look through this fallback.
- **test_config_fields**: the settings table in `main/config/config_fields.cpp`.
  No two rows share a name. A name is usable as a POST argument and as an
  MQTT topic segment. Every tab has rows. The restart flags are correct. No
  two rows claim the same storage place. Every default is inside its own
  range. Colours parse from exactly six hex digits and nothing looser.
- **test_config_file**: `config.json` itself. The shipped defaults, a value
  per section surviving save and load, a corrupt file, a file with missing
  sections, colours read as `#rrggbb` or as a number, and the validation. The suite makes its own directory under
  `$TMPDIR`. It cannot touch the config of a running simulator.
- **test_multipart**: the firmware upload's body scanner in `main/web/multipart.c`.
  This is the one path that can leave a panel unbootable. It parses bytes
  somebody else chose, with no authentication in front of it. The suite found
  a buffer overrun on the first run: nothing checked the length of the
  multipart boundary.
- **test_ble_beacon**: the advertisement parsers in `main/ble/ble_beacon.cpp`.
  The iBeacon and Eddystone layouts come from devices nobody here wrote.
  Malformed input is the normal case. The suite walks a valid advertisement
  truncated at every possible length. It found two bugs in its own fixtures
  and one in the URL character ranges on the first run. It also checks the
  ESPresense output: the id spelling, the JSON of a report, the escaping of a
  name and the refusal of a buffer that is too small. The label of the
  Systeminfo page is checked for each kind, with and without a name.
- **test_testif_parse**: the request tokenizer in `main/testif/testif_parse.c`.
  It reads datagrams composed outside the process. The cases that matter are
  the ones a hand-typed `nc -u` line produces: a trailing newline, a doubled
  space, an unclosed quote, a lone `@`, and the two token limits.
- **test_touch_cal**: the touchscreen calibration in `main/port/touch_cal.c`.
  The map is swept over the whole 12-bit input space against a second copy of
  the expression `port_indev.c` carried before it was extracted, in both
  orientations with the flip both ways: the two have to agree everywhere, which
  is what makes the extraction provably a move. The solve is checked by round
  trip -- a panel is invented, its map is run backwards to produce the readings
  four corner presses would give, and what comes out has to put every pixel
  back within one of itself. Then every refusal: four identical readings, a
  mirrored panel, two presses at one end that disagree, a short set, and the
  widest term the arithmetic can produce. This is the one file here whose bugs
  cannot be found by running the thing, because a calibration wrong enough to
  notice has already taken away the pointer needed to correct it.
- **test_backlight_control**: the dim state machine in
  `main/control/backlight_control.cpp`, against a clock the test moves by
  hand. The plain dim is unchanged. Equal levels do not swallow the waking tap.
  Each phase of the transition through black arrives on time, with the dim
  flag changing only in the dark. A tap during the fade-out turns it back
  without a swap. A brightness setting changed mid-transition does not cut in.
- **test_beeper_mixer**: the arithmetic in `main/control/beeper_mixer.c`.
  Envelope curves and edges, sweeps in both directions, and how a frame
  divides itself between voices. Two assertions are load-bearing: a frame is
  a pure function of its arguments, and the shipped defaults come out at 63
  counts of duty (the loudness every beep of this firmware has ever had).
- **test_beeper_seq**: the default engine's arithmetic. The same sweeps, a
  glide that must stay monotone, an LFO that must not overflow, a tremolo
  that must not pass the envelope's peak, and a zero-length note that must be
  stepped over.
- **test_ui_beep_chimes** and **test_ui_beep_tunes**: the sound tables, one
  suite per engine. Three families times eighteen sounds. The suites check
  that no sound is missing, that frequencies stay in the band a small piezo
  is loud in, and that no sound outstays the gesture it answers. Both suites
  run even though a panel ships one engine: the unselected engine is the one
  nobody would notice going stale.

- **test_event_parse**: the event stream's reader in
  `main/openhab/openhab_event_parse.cpp`. The line splitter gets `data:` lines
  split across reads, CRLF endings and a line too long to keep. The event
  parser gets what openHAB 5 sends on `/rest/events`: a state change, a
  group's change (named by the group), a quantity with `°` both raw and
  `\u`-escaped, `NULL` and `UNDEF`, the openHAB 2 `smarthome/` root, the
  keepalive, events that are not state changes, malformed input and an
  over-long value.
- **test_json_squeeze**: the filter in `main/openhab/json_squeeze.c` that cuts
  every JSON string longer than 512 bytes short. An Image item's state is a
  picture in base64, and openHAB puts it into the sitemap page and into every
  event for the widget. The suite feeds a page carrying a 60 KB state in reads
  of 1 byte to 100 KB and parses what comes out. It also cuts at every
  position around an escape sequence and a UTF-8 character, and checks that a
  newline starts a fresh line of an event stream.
- **test_image_decode**: the picture decoders in `main/openhab/`:
  `image_decode.c` over TJpgDec for baseline JPEG, `image_jpeg_prog.c` for
  progressive JPEG and `image_png.c` for PNG. The fixtures in
  `test/host/fixtures/` are four flat quadrants (red, green, blue, white).
  Each one has to come out inside the box it was asked to fit, with one side
  of the box filled and each quadrant's colour in its place, from reads of
  any size. The baseline files are reduced by factors that are no whole
  number, and no pixel of the result may be left unwritten: every fixture
  into eight boxes. The size and TJpgDec's descale are checked for every
  size up to 4000x3000 in five boxes, and the arithmetic at the largest
  sides it is exact for. A JPEG with a longer side is refused. The progressive
  files have their DC scans interleaved, split into luma and chroma, one per
  component with chroma first, and with restart markers. Every PNG is also
  decoded by lodepng and averaged in the test, and the two results have to
  match pixel for pixel: RGB with a full 32 KB window, a 512 byte window,
  stored blocks, alpha, 16 bits, grey with alpha and a 2-bit palette. A
  checkerboard of single pixels has to come out mid-grey. An interlaced PNG is
  refused. Files cut at any length and files with one bit changed have to
  fail or decode without leaving anything allocated; the sanitizer build
  checks that they read nothing outside their buffers.
  `make_picture_fixtures.py` writes the progressive and PNG fixtures.
- **test_ds18b20**: the DS18B20 protocol in `main/peripherals/ds18b20.c`.
  The other end of the bus is the simulated one in
  `main/port/linux/port_onewire.c`: sensors that take part in a ROM search bit
  by bit and hand over a scratchpad. One sensor and four are found, each
  reads its own temperature from -55 to 125 °C, and a second search finds
  them in the same order. A bus with eight sensors gives the first four. A
  device of another family is left out. A scratchpad with a wrong checksum,
  the 85 °C of a sensor that has not measured yet and a sensor that was
  unplugged are no readings. The timing of the bit slots is the device
  port's and is not tested here.
- **test_ha_model**: the Home Assistant connector's parts without a socket,
  in `main/homeassistant/`. The WebSocket frame header of `ha_ws.c`: the
  three length forms, a fragmented frame, and the headers the client
  refuses. Of `ha_model.cpp`, against real answers of Home Assistant
  2026.11.1 in `test/host/fixtures/ha_dashboard.json` and `ha_states.json`:
  a masonry view, a sections subview, a glance card and a stack become tiles,
  the clock card becomes the clock items, and the home page links to the
  other views; sixteen entities become their tile types and panel states;
  changes as Home Assistant sends them (a light going off, a moving cover);
  and the panel's commands become `call_service` messages. The JSON pool of
  `ha_arena.hpp`: the newest block grows, shrinks and is freed in place, an
  older block shrinks in place also in a full pool, a view with 40 cards
  either loads or fails with `NoMemory` for every pool size up to 16 KB, and
  an oversized request fails. Reading the socket (`ha_json.hpp`): a failed
  parse leaves nothing in the pool that a later clear would follow; a card
  and an attribute nested deeper than ArduinoJson's limit are left out
  instead of failing the view or the change message; and the `views` of the
  result are found, not a `views` deeper in another member or in a string.
- **test_ha_view_stream**: a Lovelace view read one card at a time
  (`main/homeassistant/ha_view_stream.hpp`). The views of the fixture
  dashboard and a view full of conditions give the same page, and the same
  condition table, as the view built whole. A view of 500 cards takes the
  pool of one card. A card larger than the pool is reported and passed over,
  and the cards after it are read from the right place, for every pool size.
  The order of the keys: a path after the cards, and a section's visibility
  after its cards, which must show the page of the other order at the first
  load, with the states known and after a change. The walk is written by
  hand, so the suite cuts each text at every length; under AddressSanitizer
  that is the test that it never reads past the end.
- **test_ha_discovery**: Home Assistant MQTT discovery and the firmware
  update entity, in `main/mqtt/ha_discovery.cpp` and `main/ota/ota_check.c`.
  The configs parse back as JSON with the right keys, a quote in a base topic
  stays inside its string, and the longest config fits its buffer. The node
  id comes from the MAC, and from the hostname only without a usable MAC. A
  release announcement is parsed, and one without a SHA-256, with an
  `https://` URL, a blank or CR LF in the URL, or without a version number is
  refused; a commit shorter than seven hex digits is left out. A release is newer, the same or older
  by version and commit. The update state carries `null` for no progress and
  leaves out a release URL that Home Assistant would reject. The target
  marker is found across every split of a download and across the head and
  the first chunk, and one target's marker
  is not found in another's (`ArduiTouch` against `ArduiTouch-HA`). An image
  head for another chip, another project or no application description is
  refused. The event, presence and clear configs carry their type list,
  device class and payload.
- **test_ha_notify**: messages from Home Assistant and the beacon presence,
  in `main/mqtt/ha_notify.cpp` and `main/ble/ble_presence.c`. Plain text and
  JSON payloads with every member and its other spellings; priorities,
  durations and clears; broken JSON, JSON without a text and JSON nested too
  deep are refused. Every field is cut at its limit and at a UTF-8 character
  boundary, invalid UTF-8 bytes and control characters are replaced, and
  every prefix and every single-byte change of a valid payload parses
  without an overrun. The queue orders by priority and age, replaces by id,
  never holds more than three messages under a storm of a hundred, drops a
  new message of a lower priority than all queued ones, and expires
  messages on time. A beacon list matches an address with or without
  colons, an identity and an identity prefix up to a field; the near state
  holds for its time and then ends.

## The visualizer's converter

The MQTT visualizer's SweetHome3D converter (`mqttviz/sh3d.py`) has
tests of its own, standard library only:

    python3 mqttviz/test_sh3d.py

They build `.sh3d` files in memory and check levels, units and axes,
sloped and round walls, rooms and openings, and the refusals: not a
zip, an old file without `Home.xml`, broken XML, an empty home. The page
itself is checked by eye: `mqttviz/demo/` runs it with a made-up fleet
(see [Trying it without panels](mqttviz.md#trying-it-without-panels)).

## Testing against a real openHAB

The simulator's compiled-in fixtures draw a screen without a server. They
cannot say what openHAB really sends. `test/openhab/` holds sitemaps and
items for a real server:

- One page with six widget types.
- One page with the shapes the first page has no example of.
- A five-level navigation tree that reaches every fixed limit of the panel.

`test/openhab/seed-states.sh` gives them all a value worth looking at.

See [doc/openhab-fixtures.md](openhab-fixtures.md) for installation, the wire
format notes, and the places where the panel and the server still disagree.

## The control interface

The simulator listens on 127.0.0.1:8781 for commands, and a bench device
offers the same channel on the network when it is built with
`CONFIG_OHEZ_TESTIF` (the `arduitouch_jtag` defaults do; every other target
leaves it off). `tools/ohez_ctl.py` is the client for both. It can tap tiles
by label, read the screen as JSON, ask for the heap's shape and pull
screenshots -- the last of those on the simulator only. See
[Simulator](simulator.md#driving-it-from-a-script) and the full reference in
[doc/test-interface.md](test-interface.md).

# System architecture

OhEzTouch is an ESP32 firmware built with ESP-IDF. The same source code also
builds a desktop simulator for Linux. This document gives an overview of the
layers, the main tasks and the performance limits.

## Layers

```
+---------------------------------------------------+
| UI (LVGL)          pages, item screens, settings  |
+---------------------------------------------------+
| Application        openHAB client, MQTT, BLE,     |
|                    sensors, web interface         |
+---------------------------------------------------+
| Control            dimming policy, beeper queue   |
+---------------------------------------------------+
| Port layer         one implementation per target  |
| (main/port/)       esp32 | linux                  |
+---------------------------------------------------+
| Hardware           display, touch, backlight,     |
|                    beeper, relays, LEDs, radios   |
+---------------------------------------------------+
```

Everything above `main/port/` is shared between the targets. The port layer
is the whole of what differs between a panel and a desktop. If a change needs
an `#if` on the target outside that directory, it probably wants a new port
instead.

## Source layout

```
main/                 main.cpp -- the entry point
main/config/          the settings, and the one field table that both the
                      panel's settings screen and the web form walk; the
                      PINs' arithmetic and their store
main/ui/              the LVGL user interface: the openHAB page, the settings
                      screen, the styles, themes and motion
main/ui/frames/       one per theme family: the chrome it draws around the
                      tiles, and where it lets them sit
main/ui/items/        one per openHAB item type: the screen its tile opens
main/connector/       the boundary between the panel and its server: one
                      header, implemented by the connector the build has
main/model/           the page model both connectors fill: Item and Sitemap
main/openhab/         the openHAB connector: the task every request waits on,
                      the sitemap parser it feeds, and the caches of which
                      servers are on the network and which sitemaps they
                      offer
main/homeassistant/   the Home Assistant connector: the WebSocket client,
                      the dashboard and entity model, the task
main/mqtt/            the MQTT client: what the panel tells a broker, and the
                      one way the broker can talk back
main/ble/             the BLE beacon scanner: the advertisement parsers, and
                      the table of what is in range
main/peripherals/     the sensors: the BME280, and the timer that decides when
                      the next reading is taken
main/web/             the web interface: one renderer, one transport per target
main/net/             WLAN credentials, the radio state machine, and the one
                      mDNS question this firmware asks
main/control/         policy on top of the port layer: when to dim, and the
                      queue that plays a chime
main/sim/             the simulator's offline fixtures
main/testif/          the simulator's control interface: the UDP command
                      socket, the synthetic pointer, and the screen dumps
main/port/            the platform boundary: one implementation directory per
                      target
components/           LVGL and ArduinoJson as submodules, lodepng and TJpgDec
                      vendored
test/host/            the unit tests, as an IDF project of their own
```

## The connector boundary

A build contains exactly one server connector, chosen by
`CONFIG_OHEZ_CONNECTOR` in `main/Kconfig.projbuild`: openHAB (`main/openhab/`)
or Home Assistant (`main/homeassistant/`). `main/CMakeLists.txt` compiles the
chosen directory and nothing of the other. A Home Assistant build reports its
target name with `-HA` appended, see [Building](building.md#home-assistant-builds).

`main/connector/connector.hpp` is the boundary, and it works like the port
layer: one header, and the active connector implements every function in it.
A function the connector does not provide is a link error. The UI
(`main/ui/openhab_ui.cpp`) and `main.cpp` reach the server only through it:

- requests for a page, an icon, a state, a picture, and commands, with the
  results on a queue (`connector_poll()`),
- the parse of a page result into the page model (`connector_page_parse()`),
- pushed changes (`connector_events_*()`),
- setup, the reset after a link change, and the loop for the work that runs
  while the station is offline.

A reference is an opaque string: for openHAB a URL, for Home Assistant what
its connector stores in an Item. The types that cross the boundary are in
`main/connector/connector_types.h`, so the parsers and the host tests can use
them without the Config and page model headers.

The page model (`main/model/page_model.hpp`: `Item`, `Sitemap`) is shared.
Four of its members are defined by the active connector: `Sitemap::parse()`,
`Item::stateUrl()`, `Item::iconUrl()` and `Item::name()`. The names are
openHAB's, because openHAB was the first server.

What only openHAB has is guarded with `CONFIG_OHEZ_CONNECTOR_OPENHAB` where it
is used: the server scan and the sitemap list in the settings screen and the
web form. The doorbell is behind the connector boundary
(`connector_bell_follow()`, `connector_bell_take_ring()`,
`connector_item_link()`); the UI only reads its settings from the active
connector's section. In a Home Assistant build the server's settings
section is a section of plain fields, and `config.json` has a
`homeassistant` section instead of `openhab`.

### The Home Assistant connector

`main/homeassistant/connector_ha.cpp` runs one task with one WebSocket
connection to `/api/websocket` (`ha_ws.c`, a small RFC 6455 client over
non-blocking sockets, for the reason `openhab_discover.cpp` gives). The UI's
requests and the task's results travel on queues, as with the openHAB client.

- **A page** is one view of the dashboard. `lovelace/config` sends the whole
  dashboard in one message; a dashboard of five views with 120 tiles was
  16.5 KB, more than the work buffer. So the task walks the `views` array
  while the message arrives, and the wanted view one card at a time
  (`ha_view_stream.hpp`): each card is deserialized through an ArduinoJson
  filter and becomes its tiles before the next one is read. Of every other
  view only the title and path are read. The page is built in the work
  buffer, the JSON pool behind it, and handed to the UI like an openHAB page
  body. The pool (`ha_arena.hpp`) holds one card at a time, so a view can
  have any number of cards; only a single card larger than the pool fails
  the page with `NoMemory`. The order of the keys is the dashboard's: a
  view's `path` can come after its cards, and a section's `visibility`
  after its cards, as the dashboard editor stores them. A view wanted by
  its path is therefore built until its path says it is another view, and a
  section that turns out to be hidden is taken back from the page.
- **States** come from `subscribe_entities` for the page's entities. Its
  first message (2.2 KB for six entities, a media player alone about 900
  bytes) decides the tile types; the page goes to the UI after it. Later
  messages are changes and become item events. Home Assistant puts the
  message `id` first in results and last in changes, so the id of an event is
  read from the parsed document, not from the first bytes.
- **Commands** become `call_service` messages; a state poll is answered from
  the task's copy of the states.
- **The doorbell** has a `subscribe_entities` of its own for the ring entity,
  kept for as long as one is set. Its first message is where the bell is,
  not a ring; `ha_bell_rings()` decides what a change is.
- **A picture** is the one request that does not go over the WebSocket: a
  `GET` of `/api/camera_proxy/` or `/api/image_proxy/` with the access token
  as the bearer token (`ha_http.c`, a new connection per picture). It is
  decoded while it arrives by `main/openhab/image_decode.c`, which is
  connector-neutral despite its directory.

`ha_model.cpp` holds what has no socket in it -- view to tiles, state to tile
type and panel state, command to service call, picture path, ring -- and the
host tests cover it
with real answers of Home Assistant 2026.11.1 (`test/host/fixtures/ha_*.json`).

## The settings table

Every setting is described once, in `main/config/config_fields.cpp`. The web
form, the panel's settings screen, the MQTT client and the config file all
walk that table. Each row carries the name, the label, the kind, the default,
the range or options, the storage place in `config.json` and a flag for
"read at boot only". This is why the three front ends cannot drift apart.

## PINs

The two PINs ([configuration](configuration.md#pins)) are three layers, split
so that the part a test can reach is the part that is arithmetic.

- `main/config/pin_code.c` decides what a PIN is (4 to 8 digits), hashes it
  with a salt, and counts wrong tries into a lockout on a clock the caller
  passes in. It includes nothing but libc, and `test_pin_code.cpp` covers it.
  The SHA-256 is its own: IDF 6.1 ships mbedtls 4, which no longer exports
  `mbedtls_sha256()`, and the PSA API that replaced it is not in the host
  build.
- `main/config/pin_store.c` keeps one salted hash per scope in NVS through
  `port_kv`, for the same reason the WLAN credentials are there: it survives
  `idf.py flash` and OTA. It also keeps the PINs out of everything the
  settings table feeds. It refuses a PIN equal to the other scope's.
- `main/ui/ui_pin.cpp` is the pad and the gate. `ui_pin_guard(scope, then,
  arg)` runs `then` at once when the scope has no PIN or is unlocked, and
  otherwise puts the pad on `lv_layer_top()` and runs it after a correct
  entry. Callers never ask whether a PIN is needed. A new protected thing is
  one call.

Two callers use the gate. The settings screen's `index_event()` sends the
**System** entry through `PIN_SCOPE_SYSTEM`; every System section is reachable
only from that menu, so this one check covers them all. The tile page's
`event_handler()` sends any tile whose item carries the tag `ohez-pin` through
`PIN_SCOPE_ITEM`, and the parser's JSON filter lets `item.tags` through for
it. A tap held at the pad is remembered by the item's two links as well as by
its slot. A page that changed underneath during the PIN entry drops the tap
instead of acting on whatever now fills the slot.

The programmatic entries do not go through the gate. These are the WLAN
portal's automatic open, `OHEZ_SETTINGS`, `OHEZ_ITEM`, and the control
interface's `settings` and `nav`.

`ui_pin_loop()` drops every unlock when the backlight dims or after a minute
without a touch. If the System scope was unlocked, it calls
`ui_settings_leave_protected()`, which saves the open System page and returns
to the settings menu. The web interface removes a PIN through
`ui_pin_request_clear()`: an atomic bit that the next loop iteration acts on,
because a web handler must not touch LVGL or race the LVGL task's reads of
the store.

## The openHAB client task

Generating the UI means asking openHAB for things: a sitemap page per
navigation level, an icon per tile, and an item state per tile whenever it
changes -- see "The event stream" below.

All requests wait on a task of their own
(`main/openhab/openhab_client.cpp`). The UI submits a URL and carries on
drawing. The answer arrives on a queue. `openhab_ui_loop()` takes one result
from the queue per iteration. A page appears as soon as its JSON parses.
Every tile shows its label, its state and a placeholder icon first. The
icons fill in over the next few frames. The clock keeps ticking and the touch
keeps responding, also while openHAB is unreachable.

The worker calls no `lv_*` function. It reads no `Item`, `Sitemap` or
`Config`. URLs go in and bytes come back. Every decision about what a body
means, and every LVGL call, stays on the task that owns the screen.
`main/openhab/openhab_connector.cpp` (the sitemap parser) and
`main/model/page_model.cpp` (the page model) have no idea that a network
exists. That is what lets the host tests cover the parser.

The parser names the keys it wants and the rest is dropped at the parser
rather than stored and stepped over. A page carries a good deal the panel has
no use for -- label sources, units, item categories, group members,
timestamps -- and storing it cost more than storing what is read: on the
six-widget demo page, 5892 bytes of document against 3136 with the filter,
188 allocations against 103. Item tags were in that list until the Item PIN;
they are read now, and on most items they are an empty array. It also means a future openHAB adding fields
costs the panel nothing. The price is that a key the parser reads has to be
named in the filter too; one that is not reads as null.

### The event stream

Item states are pushed, not polled. `main/openhab/openhab_events.cpp` keeps a
server-sent event stream open on a task and an `esp_http_client` handle of its
own: a stream never finishes, so on the worker it would hold up every page,
icon and command behind it. The UI offers what is on screen every half
second, the page and its items. An unchanged offer costs a comparison.

**The sitemap stream** comes first. Every connect POSTs
`/rest/sitemaps/events/subscribe` for a fresh subscription id. A kept id is
no good: once openHAB has let go of it, a GET on it is never answered. Then
the task opens `GET /rest/sitemaps/events/<id>?sitemap=<sm>&pageid=<page>`.
Each event is one widget of that page as openHAB would draw it now:
- the item's raw state
- the label with the formatted value in its `[...]`
- the label, value and icon colour the sitemap's rules chose
- the widget's visibility

Events are matched to tiles and clock rows by a hash of the `widgetId`. The
page JSON carries the same ids. A colour is absent, not empty, when no rule
applies, so absent means the theme's colour. What changes the layout
reloads the page:
- a tile's widget hidden
- a widget the page did not carry reporting itself visible
- `SITEMAP_CHANGED`
- a changed state description
- the stream coming back after having been up, so a missed change cannot stay
- a dropped event

A widget that still has no place after such a reload, such as a child of a
hidden Frame (it reports itself visible), is remembered until the next page,
so it reloads only once. A reload waits while an item control is open. A
change of page opens a new stream. A change of the items only, such as the
clock screen coming up, keeps the stream.

openHAB sends nothing on this stream, not even the status line, until it has
a first event. On a quiet page that is the keepalive, about once a minute. So
the task waits on the socket with `select()` in quarter-second slices, so a
page change is still noticed. The watchdog is 130 s.

**The item stream** is the fallback, for a server that refuses the subscribe
(404, 401). The task asks such a server again after five minutes, because
openHAB answers 404 to every request while it starts. The task keeps
`GET /rest/events?topics=*/items/<name>/statechanged,...` open, with the items
on screen, tiles and clock items, as the topic list. A changed list costs a
reconnect. Each event's `value` is the raw state that
`/rest/items/<name>/state` answers, so a pushed state takes the same path as
a polled one: `Item::applyState()`, the tile, the open item control, the
icon. Colours and visibility are as the page was loaded.

The parsing of both is `main/openhab/openhab_event_parse.cpp`, which has no
socket in it and is covered by the host tests. A sitemap event carries the
whole item with it and runs to 900 bytes, so the line buffer is 2 KB. A
longer line is dropped and reported. The one item whose events are always
longer is an Image item, whose state is the picture: every JSON string longer
than 512 bytes is cut short before the line is split
(`main/openhab/json_squeeze.c`), so a new snapshot is an ordinary event.

**The doorbell** has a stream of its own (`main/openhab/openhab_bell.cpp`),
because the bell is on no page: `GET /rest/events?topics=*/items/<ring>/statechanged`,
opened only while a ring item is configured.

Polling stays, as the fallback. While the stream is down -- openHAB
restarting, the link coming back, a server without the endpoint -- every tile
is polled every five seconds as before. While it is up, once a minute, and
five seconds after a tap changed it: a command that was dropped or refused
changes nothing on the server, so no event would put the tile back. Nothing
is replayed after a reconnect, so every connect, and every event dropped for
want of queue room or of heap to parse it, polls every tile once at once. On the item stream,
openHAB 3.4 and later send a keepalive every ten seconds, and thirty seconds
without a byte counts as a dead stream.

Two more requests share the worker:

- **The sitemap list.** `main/openhab/openhab_sitemaps.cpp` fetches the list
  of sitemaps a server offers. Both settings front ends show it beside the
  Sitemap field. One cache serves both.
- **Pictures.** An Image item's picture, for the picture screen
  (`main/ui/items/item_image.cpp`). It does not touch the 12 KB buffer and is
  never held whole: `GET <item>/state` with `Accept: image/*` brings the
  picture itself, TJpgDec (`main/openhab/image_decode.c`) pulls a baseline
  JPEG off the socket through a 512 byte buffer and a 3.6 KB work area,
  descales by 1/2 to 1/8 while decoding and picks the nearest pixel for the
  rest of the reduction, and the one allocation that grows is the result --
  at most half the screen each way, 29 KB in landscape. The screen asks for
  less when the largest free block is short of that. The file's tables up to
  its frame header are kept in a 1 KB block, because only that header says
  which decoder the file needs. A progressive JPEG goes to
  `image_jpeg_prog.c`, which reads the DC scans only and holds a few hundred
  bytes of tables. A PNG goes to `image_png.c`, which holds the inflate
  window as a ring of 1 KB segments (32 at most, allocated as the output
  reaches them), one row of the picture and a row of sums for the average it
  reduces by.
- **Server discovery.** `main/openhab/openhab_discover.cpp` sends one mDNS
  query (`main/net/mdns_query.c`) from its own UDP socket and reads the
  answers without blocking. One 44-byte datagram, sent twice, and a
  two-and-a-half-second window. There is no `espressif/mdns` component behind
  it. The whole feature costs about 4 KB of flash and runs on the host for
  the tests.

Requests are stamped with a generation. The generation is bumped whenever a
page is fetched. Icons and states for a page the user navigated away from are
dropped. Commands are exempt: a command the user asked for is still delivered
after they have moved on.

There is one worker and one queue, not a pool. A pool could deliver two taps
on the same item out of order. The connection to openHAB is held open between
requests. A page's six icons share one TCP handshake.

A page request goes to the front of the queue. The worker is one task and a
request in flight cannot be cancelled, so a page submitted behind a queue of
state polls waited for all of them. The polls it overtakes belong to the page
being left and are dropped unmade anyway.

The connection is dropped when the link changes. A TCP connection that spanned
a reassociation is dead, and the WLAN state machine is the only thing on the
panel that knows the link went away, so it says so (`openhab_http_reset()`).
Without that, the first request of every episode writes into the dead socket,
which succeeds, and then waits the full timeout for an answer that cannot come.

Bodies are read into one buffer, allocated once and sized for the largest
class: a 12 KB sitemap page. A page is filtered on its way in, so that an
Image item's state -- the picture, base64, in `state` and again in
`lastState` -- does not make the page 100 KB; see `json_squeeze.h`. A buffer allocated per page load needed 12 KB of
heap in one piece, and on a weak link the WiFi driver holds its transmit
buffers for as long as a frame is being retried -- so a page fetch asked for
the largest block the heap had at the moment it had least to give. The symptom
was a panel whose tiles kept updating while every sub page it navigated to
failed. An item state does not even need that: it rides inside the result, so a
poll costs no allocation at all.

### What a page load allocates

Nothing, is the answer the design aims at, and on the panel it is the answer
it gives. The buffer above is the whole of it, used twice over: the page's
body sits at its front, and the tail behind the body is the pool the JSON
document bumps its allocations out of (`JsonArenaAlloc` in
`main/openhab/openhab_connector.cpp`, handed to `Sitemap::parse()` as
scratch). No per-page body copy, no multi-kilobyte document pool on the heap
-- the two allocations a fragmented heap always stopped honouring first,
which is what "the back button cannot load the main page" was made of. The buffer
is the shared work buffer (`main/mem/work_buf.h`): the worker claims it
before a read and hands it over to the result, and a result whose payload
*is* the buffer (`payload_static`) keeps every other owner out until the UI
releases it. The UI releases every result it takes. The sitemap list rides the
buffer the same way, so the settings' list of sitemaps costs no 6 KB copy
either. A page that outgrows its tail
falls back to a heap-backed document with a log line -- the arena is the fast
path, not a second way to lose a page. Fleet pages measured through the
filter peak at 4.9 to 5.8 KB of pool, so a 12 KB body buffer holds body and
document for anything up to about six.

The icons a page wants are the other half of the same story. The built-in set
is indexed records LVGL reads without a decode (see
[icon-set](icon-set.md)); a fetched PNG is decoded on the UI task and, if the
server's icon set is larger than the panel's 32 px, halved to it before the
tile keeps it. The decoder is `main/icons/icon_png.c`, written for this heap.
lodepng decodes into two blocks the size of the picture: for a 64x64 RGBA
icon that is 16 KB of inflated scanlines and 16 KB of RGBA, each in one
piece, and on the ArduiTouch it measured 24.7 KB as the largest block and
47 KB at its peak. `icon_png.c` inflates into a chain of 2 KB segments
instead, undoes the row filters in them and downscales from them straight
into the 4 KB result. Deflate can refer back to any byte decoded so far (the
`trafficlight` icon that failed on a panel refers back 15 KB), so the chain
has to hold the whole picture. Its first segments are the unused tail of the
receive buffer: a server icon rides that buffer like a page, and the PNG of
two kilobytes leaves ten free behind it. The same icon then needs 10.3 KB of
heap, in blocks of 4 KB at most. The 4 KB result is then reduced to a
576-byte LVGL I4 image with the icon generator's median cut
(`main/icons/icon_quantize.c`), which is what the tile keeps. lodepng is kept for the formats `icon_png.c`
refuses -- 16-bit, fewer than 8 bits, interlaced -- and its patches are
marked `OH-EZ-TOUCH` in the source.

**Icons on dark tiles.** Most openHAB icons are a dark drawing on a
transparent background, made for a light page. A theme variant with dark
tiles sets `icon_night` in its row in `main/ui/ui_style.cpp`. The tile then
marks its I4 image with `UI_ICON_NIGHT_FLAG`. The image decoder
`ohez-night` (`main/ui/ui_icon_night.c`) accepts only images with that
flag. It reads them like LVGL's own decoder and then makes grey pixels light,
one line at a time, with `icon_night_invert()` (`main/icons/icon_night.c`):
black becomes white, white becomes a dark grey (87), and alpha does not
change. The inversion fades out with the pixel's chroma, so the coloured
parts of an icon keep their colour, for example a lamp's yellow or a traffic
light's red. An icon that arrives as ARGB8888 (the lodepng fallback) has no
flag and keeps its day look. The opacity is set per theme too: `icon_opa`
for the icon of an item tile, which sits between caption and state line,
and the lower `icon_watermark_opa` for a link tile, whose caption covers the
icon.

Two neighbours join in, because a page load is exactly when they compete for
the same heap. A BLE scan window defers while the panel is being touched and
stops early if it is open ([ble.md](ble.md) has the duty cycle). And a fade
that asks LVGL for a layer buffer the heap no longer has is simply skipped
(`UI_FADE_MIN_LARGEST_BLOCK` in `main/ui/ui_motion.cpp`) -- the object is
shown instead, which is the least useful thing to lose in that moment and
far better than the alternative: `LV_USE_ASSERT_MALLOC` is 0 now, because
its handler spins `while(1)` and turned a failed allocation into a frozen
panel.

A body cut short by the network is a failure, not a short answer. The
distinction is made in `main/openhab/openhab_http.cpp`, and it has to be made
by hand: `esp_http_client_read_response()` reports a read timeout as a
non-negative byte count, exactly as it reports a complete body. A state poll
that timed out therefore used to arrive as a *successful* poll with an empty
body, which the item then stored -- a switch showing nothing and a temperature
reading zero, on a panel whose server was perfectly healthy and whose signal
was merely poor.

### The heap budget

An ESP32 without PSRAM has about 205 KB of heap, and every feature takes its
share at startup. Measured on an ArduiTouch with MQTT, the BLE scanner and the
BME280 on, with the IDF's default stacks and buffers:

| What | Heap |
| --- | --- |
| WLAN, with ten static RX buffers | 41 KB |
| Display and LVGL, two DMA draw buffers | 36 KB |
| BLE controller and NimBLE host | 21 KB |
| openHAB client task and its 12 KB receive buffer | 21 KB |
| Web interface | 10.5 KB |
| openHAB event task, with a 4 KB stack | 5.4 KB |

With the settings below, setup ends with 48 KB free instead of 30 KB. The rest goes at runtime: the TCP connections
to openHAB and the MQTT broker, the tiles of the page, their icons and the
web interface's requests. A panel that settles at 15 to 20 KB free works.
A panel that settles at 6 KB does not, and the failure does not say so: the
first LVGL draw that finds no memory writes through a NULL pointer
(`StoreProhibited` in `lv_draw_add_task`), and the panel restarts. On the
way there, lwIP refuses to send (`errno=12`), web requests time out and
icons stay placeholders.

Measured at runtime on the same panel, after setup:

| What | Heap |
| --- | --- |
| MQTT client, its connection and its task | about 12 KB |
| A home page with 36 LVGL objects and 113 style entries | 13 KB |
| Each server icon on a tile | 576 bytes |
| Each built-in icon on a tile | none |

With these, the panel settles at about 16 KB free, and the largest free
block stays above 14 KB.

What keeps the budget:

- **Measure stacks, do not guess them.** `sdkconfig.defaults.esp32` sets
  the MQTT, esp_timer and NimBLE host task stacks to what a loaded panel
  used plus a margin, and six static WiFi RX buffers instead of ten.
  Together that is 11 KB. `uxTaskGetStackHighWaterMark()` per task, with
  every feature on and the web interface in use, is the measurement.
- **No buffer for a feature that is off.** The doorbell's 2 KB line buffer
  is allocated when a ring item is set, not in `.bss`.
- **One buffer per job, shared where the jobs do not overlap.** The answer
  to the sitemap stream's subscribe is read into the SSE reader's idle line
  buffer; the sitemap list rides the client's receive buffer like a page.
  A server icon rides it too, and its decode borrows the buffer's free tail
  until the UI releases the result.
- **Short jobs take turns on the work buffer.** `main/mem/work_buf.h` is one
  block of 12 KB, allocated once, with one owner at a time. The openHAB
  client reads into it, and LVGL's glyph buffers borrow it between two reads
  (`main/ui/ui_glyph_buf.c`). A glyph of the clock screen needs 5.2 to 5.7 KB
  in one piece on every frame. From the heap, it failed during BLE scans as
  soon as the largest block fell below that, and the digits went missing.
  The renderer only uses `work_buf_try_claim()`, which never waits, and takes
  the heap when the buffer is busy. A read that waits for the buffer is
  served before the next glyph.
- **A failed allocation is a dropped event, not a malformed one.** The
  event parsers report `NOMEM` when the heap cannot hold the document, and
  the task fetches the page again or polls, as for an event lost to a full
  queue. The doorbell has nothing to poll, because a ring is the change and
  not the state. It reads such an event once more as text
  (`openhab_event_scan_state()`), which needs no heap. The parsers' filters
  are built under a lock on the first call, and a build that ran out of heap
  is tried again on the next one.
- **Do not skip work by a heap threshold.** A check like "no icon below
  10 KB free" hides the shortage instead of fixing it: on a short panel it
  turns a feature off for good, and the crash comes back as soon as the
  check is gone.
- **No copy of an icon.** A tile draws a built-in icon from its record in
  flash. A server icon is reduced to the same 16-colour format after the
  decode (`main/icons/icon_quantize.c`), 576 bytes instead of a 4 KB
  ARGB8888 image. Before that change, a panel with three server icons on
  its home page settled at 8 to 12 KB free, and later icon decodes failed.
- **Keep the built-in icon set current.** A `main/icons/icon_set_data.h`
  generated before the set became indexed records holds PNGs, and every
  built-in icon then costs a decode and 4 KB per tile. See
  [icon-set](icon-set.md).

`LV_MEM_SIZE` in `lv_conf.h` has no effect: LVGL allocates through the C
library (`LV_STDLIB_CLIB`), from the same heap as everything else.

## What counts as a touch

A press has to be read twice before it is one. `read_cb()` in
`main/port/esp32/port_indev.c` holds the first press-shaped reading as a
candidate and reports nothing; the press begins only when the next poll, one
LVGL frame later, lands within a twentieth of the screen of it.

The reason is that the driver cannot tell a finger from a disturbance. An
XPT2046 reading is one pressure sample over a threshold followed by five
coordinate samples taken back to back in the same SPI transaction -- about two
hundred microseconds in total. The averaging looks like filtering and is not:
all five samples are the same instant, so anything that outlasts a fifth of a
millisecond arrives as five samples in perfect agreement. A resistive panel
beside a switching backlight and a radio produces those, and the reader is
polled sixty-two times a second for as long as the panel is powered.

TFT_eSPI's `getTouch()` did this confirmation for the Arduino firmware, and
the port to `esp_lcd_touch` dropped it. What that cost was not usually a stray
tap: the panel dims after a minute, and a press that arrives dimmed is taken
by `ohez_touch_wake()`, which sounds the wake chime and swallows the press --
a short beep and nothing else. A phantom tap on a widget was the rarer case,
because the panel is dimmed for most of its life.

The rule covers the capacitive board too, because there is one reader for
both controllers. The Lanbon does not need it -- an FT6336 reports a touch it
has already decided on -- and one frame of latency is not worth a second code
path to save.

Only the beginning of a press is confirmed. Once one is established every
reading is believed, because a dragging finger really does move further than
the tolerance, and a release is still reported the moment a poll comes back
empty. The cost is one frame of latency on a press, and that a tap shorter
than two polls is not a tap -- neither is reachable with a finger.

What a confirmed press may mean is `main/ui/ui_input.c`. A tap is the only
gesture: the click is delivered at press-down, nothing scrolls, and the
input device's scroll limit and gesture thresholds sit at 255 px so that a
moving finger cannot turn into a swipe. The exception is a slider. LVGL's
slider starts a drag only after the finger has travelled the scroll limit, so
a press that lands on one lowers the limit to 4 px until the finger lifts.

## Screens, frames and motion

The UI is built from three ideas.

**One pushed screen.** `ui_screen` owns a root and at most one thing covering
it: an item control, the settings screen or the clock screen. It is not a
general stack. The panel has exactly those three cases.

**The dim is a state machine.** `BacklightControl` (`main/control/`) owns the
activity timeout and walks the backlight through it on deadlines, because an
LEDC fade is fire-and-forget. With the clock screen off, a dim is one fade
down and a wake one fade up, as it always was. With it on, both go through
black, so the screen swap happens where nobody can see it:

```
awake -> sleep_out (1.5 s to 0) -> sleep_dark -> sleep_in (0.8 s to dim) -> asleep
asleep -> wake_out (0.1 s to 0) -> wake_dark -> wake_in (0.18 s to normal) -> awake
```

Two flags come out of it. `isInactive()` turns true when the timeout fires.
`main.cpp` reacts to that edge with `openhab_ui_request_home()`, so the home
page loads while the fade-out runs. `isDimmed()` changes only in the two dark
phases. `ui_clock_loop()` pushes or pops its screen on it and draws the new
screen at once with `lv_refr_now()`, so the light comes up on the right screen.
A touch during `sleep_out` turns straight back without a swap. The pointer
suppression after a waking tap (350 ms, `port_indev.c`) outlasts the wake, so
the finger never reaches the page underneath.

The clock screen's three items are the home page's clock frame (see
[sitemaps](sitemap.md#the-clock-frame)). They live in `widget_context[]`
slots 6 to 8, past the tiles. That way they are subscribed to, polled, answered
and given icons by the same code as the tiles, keyed on the same slot and page
generation. They have no tile. The clock screen lends them its labels and
image with `openhab_ui_clock_attach()` while it is up. While nothing is
attached they are neither polled nor in the event stream's topic list.

**A frame per theme family.** `main/ui/frames/` is where a theme stops being
a palette. Each family builds its own chrome and answers `content_area()`
with the rectangle the tile grid may have. This lets LCARS put a spine down
the left edge, Material have no chrome at all, and Reticle draw two
hairlines. The page knows nothing about it. A family can also decorate each
tile through `decorate_tile()`. LCARS fills a tile by its kind. Reticle
replaces the tile's border with corner brackets: a tile that leads to a page
has brackets whose arms grow and shrink, an operable one has still brackets,
and a plain reading has short, faint ones. The breathing repaints only the
four corner squares, and only when an arm changes by a whole pixel. Classic uses the shared frame in
`ui_frame_common.cpp`. The grid is solved by `ui_geometry.hpp`, which is free
of `<lvgl.h>` so the host tests can check it.

**Two orientations.** A panel mounted upright sets Orientation to `portrait`
and the display is created at 240x320 rather than 320x240 -- hardware, not
software rotation: the panel's MADCTL simply keeps its own axes, so a frame
costs exactly what it costs in landscape. The setting is boot-only because the
MADCTL is an init-time decision. The touch calibration was one too until it
became four settings and a procedure; it is now arithmetic in the pointer read
(`main/port/touch_cal.c`) and a change takes effect on the next press. Every theme
table entry carries a second grid for it (two columns of three tiles), every
frame measures its chrome against the resolution LVGL reports, and the page
asks `ui_style_grid()` which of the two to pack. The host geometry tests
check both orientations against the same finger floor.

A frame is not made of style properties, so `lv_obj_report_style_change()`
cannot reach it. A live theme change tears the old family's chrome down
*before* `ui_style_select()` and builds the new one after.

**A screen per item type.** `main/ui/items/` has one file per openHAB item
type, found through a registry. Each carries a `refresh` hook, so an open
control follows the server. The player's screen also shows other tiles of its
page: the title, artist and volume in its Frame, which `Item::getFrame()`
remembers after the parse flattens the Frames. Its descriptor sets
`follows_page`, so a change to any tile refreshes it, and it reads the tiles
through `item_screen_page_item()`. There is no fetch of its own and no second
subscription: the tiles are on the page, so the event stream already follows
them. The colour screen's H, S and V fields draw the
range each one sweeps as a horizontal gradient, and moving one recolours the
other two. That takes two `lv_conf.h` settings: `LV_GRADIENT_MAX_STOPS` at 7
for the hue wheel, and `LV_DRAW_SW_SUPPORT_RGB888` on. LVGL blends a
horizontal gradient from an RGB888 colour line, and with that format off it
draws nothing.

### What the panel can afford to animate

The binding constraint is not the CPU. A 320x240 RGB565 panel on a 40 MHz SPI
bus moves 5 MB/s. A full-screen repaint is **30.7 ms of pure transfer**. The
render costs about a quarter of that. Frame time is SPI time. The budget is a
*pixel* budget: roughly 24,000 px per frame for anything sustained, 40,000
for a one-shot.

This is why there are no screen transitions on paths the user walks often.
`lv_screen_load_anim()` moves the screen object. Every frame invalidates
320x240 twice. A 200 ms slide is six frames of full repaint. The settings
screen is the one exception, and it is rare. Everything else keeps the screen
still and staggers its *contents*.

`ui_motion.hpp` documents the two constructs that look free and are not:
`opa_layered` and `transform_scale`. Plain `lv_obj_set_style_opa()` fades a
whole subtree with no layer. `transform_width` and `transform_height` deform
a plate the same way.

One rule prevents most crashes here: **every animation's `var` is the
`lv_obj_t` it animates**, never a context struct. `lv_obj_delete()` cancels
animations keyed on the object it deletes.

## Where the frame time goes

There is no 2D accelerator on an ESP32. Every pixel is written by one of the
software loops in LVGL's `src/draw/sw/`. The finished strip is then pushed to
the panel over SPI. These two costs bound everything the UI can do.

**The SPI side is arithmetic.** The bus runs at 40 MHz. On the Lanbon that is
the ESP32's own ceiling (its SPI pins route through the GPIO matrix). On the
ArduiTouch boards it is as far as an ILI9341 is worth pushing. A full-screen
repaint is 320 x 240 x 2 bytes at 40 Mbit/s: about 31 ms, however fast the
CPU is. A partial repaint costs in proportion to its area. This is why the UI
is built out of tiles that invalidate one at a time.

**The CPU side is where the settings apply.** `main/port/esp32/port_display.c`
renders into two DMA-capable buffers and alternates them. The render of one
strip overlaps the transfer of the last. Keeping the render under the 3 ms
that transfer takes makes the SPI figure the real floor. Five things go into
that:

- **Core 1, not core 0.** `CONFIG_ESP_MAIN_TASK_AFFINITY_CPU1` in
  `sdkconfig.defaults.esp32`. IDF starts the main task on core 0, where it
  also pins the WiFi task, the Bluetooth controller, the NimBLE host and the
  esp_timer task. The ESP32 has one 32 KB cache per core. On core 0 the radio
  code evicted the render loops and the font glyphs.
- **240 MHz, not 160.** `CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240`. A mains-powered
  wall panel does not save the power.
- **LVGL is compiled `-O2`.** The rest of the project uses `-Os`.
  `components/lvgl/CMakeLists.txt` makes the exception. It costs 19 KB of a
  1920 KB app partition.
- **`LV_USE_ASSERT_OBJ` is off on the device** and on in the simulator. Its
  check walks every object of every screen at the top of nearly every public
  LVGL call.
- **The loop sleeps for as long as LVGL asks**, not a fixed 5 ms.
  `ohez_loop()` takes `lv_timer_handler()`'s answer and waits that long,
  capped at 10 ms so the other loops still run.

Two things look like levers and are not. The byte swap in `flush_cb()` is
about 4 % of a flush; rendering in `LV_COLOR_FORMAT_RGB565_SWAPPED` would
move the cost onto every blended pixel. And `LV_DRAW_LAYER_SIMPLE_BUF_SIZE`
is dead config here: `ui_motion.hpp` rules out every property that would
promote an object to a layer.

### Measuring it

The panel measures itself. The same code runs in the simulator.

`main/ui/ui_frame_probe.c` hangs seven event callbacks on the display. LVGL
brackets a frame with them: `REFR_START`/`REFR_READY` around the refresh,
`RENDER_START`/`RENDER_READY` around the drawing, `FLUSH_START` with the
strip's area, and `FLUSH_WAIT_START`/`FLUSH_WAIT_FINISH` around the wait for
the previous transfer. `main/ui/ui_frame_stats.c` averages them over a window
of 64 frames or ten seconds. The answer is published in three places: the
**Frame** rows on the web status page, `system/fps`, `system/render_us` and
`system/wait_us` over MQTT, and the `frame` object of the test interface's
`status`.

**`render_us` against `wait_us` decides what to do next.** If the wait
dominates, the panel is SPI-bound at the 31 ms above. Only the bus clock
helps. If the renderer dominates, the CPU-side levers below are worth their
risk.

### What is left, and what it needs

Four levers remain. Each needs a board rather than an argument:

- **80 MHz SPI on the ArduiTouch boards.** The only lever that touches the
  31 ms itself. The display pins are an exact IOMUX match. An ILI9341 is
  already past its datasheet write cycle at 40 MHz, so this is a measurement
  question. It fails as visible corruption, not as a brick.
- **Flash in QIO mode.** `CONFIG_ESPTOOLPY_FLASHMODE_DIO` today. LVGL's draw
  code and 1.3 MB of font glyphs are read straight out of flash. QIO roughly
  halves what a cache miss costs. It fails as a module that will not boot.
- **`LV_ATTRIBUTE_FAST_MEM` as `IRAM_ATTR`.** It is empty in `lv_conf.h`. It
  would cover the hot blend loops. About 33 KB of IRAM is free, but that pool
  was freed for the Bluetooth controller. Read the map before spending it.
- **The strip height, `DRAW_BUFFER_LINES`.** Taller strips walk the object
  tree fewer times per frame. This only helps if the render is losing the
  race against the transfer. The buffers come out of the heap before the
  radios start.

One more thing: LVGL waits for the DMA in a busy spin
(`while(disp->flushing);`). The spin ends when the transfer does, so no frame
is late. But the CPU looks fully occupied while it has nothing to do. The
CPU-side levers buy less than their share of a frame suggests.

## The simulator as architecture proof

The simulator is not a reduced build. It is the same sources, the same LVGL,
the same fonts and styles. Only `main/port/` differs. This is a deliberate
design property: everything above the port layer is tested and used daily on
the host. See [Simulator](simulator.md) and [Testing](testing.md).

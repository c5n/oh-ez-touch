# Four files are compiled straight out of main/ rather than mocked, and they
# are the ones that touch neither LVGL nor the network: the settings table, the
# beacon parsers, the sitemap model and parser, and the fixture pages it is fed
# here. That is not a coincidence -- port_ble.h yields raw advertisement bytes
# and leaves the parsing above the port layer precisely so that it can be
# reached from here.
#
# openhab_connector.cpp joined them when the sitemap fetch was split from the
# parse: it used to include openhab_http.hpp and the simulator fixtures, and
# now includes ArduinoJson and libc and nothing else. Two hundred lines that
# decide what every tile on the panel is had never been covered, because
# covering them would have meant a network.
#
# model/page_model.cpp came out of it when the connector boundary was drawn
# (connector/connector.hpp): the half of the page model that is not openHAB's
# -- what an Item does with a state, what a Sitemap remembers of its widgets.
# The tests here cover it through the openHAB parser as before.
#
# peripherals/relay.cpp and peripherals/led.cpp joined them for the same
# reason: the pin is behind port_relay.h and port_led.h, the broker is behind
# ohez_mqtt.hpp, and what is left is the part that decides what a payload
# means. test_outputs.cpp supplies both edges as doubles. They are also the
# only two modules with no other front end at all -- no widget, no setting --
# so a test is the only place their behaviour is written down twice.
#
# net/mdns_query.c is here for the reason the multipart scanner below is, only
# more so: it reads a packet a stranger on the network composed, on the task
# that draws, and the shapes that matter are the ones no openHAB ever sends --
# a name that never terminates, a compression pointer that points at itself or
# forwards, a record whose length runs past the end. None of those can be
# produced by asking a real server nicely, and each of them would hang or
# misread the panel rather than fail to find a host. What is in the file is
# libc and arithmetic; the socket is above it in openhab_discover.cpp.
#
# web/multipart.c joined them when the firmware upload's scanner was split out
# of webui_ota.cpp. That file called esp_ota_begin() and esp_ota_write()
# directly, which made all of it device-only, so the one path in this firmware
# that can leave a panel unbootable -- and the only one that parses bytes a
# stranger chose, with no authentication in front of it -- had no test at all.
# The scanner writes into a sink now; test_multipart.cpp supplies a buffer.
#
# config.cpp joined them when loadConfig() and saveConfig() stopped naming
# settings: what they do now is read the JSON path and the default off each row
# of config_fields[], which makes the *file format* a property of that table
# and worth pinning down. It brings the two halves of port_storage with it --
# plain stdio over a directory $OHEZ_CONFIG_DIR names, so the tests write real
# files without needing SPIFFS or a device.
#
# testif/testif_parse.c joined them for the reason multipart.c did, and it is
# the only file of main/testif/ that could: the rest of the simulator's control
# interface is a socket, an LVGL input device and a dump of the screen, and none
# of those exists here. What is left is the tokeniser -- which reads a datagram
# somebody outside the process composed, and decides where each argument of a
# command that presses buttons begins and ends.
#
# control/beeper_common.c, control/beeper_mixer.c and control/beeper_seq.c joined
# them when the beeper went polyphonic, and the split is the same one
# ui_geometry.hpp already had. control/beeper_song.c came later and for the same
# reason its header gives: it is a table of eighty notes and nothing else, the
# thing that plays it is a task, and the only claim anyone can check without a
# buzzer is that the notes obey the engine's rules -- which is exactly what
# test_ui_beep_tunes.cpp now does at its foot. Both engines are here because both ship: one is
# selected at build time and the other is one menuconfig entry away. beeper_control.cpp is a
# queue, a task and vTaskDelay(), none of which can be reached here; what came
# out of it includes nothing but <stdint.h>, and is the part that decides what
# every chime on this panel sounds like. It is also the only place any of that
# is checked at all -- the host target is silent, the Lanbon has no buzzer, and
# the ArduiTouch that does has never had this firmware on it.
#
# icons/icon_set.cpp joined them because it is the one file of the built-in
# icon set that decides anything: the rest is a generated table. It resolves a
# widget's icon *before* the network does, so once the set is compiled in its
# rules are the ones the panel obeys and openHAB no longer gets a say -- and a
# rule implemented wrongly there does not fail, it quietly draws a different
# picture than the server would have. It includes nothing but libc.
#
# It cannot be tested against the real table: tools/build_icon_set.py generates
# that from artwork this repository is not allowed to carry, so a fresh clone
# has none. ICON_SET_DATA_HEADER below points the file at icon_set_fixture.h
# instead, which is ten entries shaped like the generated ones.
#
# ui/ui_frame_stats.c joined them the day the frame started being measured, and
# the split that let it is the same one beeper_control.cpp got: the event
# callbacks that time a frame need a display and live in ui_frame_probe.c, and
# what came out is sums, a window and a mean, including nothing but libc. The
# two decisions worth a test are not the averaging -- an empty window is
# discarded rather than published, so an untouched panel keeps the last frame
# rate it really had, and every comparison is on an unsigned difference so the
# 32-bit millisecond clock can roll over inside a window. Neither is visible
# from anywhere else: what the status page shows is one struct, and a wrong one
# looks exactly like a slow panel.
#
# port/touch_cal.c joined them because it is the whole of the touchscreen
# calibration: the map a resistive panel's readings go through, and the solve
# that produces one from four taps. Both used to be four #defines and one
# expression inside port_indev.c, where nothing could reach them.
#
# port/linux/port_ntp.c joined them when daylight saving stopped being a fixed
# hour and became the EU rule: the TZ string it builds is what both targets
# read the clock through, and a rule that is wrong is wrong on two Sundays a
# year and right in front of nobody. Its one device-only half -- SNTP -- never
# runs here, which is the split the header exists for; what is left is
# setenv(), tzset() and the arithmetic the tests pin down.
#
# It includes nothing but <stdbool.h>, <stddef.h> and <stdint.h> -- no LVGL, no
# IDF, and deliberately not board_pins.h, which is what lets a board's shipped
# constants be a test fixture here rather than a compile-time fact. And it is
# the one file in this project whose bugs cannot be found by running the thing:
# a calibration wrong enough to notice is a calibration that has already taken
# away the pointer needed to correct it.
#
# control/backlight_control.cpp joined them when the dim grew a transition
# through black: eight phases on deadlines, which the clock screen and the
# return to the home page both key on. It only ever drove port_backlight, so
# test_backlight_control.cpp supplies that and port_millis() as doubles -- a
# clock the test moves by hand.
#
# openhab/openhab_event_parse.cpp joined them with the event stream, split the
# way the connector was: the task in openhab_events.cpp owns a socket, and what
# came out is the line splitter and the reading of one event -- ArduinoJson and
# libc. It decides which tile a pushed state lands on, and what state.
#
# openhab/openhab_color.c came with the sitemap's colour rules: it reads the
# string openHAB sends for a labelcolor, valuecolor or iconcolor, which is
# whatever somebody typed into a sitemap, and openhab_connector.cpp needs it.
#
# config/pin_code.c joined them with the PINs: what makes a PIN, the SHA-256
# it is stored as, and the lockout a run of wrong guesses earns. The store
# around it is NVS and the pad is LVGL; this is the part that is arithmetic,
# and a hash that is subtly wrong still opens every PIN it stored -- until it
# is fixed, and then opens none of them.
#
# openhab/json_squeeze.c and openhab/image_decode.c came with the doorbell's
# picture, and both sit between a socket and a parser that cannot afford what
# the socket brings: an Image item's state is a picture, and it arrives inside
# every page and every event that mentions the item. One cuts JSON strings
# short in a stream; the other decodes a JPEG while it streams in, through
# components/tjpgd. libc and TJpgDec, nothing else -- the socket is a read
# callback the tests supply from memory, in reads of any size.
#
# icons/icon_png.c came when server icons stopped needing a block of their
# own size: a PNG inflated into 2 KB segments and downscaled from them. libc
# only; lodepng is linked here as the reference it is checked against, the
# decoder that did the job before and still does the formats icon_png.c
# refuses.
#
# mqtt/ha_discovery.cpp and ota/ota_check.c came with Home Assistant
# discovery and the firmware update entity. One writes the configs Home
# Assistant reads and parses the release announcement a stranger on the broker
# could have written; the other decides whether a downloaded image is for this
# chip, this project and this target. A wrong answer from the second one is a
# panel with the wrong firmware on it. ArduinoJson and libc; the MQTT client,
# the HTTP download and the flash writes are in the files around them.
#
# mqtt/ha_notify.cpp and ble/ble_presence.c came with messages from Home
# Assistant and the beacon presence. The first reads a payload anything on the
# broker can publish and keeps the queue behind the box on the screen; the
# second decides which advertiser is a known beacon. ArduinoJson and libc; the
# box, the topics and the radio are in the files around them.
#
# Everything else in main/ still is not reachable from here, deliberately.
idf_component_register(SRCS "test_runner.cpp"
                            "test_backlight_control.cpp"
                            "test_beeper_mixer.cpp"
                            "test_beeper_seq.cpp"
                            "test_ble_beacon.cpp"
                            "test_config_fields.cpp"
                            "test_config_file.cpp"
                            "test_event_parse.cpp"
                            "test_frame_stats.cpp"
                            "test_ha_discovery.cpp"
                            "test_ha_model.cpp"
                            "test_ha_notify.cpp"
                            "test_ha_view_stream.cpp"
                            "test_ha_visibility.cpp"
                            "test_work_buf.cpp"
                            "test_icon_night.cpp"
                            "test_icon_png.cpp"
                            "test_icon_quantize.cpp"
                            "test_icon_set.cpp"
                            "test_image_decode.cpp"
                            "test_ds18b20.cpp"
                            "test_item_setters.cpp"
                            "test_mdns_query.cpp"
                            "test_multipart.cpp"
                            "test_openhab_color.cpp"
                            "test_port_ntp.cpp"
                            "test_item_state.cpp"
                            "test_item_urls.cpp"
                            "test_json_squeeze.cpp"
                            "test_outputs.cpp"
                            "test_pin_code.cpp"
                            "test_sitemap_list.cpp"
                            "test_sitemap_parse.cpp"
                            "test_ui_beep_chimes.cpp"
                            "test_ui_beep_tunes.cpp"
                            "test_ui_geometry.cpp"
                            "test_ui_theme.cpp"
                            "test_testif_parse.cpp"
                            "test_touch_cal.cpp"
                            "test_webui_api.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/control/backlight_control.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/control/beeper_common.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/control/beeper_mixer.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/control/beeper_seq.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/control/beeper_song.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/ui/ui_beep_tables.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/ui/ui_beep_tables_seq.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/ble/ble_beacon.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/config/config.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/icons/icon_night.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/icons/icon_png.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/icons/icon_quantize.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/icons/icon_set.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/config/config_fields.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/port/port_storage_stdio.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/port/linux/port_storage.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/model/page_model.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/homeassistant/ha_model.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/homeassistant/ha_visibility.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/homeassistant/ha_http.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/homeassistant/ha_ws.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/mqtt/ha_discovery.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/mqtt/ha_notify.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/ble/ble_presence.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/ota/ota_check.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/openhab/openhab_connector.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/openhab/openhab_event_parse.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/openhab/openhab_color.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/openhab/json_squeeze.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/openhab/image_decode.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/openhab/image_jpeg_prog.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/openhab/image_png.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/peripherals/led.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/peripherals/ds18b20.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/port/linux/port_onewire.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/net/mdns_query.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/port/linux/port_ntp.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/web/multipart.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/web/webui_api_json.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/testif/testif_parse.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/ui/ui_frame_stats.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/mem/work_buf.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/port/touch_cal.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/config/pin_code.c"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/peripherals/relay.cpp"
                            "${CMAKE_CURRENT_LIST_DIR}/../../../main/sim/sitemap_fixture.cpp"
                       INCLUDE_DIRS "."
                                    "${CMAKE_CURRENT_LIST_DIR}/../../../main"
                                    "${CMAKE_CURRENT_LIST_DIR}/../../../main/port"
                       REQUIRES unity ArduinoJson freertos tjpgd lodepng)

# test_image_decode.cpp reads its JPEGs from here at run time rather than out
# of a C array: a full-HD snapshot is 40 KB, which as hex is a quarter of a
# megabyte of source for nobody to read.
target_compile_definitions(${COMPONENT_LIB} PRIVATE
    TEST_FIXTURE_DIR="${CMAKE_CURRENT_LIST_DIR}/../fixtures")

# icon_set.cpp reads ICON_SET_DATA_HEADER instead of looking for the generated
# table; see the note above and icon_set_fixture.h. Quoted so the preprocessor
# sees a header name, and scoped to the one file that cares.
#
# CONFIG_OHEZ_ICONS_BUILTIN comes with it because this is a different project
# from the firmware and does not read main/Kconfig.projbuild, so its sdkconfig.h
# has never heard of the option -- and the file reads an absent one as "off",
# which would compile the empty stub and leave every lookup test asserting
# against nothing at all.
set_source_files_properties(
    "${CMAKE_CURRENT_LIST_DIR}/../../../main/icons/icon_set.cpp"
    TARGET_DIRECTORY ${COMPONENT_LIB}
    PROPERTIES COMPILE_DEFINITIONS
               "CONFIG_OHEZ_ICONS_BUILTIN=1;ICON_SET_DATA_HEADER=\"icon_set_fixture.h\""
)

# Both beeper engines' tables, in one binary, each compiled as though its own
# engine had been selected.
#
# The same reason as above -- this project does not read main/Kconfig.projbuild,
# so nothing here has heard of CONFIG_OHEZ_BEEPER_ENGINE and every guarded file
# would take the #error branch. Forced per file rather than for the whole
# component, because the point is that BOTH sets are checked in one run:
# fifty-one hand-written sounds each, on a target that is silent, so a missing
# one is invisible until somebody flashes a panel. The two sets use different
# type and symbol names precisely so they can be linked side by side -- see the
# note in ui_beep.hpp.
set_source_files_properties(
    "${CMAKE_CURRENT_LIST_DIR}/../../../main/ui/ui_beep_tables.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/test_ui_beep_chimes.cpp"
    TARGET_DIRECTORY ${COMPONENT_LIB}
    PROPERTIES COMPILE_DEFINITIONS "CONFIG_OHEZ_BEEPER_ENGINE_MIXER=1")

set_source_files_properties(
    "${CMAKE_CURRENT_LIST_DIR}/../../../main/ui/ui_beep_tables_seq.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/../../../main/control/beeper_song.c"
    "${CMAKE_CURRENT_LIST_DIR}/test_ui_beep_tunes.cpp"
    TARGET_DIRECTORY ${COMPONENT_LIB}
    PROPERTIES COMPILE_DEFINITIONS "CONFIG_OHEZ_BEEPER_ENGINE_SEQ=1")

# webui_api_json.cpp reaches the sound vocabulary through ui_beep.hpp, which
# wants an engine selected; the vocabulary is the same under both, so either
# define serves -- the same trick as the table files above.
set_source_files_properties(
    "${CMAKE_CURRENT_LIST_DIR}/../../../main/web/webui_api_json.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/test_webui_api.cpp"
    TARGET_DIRECTORY ${COMPONENT_LIB}
    PROPERTIES COMPILE_DEFINITIONS "CONFIG_OHEZ_BEEPER_ENGINE_MIXER=1")

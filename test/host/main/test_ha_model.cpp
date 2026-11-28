/**
 * @file test_ha_model.cpp
 *
 * The Home Assistant connector's pure parts: the WebSocket frame header, the
 * Lovelace view to tiles, the entity states to tile types and panel states,
 * the panel's commands to call_service messages, the JSON pool the
 * connector parses into (ha_arena.hpp), how it reads JSON from the socket
 * (ha_json.hpp), the picture paths, the doorbell's ring, and the HTTP
 * response of a picture request (ha_http.c, its body read from a socket
 * pair).
 *
 * The fixtures are real answers of Home Assistant 2026.11.1 with the demo
 * integration: fixtures/ha_dashboard.json is lovelace/config for a test
 * dashboard, fixtures/ha_states.json the first message of subscribe_entities
 * for sixteen of its entities (context ids and the media player's picture
 * URL removed).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include <unity.h>

#include <sys/socket.h>
#include <unistd.h>

#include "homeassistant/ha_arena.hpp"
#include "homeassistant/ha_http.h"
#include "homeassistant/ha_json.hpp"
#include "homeassistant/ha_model.hpp"
#include "homeassistant/ha_ws.h"
#include "icons/icon_set.hpp"
#include "test_suites.hpp"

static std::string load(const char *name)
{
    char path[512];

    snprintf(path, sizeof(path), "%s/%s", TEST_FIXTURE_DIR, name);

    FILE *f = fopen(path, "rb");

    TEST_ASSERT_NOT_NULL_MESSAGE(f, path);

    std::string text;
    char        buf[1024];
    size_t      n;

    while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
        text.append(buf, n);

    fclose(f);

    return text;
}

/* ------------------------------------------------------------ frame headers */

static void test_ws_header_lengths(void)
{
    const uint8_t mask[4] = {1, 2, 3, 4};
    uint8_t       h[HA_WS_HEADER_MAX];
    struct ha_ws_header_s d;

    TEST_ASSERT_EQUAL(6, ha_ws_encode_header(h, HA_WS_OP_TEXT, 125, mask));
    TEST_ASSERT_EQUAL_HEX8(0x81, h[0]);
    TEST_ASSERT_EQUAL_HEX8(0x80 | 125, h[1]);

    TEST_ASSERT_EQUAL(8, ha_ws_encode_header(h, HA_WS_OP_TEXT, 126, mask));
    TEST_ASSERT_EQUAL(1, ha_ws_decode_header(h, 8, &d));
    TEST_ASSERT_EQUAL(126, d.length);
    TEST_ASSERT_TRUE(d.masked);
    TEST_ASSERT_EQUAL_MEMORY(mask, d.mask, 4);

    TEST_ASSERT_EQUAL(14, ha_ws_encode_header(h, HA_WS_OP_BIN, 70000, mask));
    TEST_ASSERT_EQUAL(1, ha_ws_decode_header(h, 14, &d));
    TEST_ASSERT_EQUAL(70000, d.length);
    TEST_ASSERT_EQUAL(HA_WS_OP_BIN, d.opcode);
    TEST_ASSERT_EQUAL(14, d.header_len);
}

static void test_ws_decode_server_frames(void)
{
    struct ha_ws_header_s d;

    /* A server frame is not masked. */
    const uint8_t text[] = {0x81, 0x05};

    TEST_ASSERT_EQUAL(1, ha_ws_decode_header(text, sizeof(text), &d));
    TEST_ASSERT_TRUE(d.fin);
    TEST_ASSERT_FALSE(d.masked);
    TEST_ASSERT_EQUAL(5, d.length);
    TEST_ASSERT_EQUAL(2, d.header_len);

    /* The first frame of a fragmented message, length in 16 bits. */
    const uint8_t first[] = {0x01, 126, 0x40, 0x00};

    TEST_ASSERT_EQUAL(0, ha_ws_decode_header(first, 3, &d));
    TEST_ASSERT_EQUAL(1, ha_ws_decode_header(first, 4, &d));
    TEST_ASSERT_FALSE(d.fin);
    TEST_ASSERT_EQUAL(16384, d.length);

    /* Refused: a reserved bit, a long ping, a fragmented close. */
    const uint8_t rsv[] = {0xC1, 0x01};
    const uint8_t long_ping[] = {0x89, 126, 0x00, 0x80};
    const uint8_t frag_close[] = {0x08, 0x00};

    TEST_ASSERT_EQUAL(-1, ha_ws_decode_header(rsv, sizeof(rsv), &d));
    TEST_ASSERT_EQUAL(-1, ha_ws_decode_header(long_ping, sizeof(long_ping), &d));
    TEST_ASSERT_EQUAL(-1, ha_ws_decode_header(frag_close, sizeof(frag_close), &d));
}

/* -------------------------------------------------------------------- views */

static void test_ref_and_view_match(void)
{
    char view[HA_VIEW_LEN];

    ha_ref_view("ha:ohez-panel", view, sizeof(view));
    TEST_ASSERT_EQUAL_STRING("", view);
    ha_ref_view("ha:ohez-panel/media", view, sizeof(view));
    TEST_ASSERT_EQUAL_STRING("media", view);
    ha_ref_view("ha:/#2", view, sizeof(view));
    TEST_ASSERT_EQUAL_STRING("#2", view);

    TEST_ASSERT_TRUE(ha_view_matches("", 0, "home"));
    TEST_ASSERT_FALSE(ha_view_matches("", 1, "media"));
    TEST_ASSERT_TRUE(ha_view_matches("media", 1, "media"));
    TEST_ASSERT_FALSE(ha_view_matches("media", 1, NULL));
    TEST_ASSERT_TRUE(ha_view_matches("#2", 2, NULL));
}

/* Build view `index` of the fixture dashboard the way the connector does:
 * each view through the filter, the views list from all of them. */
static void build_view(size_t index, struct ha_page_s *page, struct ha_view_s *views,
                       size_t *view_count)
{
    std::string  text = load("ha_dashboard.json");
    JsonDocument all;

    TEST_ASSERT_FALSE(deserializeJson(all, text));

    JsonArrayConst list = all["result"]["views"];

    *view_count = 0;

    for (JsonVariantConst v : list)
    {
        ha_view_summary(v, *view_count, &views[*view_count]);
        (*view_count)++;
    }

    JsonDocument filter;
    JsonDocument view;
    std::string  one;

    ha_view_filter(filter);
    serializeJson(list[index], one);
    TEST_ASSERT_FALSE(deserializeJson(view, one, DeserializationOption::Filter(filter)));

    memset(page, 0, sizeof(*page));
    ha_view_build(view.as<JsonVariantConst>(), index == 0, "Clock", views, *view_count, page);
}

static struct ha_page_s page;

static void test_view_summaries(void)
{
    struct ha_view_s views[HA_VIEW_MAX];
    size_t           count;

    build_view(0, &page, views, &count);

    TEST_ASSERT_EQUAL(3, count);
    TEST_ASSERT_EQUAL_STRING("Home", views[0].title);
    TEST_ASSERT_EQUAL_STRING("home", views[0].target);
    TEST_ASSERT_EQUAL_STRING("media", views[1].target);
    TEST_ASSERT_TRUE(views[1].subview);
    TEST_ASSERT_FALSE(views[2].subview);
}

static void test_root_view_tiles_and_clock(void)
{
    struct ha_view_s views[HA_VIEW_MAX];
    size_t           count;

    build_view(0, &page, views, &count);

    TEST_ASSERT_TRUE(page.root);
    TEST_ASSERT_EQUAL_STRING("Home", page.title);
    TEST_ASSERT_EQUAL(ITEM_COUNT_MAX, page.tile_count);

    /* The cards in order; the entities card titled "Clock" is not a tile. */
    TEST_ASSERT_EQUAL_STRING("light.ceiling_lights", page.tiles[0].entity);
    TEST_ASSERT_EQUAL_STRING("tile", page.tiles[0].card);
    TEST_ASSERT_EQUAL_STRING("switch.decorative_lights", page.tiles[1].entity);
    TEST_ASSERT_EQUAL_STRING("Deko", page.tiles[1].name);
    TEST_ASSERT_EQUAL_STRING("sensor.outside_temperature", page.tiles[2].entity);
    TEST_ASSERT_EQUAL_STRING("cover.living_room_window", page.tiles[3].entity);
    TEST_ASSERT_EQUAL_STRING("thermostat", page.tiles[4].card);

    /* The navigate button. */
    TEST_ASSERT_EQUAL(HA_TILE_LINK, page.tiles[5].kind);
    TEST_ASSERT_EQUAL_STRING("media", page.tiles[5].view);
    TEST_ASSERT_EQUAL_STRING("Media", page.tiles[5].name);

    TEST_ASSERT_EQUAL(2, page.clock_count);
    TEST_ASSERT_EQUAL_STRING("sensor.outside_temperature", page.clock[0].entity);
    TEST_ASSERT_EQUAL_STRING("sensor.outside_humidity", page.clock[1].entity);
}

static void test_sections_subview(void)
{
    struct ha_view_s views[HA_VIEW_MAX];
    size_t           count;

    build_view(1, &page, views, &count);

    TEST_ASSERT_FALSE(page.root);
    TEST_ASSERT_EQUAL(5, page.tile_count);
    TEST_ASSERT_EQUAL(HA_TILE_BACK, page.tiles[0].kind);
    TEST_ASSERT_EQUAL_STRING("Home", page.tiles[0].name);

    /* The heading card is no tile. */
    TEST_ASSERT_EQUAL_STRING("media_player.living_room", page.tiles[1].entity);
    TEST_ASSERT_EQUAL_STRING("number.volume", page.tiles[2].entity);
    TEST_ASSERT_EQUAL_STRING("select.speed", page.tiles[3].entity);
    TEST_ASSERT_EQUAL_STRING("light", page.tiles[4].card);
    TEST_ASSERT_EQUAL(0, page.clock_count);
}

static void test_glance_and_stack_flattened(void)
{
    struct ha_view_s views[HA_VIEW_MAX];
    size_t           count;

    build_view(2, &page, views, &count);

    TEST_ASSERT_EQUAL(6, page.tile_count);
    TEST_ASSERT_EQUAL_STRING("binary_sensor.movement_backyard", page.tiles[1].entity);
    TEST_ASSERT_EQUAL_STRING("glance", page.tiles[1].card);
    TEST_ASSERT_EQUAL_STRING("lock.front_door", page.tiles[2].entity);
    TEST_ASSERT_EQUAL_STRING("sensor.outside_humidity", page.tiles[3].entity);
    TEST_ASSERT_EQUAL_STRING("light.bed_light", page.tiles[4].entity);
    TEST_ASSERT_EQUAL_STRING("fan.living_room_fan", page.tiles[5].entity);
}

static void test_root_links_to_other_views(void)
{
    struct ha_view_s views[HA_VIEW_MAX];
    size_t           count;

    build_view(0, &page, views, &count);

    /* With room on the page: a link to "Outside", none to the subview, and
     * none twice. */
    page.tile_count = 2;
    ha_page_add_view_links(&page, views, count);

    TEST_ASSERT_EQUAL(3, page.tile_count);
    TEST_ASSERT_EQUAL(HA_TILE_LINK, page.tiles[2].kind);
    TEST_ASSERT_EQUAL_STRING("outside", page.tiles[2].view);
    TEST_ASSERT_EQUAL_STRING("Outside", page.tiles[2].name);

    ha_page_add_view_links(&page, views, count);
    TEST_ASSERT_EQUAL(3, page.tile_count);
}

/* ----------------------------------------------------------------- entities */

static JsonDocument states;

static void load_states(void)
{
    static std::string text;

    if (states.isNull())
    {
        text = load("ha_states.json");
        TEST_ASSERT_FALSE(deserializeJson(states, text));
    }
}

/* Classify one entity of the fixture, as the connector does for a tile. */
static struct ha_tile_s tile;
static struct ha_entity_s entity;

static void classify(const char *id, const char *card = "tile")
{
    load_states();
    memset(&tile, 0, sizeof(tile));
    tile.kind = HA_TILE_ENTITY;
    strlcpy(tile.entity, id, sizeof(tile.entity));
    strlcpy(tile.card, card, sizeof(tile.card));
    ha_tile_apply_state(&tile, states["event"]["a"][id], &entity);
}

static void test_lights(void)
{
    classify("light.ceiling_lights");
    TEST_ASSERT_EQUAL(type_colorpicker, tile.type);
    TEST_ASSERT_EQUAL_STRING("Ceiling Lights", tile.label);
    TEST_ASSERT_EQUAL_STRING("light", tile.icon_name);
    /* hs_color [28.55, 67.974], brightness 94 of 255. */
    TEST_ASSERT_EQUAL_STRING("29,68,37", tile.state);

    classify("light.bed_light");
    TEST_ASSERT_EQUAL(type_colorpicker, tile.type);
    TEST_ASSERT_EQUAL_STRING("0", strrchr(tile.state, ',') + 1);

    /* A light that dims and has no colour is a slider. */
    JsonDocument dim;

    deserializeJson(dim, "{\"s\":\"on\",\"a\":{\"supported_color_modes\":[\"brightness\"],"
                         "\"brightness\":128,\"friendly_name\":\"Hall\"}}");
    memset(&tile, 0, sizeof(tile));
    strlcpy(tile.entity, "light.hall", sizeof(tile.entity));
    ha_tile_apply_state(&tile, dim.as<JsonVariantConst>(), &entity);
    TEST_ASSERT_EQUAL(type_slider, tile.type);
    TEST_ASSERT_EQUAL_STRING("50", tile.state);
    TEST_ASSERT_EQUAL_STRING("%.0f %%", tile.pattern);

    /* And one that only switches is a switch. */
    deserializeJson(dim, "{\"s\":\"off\",\"a\":{\"supported_color_modes\":[\"onoff\"]}}");
    ha_tile_apply_state(&tile, dim.as<JsonVariantConst>(), &entity);
    TEST_ASSERT_EQUAL(type_switch, tile.type);
    TEST_ASSERT_EQUAL_STRING("OFF", tile.state);
    TEST_ASSERT_EQUAL_STRING("light.hall", tile.label);
}

static void test_covers(void)
{
    classify("cover.living_room_window");
    TEST_ASSERT_EQUAL(type_rollershutter, tile.type);
    /* Home Assistant's 100 is open, openHAB's 0. */
    TEST_ASSERT_EQUAL_STRING("0", tile.state);
    TEST_ASSERT_EQUAL_STRING("rollershutter", tile.icon_name);

    classify("cover.garage_door");
    TEST_ASSERT_EQUAL_STRING("100", tile.state);
    TEST_ASSERT_EQUAL_STRING("garagedoor", tile.icon_name);
}

static void test_climate_and_numbers(void)
{
    classify("climate.heatpump", "thermostat");
    TEST_ASSERT_EQUAL(type_setpoint, tile.type);
    TEST_ASSERT_EQUAL_STRING("21", tile.state);
    TEST_ASSERT_EQUAL_FLOAT(7.0f, tile.min);
    TEST_ASSERT_EQUAL_FLOAT(35.0f, tile.max);
    TEST_ASSERT_EQUAL_FLOAT(0.5f, tile.step);
    TEST_ASSERT_EQUAL_STRING("%.1f °C", tile.pattern);

    classify("number.volume");
    TEST_ASSERT_EQUAL(type_slider, tile.type);
    TEST_ASSERT_EQUAL_STRING("42", tile.state);
    TEST_ASSERT_EQUAL_FLOAT(100.0f, tile.max);

    classify("sensor.outside_temperature");
    TEST_ASSERT_EQUAL(type_number, tile.type);
    TEST_ASSERT_TRUE(tile.read_only);
    TEST_ASSERT_EQUAL_STRING("15.6", tile.state);
    TEST_ASSERT_EQUAL_STRING("%.1f °C", tile.pattern);
    TEST_ASSERT_EQUAL_STRING("temperature", tile.icon_name);

    classify("sensor.outside_humidity");
    TEST_ASSERT_EQUAL_STRING("%.0f %%", tile.pattern);
    TEST_ASSERT_EQUAL_STRING("humidity", tile.icon_name);
}

static void test_switches_and_others(void)
{
    classify("switch.ac");
    TEST_ASSERT_EQUAL(type_switch, tile.type);
    TEST_ASSERT_EQUAL_STRING("OFF", tile.state);

    classify("lock.front_door");
    TEST_ASSERT_EQUAL(type_switch, tile.type);
    TEST_ASSERT_EQUAL_STRING("ON", tile.state);
    TEST_ASSERT_EQUAL_STRING("lock", tile.icon_name);

    /* A button is a moment: the tile never shows it on, so a tap sends ON. */
    classify("button.push");
    TEST_ASSERT_EQUAL(type_switch, tile.type);
    TEST_ASSERT_EQUAL_STRING("OFF", tile.state);

    classify("binary_sensor.movement_backyard", "glance");
    TEST_ASSERT_EQUAL(type_string, tile.type);
    TEST_ASSERT_TRUE(tile.read_only);
    TEST_ASSERT_EQUAL_STRING("Detected", tile.state);
    TEST_ASSERT_EQUAL_STRING("motion", tile.icon_name);

    classify("select.speed");
    TEST_ASSERT_EQUAL(type_selection, tile.type);
    TEST_ASSERT_EQUAL(3, tile.option_count);
    TEST_ASSERT_EQUAL_STRING("light_speed", tile.state);
    TEST_ASSERT_EQUAL_STRING("ludicrous_speed", tile.options[2]);

    classify("media_player.living_room", "media-control");
    TEST_ASSERT_EQUAL(type_player, tile.type);
    TEST_ASSERT_EQUAL_STRING("PLAY", tile.state);

    /* An entity the dashboard names and the server does not have. */
    classify("light.not_there");
    TEST_ASSERT_EQUAL(type_string, tile.type);
    TEST_ASSERT_TRUE(tile.read_only);
    TEST_ASSERT_EQUAL_STRING("unavailable", tile.state);
    TEST_ASSERT_EQUAL_STRING("light.not_there", tile.label);
}

static void test_changes(void)
{
    char         panel[STR_STATE_TEXT_LEN];
    JsonDocument change;

    /* The light goes off: the state changes, brightness is listed as gone. */
    classify("light.ceiling_lights");
    deserializeJson(change, "{\"+\":{\"s\":\"off\"},\"-\":{\"a\":[\"brightness\"]}}");
    ha_entity_update(&entity, change["+"], change["-"]);
    ha_entity_panel_state(&entity, panel, sizeof(panel));
    TEST_ASSERT_EQUAL_STRING("29,68,0", panel);
    TEST_ASSERT_TRUE(entity.brightness < 0.0f);

    /* A moving cover reports its position only, as the demo cover does. */
    classify("cover.living_room_window");
    deserializeJson(change, "{\"+\":{\"lu\":1.0,\"a\":{\"current_position\":40}}}");
    ha_entity_update(&entity, change["+"], change["-"]);
    ha_entity_panel_state(&entity, panel, sizeof(panel));
    TEST_ASSERT_EQUAL_STRING("60", panel);

    /* A set point that loses its value. */
    classify("climate.heatpump");
    deserializeJson(change, "{\"+\":{\"a\":{\"temperature\":null}}}");
    ha_entity_update(&entity, change["+"], change["-"]);
    ha_entity_panel_state(&entity, panel, sizeof(panel));
    TEST_ASSERT_EQUAL_STRING("NULL", panel);
}

/* ----------------------------------------------------------------- commands */

static JsonDocument command(const char *id, const char *text)
{
    static char  buf[384];
    JsonDocument doc;

    memset(&entity, 0, sizeof(entity));
    ha_entity_reset(&entity, id);

    size_t len = ha_command_message(&entity, text, 7, buf, sizeof(buf));

    if (len > 0)
        deserializeJson(doc, buf, len);

    return doc;
}

static void test_commands(void)
{
    JsonDocument m = command("light.hall", "50");

    TEST_ASSERT_EQUAL(7, m["id"].as<int>());
    TEST_ASSERT_EQUAL_STRING("call_service", m["type"]);
    TEST_ASSERT_EQUAL_STRING("light", m["domain"]);
    TEST_ASSERT_EQUAL_STRING("turn_on", m["service"]);
    TEST_ASSERT_EQUAL_STRING("light.hall", m["target"]["entity_id"]);
    TEST_ASSERT_EQUAL(50, m["service_data"]["brightness_pct"].as<int>());

    TEST_ASSERT_EQUAL_STRING("turn_off", command("light.hall", "0")["service"]);
    TEST_ASSERT_EQUAL_STRING("turn_off", command("light.hall", "OFF")["service"]);

    m = command("light.hall", "120,80,60");
    TEST_ASSERT_EQUAL_STRING("turn_on", m["service"]);
    TEST_ASSERT_EQUAL(120, m["service_data"]["hs_color"][0].as<int>());
    TEST_ASSERT_EQUAL(80, m["service_data"]["hs_color"][1].as<int>());
    TEST_ASSERT_EQUAL(60, m["service_data"]["brightness_pct"].as<int>());

    TEST_ASSERT_EQUAL_STRING("open_cover", command("cover.x", "UP")["service"]);
    TEST_ASSERT_EQUAL_STRING("close_cover", command("cover.x", "DOWN")["service"]);
    TEST_ASSERT_EQUAL_STRING("stop_cover", command("cover.x", "STOP")["service"]);

    m = command("cover.x", "30");
    TEST_ASSERT_EQUAL_STRING("set_cover_position", m["service"]);
    TEST_ASSERT_EQUAL(70, m["service_data"]["position"].as<int>());

    m = command("climate.x", "21.5");
    TEST_ASSERT_EQUAL_STRING("set_temperature", m["service"]);
    TEST_ASSERT_EQUAL_FLOAT(21.5f, m["service_data"]["temperature"].as<float>());

    m = command("select.speed", "ludicrous_speed");
    TEST_ASSERT_EQUAL_STRING("select_option", m["service"]);
    TEST_ASSERT_EQUAL_STRING("ludicrous_speed", m["service_data"]["option"]);

    TEST_ASSERT_EQUAL_STRING("media_next_track", command("media_player.x", "NEXT")["service"]);
    TEST_ASSERT_EQUAL_STRING("media_pause", command("media_player.x", "PAUSE")["service"]);
    TEST_ASSERT_EQUAL_STRING("unlock", command("lock.x", "OFF")["service"]);
    TEST_ASSERT_EQUAL_STRING("press", command("button.x", "ON")["service"]);
    TEST_ASSERT_EQUAL_STRING("set_value", command("number.x", "12")["service"]);

    /* Nothing to send: a button cannot be pressed off, a cover has no PLAY. */
    TEST_ASSERT_TRUE(command("button.x", "OFF").isNull());
    TEST_ASSERT_TRUE(command("cover.x", "PLAY").isNull());
}

/* The Home Assistant connector names icons of the panel's own set in the
 * form icon_set_get_by_url() reads; see Item::iconUrl() in connector_ha.cpp. */
static void test_icon_reference_form(void)
{
    char name[32];
    char state[32];

    TEST_ASSERT_TRUE(icon_url_split("ha:/icon/light?state=40&format=png", name, sizeof(name),
                                    state, sizeof(state)));
    TEST_ASSERT_EQUAL_STRING("light", name);
    TEST_ASSERT_EQUAL_STRING("40", state);

    TEST_ASSERT_TRUE(icon_url_split("ha:/icon/temperature?format=png", name, sizeof(name),
                                    state, sizeof(state)));
    TEST_ASSERT_EQUAL_STRING("temperature", name);
    TEST_ASSERT_EQUAL_STRING("", state);
}

/* ------------------------------------------------------------ the JSON pool */

/* Alignment of the test pools: what load_page() gives its pool. */
alignas(8) static uint8_t arena_mem[16384];

/* The newest block grows, shrinks and is freed in place. */
static void test_arena_newest_block(void)
{
    HaArena a;

    a.begin(arena_mem, 256);

    uint8_t *p = (uint8_t *)a.allocate(10);

    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_EQUAL(0, (uintptr_t)p % HaArena::ALIGN);
    TEST_ASSERT_EQUAL_PTR(p, a.reallocate(p, 100));
    TEST_ASSERT_EQUAL_PTR(p, a.reallocate(p, 20));
    a.deallocate(p);
    TEST_ASSERT_EQUAL_PTR(p, a.allocate(30));
    TEST_ASSERT_NULL(a.reallocate(p, 300));
}

/* ArduinoJson shrinks a string's buffer when it stores the string and does
 * not check the result. A shrink of an older block must therefore succeed in
 * place, also in a full pool. A grow of an older block copies its old
 * contents, and no more. */
static void test_arena_older_block(void)
{
    HaArena a;

    a.begin(arena_mem, 128);

    uint8_t *old = (uint8_t *)a.allocate(32);
    uint8_t *newer = (uint8_t *)a.allocate(16);

    TEST_ASSERT_NOT_NULL(old);
    TEST_ASSERT_NOT_NULL(newer);
    memset(old, 'o', 32);
    memset(newer, 'n', 16);

    while (a.allocate(8) != NULL)
        ;

    TEST_ASSERT_EQUAL_PTR(old, a.reallocate(old, 8));
    TEST_ASSERT_NULL(a.reallocate(old, 64));

    a.begin(arena_mem, 256);
    old = (uint8_t *)a.allocate(16);
    newer = (uint8_t *)a.allocate(16);
    memset(old, 'o', 16);
    memset(newer, 'n', 16);

    uint8_t *moved = (uint8_t *)a.reallocate(old, 48);

    TEST_ASSERT_NOT_NULL(moved);
    TEST_ASSERT_TRUE(moved != old);
    TEST_ASSERT_EACH_EQUAL_UINT8('o', moved, 16);
    TEST_ASSERT_EACH_EQUAL_UINT8('n', newer, 16);
}

/* peak() is the high-water mark of one pool, max_peak() the largest since
 * reset_max(), across pools. */
static void test_arena_peaks(void)
{
    HaArena a;

    a.reset_max();
    a.begin(arena_mem, 512);

    void *p = a.allocate(200);

    a.deallocate(p);
    TEST_ASSERT_EQUAL(200 + HaArena::HEADER, a.peak());

    a.begin(arena_mem, 512);
    a.allocate(40);
    TEST_ASSERT_EQUAL(40 + HaArena::HEADER, a.peak());
    TEST_ASSERT_EQUAL(200 + HaArena::HEADER, a.max_peak());
}

/* A view with more cards than the pool holds fails with NoMemory, whatever
 * the pool's size: every size from too small to large enough. The pool of a
 * view with 50 tile cards crashed the panel on a failed shrink before. */
static void test_arena_view_never_crashes(void)
{
    std::string view = "{\"title\":\"Cards\",\"path\":\"cards\",\"cards\":[";

    for (int i = 0; i < 40; i++)
    {
        char card[200];

        snprintf(card, sizeof(card),
                 "%s{\"type\":\"tile\",\"entity\":\"switch.entity_%02d\","
                 "\"name\":\"Card %02d with a longer name\","
                 "\"tap_action\":{\"action\":\"more-info\"},\"vertical\":false}",
                 (i > 0) ? "," : "", i % 19, i);
        view += card;
    }

    view += "]}";

    JsonDocument filter;

    ha_view_filter(filter);

    bool failed = false;
    bool loaded = false;

    for (size_t size = 64; size <= sizeof(arena_mem); size += 8)
    {
        HaArena a;

        a.begin(arena_mem, size);

        JsonDocument         doc(&a);
        DeserializationError err =
            deserializeJson(doc, view, DeserializationOption::Filter(filter));

        if (err)
        {
            TEST_ASSERT_EQUAL(DeserializationError::NoMemory, err.code());
            failed = true;
        }
        else
        {
            TEST_ASSERT_EQUAL(40, doc["cards"].size());
            TEST_ASSERT_EQUAL_STRING("Card 39 with a longer name", doc["cards"][39]["name"]);
            loaded = true;
        }

        TEST_ASSERT_TRUE_MESSAGE(a.peak() <= size, "peak");
    }

    TEST_ASSERT_TRUE_MESSAGE(failed, "never failed");
    TEST_ASSERT_TRUE_MESSAGE(loaded, "never loaded");
}

/* ------------------------------------------------------- reading the socket */

/* What MessageReader is to ha_json.hpp: a byte source. */
struct StrSource
{
    explicit StrSource(const char *text) : p(text) {}

    int read() { return (*p != '\0') ? (unsigned char)*p++ : -1; }

    int next_token()
    {
        int c;

        do
            c = read();
        while (c == ' ' || c == '\n' || c == '\r' || c == '\t');

        return c;
    }

    const char *p;
};

/* An oversized request fails, also where rounding up would wrap to 0. */
static void test_arena_huge_request(void)
{
    HaArena a;

    a.begin(arena_mem, 256);

    void *p = a.allocate(16);

    TEST_ASSERT_NOT_NULL(p);
    TEST_ASSERT_NULL(a.allocate(SIZE_MAX));
    TEST_ASSERT_NULL(a.allocate(SIZE_MAX - 2));
    TEST_ASSERT_NULL(a.reallocate(p, SIZE_MAX));
    TEST_ASSERT_NULL(a.reallocate(p, 257));
}

/* The review's F1: an event whose parse fails while a page load waits for
 * the dashboard. The failed document must not keep anything in the pool:
 * the dashboard is parsed into the same pool next, and the event document is
 * cleared after that. Before, clear() followed the overwritten string list
 * (SEGV under ASan in StringPool::clear()). */
static void test_json_failed_parse_leaves_nothing(void)
{
    HaArena      a;
    JsonDocument filter;

    filter["event"]["c"]["*"]["+"]["a"]["friendly_name"] = true;
    filter["event"]["c"]["*"]["+"]["s"] = true;

    a.begin(arena_mem, 8192);

    JsonDocument event(&a);
    StrSource    cut("{\"id\":4,\"type\":\"event\",\"event\":{\"c\":{\"light.kitchen\":{\"+\":"
                     "{\"s\":\"on\",\"a\":{\"friendly_name\":\"Kitchen lights over the table\"");

    DeserializationError err = ha_json_parse(event, cut, filter);
    bool                 empty = event.isNull();

    /* The dashboard overwrites the pool, as read_dashboard() does, and the
     * page load clears the event document afterwards. */
    a.begin(arena_mem, 8192);
    memset(arena_mem, 0xA5, 8192);
    event.clear();

    TEST_ASSERT_EQUAL(DeserializationError::IncompleteInput, err.code());
    TEST_ASSERT_TRUE(empty);
}

/* The review's F2: a card 12 levels deep. ArduinoJson counts the depth of
 * filtered-out values too, so the view failed with TooDeep, and with it
 * every page of the dashboard. Now the deep part is left out and the view
 * loads with its tile. */
static void test_json_deep_card_is_cut(void)
{
    const char *view =
        "{\"title\":\"Deep\",\"path\":\"deep\",\"type\":\"sections\",\"sections\":[{\"cards\":["
        "{\"type\":\"vertical-stack\",\"cards\":[{\"type\":\"horizontal-stack\",\"cards\":["
        "{\"type\":\"tile\",\"entity\":\"light.ceiling_lights\",\"name\":\"Ceiling\","
        "\"tap_action\":{\"action\":\"perform-action\",\"perform_action\":\"light.toggle\","
        "\"target\":{\"entity_id\":[\"light.ceiling_lights\",\"light.kitchen\"]}}}]}]}]}]}";

    JsonDocument filter;
    JsonDocument plain;

    ha_view_filter(filter);
    TEST_ASSERT_EQUAL(DeserializationError::TooDeep,
                      deserializeJson(plain, view, DeserializationOption::Filter(filter)).code());

    JsonDocument doc;
    StrSource    in(view);
    size_t       cut = 0;

    TEST_ASSERT_FALSE(ha_json_parse(doc, in, filter, &cut));
    TEST_ASSERT_EQUAL(1, cut);

    struct ha_view_s  views[1];
    struct ha_page_s *page = (struct ha_page_s *)calloc(1, sizeof(*page));

    TEST_ASSERT_NOT_NULL(page);
    ha_view_summary(doc.as<JsonVariantConst>(), 0, &views[0]);
    TEST_ASSERT_EQUAL_STRING("deep", views[0].target);
    ha_view_build(doc.as<JsonVariantConst>(), false, "Clock", views, 1, page);

    bool found = false;

    for (size_t i = 0; i < page->tile_count; i++)
        if (strcmp(page->tiles[i].entity, "light.ceiling_lights") == 0)
            found = true;

    TEST_ASSERT_TRUE(found);
    free(page);

    /* As a view that is not wanted: the summary filter. */
    JsonDocument summary_filter;
    JsonDocument summary;
    StrSource    again(view);

    ha_view_summary_filter(summary_filter);
    TEST_ASSERT_FALSE(ha_json_parse(summary, again, summary_filter));
    TEST_ASSERT_EQUAL_STRING("Deep", summary["title"]);
}

/* A change message with one entity's attributes too deep keeps the changes
 * of the other entities. */
static void test_json_deep_attribute_keeps_the_rest(void)
{
    const char *msg = "{\"id\":9,\"type\":\"event\",\"event\":{\"c\":{"
                      "\"sensor.deep\":{\"+\":{\"a\":{\"x\":{\"y\":{\"z\":{\"w\":{\"v\":{\"u\":1}}}}}}}},"
                      "\"light.b\":{\"+\":{\"s\":\"off\"}}}}}";

    JsonDocument filter;
    JsonDocument plain;

    filter["id"] = true;
    filter["event"]["c"]["*"]["+"]["s"] = true;
    TEST_ASSERT_EQUAL(DeserializationError::TooDeep,
                      deserializeJson(plain, msg, DeserializationOption::Filter(filter)).code());

    JsonDocument doc;
    StrSource    in(msg);

    TEST_ASSERT_FALSE(ha_json_parse(doc, in, filter));
    TEST_ASSERT_EQUAL(9, doc["id"].as<int>());
    TEST_ASSERT_EQUAL_STRING("off", doc["event"]["c"]["light.b"]["+"]["s"]);
}

/* The views of the result, not a "views" deeper in another member, in a
 * string, or as a value. */
static void test_json_find_views(void)
{
    StrSource in("{\"id\":7,\"type\":\"result\",\"success\":true,\"result\":{"
                 "\"title\":\"a \\\"views\\\": [ title\",\"kiosk\":{\"cfg\":{\"views\":[1]}},"
                 "\"note\":\"views\",\"views\" : [{\"title\":\"Home\"}]}}");

    TEST_ASSERT_TRUE(ha_json_find_key(in, "views"));
    TEST_ASSERT_EQUAL('[', in.next_token());

    JsonDocument doc;
    JsonDocument filter;

    ha_view_summary_filter(filter);
    TEST_ASSERT_FALSE(ha_json_parse(doc, in, filter));
    TEST_ASSERT_EQUAL_STRING("Home", doc["title"]);

    StrSource none("{\"id\":7,\"result\":{\"title\":\"views\",\"x\":{\"views\":[]}}}");

    TEST_ASSERT_FALSE(ha_json_find_key(none, "views"));
}

/* ----------------------------------------------------------------- pictures */

static void classify_inline(const char *id, const char *json)
{
    JsonDocument st;

    TEST_ASSERT_FALSE(deserializeJson(st, json));
    memset(&tile, 0, sizeof(tile));
    tile.kind = HA_TILE_ENTITY;
    strlcpy(tile.entity, id, sizeof(tile.entity));
    ha_tile_apply_state(&tile, st.as<JsonVariantConst>(), &entity);
}

static void test_camera_and_image_tiles(void)
{
    /* The demo camera's state object, its access token cut short. */
    classify_inline("camera.demo_camera",
                    "{\"s\":\"streaming\",\"a\":{\"access_token\":\"eaa2\","
                    "\"entity_picture\":\"/api/camera_proxy/camera.demo_camera?token=eaa2\","
                    "\"friendly_name\":\"Demo camera\",\"supported_features\":2}}");
    TEST_ASSERT_EQUAL(type_image, tile.type);
    TEST_ASSERT_TRUE(tile.read_only);
    TEST_ASSERT_EQUAL_STRING("Demo camera", tile.label);
    TEST_ASSERT_EQUAL_STRING("camera", tile.icon_name);
    TEST_ASSERT_EQUAL(HA_CAMERA_REFRESH_MS, ha_picture_refresh_ms(tile.entity));

    /* An image entity's state is the time of its picture: a new picture is a
     * state change, so no refresh of its own. */
    classify_inline("image.front_door",
                    "{\"s\":\"2026-11-28T10:00:00+00:00\",\"a\":{\"friendly_name\":\"Door\"}}");
    TEST_ASSERT_EQUAL(type_image, tile.type);
    TEST_ASSERT_EQUAL(0, ha_picture_refresh_ms(tile.entity));
    TEST_ASSERT_EQUAL_STRING("camera", tile.icon_name);
    TEST_ASSERT_EQUAL_STRING("2026-11-28T10:00:00+00:00", tile.state);

    /* Only cameras have a refresh. */
    TEST_ASSERT_EQUAL(0, ha_picture_refresh_ms("switch.ac"));
}

static void test_picture_glance_card(void)
{
    static const char view_json[] =
        "{\"title\":\"Door\",\"cards\":["
        "{\"type\":\"picture-glance\",\"title\":\"Front door\","
        "\"camera_image\":\"camera.demo_camera\","
        "\"entities\":[\"lock.front_door\",{\"entity\":\"binary_sensor.door\"}]},"
        "{\"type\":\"picture-entity\",\"entity\":\"image.snapshot\"}]}";
    JsonDocument filter;
    JsonDocument view;

    ha_view_filter(filter);
    TEST_ASSERT_FALSE(deserializeJson(view, view_json, DeserializationOption::Filter(filter)));

    struct ha_view_s views[1] = {{"Home", "home", false}};

    ha_view_build(view.as<JsonVariantConst>(), false, "", views, 1, &page);

    TEST_ASSERT_EQUAL(5, page.tile_count);
    TEST_ASSERT_EQUAL(HA_TILE_BACK, page.tiles[0].kind);
    TEST_ASSERT_EQUAL_STRING("camera.demo_camera", page.tiles[1].entity);
    TEST_ASSERT_EQUAL_STRING("Front door", page.tiles[1].name);
    TEST_ASSERT_EQUAL_STRING("picture-glance", page.tiles[1].card);
    TEST_ASSERT_EQUAL_STRING("lock.front_door", page.tiles[2].entity);
    TEST_ASSERT_EQUAL_STRING("binary_sensor.door", page.tiles[3].entity);
    TEST_ASSERT_EQUAL_STRING("image.snapshot", page.tiles[4].entity);

    /* A picture-glance card without a camera gives its entities only. */
    TEST_ASSERT_FALSE(deserializeJson(
        view, "{\"cards\":[{\"type\":\"picture-glance\",\"entities\":[\"switch.ac\"]}]}",
        DeserializationOption::Filter(filter)));
    ha_view_build(view.as<JsonVariantConst>(), false, "", views, 1, &page);
    TEST_ASSERT_EQUAL(2, page.tile_count);
    TEST_ASSERT_EQUAL_STRING("switch.ac", page.tiles[1].entity);
}

static void test_image_path(void)
{
    char path[160];

    TEST_ASSERT_TRUE(ha_image_path("camera.demo_camera", 160, 92, path, sizeof(path)));
    TEST_ASSERT_EQUAL_STRING("/api/camera_proxy/camera.demo_camera?width=160&height=92", path);

    TEST_ASSERT_TRUE(ha_image_path("image.front_door", 160, 92, path, sizeof(path)));
    TEST_ASSERT_EQUAL_STRING("/api/image_proxy/image.front_door", path);

    /* No picture for other domains, and nothing that would need escaping. */
    TEST_ASSERT_FALSE(ha_image_path("light.ceiling_lights", 160, 92, path, sizeof(path)));
    TEST_ASSERT_FALSE(ha_image_path("camera.a b", 160, 92, path, sizeof(path)));
    TEST_ASSERT_FALSE(ha_image_path("camera.a?x=1", 160, 92, path, sizeof(path)));
    TEST_ASSERT_FALSE(ha_image_path("", 160, 92, path, sizeof(path)));

    /* Too long for the buffer. */
    TEST_ASSERT_FALSE(ha_image_path("camera.demo_camera", 160, 92, path, 20));
}

/* ----------------------------------------------------------------- the bell */

static void test_bell_rings(void)
{
    /* A binary_sensor or input_boolean rings on the change to on. */
    TEST_ASSERT_TRUE(ha_bell_rings("binary_sensor.doorbell", "off", "on"));
    TEST_ASSERT_TRUE(ha_bell_rings("input_boolean.doorbell", "unknown", "on"));
    TEST_ASSERT_FALSE(ha_bell_rings("binary_sensor.doorbell", "on", "off"));
    TEST_ASSERT_FALSE(ha_bell_rings("binary_sensor.doorbell", "on", "on"));
    TEST_ASSERT_FALSE(ha_bell_rings("binary_sensor.doorbell", "off", "unavailable"));

    /* An event entity rings on every new time, also the first one. */
    TEST_ASSERT_TRUE(ha_bell_rings("event.doorbell", "2026-11-28T10:00:00.000+00:00",
                                   "2026-11-28T10:05:00.000+00:00"));
    TEST_ASSERT_TRUE(ha_bell_rings("event.doorbell", "unknown", "2026-11-28T10:05:00.000+00:00"));
    TEST_ASSERT_FALSE(ha_bell_rings("event.doorbell", "2026-11-28T10:05:00.000+00:00",
                                    "2026-11-28T10:05:00.000+00:00"));
    TEST_ASSERT_FALSE(ha_bell_rings("event.doorbell", "2026-11-28T10:05:00.000+00:00",
                                    "unavailable"));

    /* Home Assistant restarted: back from unavailable with the old time. */
    TEST_ASSERT_FALSE(ha_bell_rings("event.doorbell", "unavailable",
                                    "2026-11-28T10:05:00.000+00:00"));

    /* A button and an input_button are presses with a time, too. */
    TEST_ASSERT_TRUE(ha_bell_rings("input_button.ring", "2026-11-28T10:00:00+00:00",
                                   "2026-11-28T10:01:00+00:00"));
    TEST_ASSERT_TRUE(ha_bell_rings("button.push", "unknown", "2026-11-28T10:01:00+00:00"));

    TEST_ASSERT_FALSE(ha_bell_rings("binary_sensor.doorbell", NULL, NULL));
    TEST_ASSERT_TRUE(ha_bell_rings("binary_sensor.doorbell", NULL, "on"));
}

/* --------------------------------------------------------------- HTTP */

static void test_http_head(void)
{
    struct ha_http_head_s h;

    /* What Home Assistant 2026.11.1 answers for /api/camera_proxy. */
    TEST_ASSERT_TRUE(ha_http_parse_head("HTTP/1.1 200 OK\r\n"
                                        "Content-Type: image/jpg\r\n"
                                        "Referrer-Policy: no-referrer\r\n"
                                        "X-Content-Type-Options: nosniff\r\n"
                                        "Server: \r\n"
                                        "X-Frame-Options: SAMEORIGIN\r\n"
                                        "Content-Length: 10554\r\n"
                                        "Date: Sat, 28 Nov 2026 02:17:35 GMT\r\n"
                                        "\r\n",
                                        &h));
    TEST_ASSERT_EQUAL(200, h.status);
    TEST_ASSERT_EQUAL(10554, h.content_length);
    TEST_ASSERT_FALSE(h.chunked);
    TEST_ASSERT_EQUAL_STRING("image/jpg", h.content_type);

    TEST_ASSERT_TRUE(ha_http_parse_head("HTTP/1.1 401 Unauthorized\r\n"
                                        "content-type: text/plain; charset=utf-8\r\n"
                                        "transfer-encoding: gzip, chunked\r\n\r\n",
                                        &h));
    TEST_ASSERT_EQUAL(401, h.status);
    TEST_ASSERT_EQUAL(-1, h.content_length);
    TEST_ASSERT_TRUE(h.chunked);
    TEST_ASSERT_EQUAL_STRING("text/plain", h.content_type);

    TEST_ASSERT_FALSE(ha_http_parse_head("SSH-2.0-OpenSSH\r\n\r\n", &h));
    TEST_ASSERT_FALSE(ha_http_parse_head("HTTP/1.1 OK\r\n\r\n", &h));
}

static void test_http_chunk_size(void)
{
    uint32_t n;

    TEST_ASSERT_TRUE(ha_http_parse_chunk_size("1a2B", &n));
    TEST_ASSERT_EQUAL_UINT32(0x1a2b, n);
    TEST_ASSERT_TRUE(ha_http_parse_chunk_size("0", &n));
    TEST_ASSERT_EQUAL_UINT32(0, n);
    TEST_ASSERT_TRUE(ha_http_parse_chunk_size("10;name=value", &n));
    TEST_ASSERT_EQUAL_UINT32(16, n);
    TEST_ASSERT_FALSE(ha_http_parse_chunk_size("", &n));
    TEST_ASSERT_FALSE(ha_http_parse_chunk_size("xyz", &n));
    TEST_ASSERT_FALSE(ha_http_parse_chunk_size("ffffffffff", &n));
}

/* Read a whole body through ha_http_read() from the far end of a socket pair
 * that `wire` was written to, in reads of `step` bytes. */
static std::string http_body(bool chunked, int64_t length, const std::string &wire, size_t step)
{
    int sv[2];

    TEST_ASSERT_EQUAL(0, socketpair(AF_UNIX, SOCK_STREAM, 0, sv));
    TEST_ASSERT_EQUAL((ssize_t)wire.size(), write(sv[1], wire.data(), wire.size()));
    close(sv[1]);

    static struct ha_http_s http;

    memset(&http, 0, sizeof(http));
    http.fd = sv[0];
    http.timeout_ms = 1000;
    http.head.chunked = chunked;
    http.head.content_length = length;
    http.left = chunked ? 0 : (length >= 0 ? (uint64_t)length : UINT64_MAX);

    std::string body;
    char        buf[64];
    int         n;

    while ((n = ha_http_read(&http, buf, step < sizeof(buf) ? step : sizeof(buf))) > 0)
        body.append(buf, (size_t)n);

    TEST_ASSERT_EQUAL(0, n);
    ha_http_close(&http);

    return body;
}

static void test_http_body_framing(void)
{
    /* Content-Length: what comes after the body is not read. */
    TEST_ASSERT_EQUAL_STRING("hello", http_body(false, 5, "helloEXTRA", 3).c_str());

    /* Chunked, with an extension and a trailer. */
    TEST_ASSERT_EQUAL_STRING(
        "Wikipedia in\r\n\r\nchunks.",
        http_body(true, -1, "4\r\nWiki\r\n5;x=y\r\npedia\r\nE\r\n in\r\n\r\nchunks.\r\n0\r\nX: 1\r\n\r\n", 7)
            .c_str());

    /* No length, not chunked: the body ends with the connection. */
    TEST_ASSERT_EQUAL_STRING("all of it", http_body(false, -1, "all of it", 4).c_str());
}

void test_ha_model_run(void)
{
    RUN_TEST(test_ws_header_lengths);
    RUN_TEST(test_ws_decode_server_frames);
    RUN_TEST(test_ref_and_view_match);
    RUN_TEST(test_view_summaries);
    RUN_TEST(test_root_view_tiles_and_clock);
    RUN_TEST(test_sections_subview);
    RUN_TEST(test_glance_and_stack_flattened);
    RUN_TEST(test_root_links_to_other_views);
    RUN_TEST(test_lights);
    RUN_TEST(test_covers);
    RUN_TEST(test_climate_and_numbers);
    RUN_TEST(test_switches_and_others);
    RUN_TEST(test_changes);
    RUN_TEST(test_commands);
    RUN_TEST(test_icon_reference_form);
    RUN_TEST(test_camera_and_image_tiles);
    RUN_TEST(test_picture_glance_card);
    RUN_TEST(test_image_path);
    RUN_TEST(test_bell_rings);
    RUN_TEST(test_http_head);
    RUN_TEST(test_http_chunk_size);
    RUN_TEST(test_http_body_framing);
    RUN_TEST(test_arena_newest_block);
    RUN_TEST(test_arena_older_block);
    RUN_TEST(test_arena_peaks);
    RUN_TEST(test_arena_view_never_crashes);
    RUN_TEST(test_arena_huge_request);
    RUN_TEST(test_json_failed_parse_leaves_nothing);
    RUN_TEST(test_json_deep_card_is_cut);
    RUN_TEST(test_json_deep_attribute_keeps_the_rest);
    RUN_TEST(test_json_find_views);
}

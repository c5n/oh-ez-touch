/**
 * @file test_ha_visibility.cpp
 *
 * The visibility conditions of Lovelace cards (ha_visibility.cpp) and how
 * ha_view_build() applies them to a page: each condition type against the
 * frontend's rules, the three-valued result while states are unknown, the
 * tiles removed when the states arrive, the reload decisions, and the fixed
 * tables under conditions that do not fit.
 */
#include <stdio.h>
#include <string.h>
#include <string>

#include <unity.h>

#include "homeassistant/ha_model.hpp"
#include "homeassistant/ha_visibility.hpp"
#include "test_suites.hpp"

static struct ha_vis_s  vis;
static struct ha_page_s page;

/* The condition of one visibility list, given as JSON. */
static uint8_t parse(const char *json)
{
    JsonDocument doc;

    TEST_ASSERT_FALSE_MESSAGE(deserializeJson(doc, json, DeserializationOption::NestingLimit(32)),
                              json);

    return ha_vis_parse(&vis, doc.as<JsonVariantConst>(), HA_VIS_NONE);
}

static int eval(const char *json)
{
    return ha_vis_eval(&vis, parse(json));
}

static void fresh(void)
{
    ha_vis_init(&vis, 320, 240);
    strlcpy(vis.user_id, "u1", sizeof(vis.user_id));
}

/* Parse, then give the states: "id=state;id=state", and every other used
 * entity is missing. */
static int eval_with(const char *json, const char *states)
{
    uint8_t node = parse(json);
    char    buf[256];

    strlcpy(buf, states, sizeof(buf));

    for (char *tok = strtok(buf, ";"); tok != NULL; tok = strtok(NULL, ";"))
    {
        char *eq = strchr(tok, '=');

        TEST_ASSERT_NOT_NULL(eq);
        *eq = '\0';
        ha_vis_set_state(&vis, tok, eq + 1);
    }

    ha_vis_states_complete(&vis);

    return ha_vis_eval(&vis, node);
}

/* ------------------------------------------------------------- conditions */

static void test_state_conditions(void)
{
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"}]",
                                "light.a=on"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"}]",
                                "light.a=off"));

    /* A list, state_not. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"light.a\","
                                "\"state\":[\"off\",\"unavailable\"]}]",
                                "light.a=unavailable"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"light.a\","
                                "\"state_not\":[\"off\",\"unavailable\"]}]",
                                "light.a=off"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"light.a\",\"state_not\":\"off\"}]",
                                "light.a=on"));

    /* A value that names an entity matches that entity's state too. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"input_select.a\","
                                "\"state\":\"input_select.b\"}]",
                                "input_select.a=x;input_select.b=x"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"input_select.a\","
                                "\"state\":\"input_select.b\"}]",
                                "input_select.a=x;input_select.b=y"));

    /* An entity Home Assistant does not have is "unknown". */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"light.gone\",\"state\":\"unknown\"}]",
                                ""));

    /* A number as value is compared as text. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"sensor.n\",\"state\":5}]",
                                "sensor.n=5"));

    /* Neither state nor state_not: never. entity_id instead of entity. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN,
                      eval_with("[{\"condition\":\"state\",\"entity\":\"light.a\"}]", "light.a=on"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"condition\":\"state\",\"entity_id\":\"light.a\",\"state\":\"on\"}]",
                                "light.a=on"));

    /* The old format of the conditional card. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"entity\":\"light.a\",\"state_not\":\"on\"}]", "light.a=off"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN,
                      eval_with("[{\"entity\":\"sensor.t\",\"above\":25}]", "sensor.t=20"));
}

static void test_numeric_conditions(void)
{
    const char *above20 =
        "[{\"condition\":\"numeric_state\",\"entity\":\"sensor.t\",\"above\":20}]";
    const char *band =
        "[{\"condition\":\"numeric_state\",\"entity\":\"sensor.t\",\"above\":\"18.5\",\"below\":22}]";

    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, eval_with(above20, "sensor.t=22.5"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval_with(above20, "sensor.t=20"));   /* strict */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval_with(above20, "sensor.t=high")); /* no number */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval_with(above20, ""));              /* missing */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, eval_with(band, "sensor.t=21"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval_with(band, "sensor.t=22"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval_with(band, "sensor.t=18.5"));

    /* A bound that names an entity; one that is no number is left out. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"condition\":\"numeric_state\",\"entity\":\"sensor.t\","
                                "\"below\":\"input_number.limit\"}]",
                                "sensor.t=21;input_number.limit=21.5"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN,
                      eval_with("[{\"condition\":\"numeric_state\",\"entity\":\"sensor.t\","
                                "\"below\":\"input_number.limit\"}]",
                                "sensor.t=22;input_number.limit=21.5"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN,
                      eval_with("[{\"condition\":\"numeric_state\",\"entity\":\"sensor.t\","
                                "\"above\":\"lots\"}]",
                                "sensor.t=1"));

    /* No entity: no number. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval("[{\"condition\":\"numeric_state\",\"above\":1}]"));
}

static void test_logic_conditions(void)
{
    const char *or_ = "[{\"condition\":\"or\",\"conditions\":["
                      "{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"},"
                      "{\"condition\":\"state\",\"entity\":\"light.b\",\"state\":\"on\"}]}]";
    const char *not_ = "[{\"condition\":\"not\",\"conditions\":["
                       "{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"},"
                       "{\"condition\":\"state\",\"entity\":\"light.b\",\"state\":\"on\"}]}]";
    const char *and_ = "[{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"},"
                       "{\"condition\":\"state\",\"entity\":\"light.b\",\"state\":\"on\"}]";

    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, eval_with(or_, "light.a=off;light.b=on"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval_with(or_, "light.a=off;light.b=off"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval_with(and_, "light.a=on;light.b=off"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, eval_with(and_, "light.a=on;light.b=on"));

    /* not is "not all", as in the frontend: one of two off is enough. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, eval_with(not_, "light.a=on;light.b=off"));
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval_with(not_, "light.a=on;light.b=on"));

    /* Empty lists: and holds, or and not do not; no list: all three hold. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, eval("[{\"condition\":\"and\",\"conditions\":[]}]"));
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval("[{\"condition\":\"or\",\"conditions\":[]}]"));
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval("[{\"condition\":\"not\",\"conditions\":[]}]"));
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, eval("[{\"condition\":\"or\"}]"));
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, eval("[{\"condition\":\"not\"}]"));

    /* A kid that holds always: the or holds, the not of it alone does not. */
    TEST_ASSERT_EQUAL(HA_VIS_NONE,
                      parse("[{\"condition\":\"or\",\"conditions\":[{\"condition\":\"time\"},"
                            "{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"}]}]"));
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN,
                      eval("[{\"condition\":\"not\",\"conditions\":[{\"condition\":\"time\"}]}]"));
}

static void test_unknown_until_the_states_come(void)
{
    const char *or_ = "[{\"condition\":\"or\",\"conditions\":["
                      "{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"},"
                      "{\"condition\":\"state\",\"entity\":\"light.b\",\"state\":\"on\"}]}]";

    fresh();
    uint8_t node = parse(or_);

    TEST_ASSERT_EQUAL(HA_VIS_UNKNOWN, ha_vis_eval(&vis, node));

    /* One kid that holds decides the or, the other still unknown. */
    ha_vis_set_state(&vis, "light.b", "on");
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, ha_vis_eval(&vis, node));
    ha_vis_set_state(&vis, "light.b", "off");
    TEST_ASSERT_EQUAL(HA_VIS_UNKNOWN, ha_vis_eval(&vis, node));
    ha_vis_states_complete(&vis);
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, ha_vis_eval(&vis, node));

    /* A value that names an entity whose state is not known yet. */
    fresh();
    node = parse("[{\"condition\":\"state\",\"entity\":\"input_select.a\","
                 "\"state\":\"input_select.b\"}]");
    ha_vis_set_state(&vis, "input_select.a", "x");
    TEST_ASSERT_EQUAL(HA_VIS_UNKNOWN, ha_vis_eval(&vis, node));
    ha_vis_set_state(&vis, "input_select.b", "x");
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, ha_vis_eval(&vis, node));
}

static void test_screen_and_user(void)
{
    /* The frontend's choices for the screen condition, on 320x240. */
    const char *mobile = "(max-width: 767px)";
    const char *tablet = "(min-width: 768px) and (max-width: 1023px)";
    const char *desktop = "(min-width: 1024px) and (max-width: 1279px)";
    const char *wide = "(min-width: 1280px)";

    TEST_ASSERT_TRUE(ha_vis_media_matches(mobile, 320, 240));
    TEST_ASSERT_FALSE(ha_vis_media_matches(tablet, 320, 240));
    TEST_ASSERT_FALSE(ha_vis_media_matches(desktop, 320, 240));
    TEST_ASSERT_FALSE(ha_vis_media_matches(wide, 320, 240));
    TEST_ASSERT_TRUE(ha_vis_media_matches("(min-width: 1280px), (max-width: 400px)", 320, 240));
    TEST_ASSERT_TRUE(ha_vis_media_matches("screen and (orientation: landscape)", 320, 240));
    TEST_ASSERT_TRUE(ha_vis_media_matches("(orientation: portrait)", 240, 320));
    TEST_ASSERT_TRUE(ha_vis_media_matches("not print", 320, 240));
    TEST_ASSERT_TRUE(ha_vis_media_matches("(max-width: 20em)", 320, 240));
    TEST_ASSERT_TRUE(ha_vis_media_matches("(hover: none) and (pointer: coarse)", 320, 240));
    TEST_ASSERT_FALSE(ha_vis_media_matches("(prefers-color-scheme: dark)", 320, 240));
    TEST_ASSERT_FALSE(ha_vis_media_matches("(max-width: 767px", 320, 240));
    TEST_ASSERT_FALSE(ha_vis_media_matches("", 320, 240));
    TEST_ASSERT_FALSE(ha_vis_media_matches("(width >= 100px)", 320, 240));

    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_NONE,
                      parse("[{\"condition\":\"screen\",\"media_query\":\"(max-width: 767px)\"}]"));
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN,
                      eval("[{\"condition\":\"screen\",\"media_query\":\"(min-width: 1024px)\"}]"));
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval("[{\"condition\":\"screen\"}]"));

    TEST_ASSERT_EQUAL(HA_VIS_NONE, parse("[{\"condition\":\"user\",\"users\":[\"x\",\"u1\"]}]"));
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval("[{\"condition\":\"user\",\"users\":[\"x\"]}]"));
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval("[{\"condition\":\"user\"}]"));

    /* Without the user's id, no user condition holds. */
    vis.user_id[0] = '\0';
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval("[{\"condition\":\"user\",\"users\":[\"u1\"]}]"));
}

static void test_types_the_panel_does_not_evaluate(void)
{
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_NONE, parse("[{\"condition\":\"time\",\"after\":\"08:00\"}]"));
    TEST_ASSERT_EQUAL(HA_VIS_NONE, parse("[{\"condition\":\"location\",\"locations\":[\"home\"]}]"));
    TEST_ASSERT_EQUAL(HA_VIS_NONE, parse("[{\"condition\":\"view_columns\",\"min\":2}]"));
    TEST_ASSERT_EQUAL(HA_VIS_NONE,
                      parse("[{\"condition\":\"state\",\"entity\":\"light.a\",\"attribute\":\"x\","
                            "\"state\":\"1\"}]"));
    TEST_ASSERT_EQUAL(HA_VIS_NONE, parse("[]"));
    TEST_ASSERT_EQUAL(HA_VIS_NONE, parse("null"));
    TEST_ASSERT_EQUAL(0, vis.node_count);

    /* Any other type is a state condition, as in the frontend: without a
     * state it never holds. */
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, eval("[{\"condition\":\"sun\",\"after\":\"sunset\"}]"));
}

static void test_entity_ids(void)
{
    TEST_ASSERT_TRUE(ha_vis_is_entity_id("light.a"));
    TEST_ASSERT_TRUE(ha_vis_is_entity_id("input_number.limit_2"));
    TEST_ASSERT_FALSE(ha_vis_is_entity_id("21.5"));
    TEST_ASSERT_FALSE(ha_vis_is_entity_id("on"));
    TEST_ASSERT_FALSE(ha_vis_is_entity_id("light."));
    TEST_ASSERT_FALSE(ha_vis_is_entity_id(".a"));
    TEST_ASSERT_FALSE(ha_vis_is_entity_id("Light.A"));
    TEST_ASSERT_FALSE(ha_vis_is_entity_id(NULL));
}

/* ------------------------------------------------------------------ pages */

static const char *view_json =
    "{\"title\":\"Cond\",\"cards\":["
    /* 0: shown while light.a is on */
    "{\"type\":\"tile\",\"entity\":\"switch.one\","
    " \"visibility\":[{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"}]},"
    /* 1: a conditional card */
    "{\"type\":\"conditional\",\"conditions\":[{\"entity\":\"light.a\",\"state\":\"off\"}],"
    " \"card\":{\"type\":\"tile\",\"entity\":\"switch.two\"}},"
    /* 2: a stack whose visibility covers its cards */
    "{\"type\":\"vertical-stack\","
    " \"visibility\":[{\"condition\":\"numeric_state\",\"entity\":\"sensor.t\",\"above\":20}],"
    " \"cards\":[{\"type\":\"tile\",\"entity\":\"switch.three\"},"
    "            {\"type\":\"tile\",\"entity\":\"switch.four\"}]},"
    /* 3: an entities card with a conditional row */
    "{\"type\":\"entities\",\"entities\":[\"switch.five\","
    " {\"type\":\"conditional\",\"conditions\":[{\"entity\":\"light.a\",\"state\":\"on\"}],"
    "  \"row\":{\"entity\":\"switch.six\",\"name\":\"Six\"}}]},"
    /* 4: always */
    "{\"type\":\"tile\",\"entity\":\"switch.seven\"}"
    "]}";

static void build(const char *json, struct ha_vis_s *v)
{
    JsonDocument filter;
    JsonDocument doc;

    ha_view_filter(filter);
    TEST_ASSERT_FALSE(deserializeJson(doc, json, DeserializationOption::Filter(filter)));

    struct ha_view_s views[1] = {{"Home", "#0", false}};

    memset(&page, 0, sizeof(page));

    if (v != NULL)
        ha_vis_page_begin(v);

    ha_view_build(doc.as<JsonVariantConst>(), false, "", views, 1, &page, v);
}

static std::string tiles(void)
{
    std::string s;

    for (size_t i = 0; i < page.tile_count; i++)
    {
        if (page.tiles[i].kind == HA_TILE_BACK)
            continue;
        if (s.empty() == false)
            s += ",";
        s += page.tiles[i].entity;
    }

    return s;
}

static void test_view_with_conditions(void)
{
    JsonDocument filter;
    JsonDocument doc;

    ha_view_filter(filter);
    TEST_ASSERT_FALSE(deserializeJson(doc, view_json, DeserializationOption::Filter(filter)));
    TEST_ASSERT_TRUE(ha_vis_view_has_conditions(doc.as<JsonVariantConst>()));
    TEST_ASSERT_FALSE(ha_vis_view_has_conditions(doc["cards"][4]));

    /* Without a table, every card is shown, the conditional card's too. One
     * tile is the back tile, so the seventh entity has no room. */
    build(view_json, NULL);
    TEST_ASSERT_EQUAL_STRING("switch.one,switch.two,switch.three,switch.four,switch.five",
                             tiles().c_str());
    TEST_ASSERT_TRUE(page.cut);

    /* No state known yet: as without a table. */
    fresh();
    build(view_json, &vis);
    TEST_ASSERT_EQUAL_STRING("switch.one,switch.two,switch.three,switch.four,switch.five",
                             tiles().c_str());
    TEST_ASSERT_EQUAL_STRING("light.a", vis.entities[0].id);
    TEST_ASSERT_EQUAL_STRING("sensor.t", vis.entities[1].id);
    TEST_ASSERT_EQUAL(HA_VIS_F_USED, vis.entities[1].flags);

    /* The states arrive: light.a off, sensor.t 18. switch.one, three and
     * four go; there is room now for cards that had none, so: reload. */
    ha_vis_set_state(&vis, "light.a", "off");
    ha_vis_set_state(&vis, "sensor.t", "18");
    ha_vis_states_complete(&vis);
    TEST_ASSERT_TRUE(ha_page_apply_visibility(&page, &vis));
    TEST_ASSERT_EQUAL_STRING("switch.two,switch.five", tiles().c_str());
    TEST_ASSERT_FALSE(ha_vis_changed(&vis));

    /* The reload builds with the states it has: the hidden cards are left
     * out, and the room goes to the rest. */
    build(view_json, &vis);
    TEST_ASSERT_EQUAL_STRING("switch.two,switch.five,switch.seven", tiles().c_str());
    TEST_ASSERT_FALSE(page.cut);
    TEST_ASSERT_FALSE(ha_page_apply_visibility(&page, &vis));
    TEST_ASSERT_FALSE(ha_vis_changed(&vis));

    /* A state that changes no result: no reload. */
    TEST_ASSERT_TRUE(ha_vis_set_state(&vis, "sensor.t", "19"));
    TEST_ASSERT_FALSE(ha_vis_changed(&vis));

    /* sensor.t above 20: the stack comes. */
    ha_vis_set_state(&vis, "sensor.t", "21");
    TEST_ASSERT_TRUE(ha_vis_changed(&vis));
    build(view_json, &vis);
    TEST_ASSERT_EQUAL_STRING("switch.two,switch.three,switch.four,switch.five,switch.seven",
                             tiles().c_str());

    /* light.a on: switch.one and switch.six come, switch.two goes. */
    TEST_ASSERT_TRUE(ha_vis_set_state(&vis, "light.a", "on"));
    TEST_ASSERT_TRUE(ha_vis_changed(&vis));
    build(view_json, &vis);
    TEST_ASSERT_EQUAL_STRING("switch.one,switch.three,switch.four,switch.five,switch.six",
                             tiles().c_str());
    TEST_ASSERT_EQUAL_STRING("Six", page.tiles[5].name);
    TEST_ASSERT_TRUE(page.cut);
}

static void test_stale_state_left_a_card_out(void)
{
    fresh();

    /* The table remembers light.a off from an earlier page. */
    build(view_json, &vis);
    ha_vis_set_state(&vis, "light.a", "off");
    ha_vis_set_state(&vis, "sensor.t", "25");
    ha_vis_states_complete(&vis);
    build(view_json, &vis);
    TEST_ASSERT_EQUAL_STRING("switch.two,switch.three,switch.four,switch.five,switch.seven",
                             tiles().c_str());

    /* The page's own subscription says light.a is on: switch.two goes, and
     * switch.one, left out on the old state, holds now. */
    ha_vis_set_state(&vis, "light.a", "on");
    ha_vis_states_complete(&vis);
    TEST_ASSERT_TRUE(ha_page_apply_visibility(&page, &vis));
    TEST_ASSERT_EQUAL_STRING("switch.three,switch.four,switch.five,switch.seven",
                             tiles().c_str());
}

static void test_sections_and_links(void)
{
    const char *json =
        "{\"type\":\"sections\",\"sections\":["
        "{\"visibility\":[{\"condition\":\"user\",\"users\":[\"someone-else\"]}],"
        " \"cards\":[{\"type\":\"tile\",\"entity\":\"switch.hidden\"}]},"
        "{\"cards\":[{\"type\":\"tile\",\"entity\":\"switch.shown\"},"
        "  {\"type\":\"button\",\"name\":\"Media\","
        "   \"tap_action\":{\"action\":\"navigate\",\"navigation_path\":\"/x/media\"},"
        "   \"visibility\":[{\"condition\":\"state\",\"entity\":\"media_player.tv\",\"state\":\"playing\"}]}]}"
        "]}";

    fresh();
    build(json, &vis);
    TEST_ASSERT_EQUAL(3, page.tile_count); /* back, switch.shown, link */
    TEST_ASSERT_EQUAL(HA_TILE_LINK, page.tiles[2].kind);
    TEST_ASSERT_EQUAL(2, vis.card_count);  /* the section left out, the link */

    ha_vis_set_state(&vis, "media_player.tv", "idle");
    ha_vis_states_complete(&vis);
    TEST_ASSERT_FALSE(ha_page_apply_visibility(&page, &vis));
    TEST_ASSERT_EQUAL(2, page.tile_count);
    TEST_ASSERT_EQUAL_STRING("switch.shown", page.tiles[1].entity);

    ha_vis_set_state(&vis, "media_player.tv", "playing");
    TEST_ASSERT_TRUE(ha_vis_changed(&vis));
}

static void test_clock_frame_has_no_conditions(void)
{
    const char *json =
        "{\"cards\":[{\"type\":\"entities\",\"title\":\"Clock\","
        "  \"visibility\":[{\"condition\":\"screen\",\"media_query\":\"(min-width: 2000px)\"}],"
        "  \"entities\":[\"sensor.t\"]},"
        " {\"type\":\"tile\",\"entity\":\"switch.a\"}]}";
    JsonDocument filter;
    JsonDocument doc;

    ha_view_filter(filter);
    TEST_ASSERT_FALSE(deserializeJson(doc, json, DeserializationOption::Filter(filter)));

    struct ha_view_s views[1] = {{"Home", "#0", false}};

    fresh();
    ha_vis_page_begin(&vis);
    memset(&page, 0, sizeof(page));
    ha_view_build(doc.as<JsonVariantConst>(), true, "Clock", views, 1, &page, &vis);
    TEST_ASSERT_EQUAL(1, page.clock_count);
    TEST_ASSERT_EQUAL(1, page.tile_count);
    TEST_ASSERT_EQUAL(0, vis.card_count);
}

/* ----------------------------------------------------------------- limits */

static void test_entities_are_kept_and_reused(void)
{
    fresh();

    /* More entities than the table has: the ones past it hold. */
    std::string json = "[";

    for (int i = 0; i < HA_VIS_ENTITY_MAX + 2; i++)
    {
        char one[96];

        snprintf(one, sizeof(one), "%s{\"condition\":\"state\",\"entity\":\"light.l%d\",\"state\":\"on\"}",
                 i ? "," : "", i);
        json += one;
    }

    json += "]";

    uint8_t node = parse(json.c_str());

    TEST_ASSERT_EQUAL(2, vis.overflow);
    ha_vis_states_complete(&vis);
    TEST_ASSERT_EQUAL(HA_VIS_HIDDEN, ha_vis_eval(&vis, node));

    /* A new page: the entries no condition reads are taken again, and a
     * kept one keeps its state. */
    ha_vis_page_begin(&vis);
    ha_vis_set_state(&vis, "light.l0", "on");
    node = parse("[{\"condition\":\"state\",\"entity\":\"light.l0\",\"state\":\"on\"},"
                 "{\"condition\":\"state\",\"entity\":\"light.new\",\"state\":\"on\"}]");
    TEST_ASSERT_EQUAL(0, vis.overflow);
    TEST_ASSERT_EQUAL(HA_VIS_UNKNOWN, ha_vis_eval(&vis, node));
    TEST_ASSERT_FALSE(ha_vis_set_state(&vis, "light.l0", "on")); /* the same */
    TEST_ASSERT_TRUE(ha_vis_set_state(&vis, "light.new", "on"));
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, ha_vis_eval(&vis, node));

    /* A state of an entity no condition reads changes nothing. */
    TEST_ASSERT_FALSE(ha_vis_set_state(&vis, "light.l3", "off"));
    TEST_ASSERT_FALSE(ha_vis_set_state(&vis, "light.never", "off"));
}

static void test_limits_never_hide_wrongly(void)
{
    fresh();

    /* Nested deeper than the limit: the deep part holds. */
    std::string deep = "[";

    for (int i = 0; i < HA_VIS_DEPTH_MAX + 3; i++)
        deep += "{\"condition\":\"and\",\"conditions\":[";

    deep += "{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"}";

    for (int i = 0; i < HA_VIS_DEPTH_MAX + 3; i++)
        deep += "]}";

    deep += "]";
    TEST_ASSERT_EQUAL(HA_VIS_NONE, parse(deep.c_str()));
    TEST_ASSERT_TRUE(vis.overflow > 0);

    /* Many conditions: the node table fills, and what is past it holds. */
    fresh();

    uint8_t last = HA_VIS_NONE;

    for (int i = 0; i < HA_VIS_NODE_MAX + 5; i++)
        last = parse("[{\"condition\":\"screen\",\"media_query\":\"(min-width: 5000px)\"}]");

    TEST_ASSERT_EQUAL(HA_VIS_NONE, last);
    TEST_ASSERT_EQUAL(HA_VIS_NODE_MAX, vis.node_count);

    /* Long values: the text fills; a condition that lost values holds. */
    fresh();

    std::string longv = "[{\"condition\":\"state\",\"entity\":\"sensor.x\",\"state\":[";

    for (int i = 0; i < 40; i++)
    {
        longv += i ? "," : "";
        longv += "\"a-rather-long-state-value-number-";
        longv += std::to_string(i);
        longv += "\"";
    }

    longv += "]}]";
    TEST_ASSERT_EQUAL(HA_VIS_NONE, parse(longv.c_str()));
    TEST_ASSERT_TRUE(vis.text_used <= HA_VIS_TEXT_LEN);

    /* Wrong types everywhere: no crash, nothing hidden for it. */
    fresh();
    TEST_ASSERT_EQUAL(HA_VIS_NONE, parse("[5, \"x\", null, [1]]"));
    eval("[{\"condition\":5}]");
    eval("[{\"condition\":\"state\",\"entity\":5,\"state\":{}}]");
    eval("[{\"condition\":\"numeric_state\",\"entity\":\"sensor.a\",\"above\":[1],\"below\":{}}]");
    eval("[{\"condition\":\"or\",\"conditions\":5}]");
    eval("[{\"condition\":\"user\",\"users\":\"u1\"}]");
    eval("[{\"condition\":\"screen\",\"media_query\":\"((((\"}]");
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, ha_vis_eval(&vis, HA_VIS_NONE));
    TEST_ASSERT_EQUAL(HA_VIS_SHOWN, ha_vis_eval(&vis, 200));

    /* More tiles and cards than the card table follows. */
    fresh();
    ha_vis_page_begin(&vis);

    for (int i = 0; i < HA_VIS_CARD_MAX + 3; i++)
        ha_vis_track(&vis, 0, HA_VIS_NO_TILE);

    TEST_ASSERT_EQUAL(HA_VIS_CARD_MAX, vis.card_count);
}

void test_ha_visibility_run(void)
{
    RUN_TEST(test_state_conditions);
    RUN_TEST(test_numeric_conditions);
    RUN_TEST(test_logic_conditions);
    RUN_TEST(test_unknown_until_the_states_come);
    RUN_TEST(test_screen_and_user);
    RUN_TEST(test_types_the_panel_does_not_evaluate);
    RUN_TEST(test_entity_ids);
    RUN_TEST(test_view_with_conditions);
    RUN_TEST(test_stale_state_left_a_card_out);
    RUN_TEST(test_sections_and_links);
    RUN_TEST(test_clock_frame_has_no_conditions);
    RUN_TEST(test_entities_are_kept_and_reused);
    RUN_TEST(test_limits_never_hide_wrongly);
}

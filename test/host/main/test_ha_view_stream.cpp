/**
 * @file test_ha_view_stream.cpp
 *
 * A Lovelace view read a card at a time (ha_view_stream.hpp): the page is
 * the one ha_view_build() makes of the whole view, a view of any number of
 * cards fits a small pool, the order of the keys does not matter, a card
 * that is too large is passed over, and text that ends early never crashes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

#include <unity.h>

#include "homeassistant/ha_arena.hpp"
#include "homeassistant/ha_json.hpp"
#include "homeassistant/ha_model.hpp"
#include "homeassistant/ha_view_stream.hpp"
#include "homeassistant/ha_visibility.hpp"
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

/* A byte source over a text of a given length. */
struct TextSource
{
    TextSource(const char *text, size_t len) : p(text), end(text + len) {}
    explicit TextSource(const std::string &text) : p(text.data()), end(text.data() + text.size()) {}

    int read() { return (p < end) ? (unsigned char)*p++ : -1; }

    const char *p;
    const char *end;
};

/* What the connector's sink is, with the pool's size as a parameter. */
static uint8_t pool_mem[8192] __attribute__((aligned(8)));

/* A pool for one card and no more. ArduinoJson takes its slots a block at a
 * time, and on a 64-bit host one block is 4 KB: this is one block and the
 * strings of a card. */
#define SMALL_POOL 6144

struct TestSink
{
    enum match_e
    {
        NO,
        YES,
        MAYBE,
    };

    HaArena     arena;
    size_t      pool_size = sizeof(pool_mem);
    size_t      peak = 0;
    const char *want = "";
    match_e     match = YES;
    unsigned    too_large = 0;
    unsigned    cards = 0;
    unsigned    sections = 0;

    struct ha_view_builder_s b;

    void note_peak()
    {
        if (arena.peak() > peak)
            peak = arena.peak();
    }

    ArduinoJson::Allocator *pool()
    {
        note_peak();
        arena.begin(pool_mem, pool_size);
        return &arena;
    }

    bool build() { return match != NO; }

    void path(const char *p)
    {
        if (match == MAYBE)
            match = (strcmp(p, want) == 0) ? YES : NO;
    }

    void card(JsonVariantConst c)
    {
        cards++;
        ha_view_add_card(&b, c);
    }

    void section_begin()
    {
        sections++;
        ha_view_section_begin(&b);
    }

    void section_visibility(JsonVariantConst list) { ha_view_section_visibility(&b, list); }
    void section_end() { ha_view_section_end(&b); }
    void no_memory() { too_large++; }
};

static struct ha_page_s       page;
static struct ha_page_s       whole;
static struct ha_vis_s        vis;
static struct ha_vis_s        whole_vis;
static struct ha_view_head_s  head;
static const struct ha_view_s home[1] = {{"Home", "#0", false}};

/* Read `text` as a view into `page` through `sink`. */
static bool stream(const std::string &text, TestSink &sink, bool root, const char *clock,
                   struct ha_vis_s *v, size_t *cut = NULL)
{
    JsonDocument filter;
    TextSource   in(text);

    ha_card_filter(filter);
    memset(&page, 0, sizeof(page));

    if (v != NULL)
        ha_vis_page_begin(v);

    ha_view_begin(&sink.b, &page, root, clock, home, 1, v);

    bool ok = ha_view_read(in, sink, filter, &head, cut);

    sink.note_peak();

    if (ok)
    {
        /* Read to the view's last byte and no further. */
        TEST_ASSERT_EQUAL_PTR(in.end, in.p);
        ha_view_end(&sink.b, head.title, home, 1);
    }

    return ok;
}

/* The same view, whole, into `whole`. */
static void build_whole(const std::string &text, bool root, const char *clock, struct ha_vis_s *v)
{
    JsonDocument filter;
    JsonDocument doc;

    ha_view_filter(filter);
    TEST_ASSERT_FALSE(deserializeJson(doc, text, DeserializationOption::Filter(filter)));

    memset(&whole, 0, sizeof(whole));

    if (v != NULL)
        ha_vis_page_begin(v);

    ha_view_build(doc.as<JsonVariantConst>(), root, clock, home, 1, &whole, v);
}

static std::string tiles(void)
{
    std::string s;

    for (size_t i = 0; i < page.tile_count; i++)
    {
        if (page.tiles[i].kind == HA_TILE_BACK)
            continue;
        if (s.empty() == false)
            s += " ";

        const char *dot = strchr(page.tiles[i].entity, '.');

        s += (dot != NULL) ? dot + 1 : page.tiles[i].view;
    }

    return s;
}

static std::string tile_cards(int count)
{
    std::string view = "{\"title\":\"Cards\",\"path\":\"cards\",\"cards\":[";

    for (int i = 0; i < count; i++)
    {
        char card[200];

        snprintf(card, sizeof(card),
                 "%s{\"type\":\"tile\",\"entity\":\"switch.entity_%03d\","
                 "\"name\":\"Card %03d with a longer name\","
                 "\"tap_action\":{\"action\":\"more-info\"},\"vertical\":false}",
                 (i > 0) ? "," : "", i, i);
        view += card;
    }

    return view + "]}";
}

/* ------------------------------------------------- the same page as whole */

/* Every view of the fixture dashboard, as the root and below it. */
static void test_fixture_views_match_whole(void)
{
    std::string  text = load("ha_dashboard.json");
    JsonDocument all;

    TEST_ASSERT_FALSE(deserializeJson(all, text));

    size_t index = 0;

    for (JsonVariantConst v : all["result"]["views"].as<JsonArrayConst>())
    {
        std::string one;

        serializeJsonPretty(v, one);

        for (int root = 0; root < 2; root++)
        {
            TestSink sink;

            sink.pool_size = SMALL_POOL;
            build_whole(one, root != 0, "Clock", NULL);
            TEST_ASSERT_TRUE(stream(one, sink, root != 0, "Clock", NULL));
            TEST_ASSERT_EQUAL(0, sink.too_large);
            TEST_ASSERT_EQUAL_MEMORY(&whole, &page, sizeof(page));
            TEST_ASSERT_EQUAL_STRING(v["title"] | "", head.title);
            TEST_ASSERT_EQUAL_STRING(v["path"] | "", head.path);
            TEST_ASSERT_EQUAL(v["subview"] | false, head.subview);
        }

        index++;
    }

    TEST_ASSERT_EQUAL(3, index);
}

static const char *view_conditions =
    "{\"title\":\"Conditions\",\"type\":\"sections\",\"sections\":["
    "{\"visibility\":[{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"}],"
    " \"cards\":[{\"type\":\"tile\",\"entity\":\"switch.one\"},"
    "  {\"type\":\"tile\",\"entity\":\"switch.two\","
    "   \"visibility\":[{\"condition\":\"numeric_state\",\"entity\":\"sensor.t\",\"above\":20}]}]},"
    "{\"cards\":[{\"type\":\"conditional\","
    "   \"conditions\":[{\"entity\":\"light.a\",\"state\":\"off\"}],"
    "   \"card\":{\"type\":\"tile\",\"entity\":\"switch.three\"}},"
    "  {\"type\":\"entities\",\"entities\":[\"switch.four\","
    "   {\"type\":\"conditional\",\"conditions\":[{\"entity\":\"light.a\",\"state\":\"on\"}],"
    "    \"row\":{\"entity\":\"switch.five\"}}]}]},"
    "{\"cards\":[{\"type\":\"vertical-stack\","
    "   \"visibility\":[{\"condition\":\"or\",\"conditions\":["
    "     {\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"},"
    "     {\"condition\":\"state\",\"entity\":\"sensor.t\",\"state_not\":\"5\"}]}],"
    "   \"cards\":[{\"type\":\"tile\",\"entity\":\"switch.six\"},"
    "             {\"type\":\"tile\",\"entity\":\"switch.seven\"}]}]}"
    "]}";

/* Conditions before the cards they cover: the table is the same too, for
 * states that are unknown, that show and that hide. */
static void test_conditions_match_whole(void)
{
    static const char *const states[][2] = {{NULL, NULL}, {"on", "25"}, {"off", "5"}, {"on", "5"}};

    for (size_t i = 0; i < sizeof(states) / sizeof(states[0]); i++)
    {
        ha_vis_init(&vis, 320, 240);
        ha_vis_init(&whole_vis, 320, 240);

        for (int pass = 0; pass < 2; pass++)
        {
            TestSink sink;

            sink.pool_size = SMALL_POOL;
            build_whole(view_conditions, false, "", &whole_vis);
            TEST_ASSERT_TRUE(stream(view_conditions, sink, false, "", &vis));
            TEST_ASSERT_EQUAL(0, sink.too_large);
            TEST_ASSERT_EQUAL_MEMORY(&whole, &page, sizeof(page));
            TEST_ASSERT_EQUAL_MEMORY(&whole_vis, &vis, sizeof(vis));

            /* The second pass builds with the states known. */
            if (states[i][0] != NULL)
            {
                ha_vis_set_state(&vis, "light.a", states[i][0]);
                ha_vis_set_state(&vis, "sensor.t", states[i][1]);
                ha_vis_set_state(&whole_vis, "light.a", states[i][0]);
                ha_vis_set_state(&whole_vis, "sensor.t", states[i][1]);
            }
        }
    }
}

/* The cut at HA_JSON_DEPTH is where it was with the view at the top: the
 * target of the action, 11 levels down, is left out and the tile is there. */
static void test_deep_card_is_cut_at_the_same_depth(void)
{
    const char *view =
        "{\"title\":\"Deep\",\"path\":\"deep\",\"type\":\"sections\",\"sections\":[{\"cards\":["
        "{\"type\":\"vertical-stack\",\"cards\":[{\"type\":\"horizontal-stack\",\"cards\":["
        "{\"type\":\"tile\",\"entity\":\"light.ceiling_lights\",\"name\":\"Ceiling\","
        "\"tap_action\":{\"action\":\"perform-action\",\"perform_action\":\"light.toggle\","
        "\"target\":{\"entity_id\":[\"light.ceiling_lights\",\"light.kitchen\"]}}}]}]}]}]}";

    TestSink sink;
    size_t   cut = 0;

    TEST_ASSERT_TRUE(stream(view, sink, false, "", NULL, &cut));
    TEST_ASSERT_EQUAL(1, cut);
    TEST_ASSERT_EQUAL_STRING("ceiling_lights", tiles().c_str());
}

/* ------------------------------------------------------------ the pool */

/* What the change is for: the pool holds one card, so the number of cards
 * does not matter. Whole, 45 such cards were the limit of a 7.6 KB pool on
 * the panel. */
static void test_many_cards_fit_a_small_pool(void)
{
    static const int counts[] = {1, 6, 7, 50, 500};
    size_t           one_card = 0;

    for (size_t i = 0; i < sizeof(counts) / sizeof(counts[0]); i++)
    {
        TestSink sink;

        sink.pool_size = SMALL_POOL;
        TEST_ASSERT_TRUE(stream(tile_cards(counts[i]), sink, true, "", NULL));
        TEST_ASSERT_EQUAL(0, sink.too_large);
        TEST_ASSERT_EQUAL(counts[i], sink.cards);
        TEST_ASSERT_EQUAL((counts[i] < ITEM_COUNT_MAX) ? counts[i] : ITEM_COUNT_MAX,
                          page.tile_count);
        TEST_ASSERT_EQUAL(counts[i] > ITEM_COUNT_MAX, page.cut);
        TEST_ASSERT_EQUAL_STRING("switch.entity_000", page.tiles[0].entity);
        TEST_ASSERT_EQUAL_STRING("Cards", page.title);

        /* The peak is one card's, whatever the count. */
        if (i == 0)
            one_card = sink.peak;

        TEST_ASSERT_EQUAL(one_card, sink.peak);
    }
}

/* A card that is larger than the pool is reported and passed over: the
 * cards after it are read from the right place. Every pool size, from one
 * that fits nothing to one that fits all. */
static void test_card_larger_than_the_pool(void)
{
    std::string big = "{\"type\":\"entities\",\"entities\":[";

    for (int i = 0; i < 40; i++)
    {
        char row[96];

        snprintf(row, sizeof(row), "%s{\"entity\":\"sensor.row_%02d\",\"name\":\"A \\\"row\\\" ]} %02d\"}",
                 (i > 0) ? "," : "", i, i);
        big += row;
    }

    big += "]}";

    std::string view = "{\"cards\":[{\"type\":\"tile\",\"entity\":\"switch.first\"}," + big
                       + ",{\"type\":\"tile\",\"entity\":\"switch.last\"}],\"title\":\"After\"}";

    bool passed_over = false;
    bool loaded = false;

    for (size_t size = 16; size <= sizeof(pool_mem); size += 8)
    {
        TestSink sink;

        sink.pool_size = size;
        TEST_ASSERT_TRUE(stream(view, sink, false, "", NULL));
        TEST_ASSERT_TRUE_MESSAGE(sink.peak <= size, "peak");

        if (sink.too_large == 0)
        {
            TEST_ASSERT_EQUAL(3, sink.cards);
            TEST_ASSERT_EQUAL_STRING("After", head.title);
            TEST_ASSERT_EQUAL(ITEM_COUNT_MAX, page.tile_count);
            loaded = true;
        }
        else if (sink.cards == 2)
        {
            /* Only the large card did not fit. */
            TEST_ASSERT_EQUAL(1, sink.too_large);
            TEST_ASSERT_EQUAL_STRING("first last", tiles().c_str());
            TEST_ASSERT_EQUAL_STRING("After", head.title);
            passed_over = true;
        }
    }

    TEST_ASSERT_TRUE_MESSAGE(passed_over, "never passed over");
    TEST_ASSERT_TRUE_MESSAGE(loaded, "never loaded");
}

/* ------------------------------------------------------ the order of keys */

/* The path after the cards: a view wanted by its path is built before the
 * path says whether it is the one. */
static void test_path_after_the_cards(void)
{
    const char *view = "{\"cards\":[{\"type\":\"tile\",\"entity\":\"switch.a\"}],"
                       "\"subview\":true,\"path\":\"media\",\"title\":\"Media\","
                       "\"sections\":[{\"cards\":[{\"type\":\"tile\",\"entity\":\"switch.b\"}]}]}";

    TestSink yes;

    yes.match = TestSink::MAYBE;
    yes.want = "media";
    TEST_ASSERT_TRUE(stream(view, yes, false, "", NULL));
    TEST_ASSERT_EQUAL(TestSink::YES, yes.match);
    TEST_ASSERT_EQUAL_STRING("a b", tiles().c_str());
    TEST_ASSERT_EQUAL_STRING("Media", page.title);
    TEST_ASSERT_EQUAL_STRING("media", head.path);
    TEST_ASSERT_TRUE(head.has_path);
    TEST_ASSERT_TRUE(head.subview);

    /* Another view: built up to the path, and nothing is parsed after it. */
    TestSink no;

    no.match = TestSink::MAYBE;
    no.want = "outside";
    TEST_ASSERT_TRUE(stream(view, no, false, "", NULL));
    TEST_ASSERT_EQUAL(TestSink::NO, no.match);
    TEST_ASSERT_EQUAL(1, no.cards);
    TEST_ASSERT_EQUAL(0, no.sections);

    /* A view that is not wanted: no card is parsed, the head is read. */
    TestSink skip;

    skip.match = TestSink::NO;
    TEST_ASSERT_TRUE(stream(view, skip, false, "", NULL));
    TEST_ASSERT_EQUAL(0, skip.cards);
    TEST_ASSERT_EQUAL(0, skip.sections);
    TEST_ASSERT_EQUAL_STRING("Media", head.title);
    TEST_ASSERT_EQUAL_STRING("media", head.path);

    /* No path at all. */
    TestSink none;

    TEST_ASSERT_TRUE(stream("{\"title\":\"T\",\"path\":null,\"subview\":false}", none, false, "",
                            NULL));
    TEST_ASSERT_FALSE(head.has_path);
    TEST_ASSERT_FALSE(head.subview);
    TEST_ASSERT_EQUAL_STRING("T", head.title);
}

static std::string section_view(bool visibility_first)
{
    const char *vis_list = "\"visibility\":[{\"condition\":\"state\",\"entity\":\"light.a\","
                           "\"state\":\"on\"}]";
    const char *cards = "\"cards\":[{\"type\":\"tile\",\"entity\":\"switch.one\"},"
                        "{\"type\":\"tile\",\"entity\":\"switch.two\","
                        "\"visibility\":[{\"condition\":\"state\",\"entity\":\"light.b\","
                        "\"state\":\"on\"}]},"
                        "{\"type\":\"tile\",\"entity\":\"switch.three\"},"
                        "{\"type\":\"tile\",\"entity\":\"switch.four\"},"
                        "{\"type\":\"tile\",\"entity\":\"switch.five\"}]";

    std::string s = "{\"title\":\"S\",\"sections\":[{\"type\":\"grid\",";

    s += visibility_first ? vis_list : cards;
    s += ",\"column_span\":1,";
    s += visibility_first ? cards : vis_list;
    s += "},{\"cards\":[{\"type\":\"tile\",\"entity\":\"switch.six\"},"
         "{\"type\":\"tile\",\"entity\":\"switch.seven\"}]}]}";

    return s;
}

/* A section whose visibility comes after its cards, as the dashboard editor
 * stores it: the page on screen is the one of the other order, at the first
 * load and after the states have come. */
static void test_section_visibility_after_the_cards(void)
{
    static const char *const cases[][3] = {
        /* light.a, light.b, the tiles */
        {"on", "on", "one two three four five"},
        {"on", "off", "one three four five six"},
        {"off", "on", "six seven"},
        {"off", "off", "six seven"},
    };

    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
    {
        for (int first = 0; first < 2; first++)
        {
            ha_vis_init(&vis, 320, 240);

            /* The first load: no state is known, every card is built, and
             * the states then take the hidden ones away. */
            TestSink a;

            TEST_ASSERT_TRUE(stream(section_view(first != 0), a, false, "", &vis));
            TEST_ASSERT_EQUAL_STRING("one two three four five", tiles().c_str());
            TEST_ASSERT_TRUE(page.cut);

            ha_vis_set_state(&vis, "light.a", cases[i][0]);
            ha_vis_set_state(&vis, "light.b", cases[i][1]);

            bool reload = ha_page_apply_visibility(&page, &vis);

            /* A tile went from a full page: loaded again. */
            TEST_ASSERT_EQUAL(i != 0, reload);

            /* The load with the states known is the page to show, and it
             * asks for no further load. */
            TestSink b;

            TEST_ASSERT_TRUE(stream(section_view(first != 0), b, false, "", &vis));
            TEST_ASSERT_EQUAL_STRING(cases[i][2], tiles().c_str());
            TEST_ASSERT_FALSE(ha_page_apply_visibility(&page, &vis));
            TEST_ASSERT_EQUAL_STRING(cases[i][2], tiles().c_str());
            TEST_ASSERT_FALSE(ha_vis_changed(&vis));
            TEST_ASSERT_EQUAL(0, vis.overflow);

            /* The section comes back, or goes: the page is loaded again. */
            ha_vis_set_state(&vis, "light.a", (cases[i][0][1] == 'n') ? "off" : "on");
            TEST_ASSERT_TRUE(ha_vis_changed(&vis));
        }
    }
}

/* A hidden section that came with its cards first leaves the clock items
 * and the cut flag as they were before it. */
static void test_hidden_section_is_taken_back(void)
{
    const char *view =
        "{\"sections\":["
        "{\"cards\":[{\"type\":\"tile\",\"entity\":\"switch.one\"}]},"
        "{\"cards\":[{\"type\":\"entities\",\"title\":\"Clock\",\"entities\":[\"sensor.t\"]},"
        "  {\"type\":\"entities\",\"entities\":[\"switch.a\",\"switch.b\",\"switch.c\","
        "   \"switch.d\",\"switch.e\",\"switch.f\",\"switch.g\"]}],"
        " \"visibility\":[{\"condition\":\"state\",\"entity\":\"light.a\",\"state\":\"on\"}]},"
        "{\"cards\":[{\"type\":\"tile\",\"entity\":\"switch.two\"}]}]}";

    ha_vis_init(&vis, 320, 240);
    ha_vis_set_state(&vis, "light.a", "off");

    /* Known only once a condition has used the entity. */
    TestSink first;

    TEST_ASSERT_TRUE(stream(view, first, true, "Clock", &vis));
    ha_vis_set_state(&vis, "light.a", "off");

    TestSink sink;

    TEST_ASSERT_TRUE(stream(view, sink, true, "Clock", &vis));
    TEST_ASSERT_EQUAL_STRING("one two", tiles().c_str());
    TEST_ASSERT_FALSE(page.cut);
    TEST_ASSERT_EQUAL(0, page.clock_count);
    TEST_ASSERT_EQUAL(1, vis.card_count);
    TEST_ASSERT_EQUAL(HA_VIS_NO_TILE, vis.cards[0].tile);

    ha_vis_set_state(&vis, "light.a", "on");
    TEST_ASSERT_TRUE(ha_vis_changed(&vis));

    TestSink shown;

    TEST_ASSERT_TRUE(stream(view, shown, true, "Clock", &vis));
    TEST_ASSERT_EQUAL_STRING("one a b c d e", tiles().c_str());
    TEST_ASSERT_TRUE(page.cut);
    TEST_ASSERT_EQUAL(1, page.clock_count);
}

/* ------------------------------------------------------- what is skipped */

/* Everything the reader does not parse, in the places where it can be:
 * strings with brackets, quotes and escapes, numbers, literals, nested
 * values, a key longer than any it knows, elements that are no objects. */
static void test_skips_what_it_does_not_read(void)
{
    const char *view =
        " { \"type\" : \"sections\" , \"icon\":\"mdi:a\\\"]}\\\\\",\"max_columns\":4,"
        "\"dense_section_placement\":true,\"background\":{\"image\":\"/a]b}\",\"x\":[1,[2,{}]]},"
        "\"a_key_that_is_longer_than_any_the_reader_knows\":null,"
        "\"t\\u0069tle\":\"not the title\","
        "\"badges\":[{\"type\":\"entity\",\"entity\":\"sensor.t\"},\"sensor.u\"],"
        "\"title\":\"T \\\"q\\\" \\u00e4\",\"subview\" : true ,"
        "\"cards\":[null,7,\"x\",[{\"type\":\"tile\",\"entity\":\"switch.no\"}],"
        " {\"type\":\"tile\",\"entity\":\"switch.one\"} , -1.5e3,true],"
        "\"sections\":[null,3,{\"type\":\"grid\",\"cards\":7,\"visibility\":null},"
        " {\"visibility\":{\"condition\":\"state\"},\"title\":\"x\",\"cards\":["
        "  \"y\",{\"type\":\"tile\",\"entity\":\"switch.two\"}],\"column_span\":2}],"
        "\"path\":\"p\"}";

    TestSink sink;

    TEST_ASSERT_TRUE(stream(view, sink, false, "", NULL));
    TEST_ASSERT_EQUAL_STRING("one two", tiles().c_str());
    TEST_ASSERT_EQUAL_STRING("T \"q\" \xc3\xa4", head.title);
    TEST_ASSERT_EQUAL_STRING("p", head.path);
    TEST_ASSERT_TRUE(head.subview);
    TEST_ASSERT_EQUAL(2, sink.cards);
    TEST_ASSERT_EQUAL(2, sink.sections);

    /* A view that is no object is no view. */
    TestSink     other;
    JsonDocument filter;
    TextSource   null_view("null", 4);

    ha_card_filter(filter);
    TEST_ASSERT_FALSE(ha_view_read(null_view, other, filter, &head));
}

/* A title and a path longer than their fields are cut, not an error; a
 * title longer than the pool is left out. */
static void test_long_strings(void)
{
    std::string view = "{\"title\":\"" + std::string(100, 'T') + "\",\"path\":\""
                       + std::string(100, 'p') + "\",\"cards\":["
                         "{\"type\":\"tile\",\"entity\":\"switch.one\"}]}";

    TestSink sink;

    TEST_ASSERT_TRUE(stream(view, sink, false, "", NULL));
    TEST_ASSERT_EQUAL(sizeof(head.title) - 1, strlen(head.title));
    TEST_ASSERT_EQUAL(sizeof(head.path) - 1, strlen(head.path));
    TEST_ASSERT_EQUAL_STRING("one", tiles().c_str());

    TestSink small;

    small.pool_size = 64;
    TEST_ASSERT_TRUE(stream(view, small, false, "", NULL));
    TEST_ASSERT_EQUAL_STRING("", head.title);
    TEST_ASSERT_TRUE(small.too_large >= 2);
}

/* Text that ends anywhere: false, and nothing read past the end. Run under
 * AddressSanitizer, this is the test for the hand-written walk. */
static void test_text_that_ends_early(void)
{
    const std::string texts[] = {section_view(false), section_view(true), view_conditions,
                                 tile_cards(3)};

    for (const std::string &text : texts)
    {
        JsonDocument filter;

        ha_card_filter(filter);

        for (size_t len = 0; len < text.size(); len++)
        {
            /* A copy of exactly `len` bytes, so that a read past the end is
             * a read past an allocation. */
            char *copy = (char *)malloc(len ? len : 1);

            TEST_ASSERT_NOT_NULL(copy);
            memcpy(copy, text.data(), len);

            TestSink   sink;
            TextSource in(copy, len);

            sink.pool_size = SMALL_POOL;
            ha_vis_init(&vis, 320, 240);
            memset(&page, 0, sizeof(page));
            ha_view_begin(&sink.b, &page, false, "", home, 1, &vis);
            TEST_ASSERT_FALSE(ha_view_read(in, sink, filter, &head));
            TEST_ASSERT_TRUE(page.tile_count <= ITEM_COUNT_MAX);
            free(copy);
        }
    }
}

void test_ha_view_stream_run(void)
{
    RUN_TEST(test_fixture_views_match_whole);
    RUN_TEST(test_conditions_match_whole);
    RUN_TEST(test_deep_card_is_cut_at_the_same_depth);
    RUN_TEST(test_many_cards_fit_a_small_pool);
    RUN_TEST(test_card_larger_than_the_pool);
    RUN_TEST(test_path_after_the_cards);
    RUN_TEST(test_section_visibility_after_the_cards);
    RUN_TEST(test_hidden_section_is_taken_back);
    RUN_TEST(test_skips_what_it_does_not_read);
    RUN_TEST(test_long_strings);
    RUN_TEST(test_text_that_ends_early);
}

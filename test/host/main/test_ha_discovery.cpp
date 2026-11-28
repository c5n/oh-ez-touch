/**
 * @file test_ha_discovery.cpp
 *
 * Home Assistant MQTT discovery and the firmware update entity, the pure
 * parts: mqtt/ha_discovery.cpp (configs, release announcements, versions)
 * and ota/ota_check.c (the image head and the target marker).
 *
 * The configs are parsed back with ArduinoJson: what matters is that Home
 * Assistant reads valid JSON with the right keys, not the byte order.
 */
#include <stdio.h>
#include <string.h>

#include <ArduinoJson.h>
#include <unity.h>

#include "mqtt/ha_discovery.hpp"
#include "ota/ota_check.h"
#include "test_suites.hpp"

static const struct ha_device_s test_dev = {
    "panel-1", "oheztouch/panel-1", "panel-1", "ArduiTouch-HA", "0.96 (23e865d)",
    "http://10.0.0.5/",
};

/* ------------------------------------------------------------------- names */

static void test_node_id(void)
{
    char out[HA_NODE_MAX];

    ha_node_id("arduitouch-ke-ws2-retro", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("arduitouch-ke-ws2-retro", out);

    ha_node_id("a.b c/d+#", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("a_b_c_d__", out);

    ha_node_id("", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("oheztouch", out);

    ha_node_id(NULL, out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("oheztouch", out);

    /* Cut, never overrun. */
    char small[5];

    ha_node_id("abcdefgh", small, sizeof(small));
    TEST_ASSERT_EQUAL_STRING("abcd", small);
}

static void test_node_from_mac(void)
{
    char out[HA_NODE_MAX];

    /* The MAC decides, the hostname does not: a renamed panel keeps its
     * entities. */
    ha_node_from_mac("24:6F:28:A1:B2:C3", "panel-1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("oheztouch_246f28a1b2c3", out);

    ha_node_from_mac("24:6f:28:a1:b2:c3", "renamed", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("oheztouch_246f28a1b2c3", out);

    /* No usable MAC: the hostname. */
    ha_node_from_mac("", "panel-1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("panel-1", out);

    ha_node_from_mac(NULL, "panel-1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("panel-1", out);

    ha_node_from_mac("00:00:00:00:00:00", "panel-1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("panel-1", out);

    ha_node_from_mac("24:6f:28:a1:b2", "panel-1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("panel-1", out);

    ha_node_from_mac("24:6f:28:a1:b2:c3:d4", "panel-1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("panel-1", out);

    ha_node_from_mac("zz:6f:28:a1:b2:c3", "panel-1", out, sizeof(out));
    TEST_ASSERT_EQUAL_STRING("panel-1", out);
}

static void test_config_topic(void)
{
    char out[96];

    TEST_ASSERT_TRUE(ha_config_topic(out, sizeof(out), "homeassistant", "sensor", "panel-1",
                                     "temperature"));
    TEST_ASSERT_EQUAL_STRING("homeassistant/sensor/panel-1/temperature/config", out);

    char small[16];

    TEST_ASSERT_FALSE(ha_config_topic(small, sizeof(small), "homeassistant", "sensor",
                                      "panel-1", "temperature"));
}

static void test_version_label(void)
{
    char out[32];

    ha_version_label(out, sizeof(out), 0, 96, "23e865d4a1b2c3d4e5f60718293a4b5c6d7e8f90");
    TEST_ASSERT_EQUAL_STRING("0.96 (23e865d)", out);

    ha_version_label(out, sizeof(out), 1, 5, "");
    TEST_ASSERT_EQUAL_STRING("1.05", out);

    ha_version_label(out, sizeof(out), 0, 96, "unknown");
    TEST_ASSERT_EQUAL_STRING("0.96", out);
}

/* ------------------------------------------------------------------ configs */

static void test_config_sensor(void)
{
    char                     out[HA_CONFIG_MAX];
    const struct ha_entity_s ent = {"sensor", "temperature", "Temperature",
                                    "sensor/temperature", NULL, "temperature", "\xc2\xb0" "C",
                                    "measurement", NULL, NULL, "\"sug_dsp_prc\":1"};

    TEST_ASSERT_TRUE(ha_config_payload(out, sizeof(out), &test_dev, &ent));

    JsonDocument doc;

    TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, out).code());
    TEST_ASSERT_EQUAL_STRING("oheztouch/panel-1", doc["~"]);
    TEST_ASSERT_EQUAL_STRING("Temperature", doc["name"]);
    TEST_ASSERT_EQUAL_STRING("panel-1_temperature", doc["uniq_id"]);
    TEST_ASSERT_EQUAL_STRING("~/sensor/temperature", doc["stat_t"]);
    TEST_ASSERT_EQUAL_STRING("~/status", doc["avty_t"]);
    TEST_ASSERT_EQUAL_STRING("temperature", doc["dev_cla"]);
    TEST_ASSERT_EQUAL_STRING("\xc2\xb0" "C", doc["unit_of_meas"]);
    TEST_ASSERT_EQUAL_STRING("measurement", doc["stat_cla"]);
    TEST_ASSERT_EQUAL(1, doc["sug_dsp_prc"].as<int>());
    TEST_ASSERT_TRUE(doc["cmd_t"].isNull());
    TEST_ASSERT_TRUE(doc["ent_cat"].isNull());

    TEST_ASSERT_EQUAL_STRING("panel-1", doc["dev"]["ids"][0]);
    TEST_ASSERT_EQUAL_STRING("panel-1", doc["dev"]["name"]);
    TEST_ASSERT_EQUAL_STRING("ArduiTouch-HA", doc["dev"]["mdl"]);
    TEST_ASSERT_EQUAL_STRING("0.96 (23e865d)", doc["dev"]["sw"]);
    TEST_ASSERT_EQUAL_STRING("http://10.0.0.5/", doc["dev"]["cu"]);
    TEST_ASSERT_EQUAL_STRING("oh-ez-touch", doc["o"]["name"]);
}

static void test_config_escapes(void)
{
    char               out[HA_CONFIG_MAX];
    struct ha_device_s dev = test_dev;

    /* A base topic is free text: a quote or a backslash in it must not end
     * the JSON string. */
    dev.prefix = "ho\"me\\x/panel-1";
    dev.url = NULL;

    const struct ha_entity_s ent = {"switch", "relay_1", "Relay 1", "relay/1", "relay/1/set",
                                    NULL,     NULL,      NULL,      NULL,      NULL, NULL};

    TEST_ASSERT_TRUE(ha_config_payload(out, sizeof(out), &dev, &ent));

    JsonDocument doc;

    TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, out).code());
    TEST_ASSERT_EQUAL_STRING("ho\"me\\x/panel-1", doc["~"]);
    TEST_ASSERT_EQUAL_STRING("~/relay/1/set", doc["cmd_t"]);
    TEST_ASSERT_TRUE(doc["dev"]["cu"].isNull());
}

static void test_config_overflow(void)
{
    char                     out[64];
    const struct ha_entity_s ent = {"sensor", "heap", "Free heap", "system/heap", NULL,
                                    NULL,     NULL,   NULL,        NULL,          NULL, NULL};

    TEST_ASSERT_FALSE(ha_config_payload(out, sizeof(out), &test_dev, &ent));
}

/* The longest config the firmware builds: the update entity, with a 31
 * character hostname and base topic. HA_CONFIG_MAX must hold it. */
static void test_config_longest_fits(void)
{
    char               out[HA_CONFIG_MAX];
    char               prefix[64];
    const char        *host = "abcdefghijabcdefghijabcdefghij1";
    struct ha_device_s dev = test_dev;

    snprintf(prefix, sizeof(prefix), "%s/%s", "abcdefghijabcdefghijabcdefghij1", host);

    dev.node = host;
    dev.prefix = prefix;
    dev.name = host;
    dev.model = "ArduiTouchJTAG-HA";
    dev.url = "http://255.255.255.255/";

    const struct ha_entity_s ent = {"update",   "firmware", "Firmware", "update/state",
                                    "update/install", "firmware", NULL, NULL, "config", NULL,
                                    "\"pl_inst\":\"install\""};

    TEST_ASSERT_TRUE(ha_config_payload(out, sizeof(out), &dev, &ent));
    TEST_ASSERT_LESS_THAN(HA_CONFIG_MAX - 128, strlen(out));

    /* The LED light, the other long one: its extra members repeat topics. */
    const struct ha_entity_s led = {
        "light", "led_green", "LED green", "led/green", "led/green/set", NULL, NULL, NULL, NULL,
        NULL,
        "\"bri_cmd_t\":\"~/led/green/set\",\"bri_stat_t\":\"~/led/green\",\"bri_scl\":100,"
        "\"on_cmd_type\":\"brightness\","
        "\"stat_val_tpl\":\"{{ 'ON' if value|int(0) > 0 else 'OFF' }}\""};

    TEST_ASSERT_TRUE(ha_config_payload(out, sizeof(out), &dev, &led));

    JsonDocument doc;

    TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, out).code());
    TEST_ASSERT_EQUAL(100, doc["bri_scl"].as<int>());
}

/* The entities of messages and presence: an event's type list is raw JSON in
 * `extra`, and it must arrive as an array. */
static void test_config_message_entities(void)
{
    char out[HA_CONFIG_MAX];

    const struct ha_entity_s ev = {"event", "message_event", "Message closed", "message/event",
                                   NULL,    NULL,            NULL,             NULL,
                                   NULL,    "mdi:message-check",
                                   "\"evt_typ\":[\"dismissed\"]"};

    TEST_ASSERT_TRUE(ha_config_payload(out, sizeof(out), &test_dev, &ev));

    JsonDocument doc;

    TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, out).code());
    TEST_ASSERT_TRUE(doc["evt_typ"].is<JsonArray>());
    TEST_ASSERT_EQUAL_STRING("dismissed", doc["evt_typ"][0].as<const char *>());
    TEST_ASSERT_EQUAL_STRING("~/message/event", doc["stat_t"].as<const char *>());

    const struct ha_entity_s near = {"binary_sensor", "ble_near", "Beacon near", "ble/near",
                                     NULL, "presence", NULL, NULL, NULL, NULL, NULL};

    TEST_ASSERT_TRUE(ha_config_payload(out, sizeof(out), &test_dev, &near));
    TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, out).code());
    TEST_ASSERT_EQUAL_STRING("presence", doc["dev_cla"].as<const char *>());
    TEST_ASSERT_EQUAL_STRING("panel-1_ble_near", doc["uniq_id"].as<const char *>());

    const struct ha_entity_s clear = {"button", "message_clear", "Clear messages", NULL,
                                      "message/clear", NULL, NULL, NULL, NULL,
                                      "mdi:message-off", "\"pl_prs\":\"all\""};

    TEST_ASSERT_TRUE(ha_config_payload(out, sizeof(out), &test_dev, &clear));
    TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, out).code());
    TEST_ASSERT_EQUAL_STRING("all", doc["pl_prs"].as<const char *>());
}

/* ------------------------------------------------------------------ release */

static const char release_json[] =
    "{\"version\":\"0.97\",\"git\":\"abc1234def\",\"target\":\"ArduiTouch-HA\","
    "\"url\":\"http://10.0.0.1:8000/0.97/oh-ez-touch-0.97-arduitouch_ha.bin\","
    "\"sha256\":\"00112233445566778899aabbccddeeff00112233445566778899AABBCCDDEEFF\","
    "\"size\":1234567}";

static void test_release_parse(void)
{
    struct ha_release_s rel;

    TEST_ASSERT_TRUE(ha_release_parse(release_json, strlen(release_json), &rel));
    TEST_ASSERT_EQUAL_UINT(0, rel.major);
    TEST_ASSERT_EQUAL_UINT(97, rel.minor);
    TEST_ASSERT_EQUAL_STRING("0.97", rel.version);
    TEST_ASSERT_EQUAL_STRING("abc1234def", rel.git);
    TEST_ASSERT_EQUAL_STRING("ArduiTouch-HA", rel.target);
    TEST_ASSERT_EQUAL_STRING("http://10.0.0.1:8000/0.97/oh-ez-touch-0.97-arduitouch_ha.bin",
                             rel.url);
    TEST_ASSERT_EQUAL_HEX8(0x00, rel.sha256[0]);
    TEST_ASSERT_EQUAL_HEX8(0x11, rel.sha256[1]);
    TEST_ASSERT_EQUAL_HEX8(0xff, rel.sha256[31]);
    TEST_ASSERT_EQUAL_UINT32(1234567, rel.size);
}

static void test_release_parse_rejects(void)
{
    struct ha_release_s rel;
    const char         *bad[] = {
        "",
        "not json",
        "[1,2]",
        /* no sha256 */
        "{\"version\":\"0.97\",\"target\":\"X\",\"url\":\"http://h/x.bin\"}",
        /* sha256 too short */
        "{\"version\":\"0.97\",\"target\":\"X\",\"url\":\"http://h/x.bin\",\"sha256\":\"0011\"}",
        /* sha256 not hex */
        "{\"version\":\"0.97\",\"target\":\"X\",\"url\":\"http://h/x.bin\",\"sha256\":"
        "\"zz112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\"}",
        /* https: no certificate store */
        "{\"version\":\"0.97\",\"target\":\"X\",\"url\":\"https://h/x.bin\",\"sha256\":"
        "\"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\"}",
        /* no version number */
        "{\"version\":\"latest\",\"target\":\"X\",\"url\":\"http://h/x.bin\",\"sha256\":"
        "\"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\"}",
        /* no target */
        "{\"version\":\"0.97\",\"url\":\"http://h/x.bin\",\"sha256\":"
        "\"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\"}",
        /* a blank in the URL */
        "{\"version\":\"0.97\",\"target\":\"X\",\"url\":\"http://h/x y.bin\",\"sha256\":"
        "\"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\"}",
        /* CR LF in the URL */
        "{\"version\":\"0.97\",\"target\":\"X\",\"url\":\"http://h/x.bin\\r\\nX: y\",\"sha256\":"
        "\"00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff\"}",
    };

    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++)
    {
        char msg[32];

        snprintf(msg, sizeof(msg), "case %u", (unsigned)i);
        TEST_ASSERT_FALSE_MESSAGE(ha_release_parse(bad[i], strlen(bad[i]), &rel), msg);
    }

    /* Optional members may be absent. */
    const char *minimal = "{\"version\":\"1.2\",\"target\":\"X\",\"url\":\"http://h/x.bin\","
                          "\"sha256\":\"00112233445566778899aabbccddeeff00112233445566778899"
                          "aabbccddeeff\"}";

    TEST_ASSERT_TRUE(ha_release_parse(minimal, strlen(minimal), &rel));
    TEST_ASSERT_EQUAL_STRING("", rel.git);
    TEST_ASSERT_EQUAL_UINT32(0, rel.size);

    /* A commit shorter than git's own abbreviation, or not hex, is left
     * out: "2" would match every running commit that starts with a 2. The
     * size must be a number. */
    const char *odd[] = {
        "{\"version\":\"1.2\",\"git\":\"2\",\"size\":\"12\",\"target\":\"X\",\"url\":"
        "\"http://h/x.bin\",\"sha256\":\"00112233445566778899aabbccddeeff0011223344556677"
        "8899aabbccddeeff\"}",
        "{\"version\":\"1.2\",\"git\":\"23e865g\",\"size\":-5,\"target\":\"X\",\"url\":"
        "\"http://h/x.bin\",\"sha256\":\"00112233445566778899aabbccddeeff0011223344556677"
        "8899aabbccddeeff\"}",
    };

    for (size_t i = 0; i < sizeof(odd) / sizeof(odd[0]); i++)
    {
        TEST_ASSERT_TRUE(ha_release_parse(odd[i], strlen(odd[i]), &rel));
        TEST_ASSERT_EQUAL_STRING("", rel.git);
        TEST_ASSERT_EQUAL_UINT32(0, rel.size);
    }
}

static void test_release_compare(void)
{
    struct ha_release_s rel = {};

    rel.major = 0;
    rel.minor = 96;
    strcpy(rel.git, "23e865d");

    /* The same build, the hash abbreviated on one side. */
    TEST_ASSERT_EQUAL(HA_RELEASE_SAME,
                      ha_release_compare(&rel, 0, 96, "23e865d4a1b2c3d4e5f60718293a4b5c6d7e8f90"));

    /* Same number, another commit: the release replaces a development build. */
    TEST_ASSERT_EQUAL(HA_RELEASE_NEWER,
                      ha_release_compare(&rel, 0, 96, "ca0d71f000000000000000000000000000000000"));

    /* A higher and a lower number decide whatever the commit. */
    TEST_ASSERT_EQUAL(HA_RELEASE_NEWER, ha_release_compare(&rel, 0, 95, "23e865d"));
    TEST_ASSERT_EQUAL(HA_RELEASE_OLDER, ha_release_compare(&rel, 0, 97, "ffffff0"));
    TEST_ASSERT_EQUAL(HA_RELEASE_OLDER, ha_release_compare(&rel, 1, 0, "23e865d"));

    /* No commit on either side: the number alone. */
    TEST_ASSERT_EQUAL(HA_RELEASE_SAME, ha_release_compare(&rel, 0, 96, "unknown"));
    rel.git[0] = '\0';
    TEST_ASSERT_EQUAL(HA_RELEASE_SAME, ha_release_compare(&rel, 0, 96, "23e865d"));
}

static void test_version_parse(void)
{
    unsigned ma = 9;
    unsigned mi = 9;

    TEST_ASSERT_TRUE(ha_version_parse("0.96", &ma, &mi));
    TEST_ASSERT_EQUAL_UINT(0, ma);
    TEST_ASSERT_EQUAL_UINT(96, mi);

    TEST_ASSERT_TRUE(ha_version_parse("1.5-rc1", &ma, &mi));
    TEST_ASSERT_EQUAL_UINT(1, ma);
    TEST_ASSERT_EQUAL_UINT(5, mi);

    TEST_ASSERT_FALSE(ha_version_parse("v1.5", &ma, &mi));
    TEST_ASSERT_FALSE(ha_version_parse("1", &ma, &mi));
    TEST_ASSERT_FALSE(ha_version_parse("1.", &ma, &mi));
    TEST_ASSERT_FALSE(ha_version_parse(NULL, &ma, &mi));
}

/* ------------------------------------------------------------- update state */

static void test_update_state(void)
{
    char                     out[400];
    struct ha_update_state_s st = {};

    st.installed = "0.96 (23e865d)";
    st.latest = "0.97 (abc1234)";
    st.title = "oh-ez-touch ArduiTouch-HA";
    st.summary = "Release 0.97";
    st.url = "ftp://not/a/web/url";
    st.in_progress = true;
    st.percent = 42;

    TEST_ASSERT_TRUE(ha_update_state_json(out, sizeof(out), &st));

    JsonDocument doc;

    TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, out).code());
    TEST_ASSERT_EQUAL_STRING("0.96 (23e865d)", doc["installed_version"]);
    TEST_ASSERT_EQUAL_STRING("0.97 (abc1234)", doc["latest_version"]);
    TEST_ASSERT_TRUE(doc["in_progress"].as<bool>());
    TEST_ASSERT_EQUAL(42, doc["update_percentage"].as<int>());

    /* Home Assistant drops a whole state whose release_url is not a URL. */
    TEST_ASSERT_TRUE(doc["release_url"].isNull());

    /* No progress: null, which Home Assistant reads as "not installing". No
     * latest: the installed version, which is "up to date". */
    st.latest = NULL;
    st.in_progress = false;
    st.percent = -1;
    st.url = "http://example.org/notes";

    TEST_ASSERT_TRUE(ha_update_state_json(out, sizeof(out), &st));
    doc.clear();
    TEST_ASSERT_EQUAL(DeserializationError::Ok, deserializeJson(doc, out).code());
    TEST_ASSERT_EQUAL_STRING("0.96 (23e865d)", doc["latest_version"]);
    TEST_ASSERT_TRUE(doc["update_percentage"].isNull());
    TEST_ASSERT_TRUE(doc.as<JsonObjectConst>()["update_percentage"].is<std::nullptr_t>()
                     || doc["update_percentage"].isNull());
    TEST_ASSERT_FALSE(doc["in_progress"].as<bool>());
    TEST_ASSERT_EQUAL_STRING("http://example.org/notes", doc["release_url"]);
}

/* ------------------------------------------------------------- image checks */

static void test_marker_stream(void)
{
    const char         *needle = OTA_TARGET_MARKER("ArduiTouch-HA");
    struct ota_marker_s m;
    char                image[256];

    memset(image, 0xA5, sizeof(image));
    memcpy(image + 100, needle, strlen(needle));

    /* Every split point, so a marker across two reads is found. */
    for (size_t split = 0; split <= sizeof(image); split++)
    {
        TEST_ASSERT_TRUE(ota_marker_init(&m, needle, strlen(needle)));
        ota_marker_feed(&m, (const uint8_t *)image, split);
        ota_marker_feed(&m, (const uint8_t *)image + split, sizeof(image) - split);
        TEST_ASSERT_TRUE(ota_marker_found(&m));
    }

    /* Byte by byte. */
    TEST_ASSERT_TRUE(ota_marker_init(&m, needle, strlen(needle)));

    for (size_t i = 0; i < sizeof(image); i++)
        ota_marker_feed(&m, (const uint8_t *)image + i, 1);

    TEST_ASSERT_TRUE(ota_marker_found(&m));
}

/* The marker across the head (the first OTA_IMAGE_HEAD_LEN bytes, read and
 * checked on their own) and the first chunk after it. */
static void test_marker_across_head(void)
{
    const char         *needle = OTA_TARGET_MARKER("CYD-HA");
    size_t              len = strlen(needle);
    struct ota_marker_s m;
    uint8_t             image[OTA_IMAGE_HEAD_LEN + 1024];

    for (size_t at = OTA_IMAGE_HEAD_LEN - len + 1; at < OTA_IMAGE_HEAD_LEN; at++)
    {
        memset(image, 0, sizeof(image));
        memcpy(image + at, needle, len);

        TEST_ASSERT_TRUE(ota_marker_init(&m, needle, len));
        ota_marker_feed(&m, image, OTA_IMAGE_HEAD_LEN);
        TEST_ASSERT_FALSE(ota_marker_found(&m));
        ota_marker_feed(&m, image + OTA_IMAGE_HEAD_LEN, 1024);
        TEST_ASSERT_TRUE(ota_marker_found(&m));
    }
}

static void test_marker_other_target(void)
{
    struct ota_marker_s m;
    char                image[128];
    const char         *ha = OTA_TARGET_MARKER("ArduiTouch-HA");
    const char         *oh = OTA_TARGET_MARKER("ArduiTouch");

    /* The openHAB image on an HA panel, and the other way round: neither
     * name is found inside the other's marker. */
    memset(image, 0, sizeof(image));
    memcpy(image + 10, oh, strlen(oh));

    TEST_ASSERT_TRUE(ota_marker_init(&m, ha, strlen(ha)));
    ota_marker_feed(&m, (const uint8_t *)image, sizeof(image));
    TEST_ASSERT_FALSE(ota_marker_found(&m));

    memset(image, 0, sizeof(image));
    memcpy(image + 10, ha, strlen(ha));

    TEST_ASSERT_TRUE(ota_marker_init(&m, oh, strlen(oh)));
    ota_marker_feed(&m, (const uint8_t *)image, sizeof(image));
    TEST_ASSERT_FALSE(ota_marker_found(&m));
}

static void test_marker_overlap(void)
{
    /* A needle with a repeated prefix, where a naive restart after a
     * mismatch would miss the match: "aab" in "aaab". */
    struct ota_marker_s m;

    TEST_ASSERT_TRUE(ota_marker_init(&m, "aab", 3));
    ota_marker_feed(&m, (const uint8_t *)"aa", 2);
    ota_marker_feed(&m, (const uint8_t *)"ab", 2);
    TEST_ASSERT_TRUE(ota_marker_found(&m));

    TEST_ASSERT_TRUE(ota_marker_init(&m, "abab", 4));
    ota_marker_feed(&m, (const uint8_t *)"abaabab", 7);
    TEST_ASSERT_TRUE(ota_marker_found(&m));

    TEST_ASSERT_FALSE(ota_marker_init(&m, "", 0));
}

/* An image head: the image header, a segment header, the app description. */
static void make_head(uint8_t *head, uint16_t chip, const char *project)
{
    memset(head, 0, OTA_IMAGE_HEAD_LEN);
    head[0] = 0xE9;
    head[12] = (uint8_t)(chip & 0xff);
    head[13] = (uint8_t)(chip >> 8);
    head[32] = 0x32;
    head[33] = 0x54;
    head[34] = 0xCD;
    head[35] = 0xAB;
    strncpy((char *)head + 80, project, 32);
}

static void test_image_head(void)
{
    uint8_t head[OTA_IMAGE_HEAD_LEN];

    make_head(head, 0, "oh-ez-touch");
    TEST_ASSERT_EQUAL(OTA_IMAGE_OK,
                      ota_image_header_check(head, sizeof(head), 0, "oh-ez-touch"));

    TEST_ASSERT_EQUAL(OTA_IMAGE_SHORT,
                      ota_image_header_check(head, sizeof(head) - 1, 0, "oh-ez-touch"));

    /* An ESP32-S3 image (chip id 9) on an ESP32. */
    make_head(head, 9, "oh-ez-touch");
    TEST_ASSERT_EQUAL(OTA_IMAGE_CHIP,
                      ota_image_header_check(head, sizeof(head), 0, "oh-ez-touch"));

    make_head(head, 0, "esphome");
    TEST_ASSERT_EQUAL(OTA_IMAGE_PROJECT,
                      ota_image_header_check(head, sizeof(head), 0, "oh-ez-touch"));

    make_head(head, 0, "oh-ez-touch");
    head[0] = 0x7F; /* an ELF file, say */
    TEST_ASSERT_EQUAL(OTA_IMAGE_MAGIC,
                      ota_image_header_check(head, sizeof(head), 0, "oh-ez-touch"));

    make_head(head, 0, "oh-ez-touch");
    head[33] = 0;
    TEST_ASSERT_EQUAL(OTA_IMAGE_DESC,
                      ota_image_header_check(head, sizeof(head), 0, "oh-ez-touch"));
}

void test_ha_discovery_run(void)
{
    RUN_TEST(test_node_id);
    RUN_TEST(test_node_from_mac);
    RUN_TEST(test_config_topic);
    RUN_TEST(test_version_label);
    RUN_TEST(test_config_sensor);
    RUN_TEST(test_config_escapes);
    RUN_TEST(test_config_overflow);
    RUN_TEST(test_config_longest_fits);
    RUN_TEST(test_config_message_entities);
    RUN_TEST(test_release_parse);
    RUN_TEST(test_release_parse_rejects);
    RUN_TEST(test_release_compare);
    RUN_TEST(test_version_parse);
    RUN_TEST(test_update_state);
    RUN_TEST(test_marker_stream);
    RUN_TEST(test_marker_across_head);
    RUN_TEST(test_marker_other_target);
    RUN_TEST(test_marker_overlap);
    RUN_TEST(test_image_head);
}

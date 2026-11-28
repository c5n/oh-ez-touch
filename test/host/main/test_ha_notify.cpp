/**
 * @file test_ha_notify.cpp
 *
 * Messages from Home Assistant and the beacon presence, the pure parts:
 * mqtt/ha_notify.cpp (the payload of `message/set` and the queue behind the
 * box) and ble/ble_presence.c (the list of known beacons and the near/far
 * state).
 *
 * The payloads come from automations somebody else wrote, and from anything
 * else that can publish on the broker. What matters is that no payload can
 * overrun a buffer, show a control character or a cut UTF-8 sequence, or
 * make the queue hold more than it has room for.
 */
#include <stdio.h>
#include <string.h>

#include <unity.h>

#include "ble/ble_presence.h"
#include "mqtt/ha_notify.hpp"
#include "test_suites.hpp"

static enum ha_msg_action_e parse(const char *s, struct ha_message_s *m)
{
    return ha_message_parse(s, strlen(s), m);
}

/* ------------------------------------------------------------------- parse */

static void test_plain_text(void)
{
    struct ha_message_s m;

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("Post ist da", &m));
    TEST_ASSERT_EQUAL_STRING("Post ist da", m.text);
    TEST_ASSERT_EQUAL_STRING("", m.title);
    TEST_ASSERT_EQUAL_STRING("", m.id);
    TEST_ASSERT_EQUAL(HA_MSG_INFO, m.priority);
    TEST_ASSERT_TRUE(m.beep);
    TEST_ASSERT_TRUE(m.wake);
    TEST_ASSERT_EQUAL_UINT32(0, m.duration);

    /* Not terminated: the length decides, not a NUL. */
    TEST_ASSERT_EQUAL(HA_MSG_SHOW, ha_message_parse("Waschmaschine fertigXXXX", 20, &m));
    TEST_ASSERT_EQUAL_STRING("Waschmaschine fertig", m.text);

    /* Nothing to show. */
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, parse("", &m));
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, parse("   \n ", &m));
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, ha_message_parse(NULL, 5, &m));
}

static void test_json_full(void)
{
    struct ha_message_s m;

    TEST_ASSERT_EQUAL(HA_MSG_SHOW,
                      parse("{\"title\":\"Haus-Doktor\",\"message\":\"Wasser im Keller\","
                            "\"id\":\"doc\",\"priority\":\"alarm\",\"duration\":600,"
                            "\"beep\":\"door_chime\",\"icon\":\"mdi:water\",\"wake\":false}",
                            &m));
    TEST_ASSERT_EQUAL_STRING("Haus-Doktor", m.title);
    TEST_ASSERT_EQUAL_STRING("Wasser im Keller", m.text);
    TEST_ASSERT_EQUAL_STRING("doc", m.id);
    TEST_ASSERT_EQUAL(HA_MSG_ALARM, m.priority);
    TEST_ASSERT_EQUAL_UINT32(600, m.duration);
    TEST_ASSERT_TRUE(m.beep);
    TEST_ASSERT_EQUAL_STRING("door_chime", m.sound);
    TEST_ASSERT_EQUAL_STRING("mdi:water", m.icon);
    TEST_ASSERT_FALSE(m.wake);

    /* The other spellings: "text", "tag", "timeout", a number priority. */
    TEST_ASSERT_EQUAL(HA_MSG_SHOW,
                      parse(" {\"text\":\"x\",\"tag\":\"t1\",\"timeout\":5,\"priority\":1,"
                            "\"beep\":false}",
                            &m));
    TEST_ASSERT_EQUAL_STRING("x", m.text);
    TEST_ASSERT_EQUAL_STRING("t1", m.id);
    TEST_ASSERT_EQUAL_UINT32(5, m.duration);
    TEST_ASSERT_EQUAL(HA_MSG_WARNING, m.priority);
    TEST_ASSERT_FALSE(m.beep);
    TEST_ASSERT_EQUAL_STRING("", m.sound);

    /* "beep" as a word, and "wake" as a string. */
    TEST_ASSERT_EQUAL(HA_MSG_SHOW,
                      parse("{\"message\":\"x\",\"beep\":\"off\",\"wake\":\"no\"}", &m));
    TEST_ASSERT_FALSE(m.beep);
    TEST_ASSERT_FALSE(m.wake);

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"beep\":\"ON\"}", &m));
    TEST_ASSERT_TRUE(m.beep);
    TEST_ASSERT_EQUAL_STRING("", m.sound);

    /* Unknown members, also nested ones, are ignored. */
    TEST_ASSERT_EQUAL(HA_MSG_SHOW,
                      parse("{\"data\":{\"a\":[1,2,{\"b\":3}]},\"message\":\"ok\"}", &m));
    TEST_ASSERT_EQUAL_STRING("ok", m.text);
}

static void test_json_priority_names(void)
{
    TEST_ASSERT_EQUAL(HA_MSG_INFO, ha_msg_priority_from("info", HA_MSG_ALARM));
    TEST_ASSERT_EQUAL(HA_MSG_INFO, ha_msg_priority_from("Normal", HA_MSG_ALARM));
    TEST_ASSERT_EQUAL(HA_MSG_WARNING, ha_msg_priority_from("WARNING", HA_MSG_INFO));
    TEST_ASSERT_EQUAL(HA_MSG_WARNING, ha_msg_priority_from("high", HA_MSG_INFO));
    TEST_ASSERT_EQUAL(HA_MSG_ALARM, ha_msg_priority_from("critical", HA_MSG_INFO));
    TEST_ASSERT_EQUAL(HA_MSG_ALARM, ha_msg_priority_from("error", HA_MSG_INFO));
    TEST_ASSERT_EQUAL(HA_MSG_WARNING, ha_msg_priority_from("bogus", HA_MSG_WARNING));
    TEST_ASSERT_EQUAL(HA_MSG_INFO, ha_msg_priority_from(NULL, HA_MSG_INFO));

    struct ha_message_s m;

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"priority\":7}", &m));
    TEST_ASSERT_EQUAL(HA_MSG_ALARM, m.priority);
    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"priority\":-3}", &m));
    TEST_ASSERT_EQUAL(HA_MSG_INFO, m.priority);
    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"priority\":\"??\"}", &m));
    TEST_ASSERT_EQUAL(HA_MSG_INFO, m.priority);
}

static void test_json_duration(void)
{
    struct ha_message_s m;

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"duration\":99999999}", &m));
    TEST_ASSERT_EQUAL_UINT32(HA_MSG_DURATION_MAX, m.duration);

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"duration\":-5}", &m));
    TEST_ASSERT_EQUAL_UINT32(0, m.duration);

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"duration\":2.7}", &m));
    TEST_ASSERT_EQUAL_UINT32(2, m.duration);

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"duration\":0.2}", &m));
    TEST_ASSERT_EQUAL_UINT32(1, m.duration);

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"duration\":\"10\"}", &m));
    TEST_ASSERT_EQUAL_UINT32(0, m.duration);

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse("{\"message\":\"x\",\"duration\":1e300}", &m));
    TEST_ASSERT_EQUAL_UINT32(HA_MSG_DURATION_MAX, m.duration);
}

static void test_json_clear(void)
{
    struct ha_message_s m;

    TEST_ASSERT_EQUAL(HA_MSG_CLEAR, parse("{\"clear\":true}", &m));
    TEST_ASSERT_EQUAL_STRING("", m.id);

    TEST_ASSERT_EQUAL(HA_MSG_CLEAR, parse("{\"clear\":true,\"id\":\"post\"}", &m));
    TEST_ASSERT_EQUAL_STRING("post", m.id);

    /* clear false is a message like any other, and needs a text. */
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, parse("{\"clear\":false}", &m));
}

static void test_json_rejects(void)
{
    struct ha_message_s m;

    /* Broken, or not an object: never shown as raw text either. */
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, parse("{\"message\":\"x\"", &m));
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, parse("{message:x}", &m));
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, parse("{\"title\":\"no text\"}", &m));
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, parse("{\"message\":42}", &m));
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, parse("{\"message\":\"  \"}", &m));
    TEST_ASSERT_EQUAL_STRING("", m.text);
    TEST_ASSERT_EQUAL_STRING("", m.title);

    /* Too deep: refused before it reaches the stack. */
    char deep[300];
    size_t n = 0;

    n += (size_t)snprintf(deep + n, sizeof(deep) - n, "{\"message\":\"x\",\"a\":");
    for (int i = 0; i < 40; i++)
        deep[n++] = '[';
    for (int i = 0; i < 40; i++)
        deep[n++] = ']';
    deep[n++] = '}';
    deep[n] = '\0';
    TEST_ASSERT_EQUAL(HA_MSG_INVALID, parse(deep, &m));
}

static void test_limits(void)
{
    struct ha_message_s m;
    char                payload[1600];
    char                long_text[900];

    memset(long_text, 'a', sizeof(long_text) - 1);
    long_text[sizeof(long_text) - 1] = '\0';

    int n = snprintf(payload, sizeof(payload),
                     "{\"title\":\"%.200s\",\"message\":\"%.899s\",\"id\":\"%.100s\","
                     "\"icon\":\"%.100s\",\"beep\":\"%.100s\"}",
                     long_text, long_text, long_text, long_text, long_text);

    TEST_ASSERT_TRUE(n > 0 && (size_t)n < sizeof(payload));

    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse(payload, &m));
    TEST_ASSERT_EQUAL(HA_MSG_TITLE_MAX - 1, strlen(m.title));
    TEST_ASSERT_EQUAL(HA_MSG_TEXT_MAX - 1, strlen(m.text));
    TEST_ASSERT_EQUAL(HA_MSG_ID_MAX - 1, strlen(m.id));
    TEST_ASSERT_EQUAL(HA_MSG_ICON_MAX - 1, strlen(m.icon));
    TEST_ASSERT_EQUAL(HA_MSG_SOUND_MAX - 1, strlen(m.sound));

    /* Plain text longer than the box. */
    TEST_ASSERT_EQUAL(HA_MSG_SHOW, parse(long_text, &m));
    TEST_ASSERT_EQUAL(HA_MSG_TEXT_MAX - 1, strlen(m.text));
}

static void test_text_sanitised(void)
{
    char out[16];

    /* Control characters become blanks; a newline stays where asked. */
    ha_msg_copy_text(out, sizeof(out), "a\tb\nc\x1b" "d", true);
    TEST_ASSERT_EQUAL_STRING("a b\nc d", out);
    ha_msg_copy_text(out, sizeof(out), "a\nb", false);
    TEST_ASSERT_EQUAL_STRING("a b", out);

    /* UTF-8 is cut between characters, never inside one. "ü" is two bytes:
     * eight of them do not fit 16 bytes with the terminator. */
    ha_msg_copy_text(out, sizeof(out), "\xc3\xbc\xc3\xbc\xc3\xbc\xc3\xbc\xc3\xbc\xc3\xbc\xc3\xbc\xc3\xbc",
                     false);
    TEST_ASSERT_EQUAL(14, strlen(out));

    ha_msg_copy_text(out, 4, "a\xe2\x82\xac", false); /* "a€": the euro does not fit */
    TEST_ASSERT_EQUAL_STRING("a", out);

    /* Invalid bytes are replaced one by one, and the text goes on. */
    ha_msg_copy_text(out, sizeof(out), "a\xff" "b\xc3" "c\xc0\xaf" "d", false);
    TEST_ASSERT_EQUAL_STRING("a?b?c??d", out);

    /* A cut sequence at the end. */
    ha_msg_copy_text(out, sizeof(out), "ab\xe2\x82", false);
    TEST_ASSERT_EQUAL_STRING("ab??", out);

    ha_msg_copy_text(out, sizeof(out), NULL, false);
    TEST_ASSERT_EQUAL_STRING("", out);

    /* JSON escapes arrive decoded, and are checked the same way. */
    struct ha_message_s m;

    TEST_ASSERT_EQUAL(HA_MSG_SHOW,
                      parse("{\"message\":\"T\\u00fcr\\u0007offen\",\"title\":\"a\\nb\"}", &m));
    TEST_ASSERT_EQUAL_STRING("T\xc3\xbcr offen", m.text);
    TEST_ASSERT_EQUAL_STRING("a b", m.title);

    /* Ids and icons are names, not text. */
    TEST_ASSERT_EQUAL(HA_MSG_SHOW,
                      parse("{\"message\":\"x\",\"id\":\"a b/c\",\"icon\":\"mdi:a b\"}", &m));
    TEST_ASSERT_EQUAL_STRING("a_b_c", m.id);
    TEST_ASSERT_EQUAL_STRING("mdi:a_b", m.icon);
}

/* Every prefix of a valid payload, and every single-byte change of it: no
 * crash, no overrun (AddressSanitizer), and always a terminated result. */
static void test_parse_mangled(void)
{
    const char *good = "{\"title\":\"T\xc3\xbcr\",\"message\":\"offen\",\"id\":\"door\","
                       "\"priority\":\"warning\",\"duration\":30,\"beep\":true}";
    size_t      len = strlen(good);
    char        buf[256];

    for (size_t cut = 0; cut <= len; cut++)
    {
        struct ha_message_s m;

        memcpy(buf, good, cut);
        ha_message_parse(buf, cut, &m);
        TEST_ASSERT_TRUE(strlen(m.text) < sizeof(m.text));
        TEST_ASSERT_TRUE(strlen(m.title) < sizeof(m.title));
    }

    static const char repl[] = {'\0', '"', '\\', '{', '}', '[', ':', ',', '\xff', '\x80'};

    for (size_t i = 0; i < len; i++)
    {
        for (size_t r = 0; r < sizeof(repl); r++)
        {
            struct ha_message_s m;

            memcpy(buf, good, len);
            buf[i] = repl[r];
            ha_message_parse(buf, len, &m);
            TEST_ASSERT_TRUE(strlen(m.text) < sizeof(m.text));
            TEST_ASSERT_TRUE(strlen(m.id) < sizeof(m.id));
        }
    }
}

/* -------------------------------------------------------------------- queue */

static struct ha_message_s msg(const char *id, const char *text, uint8_t prio, uint32_t dur)
{
    struct ha_message_s m;

    memset(&m, 0, sizeof(m));
    snprintf(m.id, sizeof(m.id), "%s", id);
    snprintf(m.text, sizeof(m.text), "%s", text);
    m.priority = prio;
    m.duration = dur;
    m.beep = true;

    return m;
}

static const char *head_text(const struct ha_msg_queue_s *q)
{
    int h = ha_msg_queue_head(q);

    return (h < 0) ? NULL : q->e[h].msg.text;
}

static void test_queue_order(void)
{
    struct ha_msg_queue_s q;

    ha_msg_queue_init(&q);
    TEST_ASSERT_EQUAL(-1, ha_msg_queue_head(&q));
    TEST_ASSERT_EQUAL_UINT(0, ha_msg_queue_count(&q));

    struct ha_message_s a = msg("", "post", HA_MSG_INFO, 0);
    struct ha_message_s b = msg("", "washer", HA_MSG_INFO, 0);
    struct ha_message_s c = msg("", "water", HA_MSG_ALARM, 0);

    TEST_ASSERT_TRUE(ha_msg_queue_push(&q, &a, 0) >= 0);
    TEST_ASSERT_EQUAL_STRING("post", head_text(&q));

    /* The newest of a priority is on the screen... */
    TEST_ASSERT_TRUE(ha_msg_queue_push(&q, &b, 10) >= 0);
    TEST_ASSERT_EQUAL_STRING("washer", head_text(&q));

    /* ...and a higher priority before it. */
    TEST_ASSERT_TRUE(ha_msg_queue_push(&q, &c, 20) >= 0);
    TEST_ASSERT_EQUAL_STRING("water", head_text(&q));
    TEST_ASSERT_EQUAL_UINT(3, ha_msg_queue_count(&q));

    /* Gone, and the one behind it comes back. */
    TEST_ASSERT_TRUE(ha_msg_queue_remove_seq(&q, q.e[ha_msg_queue_head(&q)].seq));
    TEST_ASSERT_EQUAL_STRING("washer", head_text(&q));
    TEST_ASSERT_TRUE(ha_msg_queue_remove_seq(&q, q.e[ha_msg_queue_head(&q)].seq));
    TEST_ASSERT_EQUAL_STRING("post", head_text(&q));
    TEST_ASSERT_FALSE(ha_msg_queue_remove_seq(&q, 9999));
    TEST_ASSERT_FALSE(ha_msg_queue_remove_seq(&q, 0));
}

static void test_queue_replace_by_id(void)
{
    struct ha_msg_queue_s q;

    ha_msg_queue_init(&q);

    struct ha_message_s a = msg("post", "Post 1", HA_MSG_INFO, 0);
    struct ha_message_s b = msg("other", "other", HA_MSG_INFO, 0);
    struct ha_message_s a2 = msg("post", "Post 2", HA_MSG_INFO, 0);

    int ia = ha_msg_queue_push(&q, &a, 0);

    q.e[ia].announced = true;
    ha_msg_queue_push(&q, &b, 1);

    /* Same place, new content, and new again: it comes to the front and is
     * announced again. */
    TEST_ASSERT_EQUAL(ia, ha_msg_queue_push(&q, &a2, 2));
    TEST_ASSERT_EQUAL_UINT(2, ha_msg_queue_count(&q));
    TEST_ASSERT_EQUAL_STRING("Post 2", head_text(&q));
    TEST_ASSERT_FALSE(q.e[ia].announced);

    /* Removed by id, and all. */
    TEST_ASSERT_EQUAL_UINT(1, ha_msg_queue_remove(&q, "post"));
    TEST_ASSERT_EQUAL_UINT(0, ha_msg_queue_remove(&q, "post"));
    TEST_ASSERT_EQUAL_STRING("other", head_text(&q));
    ha_msg_queue_push(&q, &a, 3);
    TEST_ASSERT_EQUAL_UINT(2, ha_msg_queue_remove(&q, ""));
    TEST_ASSERT_EQUAL_UINT(0, ha_msg_queue_count(&q));
    ha_msg_queue_push(&q, &a, 4);
    TEST_ASSERT_EQUAL_UINT(1, ha_msg_queue_remove(&q, NULL));
}

static void test_queue_full(void)
{
    struct ha_msg_queue_s q;
    char                  text[16];

    ha_msg_queue_init(&q);

    /* A storm of info messages: the queue never holds more than it has, and
     * the oldest make room. */
    for (int i = 0; i < 100; i++)
    {
        snprintf(text, sizeof(text), "m%d", i);
        struct ha_message_s m = msg("", text, HA_MSG_INFO, 0);

        TEST_ASSERT_TRUE(ha_msg_queue_push(&q, &m, (uint64_t)i) >= 0);
        TEST_ASSERT_TRUE(ha_msg_queue_count(&q) <= HA_MSG_QUEUE);
    }

    TEST_ASSERT_EQUAL_UINT(HA_MSG_QUEUE, ha_msg_queue_count(&q));
    TEST_ASSERT_EQUAL_STRING("m99", head_text(&q));

    /* An alarm takes the place of the oldest info. */
    struct ha_message_s alarm = msg("", "alarm", HA_MSG_ALARM, 0);

    TEST_ASSERT_TRUE(ha_msg_queue_push(&q, &alarm, 200) >= 0);
    TEST_ASSERT_EQUAL_STRING("alarm", head_text(&q));

    bool has_m97 = false;

    for (int i = 0; i < HA_MSG_QUEUE; i++)
        has_m97 = has_m97 || strcmp(q.e[i].msg.text, "m97") == 0;

    TEST_ASSERT_FALSE(has_m97);

    /* Fill with alarms: a new info finds no room, and is dropped. */
    for (int i = 0; i < HA_MSG_QUEUE; i++)
    {
        struct ha_message_s a = msg("", "alarm", HA_MSG_ALARM, 0);

        ha_msg_queue_push(&q, &a, 300);
    }

    struct ha_message_s info = msg("", "late info", HA_MSG_INFO, 0);

    TEST_ASSERT_EQUAL(-1, ha_msg_queue_push(&q, &info, 400));
    TEST_ASSERT_EQUAL_UINT(HA_MSG_QUEUE, ha_msg_queue_count(&q));
}

static void test_queue_expire(void)
{
    struct ha_msg_queue_s q;

    ha_msg_queue_init(&q);

    struct ha_message_s a = msg("", "10 s", HA_MSG_INFO, 10);
    struct ha_message_s b = msg("", "forever", HA_MSG_INFO, 0);

    ha_msg_queue_push(&q, &b, 1000);
    ha_msg_queue_push(&q, &a, 1000);

    TEST_ASSERT_EQUAL_UINT(0, ha_msg_queue_expire(&q, 10999));
    TEST_ASSERT_EQUAL_STRING("10 s", head_text(&q));
    TEST_ASSERT_EQUAL_UINT(1, ha_msg_queue_expire(&q, 11000));
    TEST_ASSERT_EQUAL_STRING("forever", head_text(&q));
    TEST_ASSERT_EQUAL_UINT(0, ha_msg_queue_expire(&q, UINT64_MAX));
}

/* ----------------------------------------------------------------- presence */

static void test_presence_listed(void)
{
    const char *ib = "f7826da6-4fa2-4e98-8024-bc5b71e0893e-100-7";

    /* The address, with or without colons, in any case. */
    TEST_ASSERT_TRUE(ble_presence_listed("aa:bb:cc:dd:ee:ff", "aabbccddeeff", ""));
    TEST_ASSERT_TRUE(ble_presence_listed("AABBCCDDEEFF", "aabbccddeeff", ""));
    TEST_ASSERT_TRUE(ble_presence_listed("x, 112233445566;aabbccddeeff", "aabbccddeeff", ""));
    TEST_ASSERT_FALSE(ble_presence_listed("aabbccddeef", "aabbccddeeff", ""));
    TEST_ASSERT_FALSE(ble_presence_listed("aabbccddeeff00", "aabbccddeeff", ""));

    /* The identity, whole or up to a field. */
    TEST_ASSERT_TRUE(ble_presence_listed(ib, "001122334455", ib));
    TEST_ASSERT_TRUE(ble_presence_listed("F7826DA6-4FA2-4E98-8024-BC5B71E0893E", "x", ib));
    TEST_ASSERT_TRUE(ble_presence_listed("f7826da6-4fa2-4e98-8024-bc5b71e0893e-100", "x", ib));
    TEST_ASSERT_FALSE(ble_presence_listed("f7826da6-4fa2-4e98-8024-bc5b71e0893e-10", "x", ib));
    TEST_ASSERT_FALSE(ble_presence_listed("f7826da6", "x", "f7826da6x"));
    TEST_ASSERT_FALSE(ble_presence_listed(ib, "x", ""));

    /* Nothing listed matches nothing. */
    TEST_ASSERT_FALSE(ble_presence_listed("", "aabbccddeeff", ib));
    TEST_ASSERT_FALSE(ble_presence_listed(NULL, "aabbccddeeff", ib));
    TEST_ASSERT_FALSE(ble_presence_listed(" , ;", "aabbccddeeff", ""));
}

static void test_presence_hold(void)
{
    struct ble_presence_s p;

    memset(&p, 0, sizeof(p));

    TEST_ASSERT_FALSE(ble_presence_update(&p, false, 1000, 120000));
    TEST_ASSERT_FALSE(p.near);

    TEST_ASSERT_TRUE(ble_presence_update(&p, true, 2000, 120000));
    TEST_ASSERT_TRUE(p.near);

    /* A weak window inside the hold changes nothing. */
    TEST_ASSERT_FALSE(ble_presence_update(&p, false, 32000, 120000));
    TEST_ASSERT_TRUE(p.near);
    TEST_ASSERT_FALSE(ble_presence_update(&p, true, 62000, 120000));
    TEST_ASSERT_FALSE(ble_presence_update(&p, false, 181999, 120000));
    TEST_ASSERT_TRUE(p.near);

    TEST_ASSERT_TRUE(ble_presence_update(&p, false, 182000, 120000));
    TEST_ASSERT_FALSE(p.near);
}

void test_ha_notify_run(void)
{
    RUN_TEST(test_plain_text);
    RUN_TEST(test_json_full);
    RUN_TEST(test_json_priority_names);
    RUN_TEST(test_json_duration);
    RUN_TEST(test_json_clear);
    RUN_TEST(test_json_rejects);
    RUN_TEST(test_limits);
    RUN_TEST(test_text_sanitised);
    RUN_TEST(test_parse_mangled);
    RUN_TEST(test_queue_order);
    RUN_TEST(test_queue_replace_by_id);
    RUN_TEST(test_queue_full);
    RUN_TEST(test_queue_expire);
    RUN_TEST(test_presence_listed);
    RUN_TEST(test_presence_hold);
}

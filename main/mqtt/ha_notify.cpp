/**
 * @file ha_notify.cpp
 *
 * See ha_notify.hpp.
 */

#include "ha_notify.hpp"

#include <ctype.h>
#include <string.h>
#include <strings.h>

#include <ArduinoJson.h>

/* Deep enough to skip a nested member somebody added for their own use, and
 * shallow enough that a hostile payload cannot recurse the parser into the
 * stack. The filter keeps only the members below, so the document stays a
 * handful of strings whatever the payload holds. */
#define HA_MSG_JSON_DEPTH 4

/* ------------------------------------------------------------------- strings */

/* The length of the UTF-8 sequence that starts with `c`, or 0 for a byte that
 * cannot start one. */
static size_t utf8_len(unsigned char c)
{
    if (c < 0x80)
        return 1;
    if (c >= 0xc2 && c <= 0xdf)
        return 2;
    if (c >= 0xe0 && c <= 0xef)
        return 3;
    if (c >= 0xf0 && c <= 0xf4)
        return 4;

    return 0;
}

void ha_msg_copy_text(char *dst, size_t size, const char *src, bool keep_newline)
{
    size_t n = 0;

    if (size == 0)
        return;

    for (const unsigned char *s = (const unsigned char *)src; s != NULL && *s != '\0';)
    {
        size_t len = utf8_len(*s);
        bool   valid = (len > 0);

        for (size_t i = 1; valid && i < len; i++)
            valid = (s[i] & 0xc0) == 0x80;

        if (valid == false)
        {
            /* One byte at a time, so a bad lead byte does not eat the text
             * after it. */
            if (n + 1 >= size)
                break;

            dst[n++] = '?';
            s++;
            continue;
        }

        /* A whole character or nothing: a cut sequence would show as a box. */
        if (n + len >= size)
            break;

        if (len == 1 && (*s < 0x20 || *s == 0x7f))
            dst[n++] = (*s == '\n' && keep_newline) ? '\n' : ' ';
        else
        {
            memcpy(dst + n, s, len);
            n += len;
        }

        s += len;
    }

    dst[n] = '\0';
}

/* [A-Za-z0-9_.-], the rest becomes '_'; cut at the buffer. For an id and an
 * icon name, which name things and are never shown as text. `extra` is one
 * more character to keep, or 0. */
static void copy_token(char *dst, size_t size, const char *src, char extra)
{
    size_t n = 0;

    if (size == 0)
        return;

    for (const char *s = src; s != NULL && *s != '\0' && n + 1 < size; s++)
    {
        unsigned char c = (unsigned char)*s;

        dst[n++] = (isalnum(c) || c == '_' || c == '.' || c == '-' || (extra != 0 && c == extra))
                       ? (char)c
                       : '_';
    }

    dst[n] = '\0';
}

/* Whether the text has anything but blanks. */
static bool has_content(const char *s)
{
    for (; *s != '\0'; s++)
    {
        if (*s != ' ' && *s != '\n')
            return true;
    }

    return false;
}

/* ------------------------------------------------------------------ priority */

uint8_t ha_msg_priority_from(const char *name, uint8_t fallback)
{
    static const struct
    {
        const char *name;
        uint8_t     prio;
    } names[] = {
        {"info", HA_MSG_INFO},       {"low", HA_MSG_INFO},         {"normal", HA_MSG_INFO},
        {"0", HA_MSG_INFO},          {"warning", HA_MSG_WARNING},  {"high", HA_MSG_WARNING},
        {"1", HA_MSG_WARNING},       {"alarm", HA_MSG_ALARM},      {"critical", HA_MSG_ALARM},
        {"error", HA_MSG_ALARM},     {"2", HA_MSG_ALARM},
    };

    if (name == NULL)
        return fallback;

    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++)
    {
        if (strcasecmp(name, names[i].name) == 0)
            return names[i].prio;
    }

    return fallback;
}

/* --------------------------------------------------------------------- parse */

static void message_defaults(struct ha_message_s *out)
{
    memset(out, 0, sizeof(*out));
    out->priority = HA_MSG_INFO;
    out->beep = true;
    out->wake = true;
}

/* true/false, on/off, yes/no, 1/0. @return false for any other word. */
static bool bool_word(const char *s, bool *out)
{
    if (strcasecmp(s, "true") == 0 || strcasecmp(s, "on") == 0 || strcasecmp(s, "yes") == 0
        || strcmp(s, "1") == 0)
        *out = true;
    else if (strcasecmp(s, "false") == 0 || strcasecmp(s, "off") == 0
             || strcasecmp(s, "no") == 0 || strcmp(s, "0") == 0)
        *out = false;
    else
        return false;

    return true;
}

/* A JSON bool, a number, or one of the words above. */
static bool json_bool(JsonVariantConst v, bool fallback)
{
    bool b = fallback;

    if (v.is<bool>())
        return v.as<bool>();

    if (v.is<long>())
        return v.as<long>() != 0;

    if (v.is<const char *>())
        bool_word(v.as<const char *>(), &b);

    return b;
}

static enum ha_msg_action_e parse_json(const char *payload, size_t len, struct ha_message_s *out)
{
    JsonDocument filter;

    filter["title"] = true;
    filter["message"] = true;
    filter["text"] = true;
    filter["id"] = true;
    filter["tag"] = true;
    filter["priority"] = true;
    filter["duration"] = true;
    filter["timeout"] = true;
    filter["beep"] = true;
    filter["icon"] = true;
    filter["wake"] = true;
    filter["clear"] = true;

    JsonDocument doc;

    if (deserializeJson(doc, payload, len, DeserializationOption::Filter(filter),
                        DeserializationOption::NestingLimit(HA_MSG_JSON_DEPTH))
            != DeserializationError::Ok
        || doc.is<JsonObjectConst>() == false)
        return HA_MSG_INVALID;

    JsonVariantConst id = doc["id"];

    if (id.isNull())
        id = doc["tag"];

    copy_token(out->id, sizeof(out->id), id.as<const char *>(), 0);

    if (json_bool(doc["clear"], false))
        return HA_MSG_CLEAR;

    JsonVariantConst text = doc["message"];

    if (text.isNull())
        text = doc["text"];

    ha_msg_copy_text(out->text, sizeof(out->text), text.as<const char *>(), true);
    ha_msg_copy_text(out->title, sizeof(out->title), doc["title"].as<const char *>(), false);

    if (has_content(out->text) == false)
        return HA_MSG_INVALID;

    JsonVariantConst prio = doc["priority"];

    if (prio.is<long>())
    {
        long p = prio.as<long>();

        out->priority = (p <= 0) ? HA_MSG_INFO : (p == 1) ? HA_MSG_WARNING : HA_MSG_ALARM;
    }
    else
    {
        out->priority = ha_msg_priority_from(prio.as<const char *>(), HA_MSG_INFO);
    }

    JsonVariantConst dur = doc["duration"];

    if (dur.isNull())
        dur = doc["timeout"];

    /* A float is taken too ("duration": 2.5 from a template); a negative or
     * not-a-number one is "until dismissed", the same as none. */
    if (dur.is<double>() || dur.is<long>())
    {
        double d = dur.as<double>();

        if (d > (double)HA_MSG_DURATION_MAX)
            out->duration = HA_MSG_DURATION_MAX;
        else if (d >= 1.0)
            out->duration = (uint32_t)d;
        else if (d > 0.0)
            out->duration = 1;
    }

    JsonVariantConst beep = doc["beep"];
    bool             b;

    if (beep.is<const char *>() && bool_word(beep.as<const char *>(), &b) == false)
    {
        /* A sound's name. Whether it is one is the UI's question, which knows
         * the vocabulary; an unknown one falls back to the default there. */
        copy_token(out->sound, sizeof(out->sound), beep.as<const char *>(), 0);
        out->beep = (out->sound[0] != '\0');
    }
    else
    {
        out->beep = json_bool(beep, true);
    }

    copy_token(out->icon, sizeof(out->icon), doc["icon"].as<const char *>(), ':');
    out->wake = json_bool(doc["wake"], true);

    return HA_MSG_SHOW;
}

enum ha_msg_action_e ha_message_parse(const char *payload, size_t len, struct ha_message_s *out)
{
    message_defaults(out);

    if (payload == NULL || len == 0)
        return HA_MSG_INVALID;

    /* The JSON test looks past leading blanks, as a parser would. */
    size_t skip = 0;

    while (skip < len && isspace((unsigned char)payload[skip]))
        skip++;

    if (skip < len && payload[skip] == '{')
    {
        enum ha_msg_action_e action = parse_json(payload, len, out);

        /* A failed parse leaves partial fields behind; they are not a
         * message. */
        if (action == HA_MSG_INVALID)
        {
            message_defaults(out);
            return HA_MSG_INVALID;
        }

        return action;
    }

    /* Plain text, which is what Home Assistant's notify entity sends: the
     * message alone. The payload is not terminated, so through a bounded
     * copy first, a few bytes longer than the text: the cut at a character
     * boundary is ha_msg_copy_text()'s, and a sequence this copy cuts lies
     * beyond it. */
    char   raw[HA_MSG_TEXT_MAX + 4];
    size_t n = (len < sizeof(raw) - 1) ? len : sizeof(raw) - 1;

    memcpy(raw, payload, n);
    raw[n] = '\0';

    ha_msg_copy_text(out->text, sizeof(out->text), raw, true);

    if (has_content(out->text) == false)
    {
        message_defaults(out);
        return HA_MSG_INVALID;
    }

    return HA_MSG_SHOW;
}

/* --------------------------------------------------------------------- queue */

void ha_msg_queue_init(struct ha_msg_queue_s *q)
{
    memset(q, 0, sizeof(*q));
}

static uint32_t next_seq(struct ha_msg_queue_s *q)
{
    /* 0 marks a free place. A wrap after four billion messages would put one
     * message out of order once; that is all it costs. */
    if (++q->next_seq == 0)
        q->next_seq = 1;

    return q->next_seq;
}

int ha_msg_queue_push(struct ha_msg_queue_s *q, const struct ha_message_s *msg, uint64_t now)
{
    int slot = -1;

    /* The same id replaces, wherever it is in the queue. */
    if (msg->id[0] != '\0')
    {
        for (int i = 0; i < HA_MSG_QUEUE && slot < 0; i++)
        {
            if (q->e[i].seq != 0 && strcmp(q->e[i].msg.id, msg->id) == 0)
                slot = i;
        }
    }

    for (int i = 0; i < HA_MSG_QUEUE && slot < 0; i++)
    {
        if (q->e[i].seq == 0)
            slot = i;
    }

    if (slot < 0)
    {
        /* Full: the least important message makes room, the oldest of those. */
        int victim = 0;

        for (int i = 1; i < HA_MSG_QUEUE; i++)
        {
            const struct ha_msg_entry_s *a = &q->e[i];
            const struct ha_msg_entry_s *v = &q->e[victim];

            if (a->msg.priority < v->msg.priority
                || (a->msg.priority == v->msg.priority && a->seq < v->seq))
                victim = i;
        }

        if (q->e[victim].msg.priority > msg->priority)
            return -1;

        slot = victim;
    }

    struct ha_msg_entry_s *e = &q->e[slot];

    e->msg = *msg;
    e->seq = next_seq(q);
    e->expires = (msg->duration > 0) ? now + (uint64_t)msg->duration * 1000u : 0;
    e->announced = false;

    return slot;
}

unsigned ha_msg_queue_remove(struct ha_msg_queue_s *q, const char *id)
{
    unsigned n = 0;

    for (int i = 0; i < HA_MSG_QUEUE; i++)
    {
        if (q->e[i].seq == 0)
            continue;

        if (id == NULL || id[0] == '\0' || strcmp(q->e[i].msg.id, id) == 0)
        {
            memset(&q->e[i], 0, sizeof(q->e[i]));
            n++;
        }
    }

    return n;
}

bool ha_msg_queue_remove_seq(struct ha_msg_queue_s *q, uint32_t seq)
{
    int i = ha_msg_queue_find_seq(q, seq);

    if (i < 0)
        return false;

    memset(&q->e[i], 0, sizeof(q->e[i]));

    return true;
}

unsigned ha_msg_queue_expire(struct ha_msg_queue_s *q, uint64_t now)
{
    unsigned n = 0;

    for (int i = 0; i < HA_MSG_QUEUE; i++)
    {
        if (q->e[i].seq != 0 && q->e[i].expires != 0 && q->e[i].expires <= now)
        {
            memset(&q->e[i], 0, sizeof(q->e[i]));
            n++;
        }
    }

    return n;
}

int ha_msg_queue_head(const struct ha_msg_queue_s *q)
{
    int head = -1;

    for (int i = 0; i < HA_MSG_QUEUE; i++)
    {
        const struct ha_msg_entry_s *e = &q->e[i];

        if (e->seq == 0)
            continue;

        if (head < 0 || e->msg.priority > q->e[head].msg.priority
            || (e->msg.priority == q->e[head].msg.priority && e->seq > q->e[head].seq))
            head = i;
    }

    return head;
}

int ha_msg_queue_find_seq(const struct ha_msg_queue_s *q, uint32_t seq)
{
    if (seq == 0)
        return -1;

    for (int i = 0; i < HA_MSG_QUEUE; i++)
    {
        if (q->e[i].seq == seq)
            return i;
    }

    return -1;
}

unsigned ha_msg_queue_count(const struct ha_msg_queue_s *q)
{
    unsigned n = 0;

    for (int i = 0; i < HA_MSG_QUEUE; i++)
        n += (q->e[i].seq != 0) ? 1 : 0;

    return n;
}

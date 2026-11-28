/**
 * @file ha_discovery.cpp
 *
 * See ha_discovery.hpp.
 */

#include "ha_discovery.hpp"

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include <ArduinoJson.h>

/* Where the origin block points. Home Assistant shows it in the log of a
 * discovery message, so a broken config can be traced back to this project. */
#define HA_ORIGIN_NAME "oh-ez-touch"
#define HA_ORIGIN_URL  "https://github.com/c5n/oh-ez-touch"

/* ------------------------------------------------------------------- writer */

/* A bounded string builder. Writes past the end are counted, not done, and
 * leave `overflow` set: the caller checks once at the end. */
struct out_s
{
    char  *buf;
    size_t cap;
    size_t len;
    bool   overflow;
};

static void out_char(struct out_s *o, char c)
{
    if (o->len + 1 >= o->cap)
    {
        o->overflow = true;
        return;
    }

    o->buf[o->len++] = c;
    o->buf[o->len] = '\0';
}

static void out_raw(struct out_s *o, const char *s)
{
    while (*s != '\0')
        out_char(o, *s++);
}

/* A JSON string, quoted and escaped. Control characters become \u00XX. */
static void out_str(struct out_s *o, const char *s)
{
    out_char(o, '"');

    for (; *s != '\0'; s++)
    {
        unsigned char c = (unsigned char)*s;

        if (c == '"' || c == '\\')
        {
            out_char(o, '\\');
            out_char(o, (char)c);
        }
        else if (c < 0x20)
        {
            char esc[8];

            snprintf(esc, sizeof(esc), "\\u%04x", c);
            out_raw(o, esc);
        }
        else
        {
            out_char(o, (char)c);
        }
    }

    out_char(o, '"');
}

/* ,"key":"value" -- or nothing when value is NULL. `first` drops the comma. */
static void out_kv(struct out_s *o, const char *key, const char *value, bool first = false)
{
    if (value == NULL)
        return;

    if (first == false)
        out_char(o, ',');

    out_str(o, key);
    out_char(o, ':');
    out_str(o, value);
}

/* ,"key":"~/suffix" */
static void out_topic(struct out_s *o, const char *key, const char *suffix)
{
    if (suffix == NULL)
        return;

    out_char(o, ',');
    out_str(o, key);
    out_raw(o, ":\"~/");

    /* The suffix is one of this firmware's own topic names: no quotes, no
     * backslashes. out_str() would add the quotes in the wrong place. */
    out_raw(o, suffix);
    out_char(o, '"');
}

/* -------------------------------------------------------------------- names */

void ha_node_id(const char *hostname, char *out, size_t size)
{
    size_t n = 0;

    if (size == 0)
        return;

    for (const char *s = hostname; s != NULL && *s != '\0' && n + 1 < size; s++)
    {
        unsigned char c = (unsigned char)*s;

        out[n++] = (isalnum(c) || c == '_' || c == '-') ? (char)c : '_';
    }

    out[n] = '\0';

    if (n == 0)
        snprintf(out, size, "oheztouch");
}

void ha_node_from_mac(const char *mac, const char *hostname, char *out, size_t size)
{
    char   hex[13];
    size_t n = 0;

    for (const char *s = mac; s != NULL && *s != '\0'; s++)
    {
        if (*s == ':')
            continue;

        if (isxdigit((unsigned char)*s) == 0 || n >= 12)
        {
            n = 0;
            break;
        }

        hex[n++] = (char)tolower((unsigned char)*s);
    }

    hex[n] = '\0';

    /* All zero is what a port reports when it has no address yet. */
    if (n != 12 || strcmp(hex, "000000000000") == 0)
    {
        ha_node_id(hostname, out, size);
        return;
    }

    snprintf(out, size, "oheztouch_%s", hex);
}

bool ha_config_topic(char *out, size_t size, const char *disc_prefix,
                     const char *component, const char *node, const char *object)
{
    int n = snprintf(out, size, "%s/%s/%s/%s/config", disc_prefix, component, node, object);

    return n > 0 && (size_t)n < size;
}

void ha_version_label(char *out, size_t size, unsigned major, unsigned minor,
                      const char *git)
{
    if (git == NULL || git[0] == '\0' || strcmp(git, "unknown") == 0)
        snprintf(out, size, "%u.%02u", major, minor);
    else
        snprintf(out, size, "%u.%02u (%.7s)", major, minor, git);
}

/* ----------------------------------------------------------------- payloads */

bool ha_config_payload(char *out, size_t size, const struct ha_device_s *dev,
                       const struct ha_entity_s *ent)
{
    struct out_s o = {out, size, 0, false};
    char         uniq[2 * HA_NODE_MAX + 8];

    if (size == 0)
        return false;

    out[0] = '\0';

    snprintf(uniq, sizeof(uniq), "%s_%s", dev->node, ent->object);

    out_char(&o, '{');
    out_kv(&o, "~", dev->prefix, true);
    out_kv(&o, "name", ent->name);
    out_kv(&o, "uniq_id", uniq);
    out_topic(&o, "stat_t", ent->state);
    out_topic(&o, "cmd_t", ent->command);
    out_topic(&o, "avty_t", "status");
    out_kv(&o, "dev_cla", ent->device_class);
    out_kv(&o, "unit_of_meas", ent->unit);
    out_kv(&o, "stat_cla", ent->state_class);
    out_kv(&o, "ent_cat", ent->category);
    out_kv(&o, "ic", ent->icon);

    if (ent->extra != NULL)
    {
        out_char(&o, ',');
        out_raw(&o, ent->extra);
    }

    /* The device block is the same in every config. Home Assistant merges
     * them by "ids", so each config could carry the ids alone -- but then the
     * device would have no name until the one config with the full block
     * arrived, and the order is the broker's. */
    out_raw(&o, ",\"dev\":{\"ids\":[");
    out_str(&o, dev->node);
    out_char(&o, ']');
    out_kv(&o, "name", dev->name);
    out_kv(&o, "mf", HA_ORIGIN_NAME);
    out_kv(&o, "mdl", dev->model);
    out_kv(&o, "sw", dev->sw);
    out_kv(&o, "cu", dev->url);
    out_char(&o, '}');

    out_raw(&o, ",\"o\":{");
    out_kv(&o, "name", HA_ORIGIN_NAME, true);
    out_kv(&o, "sw", dev->sw);
    out_kv(&o, "url", HA_ORIGIN_URL);
    out_raw(&o, "}}");

    return o.overflow == false;
}

static bool is_http_url(const char *s)
{
    return s != NULL && (strncmp(s, "http://", 7) == 0 || strncmp(s, "https://", 8) == 0);
}

bool ha_update_state_json(char *out, size_t size, const struct ha_update_state_s *st)
{
    struct out_s o = {out, size, 0, false};
    char         pct[8];

    if (size == 0)
        return false;

    out[0] = '\0';

    out_char(&o, '{');
    out_kv(&o, "installed_version", st->installed, true);
    out_kv(&o, "latest_version", st->latest != NULL ? st->latest : st->installed);
    out_kv(&o, "title", st->title);
    out_kv(&o, "release_summary", st->summary);

    /* Home Assistant validates release_url as a URL and drops the whole state
     * message when it is not one. */
    if (is_http_url(st->url))
        out_kv(&o, "release_url", st->url);

    out_raw(&o, st->in_progress ? ",\"in_progress\":true" : ",\"in_progress\":false");

    if (st->percent >= 0 && st->percent <= 100)
    {
        snprintf(pct, sizeof(pct), "%d", st->percent);
        out_raw(&o, ",\"update_percentage\":");
        out_raw(&o, pct);
    }
    else
    {
        out_raw(&o, ",\"update_percentage\":null");
    }

    out_char(&o, '}');

    return o.overflow == false;
}

/* ------------------------------------------------------------------ release */

bool ha_version_parse(const char *s, unsigned *major, unsigned *minor)
{
    unsigned ma = 0;
    unsigned mi = 0;
    int      digits = 0;

    if (s == NULL)
        return false;

    while (isdigit((unsigned char)*s) && digits < 6)
    {
        ma = ma * 10 + (unsigned)(*s++ - '0');
        digits++;
    }

    if (digits == 0 || *s != '.')
        return false;

    s++;
    digits = 0;

    while (isdigit((unsigned char)*s) && digits < 6)
    {
        mi = mi * 10 + (unsigned)(*s++ - '0');
        digits++;
    }

    if (digits == 0)
        return false;

    *major = ma;
    *minor = mi;

    return true;
}

static int hex_digit(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

bool ha_sha256_from_hex(const char *hex, uint8_t out[32])
{
    if (hex == NULL || strlen(hex) != 64)
        return false;

    for (size_t i = 0; i < 32; i++)
    {
        int hi = hex_digit(hex[2 * i]);
        int lo = hex_digit(hex[2 * i + 1]);

        if (hi < 0 || lo < 0)
            return false;

        out[i] = (uint8_t)((hi << 4) | lo);
    }

    return true;
}

/* Copy a member that must be there and must fit. */
static bool copy_required(JsonVariantConst v, char *out, size_t size)
{
    const char *s = v.as<const char *>();

    if (s == NULL || s[0] == '\0' || strlen(s) >= size)
        return false;

    memcpy(out, s, strlen(s) + 1);

    return true;
}

bool ha_release_parse(const char *json, size_t len, struct ha_release_s *out)
{
    JsonDocument doc;

    memset(out, 0, sizeof(*out));

    if (json == NULL || len == 0)
        return false;

    if (deserializeJson(doc, json, len) != DeserializationError::Ok)
        return false;

    if (doc.is<JsonObjectConst>() == false)
        return false;

    if (copy_required(doc["version"], out->version, sizeof(out->version)) == false
        || copy_required(doc["target"], out->target, sizeof(out->target)) == false
        || copy_required(doc["url"], out->url, sizeof(out->url)) == false)
        return false;

    if (ha_version_parse(out->version, &out->major, &out->minor) == false)
        return false;

    /* Plain HTTP only: the client has no certificate store to check a server
     * against, and an https:// URL would fail later, during the install.
     * Printable ASCII without blanks: the HTTP client refuses anything else,
     * and its refusal would read as "no memory". */
    if (strncmp(out->url, "http://", 7) != 0)
        return false;

    for (const char *u = out->url; *u != '\0'; u++)
    {
        if (*u <= ' ' || *u >= 0x7f)
            return false;
    }

    if (ha_sha256_from_hex(doc["sha256"].as<const char *>(), out->sha256) == false)
        return false;

    /* Optional. A commit that does not fit is dropped rather than cut: a cut
     * hash would still compare equal to the right one, but it would be shown.
     * So is one shorter than git's own abbreviation (7) or not hex: "2" would
     * otherwise match every running commit that starts with a 2. */
    const char *git = doc["git"].as<const char *>();
    size_t      git_len = (git != NULL) ? strlen(git) : 0;
    bool        git_hex = git_len >= 7 && git_len < sizeof(out->git);

    for (size_t i = 0; git_hex && i < git_len; i++)
        git_hex = isxdigit((unsigned char)git[i]) != 0;

    if (git_hex)
        memcpy(out->git, git, git_len + 1);

    if (doc["size"].is<uint32_t>())
        out->size = doc["size"].as<uint32_t>();

    return true;
}

enum ha_release_cmp_e ha_release_compare(const struct ha_release_s *rel, unsigned major,
                                         unsigned minor, const char *git)
{
    if (rel->major != major)
        return rel->major > major ? HA_RELEASE_NEWER : HA_RELEASE_OLDER;

    if (rel->minor != minor)
        return rel->minor > minor ? HA_RELEASE_NEWER : HA_RELEASE_OLDER;

    /* Same number. Without a commit on both sides that is all there is to
     * compare. */
    if (rel->git[0] == '\0' || git == NULL || git[0] == '\0' || strcmp(git, "unknown") == 0)
        return HA_RELEASE_SAME;

    size_t a = strlen(rel->git);
    size_t b = strlen(git);
    size_t n = (a < b) ? a : b;

    return (strncasecmp(rel->git, git, n) == 0) ? HA_RELEASE_SAME : HA_RELEASE_NEWER;
}

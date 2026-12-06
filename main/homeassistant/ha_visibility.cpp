/**
 * @file ha_visibility.cpp
 *
 * See ha_visibility.hpp. ArduinoJson and libc only.
 */
#include "ha_visibility.hpp"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEXT_NONE 0xFFFFu

/* ------------------------------------------------------------------ setup */

void ha_vis_init(struct ha_vis_s *v, uint16_t screen_w, uint16_t screen_h)
{
    memset(v, 0, sizeof(*v));
    v->screen_w = screen_w;
    v->screen_h = screen_h;
}

void ha_vis_page_begin(struct ha_vis_s *v)
{
    v->node_count = 0;
    v->kid_count = 0;
    v->card_count = 0;
    v->text_used = 0;
    v->overflow = 0;

    for (size_t i = 0; i < HA_VIS_ENTITY_MAX; i++)
        v->entities[i].flags &= (uint8_t)~HA_VIS_F_USED;
}

/* ----------------------------------------------------------------- tables */

static uint8_t node_add(struct ha_vis_s *v, uint8_t kind)
{
    if (v->node_count >= HA_VIS_NODE_MAX)
    {
        v->overflow++;
        return HA_VIS_NONE;
    }

    struct ha_vis_node_s *n = &v->nodes[v->node_count];

    memset(n, 0, sizeof(*n));
    n->kind = kind;
    n->entity = HA_VIS_NONE;
    n->first = TEXT_NONE;
    n->second = TEXT_NONE;

    return v->node_count++;
}

static uint16_t text_add(struct ha_vis_s *v, const char *s)
{
    size_t len = strlen(s) + 1;

    if (len > (size_t)(HA_VIS_TEXT_LEN - v->text_used))
    {
        v->overflow++;
        return TEXT_NONE;
    }

    uint16_t at = v->text_used;

    memcpy(&v->text[at], s, len);
    v->text_used = (uint16_t)(v->text_used + len);

    return at;
}

static int entity_find(const struct ha_vis_s *v, const char *id)
{
    for (int i = 0; i < HA_VIS_ENTITY_MAX; i++)
        if (v->entities[i].id[0] != '\0' && strcmp(v->entities[i].id, id) == 0)
            return i;

    return -1;
}

/* The entity's index, taken into use by the page. A new entity takes a free
 * entry, or the entry of an entity no condition of this page reads. */
static uint8_t entity_use(struct ha_vis_s *v, const char *id)
{
    if (id == NULL || id[0] == '\0' || strlen(id) >= CONNECTOR_EVENT_NAME_LEN)
        return HA_VIS_NONE;

    int i = entity_find(v, id);

    if (i < 0)
    {
        for (int k = 0; k < HA_VIS_ENTITY_MAX && i < 0; k++)
            if (v->entities[k].id[0] == '\0')
                i = k;

        for (int k = 0; k < HA_VIS_ENTITY_MAX && i < 0; k++)
            if ((v->entities[k].flags & HA_VIS_F_USED) == 0)
                i = k;

        if (i < 0)
        {
            v->overflow++;
            return HA_VIS_NONE;
        }

        memset(&v->entities[i], 0, sizeof(v->entities[i]));
        strlcpy(v->entities[i].id, id, sizeof(v->entities[i].id));
    }

    v->entities[i].flags |= HA_VIS_F_USED;

    return (uint8_t)i;
}

bool ha_vis_is_entity_id(const char *id)
{
    const char *dot = (id != NULL) ? strchr(id, '.') : NULL;

    if (dot == NULL || dot == id || dot[1] == '\0' || id[0] < 'a' || id[0] > 'z')
        return false;

    for (const char *c = id; *c != '\0'; c++)
    {
        if (c == dot)
            continue;
        if (!((*c >= 'a' && *c <= 'z') || (*c >= '0' && *c <= '9') || *c == '_'))
            return false;
    }

    return true;
}

/* A value of a condition as text: a string as it is, a number as Home
 * Assistant writes a state. Anything else is no value. */
static const char *value_text(JsonVariantConst v, char *buf, size_t size)
{
    if (v.is<const char *>())
        return v.as<const char *>();

    if (v.is<long>())
    {
        snprintf(buf, size, "%ld", v.as<long>());
        return buf;
    }

    if (v.is<double>())
    {
        snprintf(buf, size, "%.15g", v.as<double>());
        return buf;
    }

    return NULL;
}

/* Store a value; a value that names an entity takes that entity into use, so
 * that its state is followed. */
static uint16_t value_add(struct ha_vis_s *v, JsonVariantConst value)
{
    char        buf[32];
    const char *t = value_text(value, buf, sizeof(buf));

    if (t == NULL)
        return TEXT_NONE;

    if (ha_vis_is_entity_id(t))
        entity_use(v, t);

    return text_add(v, t);
}

/* -------------------------------------------------------- media queries */

static const char *skip_space(const char *p, const char *end)
{
    while (p < end && isspace((unsigned char)*p))
        p++;

    return p;
}

/* The next word (letters, digits, '-') of [p, end) into `out`, lower case. */
static const char *word(const char *p, const char *end, char *out, size_t size)
{
    size_t n = 0;

    p = skip_space(p, end);

    while (p < end && (isalnum((unsigned char)*p) || *p == '-' || *p == '.'))
    {
        if (n + 1 < size)
            out[n++] = (char)tolower((unsigned char)*p);
        p++;
    }

    out[n] = '\0';

    return p;
}

/* A length in px: "768px", "48em" (16 px each), "0". -1 for none. */
static long length_px(const char *text)
{
    char *unit;
    double d = strtod(text, &unit);

    if (unit == text)
        return -1;

    if (strcmp(unit, "px") == 0 || (d == 0 && unit[0] == '\0'))
        return (long)d;

    if (strcmp(unit, "em") == 0 || strcmp(unit, "rem") == 0)
        return (long)(d * 16);

    return -1;
}

/* One feature: "(min-width: 768px)", the parentheses already taken off. -1
 * for one the panel does not know, which makes the whole query false, as an
 * unknown feature does in a browser. */
static int feature_matches(const char *p, const char *end, uint16_t w, uint16_t h)
{
    char name[24];
    char value[24];

    p = word(p, end, name, sizeof(name));
    p = skip_space(p, end);

    if (p >= end || *p != ':')
        return -1;

    p = word(p + 1, end, value, sizeof(value));

    if (skip_space(p, end) != end)
        return -1;

    if (strcmp(name, "orientation") == 0)
    {
        if (strcmp(value, "portrait") == 0)
            return h >= w;
        if (strcmp(value, "landscape") == 0)
            return w > h;
        return -1;
    }

    /* A touch screen: no hover, a coarse pointer. */
    if (strcmp(name, "hover") == 0 || strcmp(name, "any-hover") == 0)
        return strcmp(value, "none") == 0;

    if (strcmp(name, "pointer") == 0 || strcmp(name, "any-pointer") == 0)
        return strcmp(value, "coarse") == 0;

    long px = length_px(value);

    if (px < 0)
        return -1;

    if (strcmp(name, "min-width") == 0)
        return w >= px;
    if (strcmp(name, "max-width") == 0)
        return w <= px;
    if (strcmp(name, "width") == 0)
        return w == px;
    if (strcmp(name, "min-height") == 0)
        return h >= px;
    if (strcmp(name, "max-height") == 0)
        return h <= px;
    if (strcmp(name, "height") == 0)
        return h == px;

    return -1;
}

/* One query of the list: [only|not] [type] [and (feature)]... */
static bool query_matches(const char *p, const char *end, uint16_t w, uint16_t h)
{
    bool negate = false;
    bool result = true;
    bool first = true;
    char tok[16];

    p = skip_space(p, end);

    if (p >= end)
        return false;

    for (;;)
    {
        p = skip_space(p, end);

        if (p >= end)
            break;

        if (*p == '(')
        {
            const char *close = (const char *)memchr(p, ')', (size_t)(end - p));

            if (close == NULL)
                return false;

            int r = feature_matches(p + 1, close, w, h);

            if (r < 0)
                return false;

            result = result && r;
            p = close + 1;
            first = false;
            continue;
        }

        const char *next = word(p, end, tok, sizeof(tok));

        if (next == p)
            return false; /* a character no query has */

        p = next;

        if (strcmp(tok, "and") == 0 && first == false)
            continue;

        if (first && strcmp(tok, "not") == 0)
        {
            negate = true;
            continue;
        }

        if (first && strcmp(tok, "only") == 0)
            continue;

        if (first && (strcmp(tok, "all") == 0 || strcmp(tok, "screen") == 0))
        {
            first = false;
            continue;
        }

        if (first && strcmp(tok, "print") == 0)
        {
            result = false;
            first = false;
            continue;
        }

        return false;
    }

    return negate ? !result : result;
}

bool ha_vis_media_matches(const char *query, uint16_t w, uint16_t h)
{
    if (query == NULL)
        return false;

    const char *p = query;

    for (;;)
    {
        const char *comma = strchr(p, ',');
        const char *end = (comma != NULL) ? comma : p + strlen(p);

        if (query_matches(p, end, w, h))
            return true;

        if (comma == NULL)
            return false;

        p = comma + 1;
    }
}

/* ---------------------------------------------------------------- parsing */

static uint8_t parse_list(struct ha_vis_s *v, uint8_t kind, JsonVariantConst list, int depth);

static const char *entity_of(JsonVariantConst c)
{
    const char *e = c["entity"].as<const char *>();

    return (e != NULL) ? e : c["entity_id"].as<const char *>();
}

/* An entity for a condition: HA_VIS_NONE when the condition has none (its
 * state is then "unknown"). `*full` is set when it has one but the table is
 * full. */
static uint8_t condition_entity(struct ha_vis_s *v, JsonVariantConst c, bool *full)
{
    const char *id = entity_of(c);

    *full = false;

    if (id == NULL)
        return HA_VIS_NONE;

    uint8_t e = entity_use(v, id);

    *full = (e == HA_VIS_NONE);

    return e;
}

/* One condition object. HA_VIS_NONE: it holds always. */
static uint8_t parse_one(struct ha_vis_s *v, JsonVariantConst c, int depth)
{
    if (c.is<JsonObjectConst>() == false)
        return HA_VIS_NONE;

    const char *type = c["condition"].as<const char *>();

    if (type == NULL)
        type = (c["above"].isNull() && c["below"].isNull()) ? "state" : "numeric_state";

    if (strcmp(type, "and") == 0)
        return parse_list(v, HA_VIS_AND, c["conditions"], depth + 1);
    if (strcmp(type, "or") == 0)
        return parse_list(v, HA_VIS_OR, c["conditions"], depth + 1);
    if (strcmp(type, "not") == 0)
        return parse_list(v, HA_VIS_NOT, c["conditions"], depth + 1);

    if (strcmp(type, "screen") == 0)
    {
        const char *q = c["media_query"].as<const char *>();

        if (q != NULL && ha_vis_media_matches(q, v->screen_w, v->screen_h))
            return HA_VIS_NONE;

        return node_add(v, HA_VIS_FALSE);
    }

    if (strcmp(type, "user") == 0)
    {
        if (v->user_id[0] != '\0')
            for (JsonVariantConst u : c["users"].as<JsonArrayConst>())
                if (u.is<const char *>() && strcmp(u.as<const char *>(), v->user_id) == 0)
                    return HA_VIS_NONE;

        return node_add(v, HA_VIS_FALSE);
    }

    /* Not evaluated on the panel: no clock rule, no person, no columns. */
    if (strcmp(type, "time") == 0 || strcmp(type, "location") == 0
        || strcmp(type, "view_columns") == 0)
        return HA_VIS_NONE;

    /* An attribute's value is not kept: such a condition holds. */
    if (c["attribute"].isNull() == false)
        return HA_VIS_NONE;

    bool full;

    if (strcmp(type, "numeric_state") == 0)
    {
        uint8_t e = condition_entity(v, c, &full);

        if (full)
            return HA_VIS_NONE;

        /* No entity: no state, no number. */
        if (e == HA_VIS_NONE)
            return node_add(v, HA_VIS_FALSE);

        uint8_t n = node_add(v, HA_VIS_NUMERIC);

        if (n == HA_VIS_NONE)
            return HA_VIS_NONE;

        v->nodes[n].entity = e;
        v->nodes[n].first = value_add(v, c["above"]);
        v->nodes[n].second = value_add(v, c["below"]);

        return n;
    }

    /* "state", and every other type, as the frontend does. */
    JsonVariantConst value = c["state"];
    bool             negate = value.isNull();

    if (negate)
        value = c["state_not"];

    if (value.isNull())
        return node_add(v, HA_VIS_FALSE);

    uint8_t e = condition_entity(v, c, &full);

    if (full)
        return HA_VIS_NONE;

    uint8_t n = node_add(v, HA_VIS_STATE);

    if (n == HA_VIS_NONE)
        return HA_VIS_NONE;

    v->nodes[n].entity = e;
    v->nodes[n].negate = negate;

    uint16_t overflow = v->overflow;

    if (value.is<JsonArrayConst>())
    {
        for (JsonVariantConst one : value.as<JsonArrayConst>())
        {
            uint16_t at = value_add(v, one);

            if (at == TEXT_NONE)
                continue;
            if (v->nodes[n].count == 0)
                v->nodes[n].first = at;
            if (v->nodes[n].count < 255)
                v->nodes[n].count++;
        }
    }
    else
    {
        v->nodes[n].first = value_add(v, value);
        v->nodes[n].count = (v->nodes[n].first != TEXT_NONE) ? 1 : 0;
    }

    /* Values left out for a full text: the condition holds rather than
     * deciding on part of its values. */
    if (v->overflow != overflow)
        return HA_VIS_NONE;

    return n;
}

static uint8_t node_with_kids(struct ha_vis_s *v, uint8_t kind, const uint8_t *kids, size_t n)
{
    if (v->kid_count + n > HA_VIS_KID_MAX)
    {
        v->overflow++;
        return HA_VIS_NONE;
    }

    uint8_t node = node_add(v, kind);

    if (node == HA_VIS_NONE)
        return HA_VIS_NONE;

    v->nodes[node].first = v->kid_count;
    v->nodes[node].count = (uint8_t)n;
    memcpy(&v->kids[v->kid_count], kids, n);
    v->kid_count = (uint8_t)(v->kid_count + n);

    return node;
}

/* An and, or or not over the conditions of `list`. */
static uint8_t parse_list(struct ha_vis_s *v, uint8_t kind, JsonVariantConst list, int depth)
{
    /* No list: all three hold, as in the frontend. */
    if (list.is<JsonArrayConst>() == false)
        return HA_VIS_NONE;

    if (depth > HA_VIS_DEPTH_MAX)
    {
        v->overflow++;
        return HA_VIS_NONE;
    }

    uint8_t kids[HA_VIS_LIST_MAX];
    size_t  n = 0;

    for (JsonVariantConst c : list.as<JsonArrayConst>())
    {
        uint8_t k = parse_one(v, c, depth);

        /* A kid that holds always decides an or, and is left out of an and
         * and of a not (which is "not all"). */
        if (k == HA_VIS_NONE)
        {
            if (kind == HA_VIS_OR)
                return HA_VIS_NONE;
            continue;
        }

        if (n >= HA_VIS_LIST_MAX)
        {
            /* Left out: an or of what is left could be wrong both ways. */
            v->overflow++;
            if (kind == HA_VIS_OR)
                return HA_VIS_NONE;
            continue;
        }

        kids[n++] = k;
    }

    if (n == 0)
    {
        /* and: all of none hold; or: one of none does not; not: all of none
         * hold, so the not does not. */
        return (kind == HA_VIS_AND) ? HA_VIS_NONE : node_add(v, HA_VIS_FALSE);
    }

    if (n == 1 && kind != HA_VIS_NOT)
        return kids[0];

    return node_with_kids(v, kind, kids, n);
}

uint8_t ha_vis_parse(struct ha_vis_s *v, JsonVariantConst list, uint8_t outer)
{
    uint8_t own = parse_list(v, HA_VIS_AND, list, 0);

    if (outer == HA_VIS_NONE)
        return own;

    if (own == HA_VIS_NONE)
        return outer;

    const uint8_t both[2] = {outer, own};
    uint8_t       node = node_with_kids(v, HA_VIS_AND, both, 2);

    /* No room for the join: the container's condition, which the cards
     * around this one follow too. */
    return (node != HA_VIS_NONE) ? node : outer;
}

/* ------------------------------------------------------------- evaluation */

/* A number as the frontend's Number() reads it: blanks around it, "" is 0. */
static bool number_of(const char *text, double *out)
{
    char *end;

    while (*text == ' ' || *text == '\t' || *text == '\n')
        text++;

    if (*text == '\0')
    {
        *out = 0;
        return true;
    }

    /* strtod() reads "nan" and "inf", which Number() does not. */
    if (isalpha((unsigned char)*text))
        return false;

    *out = strtod(text, &end);

    while (*end == ' ' || *end == '\t' || *end == '\n')
        end++;

    return *end == '\0' && isfinite(*out);
}

/* The state of entity `e` of the table: NULL while unknown. */
static const char *state_at(const struct ha_vis_s *v, uint8_t e)
{
    if (e == HA_VIS_NONE)
        return "unknown";

    const struct ha_vis_entity_s *ent = &v->entities[e];

    if (ent->flags & HA_VIS_F_MISSING)
        return "unknown";

    if (ent->flags & HA_VIS_F_KNOWN)
        return ent->state;

    return NULL;
}

/* What a value that may name an entity stands for besides itself: the
 * entity's state. 1 with `*ref` set, 0 for nothing, -1 while unknown. */
static int value_ref(const struct ha_vis_s *v, const char *value, const char **ref)
{
    *ref = NULL;

    if (ha_vis_is_entity_id(value) == false)
        return 0;

    int i = entity_find(v, value);

    if (i < 0 || (v->entities[i].flags & HA_VIS_F_MISSING))
        return 0;

    if ((v->entities[i].flags & HA_VIS_F_KNOWN) == 0)
        return -1;

    *ref = v->entities[i].state;

    return 1;
}

static int eval_state(const struct ha_vis_s *v, const struct ha_vis_node_s *n)
{
    const char *st = state_at(v, n->entity);

    if (st == NULL)
        return HA_VIS_UNKNOWN;

    bool        hit = false;
    bool        unsure = false;
    const char *val = (n->first != TEXT_NONE) ? &v->text[n->first] : NULL;

    for (uint8_t k = 0; k < n->count && val != NULL && hit == false; k++)
    {
        const char *ref;
        int         r = value_ref(v, val, &ref);

        if (strcmp(val, st) == 0 || (r > 0 && strcmp(ref, st) == 0))
            hit = true;
        else if (r < 0)
            unsure = true;

        val += strlen(val) + 1;
    }

    if (hit == false && unsure)
        return HA_VIS_UNKNOWN;

    return (hit != (n->negate != 0)) ? HA_VIS_SHOWN : HA_VIS_HIDDEN;
}

/* A bound: 1 with `*out`, 0 when it is left out, -1 while unknown. */
static int bound_of(const struct ha_vis_s *v, uint16_t at, double *out)
{
    if (at == TEXT_NONE)
        return 0;

    const char *text = &v->text[at];
    const char *ref;
    int         r = value_ref(v, text, &ref);

    if (r < 0)
        return -1;

    return number_of((r > 0) ? ref : text, out) ? 1 : 0;
}

static int eval_numeric(const struct ha_vis_s *v, const struct ha_vis_node_s *n)
{
    const char *st = state_at(v, n->entity);

    if (st == NULL)
        return HA_VIS_UNKNOWN;

    double value;

    /* A missing entity's "unknown" is no number either. */
    if (number_of(st, &value) == false)
        return HA_VIS_HIDDEN;

    double above, below;
    int    ra = bound_of(v, n->first, &above);
    int    rb = bound_of(v, n->second, &below);

    if ((ra > 0 && !(above < value)) || (rb > 0 && !(below > value)))
        return HA_VIS_HIDDEN;

    if (ra < 0 || rb < 0)
        return HA_VIS_UNKNOWN;

    return HA_VIS_SHOWN;
}

static int eval_node(const struct ha_vis_s *v, uint8_t node, int depth)
{
    if (node == HA_VIS_NONE)
        return HA_VIS_SHOWN;

    /* The parse makes a tree, kids before parents; this only guards a
     * table that is not one. */
    if (node >= v->node_count || depth > HA_VIS_DEPTH_MAX * 2 + 4)
        return HA_VIS_SHOWN;

    const struct ha_vis_node_s *n = &v->nodes[node];

    switch (n->kind)
    {
    case HA_VIS_TRUE:
        return HA_VIS_SHOWN;

    case HA_VIS_FALSE:
        return HA_VIS_HIDDEN;

    case HA_VIS_STATE:
        return eval_state(v, n);

    case HA_VIS_NUMERIC:
        return eval_numeric(v, n);

    case HA_VIS_AND:
    case HA_VIS_NOT:
    case HA_VIS_OR:
    {
        /* Three-valued: a decided kid decides, an unknown one leaves the
         * result unknown unless another kid decides. */
        bool is_or = (n->kind == HA_VIS_OR);
        bool unsure = false;
        int  all = HA_VIS_SHOWN;

        for (uint8_t k = 0; k < n->count; k++)
        {
            int r = eval_node(v, v->kids[n->first + k], depth + 1);

            if (r == HA_VIS_UNKNOWN)
                unsure = true;
            else if (is_or && r == HA_VIS_SHOWN)
                return HA_VIS_SHOWN;
            else if (is_or == false && r == HA_VIS_HIDDEN)
            {
                all = HA_VIS_HIDDEN;
                break;
            }
        }

        if (is_or)
            return unsure ? HA_VIS_UNKNOWN : HA_VIS_HIDDEN;

        if (all == HA_VIS_SHOWN && unsure)
            return HA_VIS_UNKNOWN;

        if (n->kind == HA_VIS_NOT)
            return (all == HA_VIS_SHOWN) ? HA_VIS_HIDDEN : HA_VIS_SHOWN;

        return all;
    }

    default:
        return HA_VIS_SHOWN;
    }
}

int ha_vis_eval(const struct ha_vis_s *v, uint8_t node)
{
    return eval_node(v, node, 0);
}

/* ------------------------------------------------------------ the states */

bool ha_vis_track(struct ha_vis_s *v, uint8_t node, uint8_t tile)
{
    if (node == HA_VIS_NONE)
        return true;

    if (v->card_count >= HA_VIS_CARD_MAX)
    {
        v->overflow++;
        return false;
    }

    v->cards[v->card_count].node = node;
    v->cards[v->card_count].tile = tile;
    v->card_count++;

    return true;
}

bool ha_vis_set_state(struct ha_vis_s *v, const char *id, const char *state)
{
    int i = entity_find(v, id);

    if (i < 0)
        return false;

    struct ha_vis_entity_s *e = &v->entities[i];
    uint8_t                 old_flags = e->flags;
    bool                    same;

    if (state == NULL)
    {
        same = (e->flags & HA_VIS_F_MISSING) != 0;
        e->flags = (uint8_t)((e->flags & HA_VIS_F_USED) | HA_VIS_F_MISSING);
        e->state[0] = '\0';
    }
    else
    {
        same = (e->flags & HA_VIS_F_KNOWN) && strncmp(e->state, state, sizeof(e->state) - 1) == 0;
        strlcpy(e->state, state, sizeof(e->state));
        e->flags = (uint8_t)((e->flags & HA_VIS_F_USED) | HA_VIS_F_KNOWN);
    }

    return (old_flags & HA_VIS_F_USED) && same == false;
}

void ha_vis_states_complete(struct ha_vis_s *v)
{
    for (size_t i = 0; i < HA_VIS_ENTITY_MAX; i++)
    {
        struct ha_vis_entity_s *e = &v->entities[i];

        if ((e->flags & HA_VIS_F_USED) && (e->flags & HA_VIS_F_KNOWN) == 0)
        {
            e->flags = HA_VIS_F_USED | HA_VIS_F_MISSING;
            e->state[0] = '\0';
        }
    }
}

bool ha_vis_changed(const struct ha_vis_s *v)
{
    for (size_t i = 0; i < v->card_count; i++)
    {
        int  r = ha_vis_eval(v, v->cards[i].node);
        bool shown = (v->cards[i].tile != HA_VIS_NO_TILE);

        if ((shown && r == HA_VIS_HIDDEN) || (shown == false && r == HA_VIS_SHOWN))
            return true;
    }

    return false;
}

/* ------------------------------------------------------------- the view */

static bool card_has_conditions(JsonVariantConst card, int depth)
{
    if (depth > 8 || card.is<JsonObjectConst>() == false)
        return false;

    if (card["visibility"].isNull() == false)
        return true;

    const char *type = card["type"].as<const char *>();

    if (type != NULL && strcmp(type, "conditional") == 0)
        return true;

    for (JsonVariantConst row : card["entities"].as<JsonArrayConst>())
    {
        const char *rt = row["type"].as<const char *>();

        if (rt != NULL && strcmp(rt, "conditional") == 0)
            return true;
    }

    for (JsonVariantConst c : card["cards"].as<JsonArrayConst>())
        if (card_has_conditions(c, depth + 1))
            return true;

    return false;
}

bool ha_vis_card_has_conditions(JsonVariantConst card)
{
    return card_has_conditions(card, 0);
}

bool ha_vis_view_has_conditions(JsonVariantConst view)
{
    for (JsonVariantConst card : view["cards"].as<JsonArrayConst>())
        if (card_has_conditions(card, 0))
            return true;

    for (JsonVariantConst section : view["sections"].as<JsonArrayConst>())
    {
        if (section["visibility"].isNull() == false)
            return true;

        for (JsonVariantConst card : section["cards"].as<JsonArrayConst>())
            if (card_has_conditions(card, 0))
                return true;
    }

    return false;
}

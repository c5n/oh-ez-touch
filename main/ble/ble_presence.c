/**
 * @file ble_presence.c
 *
 * See ble_presence.h.
 */

#include "ble_presence.h"

#include <ctype.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>

/* The longest token worth comparing: an iBeacon identity is 48 characters. */
#define TOKEN_MAX 64

static bool is_separator(char c)
{
    return c == ',' || c == ';' || c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

/* The token as an address: 12 hex digits once the colons are gone. */
static bool token_is_key(const char *tok, size_t len, const char *key)
{
    char   hex[13];
    size_t n = 0;

    for (size_t i = 0; i < len; i++)
    {
        if (tok[i] == ':')
            continue;

        if (isxdigit((unsigned char)tok[i]) == 0 || n >= 12)
            return false;

        hex[n++] = (char)tolower((unsigned char)tok[i]);
    }

    hex[n] = '\0';

    return n == 12 && key != NULL && strcmp(hex, key) == 0;
}

static bool token_is_id(const char *tok, size_t len, const char *id)
{
    if (id == NULL || id[0] == '\0' || len == 0 || strlen(id) < len)
        return false;

    if (strncasecmp(tok, id, len) != 0)
        return false;

    /* The whole identity, or a prefix that ends where a field ends. */
    return id[len] == '\0' || id[len] == '-';
}

bool ble_presence_listed(const char *list, const char *key, const char *id)
{
    if (list == NULL)
        return false;

    const char *s = list;

    while (*s != '\0')
    {
        while (*s != '\0' && is_separator(*s))
            s++;

        const char *tok = s;

        while (*s != '\0' && is_separator(*s) == false)
            s++;

        size_t len = (size_t)(s - tok);

        if (len == 0 || len >= TOKEN_MAX)
            continue;

        if (token_is_key(tok, len, key) || token_is_id(tok, len, id))
            return true;
    }

    return false;
}

bool ble_presence_update(struct ble_presence_s *p, bool heard_near, uint64_t now,
                         uint64_t hold_ms)
{
    bool was = p->near;

    if (heard_near)
    {
        p->near = true;
        p->last_near = now;
    }
    else if (p->near && now - p->last_near >= hold_ms)
    {
        p->near = false;
    }

    return p->near != was;
}

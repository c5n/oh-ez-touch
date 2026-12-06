/**
 * @file ha_json.hpp
 *
 * How the Home Assistant connector reads JSON from the socket, with no socket
 * in it: the host tests cover all of this.
 *
 * - HaDepthReader passes a JSON text through and replaces every object or
 *   array deeper than HA_JSON_DEPTH with `null`. The replaced value is
 *   skipped with a counter, not by recursion. ArduinoJson counts the depth of
 *   skipped values too and fails the whole document with TooDeep past its
 *   nesting limit: one deep card would fail every page of a dashboard, and one
 *   entity with deep attributes would drop a whole change message. With the
 *   reader, the document loads without the deep parts, and the parser's
 *   recursion (the connector task's stack) stays at HA_JSON_DEPTH levels.
 * - ha_json_parse() parses through that reader and empties the document when
 *   the parse fails. A failed parse leaves part of the document behind, and
 *   its strings and pools are in the connector's pool. The next user of the
 *   pool overwrites them, and a later clear() or destructor of the document
 *   then follows overwritten pointers.
 * - ha_json_find_key() finds a key of the top-level object's members, one
 *   level down: "views" of the result in {"id":1,"result":{"views":[...]}},
 *   not a "views" deeper inside or in a string.
 *
 * A Source is anything with `int read()` that returns the next byte, or -1 at
 * the end.
 */
#ifndef HA_JSON_HPP
#define HA_JSON_HPP

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <ArduinoJson.h>

/* The deepest object or array that is kept, the top level being 1. The
 * deepest one the view filter reads is a tap_action at 10: view > sections >
 * section > cards > card > cards > card > cards > card > tap_action. Also
 * ArduinoJson's nesting limit, which then can never be reached. */
#define HA_JSON_DEPTH 10

template <class Source> class HaDepthReader
{
  public:
    /* `base`: how deep the value that is read sits in its document; its
     * own objects and arrays count from there. */
    explicit HaDepthReader(Source &source, size_t base = 0) : src(source), depth(base), floor(base)
    {
    }

    int read()
    {
        if (pending < 4)
            return "null"[pending++];

        int c = src.read();

        if (c < 0)
            return c;

        if (in_string)
        {
            if (escaped)
                escaped = false;
            else if (c == '\\')
                escaped = true;
            else if (c == '"')
                in_string = false;

            return c;
        }

        switch (c)
        {
        case '"':
            in_string = true;
            break;

        case '{':
        case '[':
            if (depth >= HA_JSON_DEPTH)
            {
                skip_rest();
                cut++;
                pending = 1;
                return 'n';
            }
            depth++;
            break;

        case '}':
        case ']':
            if (depth > floor)
                depth--;
            break;

        default:
            break;
        }

        return c;
    }

    /* Whether the value being read is still open: after a parse that
     * stopped in the middle of it (NoMemory). */
    bool open() const { return depth > floor || in_string; }

    /* Read the rest of an open value and throw it away, so that the source
     * is at the value's end as after a parse that succeeded. False at the
     * end of the input. */
    bool drain()
    {
        while (open())
            if (read() < 0)
                return false;

        return true;
    }

    size_t readBytes(char *buf, size_t len)
    {
        size_t done = 0;

        while (done < len)
        {
            int c = read();

            if (c < 0)
                break;

            buf[done++] = (char)c;
        }

        return done;
    }

    /* How many values were replaced with null. */
    size_t truncated() const { return cut; }

  private:
    /* The opening bracket has been read: read up to and including the one
     * that closes it. */
    void skip_rest()
    {
        size_t level = 1;
        bool   str = false;
        bool   esc = false;

        while (level > 0)
        {
            int c = src.read();

            if (c < 0)
                return;

            if (str)
            {
                if (esc)
                    esc = false;
                else if (c == '\\')
                    esc = true;
                else if (c == '"')
                    str = false;
            }
            else if (c == '"')
                str = true;
            else if (c == '{' || c == '[')
                level++;
            else if (c == '}' || c == ']')
                level--;
        }
    }

    Source &src;
    size_t  depth = 0;
    size_t  floor = 0;
    size_t  cut = 0;
    uint8_t pending = 4; /* index into "null"; 4: nothing pending */
    bool    in_string = false;
    bool    escaped = false;
};

/* Parse the next JSON value of `source` into `doc` through `filter`, with
 * objects and arrays deeper than HA_JSON_DEPTH left out. On an error `doc` is
 * empty. `truncated`, if not NULL, gets how many values were left out. */
template <class Source>
DeserializationError ha_json_parse(JsonDocument &doc, Source &source, JsonDocument &filter,
                                   size_t *truncated = NULL)
{
    HaDepthReader<Source> in(source);

    DeserializationError err =
        deserializeJson(doc, in, DeserializationOption::Filter(filter),
                        DeserializationOption::NestingLimit(HA_JSON_DEPTH));

    if (err)
        doc.clear();

    if (truncated != NULL)
        *truncated = in.truncated();

    return err;
}

/* Parse one object or array that sits `base` levels deep in its document
 * (a card of a view's `cards` sits 2 deep: the view, the array), with the
 * same cut at HA_JSON_DEPTH counted from the document's top. The value must
 * start with '{' or '[': then the parse reads exactly up to the bracket that
 * closes it.
 *
 * A value the pool has no room for (NoMemory) is read to its end and thrown
 * away, so that the caller can go on with what follows it; `doc` is empty.
 * `truncated`, if not NULL, is raised by the number of values left out. */
template <class Source>
DeserializationError ha_json_parse_part(JsonDocument &doc, Source &source, JsonDocument &filter,
                                        size_t base, size_t *truncated = NULL)
{
    HaDepthReader<Source> in(source, base);

    DeserializationError err =
        deserializeJson(doc, in, DeserializationOption::Filter(filter),
                        DeserializationOption::NestingLimit(HA_JSON_DEPTH - base));

    if (err)
        doc.clear();

    if (err == DeserializationError::NoMemory && in.drain() == false)
        err = DeserializationError::IncompleteInput;

    if (truncated != NULL)
        *truncated += in.truncated();

    return err;
}

/* Read `source` up to and including the colon after the key `key` of a member
 * of the top-level object's members ({"result":{"<key>":...}}). False at the
 * end of the input. The key must not need escapes. */
template <class Source> bool ha_json_find_key(Source &source, const char *key)
{
    const size_t len = strlen(key);
    size_t       depth = 0;
    bool         in_string = false;
    bool         escaped = false;
    bool         candidate = false; /* the string just read is `key`, at depth 2 */
    size_t       pos = 0;           /* bytes of the current string; past len: no match */

    for (;;)
    {
        int c = source.read();

        if (c < 0)
            return false;

        if (in_string)
        {
            if (escaped)
            {
                escaped = false;
                pos = len + 1;
            }
            else if (c == '\\')
                escaped = true;
            else if (c == '"')
            {
                in_string = false;
                candidate = (depth == 2 && pos == len);
            }
            else if (pos < len && c == key[pos])
                pos++;
            else
                pos = len + 1;

            continue;
        }

        if (c == ' ' || c == '\n' || c == '\r' || c == '\t')
            continue;

        if (c == ':' && candidate)
            return true;

        candidate = false;

        if (c == '"')
        {
            in_string = true;
            pos = 0;
        }
        else if (c == '{' || c == '[')
            depth++;
        else if ((c == '}' || c == ']') && depth > 0)
            depth--;
    }
}

#endif /* HA_JSON_HPP */

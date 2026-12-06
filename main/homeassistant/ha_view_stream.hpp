/**
 * @file ha_view_stream.hpp
 *
 * Reads one view of lovelace/config from a byte source, a card at a time,
 * with no socket in it: the host tests cover all of this.
 *
 * The view is never in memory as a whole. ha_view_read() walks the view's
 * object by hand and parses only these parts with ArduinoJson, each into a
 * pool of its own that the next part takes over:
 *
 * - the strings `title` and `path`;
 * - each element of `cards`;
 * - of each element of `sections`, the `visibility` list and each element
 *   of its `cards`.
 *
 * Everything else is skipped without a copy. What has to fit the pool is
 * therefore one card of the view (with the cards inside it, for a stack),
 * not the view: a view may have any number of cards.
 *
 * The parts go to a sink in the order of the JSON text. Two things follow
 * from that order, which the dashboard decides:
 *
 * - `path` can come after `cards`. The sink says with build() whether the
 *   cards are wanted; while it does not know the path yet, it has to build
 *   and throw the page away if the path then is another.
 * - A section's `visibility` can come after its `cards`.
 *   ha_view_section_visibility() handles both orders.
 *
 * A Source is anything with `int read()` that returns the next byte, or -1 at
 * the end. A Sink has:
 *
 *     ArduinoJson::Allocator *pool();   an empty pool for the next part
 *     bool build();                     whether cards and sections are wanted
 *     void path(const char *path);      the view's path, when it has one
 *     void card(JsonVariantConst card);
 *     void section_begin();
 *     void section_visibility(JsonVariantConst list);
 *     void section_end();
 *     void no_memory();                 a wanted part did not fit the pool
 */
#ifndef HA_VIEW_STREAM_HPP
#define HA_VIEW_STREAM_HPP

#include <stddef.h>
#include <string.h>

#include <ArduinoJson.h>

#include "ha_json.hpp"
#include "ha_model.hpp"

/* What ha_view_read() keeps of the view itself. */
struct ha_view_head_s
{
    char title[STR_TITLE_LEN];
    char path[HA_VIEW_LEN];
    bool has_path;
    bool subview;
};

/* How deep these sit in a view, the view being 1: what ha_json_parse_part()
 * counts the cut at HA_JSON_DEPTH from. */
#define HA_VIEW_DEPTH_STRING       1 /* title, path                     */
#define HA_VIEW_DEPTH_CARD         2 /* an element of cards             */
#define HA_VIEW_DEPTH_SECTION_VIS  3 /* a section's visibility          */
#define HA_VIEW_DEPTH_SECTION_CARD 4 /* an element of a section's cards */

template <class Source, class Sink> class HaViewReader
{
  public:
    HaViewReader(Source &source, Sink &sink, JsonDocument &card_filter,
                 struct ha_view_head_s *head, size_t *truncated)
        : in(source), out(sink), filter(card_filter), head(head), truncated(truncated)
    {
        everything.set(true);
    }

    /* The source is at the view's first byte, or at white space before it.
     * False when the view is not an object, or its text is not JSON or ends
     * early; the source is then somewhere inside the view. */
    bool read_view()
    {
        memset(head, 0, sizeof(*head));

        if (in.next_token() != '{')
            return false;

        return members(&HaViewReader::view_member);
    }

  private:
    /* The source with one byte of push-back, which the hand-walked parts
     * need after a number or a literal: only the byte after it says that it
     * has ended. Empty again whenever a value has been read to its end. */
    struct Input
    {
        explicit Input(Source &source) : src(source) {}

        int read()
        {
            if (pushed >= 0)
            {
                int c = pushed;
                pushed = -1;
                return c;
            }

            return src.read();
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

        void unread(int c) { pushed = c; }

        int next_token()
        {
            for (;;)
            {
                int c = read();

                if (c != ' ' && c != '\n' && c != '\r' && c != '\t')
                    return c;
            }
        }

        Source &src;
        int     pushed = -1;
    };

    typedef bool (HaViewReader::*member_fn)(const char *key, int first);

    /* The members of an object whose '{' has been read: `fn` gets each key
     * and the first byte of its value, and reads the value. A key that does
     * not fit `key` is no key this reader knows: it is passed as "". */
    bool members(member_fn fn)
    {
        for (;;)
        {
            int c = in.next_token();

            if (c == '}')
                return true;

            if (c == ',')
                continue;

            if (c != '"')
                return false;

            char key[16];

            if (read_key(key, sizeof(key)) == false || in.next_token() != ':')
                return false;

            if ((this->*fn)(key, in.next_token()) == false)
                return false;
        }
    }

    /* The rest of a key, after its opening quote. */
    bool read_key(char *key, size_t size)
    {
        size_t len = 0;
        bool   fits = true;

        for (;;)
        {
            int c = in.read();

            if (c < 0)
                return false;

            if (c == '"')
                break;

            if (c == '\\')
            {
                /* No key this reader knows needs an escape. */
                fits = false;

                if (in.read() < 0)
                    return false;

                continue;
            }

            if (len + 1 < size)
                key[len++] = (char)c;
            else
                fits = false;
        }

        key[fits ? len : 0] = '\0';

        return true;
    }

    /* The rest of a string, after its opening quote. */
    bool skip_string()
    {
        for (;;)
        {
            int c = in.read();

            if (c < 0)
                return false;

            if (c == '"')
                return true;

            if (c == '\\' && in.read() < 0)
                return false;
        }
    }

    /* A value whose first byte `c` has been read. */
    bool skip_value(int c)
    {
        if (c < 0)
            return false;

        if (c == '"')
            return skip_string();

        if (c == '{' || c == '[')
        {
            size_t level = 1;

            while (level > 0)
            {
                c = in.read();

                if (c < 0)
                    return false;

                if (c == '"')
                {
                    if (skip_string() == false)
                        return false;
                }
                else if (c == '{' || c == '[')
                    level++;
                else if (c == '}' || c == ']')
                    level--;
            }

            return true;
        }

        /* A number or a literal ends before the byte that cannot be part of
         * it, which belongs to what follows. */
        for (;;)
        {
            c = in.read();

            if (c < 0)
                return false;

            if (c == ',' || c == '}' || c == ']' || c == ' ' || c == '\n' || c == '\r'
                || c == '\t')
            {
                in.unread(c);
                return true;
            }
        }
    }

    /* One object or array, whose first byte `c` has been read, parsed into
     * `doc` through `f`. False for text that is not JSON; a value the pool
     * has no room for leaves `doc` empty and `*fits` false. */
    bool parse(JsonDocument &doc, int c, JsonDocument &f, size_t base, bool *fits)
    {
        in.unread(c);

        DeserializationError err = ha_json_parse_part(doc, in, f, base, truncated);

        *fits = (err == DeserializationError::Ok);

        if (err == DeserializationError::NoMemory)
        {
            out.no_memory();
            return true;
        }

        return *fits;
    }

    /* A string value into `text`, cut to its size; another value is skipped
     * and leaves `text` empty. `*found` says which. */
    bool read_string(int c, char *text, size_t size, bool *found)
    {
        *found = false;
        text[0] = '\0';

        if (c != '"')
            return skip_value(c);

        JsonDocument doc(out.pool());
        bool         fits;

        if (parse(doc, c, everything, HA_VIEW_DEPTH_STRING, &fits) == false)
            return false;

        const char *s = doc.as<const char *>();

        if (fits && s != NULL)
        {
            strlcpy(text, s, size);
            *found = true;
        }

        doc.clear();

        return true;
    }

    bool view_member(const char *key, int c)
    {
        bool found;

        if (strcmp(key, "title") == 0)
            return read_string(c, head->title, sizeof(head->title), &found);

        if (strcmp(key, "path") == 0)
        {
            if (read_string(c, head->path, sizeof(head->path), &found) == false)
                return false;

            head->has_path = found;

            if (found)
                out.path(head->path);

            return true;
        }

        if (strcmp(key, "subview") == 0)
        {
            head->subview = (c == 't');
            return skip_value(c);
        }

        if (strcmp(key, "cards") == 0 && c == '[' && out.build())
            return cards(HA_VIEW_DEPTH_CARD);

        if (strcmp(key, "sections") == 0 && c == '[' && out.build())
            return sections();

        return skip_value(c);
    }

    /* The elements of a `cards` array whose '[' has been read. */
    bool cards(size_t base)
    {
        for (;;)
        {
            int c = in.next_token();

            if (c == ']')
                return true;

            if (c == ',')
                continue;

            if (c != '{')
            {
                if (skip_value(c) == false)
                    return false;

                continue;
            }

            JsonDocument doc(out.pool());
            bool         fits;

            if (parse(doc, c, filter, base, &fits) == false)
                return false;

            if (fits)
                out.card(doc.as<JsonVariantConst>());

            doc.clear();
        }
    }

    bool sections()
    {
        for (;;)
        {
            int c = in.next_token();

            if (c == ']')
                return true;

            if (c == ',')
                continue;

            if (c != '{')
            {
                if (skip_value(c) == false)
                    return false;

                continue;
            }

            out.section_begin();

            if (members(&HaViewReader::section_member) == false)
                return false;

            out.section_end();
        }
    }

    bool section_member(const char *key, int c)
    {
        if (strcmp(key, "cards") == 0 && c == '[')
            return cards(HA_VIEW_DEPTH_SECTION_CARD);

        if (strcmp(key, "visibility") == 0 && c == '[')
        {
            JsonDocument doc(out.pool());
            bool         fits;

            if (parse(doc, c, everything, HA_VIEW_DEPTH_SECTION_VIS, &fits) == false)
                return false;

            if (fits)
                out.section_visibility(doc.as<JsonVariantConst>());

            doc.clear();

            return true;
        }

        return skip_value(c);
    }

    Input                  in;
    Sink                  &out;
    JsonDocument          &filter;
    JsonDocument           everything; /* the filter that keeps all of a part */
    struct ha_view_head_s *head;
    size_t                *truncated;
};

/**
 * Read the next view of `source` -- an element of lovelace/config's `views`
 * -- and hand its parts to `sink`.
 *
 * @param card_filter  ha_card_filter()
 * @param head         gets the view's title, path and subview flag
 * @param truncated    raised by the number of values deeper than
 *                     HA_JSON_DEPTH that were left out; may be NULL
 * @return false when the view is not an object, or the text is not JSON or
 *   ends early
 */
template <class Source, class Sink>
bool ha_view_read(Source &source, Sink &sink, JsonDocument &card_filter,
                  struct ha_view_head_s *head, size_t *truncated = NULL)
{
    size_t none = 0;

    HaViewReader<Source, Sink> reader(source, sink, card_filter, head,
                                      (truncated != NULL) ? truncated : &none);

    return reader.read_view();
}

#endif /* HA_VIEW_STREAM_HPP */

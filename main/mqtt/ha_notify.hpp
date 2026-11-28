/**
 * @file ha_notify.hpp
 *
 * Messages from Home Assistant on the panel, the pure part: what a payload on
 * `<prefix>/message/set` means, and the small queue of messages that wait for
 * the screen.
 *
 * Pure -- libc and ArduinoJson only -- so that test/host reaches all of it.
 * The box on the screen, the topics and the sound are ui/ui_notify.cpp.
 *
 * Every limit here is a fixed size. A payload that is too long is cut at a
 * UTF-8 character boundary, never rejected: a long text from an automation
 * still says most of what it had to say. The queue holds HA_MSG_QUEUE
 * messages; what does not fit is dropped by priority and then by age, so a
 * storm of messages can never take more memory than the queue has.
 */
#ifndef HA_NOTIFY_HPP
#define HA_NOTIFY_HPP

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* With the terminator. Sized for the box on a 240 px wide panel: one line of
 * title, about seven lines of text. A German umlaut takes two bytes. */
#define HA_MSG_ID_MAX    16
#define HA_MSG_TITLE_MAX 40
#define HA_MSG_TEXT_MAX  200
#define HA_MSG_ICON_MAX  32
#define HA_MSG_SOUND_MAX 12

/** How many messages the panel keeps: the one on the screen and the ones
 * behind it. */
#define HA_MSG_QUEUE 3

/** The longest duration a message can ask for, in seconds: one day. */
#define HA_MSG_DURATION_MAX 86400u

/** The priority of a message. It selects the colour of the title bar and the
 * default sound, and a higher one comes to the front of the queue. */
enum ha_msg_prio_e
{
    HA_MSG_INFO = 0,
    HA_MSG_WARNING,
    HA_MSG_ALARM,
};

/** What a payload asks for. */
enum ha_msg_action_e
{
    HA_MSG_INVALID = 0, /**< not a message: nothing to do */
    HA_MSG_SHOW,        /**< show the message */
    HA_MSG_CLEAR,       /**< remove the message with this id, or all with "" */
};

/** One message, as parsed. Every string is terminated and printable. */
struct ha_message_s
{
    /** Optional. A message with the id of a message in the queue replaces it;
     * `message/clear` removes it by this id. [A-Za-z0-9_.-] only. */
    char id[HA_MSG_ID_MAX];
    /** "" when the payload had none: the panel shows its default title. */
    char title[HA_MSG_TITLE_MAX];
    char text[HA_MSG_TEXT_MAX];
    /** "" or a name of the built-in icon set, or "mdi:<name>". */
    char icon[HA_MSG_ICON_MAX];
    /** "": the theme's sound for the priority. Else a name of the sound
     * vocabulary (ui_sound_names[]). Ignored when `beep` is false. */
    char sound[HA_MSG_SOUND_MAX];
    uint8_t  priority; /**< enum ha_msg_prio_e */
    bool     beep;     /**< make a sound when the message comes up */
    bool     wake;     /**< wake the display when the message comes up */
    uint32_t duration; /**< seconds on the screen; 0: until dismissed */
};

/**
 * Parse a payload of `message/set`.
 *
 * A payload that starts with `{` is a JSON object:
 *
 *     {"title": "Post", "message": "Post ist da", "id": "post",
 *      "priority": "info", "duration": 600, "beep": true,
 *      "icon": "mdi:mailbox", "wake": true}
 *
 * Only "message" (or "text") is necessary. `{"clear": true}` and
 * `{"clear": true, "id": "post"}` remove messages instead. Unknown members are
 * ignored. "priority" is "info", "warning" or "alarm" (also "low", "normal",
 * "high", "critical", "error", or 0 to 2). "beep" is a bool or the name of a
 * sound. Anything else is the text of the message, with the default title.
 *
 * @return what the payload asks for. `out` is fully written either way.
 */
enum ha_msg_action_e ha_message_parse(const char *payload, size_t len,
                                      struct ha_message_s *out);

/** A priority from its name or number; `fallback` for anything unknown. */
uint8_t ha_msg_priority_from(const char *name, uint8_t fallback);

/**
 * Copy `src` into `dst` as text that is safe to show: at most `size - 1`
 * bytes, cut at a UTF-8 character boundary, invalid UTF-8 bytes replaced by
 * '?', and control characters other than '\n' replaced by a space.
 */
void ha_msg_copy_text(char *dst, size_t size, const char *src, bool keep_newline);

/** One place in the queue. */
struct ha_msg_entry_s
{
    struct ha_message_s msg;
    uint32_t            seq;      /**< order of arrival; 0: the place is free */
    uint64_t            expires;  /**< ms; 0: never */
    bool                announced; /**< it was on the screen once: no second
                                    * sound, no second wake */
};

/** The messages in the panel. Zero-initialised is empty. */
struct ha_msg_queue_s
{
    struct ha_msg_entry_s e[HA_MSG_QUEUE];
    uint32_t              next_seq;
};

/** Empty the queue. */
void ha_msg_queue_init(struct ha_msg_queue_s *q);

/**
 * Add a message that arrived at `now` (ms).
 *
 * A message with the id of a queued one replaces it, and counts as new. With
 * the queue full, the lowest priority and among those the oldest message
 * makes room; a new message of a lower priority than all queued ones is
 * dropped.
 *
 * @return the index of the place it took, or -1 when it was dropped.
 */
int ha_msg_queue_push(struct ha_msg_queue_s *q, const struct ha_message_s *msg,
                      uint64_t now);

/** Remove the messages with this id; NULL or "" removes all.
 * @return how many were removed. */
unsigned ha_msg_queue_remove(struct ha_msg_queue_s *q, const char *id);

/** Remove the message with this sequence number. @return true if it was there. */
bool ha_msg_queue_remove_seq(struct ha_msg_queue_s *q, uint32_t seq);

/** Remove the messages whose duration ended at or before `now` (ms).
 * @return how many were removed. */
unsigned ha_msg_queue_expire(struct ha_msg_queue_s *q, uint64_t now);

/**
 * The message for the screen: the highest priority, and among those the
 * newest. A message that waits behind it comes back when it goes.
 *
 * @return its index, or -1 when the queue is empty.
 */
int ha_msg_queue_head(const struct ha_msg_queue_s *q);

/** The index of the message with this sequence number, or -1. */
int ha_msg_queue_find_seq(const struct ha_msg_queue_s *q, uint32_t seq);

/** How many messages are in the queue. */
unsigned ha_msg_queue_count(const struct ha_msg_queue_s *q);

#endif /* HA_NOTIFY_HPP */

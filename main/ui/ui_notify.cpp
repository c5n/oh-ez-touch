/**
 * @file ui_notify.cpp
 *
 * See ui_notify.hpp.
 *
 * One box shows one message: the one at the head of the queue
 * (mqtt/ha_notify.hpp), which is the highest priority and among those the
 * newest. The others wait, and the title says how many: "Post (+1)". Closing
 * the box with its check mark removes that message and brings up the next.
 *
 * Three things keep a storm of messages harmless:
 *
 * - the MQTT client keeps one message per wide subscription, so a burst
 *   between two loops arrives here as its last message;
 * - the queue has three places, whatever arrives;
 * - the box is made again at most every REDRAW_MS, whatever changed: a new
 *   message, a new text under the same id, or a new count in the title. A
 *   message on the screen stays there HOLD_MS before one of the same or a
 *   lower priority replaces it; a higher priority replaces it after
 *   REDRAW_MS. The panel makes a sound at most every SOUND_GAP_MS. The
 *   software renderer needs tens of milliseconds for the box, and without
 *   the limit a stream of replacements kept it drawing;
 * - a message that finds no room, or is not one, is counted and logged once
 *   per LOG_GAP_MS, not once each: a line on the UART costs milliseconds.
 */

#include "ui_notify.hpp"

#include "homeassistant/ha_model.hpp"
#include "icons/icon_set.hpp"
#include "mqtt/ha_notify.hpp"
#include "mqtt/ohez_mqtt.hpp"
#include "port/port_sys.h"
#include "ui/ui_activity.h"
#include "ui/ui_beep.hpp"
#include "ui/ui_messagebox.hpp"

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ui_notify";

/* How long a message is on the screen at least before another of the same or
 * a lower priority replaces it. */
#define HOLD_MS 2000

/* How long after one sound the next message may make another. */
#define SOUND_GAP_MS 2000

/* How often the box may be made again at most. */
#define REDRAW_MS 500

/* How often the drop counters are logged at most. */
#define LOG_GAP_MS 5000

/* The title when the message has none. */
#define DEFAULT_TITLE "Home Assistant"

Messagebox notify_messagebox;

/* About 1 KB, in .bss rather than on the heap: a fixed cost is easier to plan
 * on a panel whose heap is the scarcest thing it has, and a queue that came
 * and went with the messages would fragment it. */
static struct ha_msg_queue_s queue;

static uint32_t shown_seq = 0;   /* the message on the screen; 0: none */
static uint64_t shown_since = 0; /* ms */
static unsigned shown_count = 0; /* the queue length its title was made for */
static uint64_t last_sound = 0;  /* ms; 0: none yet */

static unsigned dropped = 0;     /* no room, since the last log line */
static unsigned rejected = 0;    /* not a message, since the last log line */
static uint64_t last_log = 0;    /* ms */

static int  published_shown = -1; /* -1: not published in this session */
static bool was_connected = false;

/* The least stack the loop's task has left unused, as seen after a message:
 * logged when it drops, so a bench run shows whether a message is the
 * deepest thing the task does. UINT32_MAX: not measured yet. */
static uint32_t stack_min = UINT32_MAX;

/* The icon of the message on the screen. The record is in flash; the
 * descriptor must outlive the image that shows it. */
static lv_image_dsc_t icon_dsc;

/* -------------------------------------------------------------------- input */

static void message_set(const char *topic, const char *value)
{
    (void)topic;

    struct ha_message_s m;

    switch (ha_message_parse(value, strlen(value), &m))
    {
    case HA_MSG_SHOW:
        if (ha_msg_queue_push(&queue, &m, port_millis()) < 0)
            dropped++;
        break;

    case HA_MSG_CLEAR:
        ha_msg_queue_remove(&queue, m.id);
        break;

    default:
        rejected++;
        break;
    }

    /* Bytes on the device, words in the simulator's FreeRTOS port. */
    uint32_t free_now = (uint32_t)uxTaskGetStackHighWaterMark(NULL);

    if (free_now < stack_min)
    {
        stack_min = free_now;
        ESP_LOGI(TAG, "loop task: %u of its stack never used", (unsigned)free_now);
    }
}

static void message_clear(const char *topic, const char *value)
{
    (void)topic;

    /* The button's payload is "all"; an empty one is what a cleared retained
     * topic would send, and it means the same. */
    if (value[0] == '\0' || strcasecmp(value, "all") == 0)
        ha_msg_queue_remove(&queue, NULL);
    else
        ha_msg_queue_remove(&queue, value);
}

static void display_wake(const char *topic, const char *value)
{
    (void)topic;
    (void)value;

    ohez_display_wake();
}

/* ------------------------------------------------------------------- screen */

static enum Messagebox::messagebox_type_e box_type(uint8_t priority)
{
    switch (priority)
    {
    case HA_MSG_ALARM:   return Messagebox::ERROR;
    case HA_MSG_WARNING: return Messagebox::WARNING;
    default:             return Messagebox::INFO;
    }
}

/* The built-in icon for a name, or NULL: a name of the icon set, or an
 * "mdi:" name the Home Assistant model knows. */
static const lv_image_dsc_t *icon_for(const char *name)
{
    size_t size = 0;

    if (name[0] == '\0')
        return NULL;

    if (strncmp(name, "mdi:", 4) == 0)
        name = ha_icon_from_mdi(name);

    const unsigned char *data = (name != NULL) ? icon_set_get(name, NULL, &size) : NULL;

    if (data == NULL)
        return NULL;

    /* The same descriptor every tile's built-in icon uses; see
     * ui_settings.cpp, which builds its icon list the same way. */
    memset(&icon_dsc, 0, sizeof(icon_dsc));
    icon_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    icon_dsc.header.cf = LV_COLOR_FORMAT_I4;
    icon_dsc.header.w = ICON_SET_PIXEL_SIZE;
    icon_dsc.header.h = ICON_SET_PIXEL_SIZE;
    icon_dsc.header.stride = ICON_SET_STRIDE;
    icon_dsc.data_size = (uint32_t)size;
    icon_dsc.data = data;

    return &icon_dsc;
}

static void show(struct ha_msg_entry_s *e, uint64_t now)
{
    const struct ha_message_s *m = &e->msg;
    unsigned                   count = ha_msg_queue_count(&queue);
    char                       title[HA_MSG_TITLE_MAX + 16];
    const char                *t = (m->title[0] != '\0') ? m->title : DEFAULT_TITLE;

    if (count > 1)
        snprintf(title, sizeof(title), "%.*s (+%u)", HA_MSG_TITLE_MAX - 1, t, count - 1);
    else
        snprintf(title, sizeof(title), "%s", t);

    /* A sound only for a message that was not on the screen before, and not
     * twice inside SOUND_GAP_MS. */
    bool sound = (e->announced == false && m->beep
                  && (last_sound == 0 || now - last_sound >= SOUND_GAP_MS));

    enum ui_sound_e named = (m->sound[0] != '\0') ? ui_sound_from_name(m->sound) : UI_SOUND_COUNT;

    notify_messagebox.create(box_type(m->priority), title, m->text, 0,
                             sound && named == UI_SOUND_COUNT);
    notify_messagebox.setCloses(true);
    notify_messagebox.setIcon(icon_for(m->icon));

    if (sound)
    {
        if (named != UI_SOUND_COUNT)
            ui_beep_play(named);

        last_sound = now;
    }

    if (e->announced == false && m->wake)
        ohez_display_wake();

    e->announced = true;
    shown_seq = e->seq;
    shown_since = now;
    shown_count = count;
}

static void take_down(void)
{
    notify_messagebox.destroy();
    shown_seq = 0;
    shown_count = 0;
}

/* ------------------------------------------------------------------- output */

static void publish_dismissed(const char *id)
{
    char topic[128];
    char payload[64];

    snprintf(topic, sizeof(topic), "%s/message/event", ohez_mqtt_prefix());
    snprintf(payload, sizeof(payload), "{\"event_type\":\"dismissed\",\"id\":\"%s\"}", id);

    /* Not retained: an event that Home Assistant read again after its restart
     * would be a second dismissal. */
    ohez_mqtt_publish_topic(topic, payload, false);
}

static void publish_state(void)
{
    bool connected = ohez_mqtt_connected();

    /* A new session holds none of the last one's retained messages. */
    if (connected && was_connected == false)
        published_shown = -1;

    was_connected = connected;

    int shown = (notify_messagebox.isUp() && shown_seq != 0) ? 1 : 0;

    if (connected && shown != published_shown
        && ohez_mqtt_publish_value("message/shown", shown ? "ON" : "OFF"))
        published_shown = shown;
}

/* ---------------------------------------------------------------------- API */

void ui_notify_setup(void)
{
    ha_msg_queue_init(&queue);

    ohez_mqtt_subscribe_at(OHEZ_MQTT_ROOT_DEVICE, "message/set", message_set,
                           OHEZ_MQTT_SUB_LIVE | OHEZ_MQTT_SUB_WIDE);
    ohez_mqtt_subscribe_live("message/clear", message_clear);
    ohez_mqtt_subscribe_live("display/wake", display_wake);
}

void ui_notify_loop(void)
{
    uint64_t now = port_millis();

    /* Closed on the panel: that message is done with. */
    if (notify_messagebox.takeClosed())
    {
        int i = ha_msg_queue_find_seq(&queue, shown_seq);

        if (i >= 0)
        {
            publish_dismissed(queue.e[i].msg.id);
            ha_msg_queue_remove_seq(&queue, shown_seq);
        }

        take_down();
    }

    if ((dropped != 0 || rejected != 0) && now - last_log >= LOG_GAP_MS)
    {
        ESP_LOGW(TAG, "%u messages found no room, %u payloads were no message", dropped,
                 rejected);
        dropped = 0;
        rejected = 0;
        last_log = now;
    }

    ha_msg_queue_expire(&queue, now);

    int  head = ha_msg_queue_head(&queue);
    bool redraw_due = (shown_seq == 0 || now - shown_since >= REDRAW_MS);

    if (head < 0)
    {
        if (shown_seq != 0)
            take_down();
    }
    else if (redraw_due == false)
    {
        /* Whatever changed waits for the next redraw. */
    }
    else if (queue.e[head].seq != shown_seq)
    {
        int  cur = ha_msg_queue_find_seq(&queue, shown_seq);
        bool hold = (cur >= 0 && queue.e[head].msg.priority <= queue.e[cur].msg.priority
                     && now - shown_since < HOLD_MS);

        if (hold == false)
            show(&queue.e[head], now);
    }
    else if (ha_msg_queue_count(&queue) != shown_count)
    {
        /* The same message, with more or fewer behind it: a new title. No
         * sound -- it is announced -- and no wake. */
        show(&queue.e[head], now);
    }

    publish_state();
}

unsigned ui_notify_count(void)
{
    return ha_msg_queue_count(&queue);
}

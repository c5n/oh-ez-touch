/**
 * @file connector_ha.cpp
 *
 * connector/connector.hpp for Home Assistant.
 *
 * One task holds one WebSocket connection to /api/websocket (ha_ws.c),
 * authenticated with the long-lived access token. Everything goes over it:
 *
 * - A page is a view of a Lovelace dashboard. lovelace/config sends the whole
 *   dashboard in one message, which can be larger than any buffer the panel
 *   has, so it is parsed while it arrives: the views array is walked one
 *   element at a time, and the wanted view one card at a time
 *   (ha_view_stream.hpp). Each card is deserialized through a filter
 *   (ha_card_filter()) and becomes its tiles (ha_view_add_card()) before the
 *   next one is read. Of every other view only the title and path are kept,
 *   for the root page's link tiles.
 * - The states of the page's entities come from subscribe_entities. Its first
 *   message gives every entity's state and attributes, which decide the tile
 *   types (ha_tile_apply_state()); then the page goes to the UI. The later
 *   messages give changes, which become item events.
 * - A command becomes a call_service message (ha_command_message()).
 * - A state poll of the UI is answered from the task's copy of the states:
 *   the subscription keeps it current.
 * - A change of the dashboard on screen (event lovelace_updated, by its
 *   url_path) asks the UI to fetch the page again.
 * - The doorbell's ring entity has a subscribe_entities of its own, kept for
 *   as long as a ring entity is set, whatever page is on screen. A ring
 *   (ha_bell_rings()) sets a flag the UI takes.
 * - The visibility conditions of the page's cards (ha_visibility.hpp) are
 *   evaluated against the states of the entities they read, which the page's
 *   subscribe_entities includes. A card whose condition does not hold gets
 *   no tile; when a condition's result changes so that a card comes or goes,
 *   the UI is asked to fetch the page again. The condition table is
 *   allocated when the first view with a condition loads.
 * - A camera's or an image entity's picture is the one thing that does not
 *   come over the WebSocket: it is a GET of its own (ha_http.c), decoded
 *   while it arrives (openhab/image_decode.c, which is connector-neutral).
 *
 * The page is built in the shared work buffer, at its front, with the JSON
 * documents' pool behind it, and handed to the UI as the result's payload
 * (WORK_BUF_HA_READ, then WORK_BUF_HA_RESULT) -- the way the openHAB client
 * hands over a page body. Sitemap::parse() below copies it into the page
 * model.
 *
 * The task reads no Config: connector_configure() copies the four values it
 * needs under a lock, and connector_bell_follow() the ring entity.
 */
#include "sdkconfig.h"

#include "connector/connector.hpp"

#include "ha_arena.hpp"
#include "ha_http.h"
#include "ha_json.hpp"
#include "ha_model.hpp"
#include "ha_view_stream.hpp"
#include "ha_visibility.hpp"
#include "ha_ws.h"
#include "icons/icon_set.hpp"
#include "mem/work_buf.h"
#include "openhab/image_decode.h"
#include "port/port_display.h"

#include <ArduinoJson.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

static const char *TAG = "connector";

/* The simulator's host pthread needs far more stack than a device task; see
 * the same note in openhab_client.cpp. On the device ArduinoJson's recursion
 * for the nested cards is the largest user. */
#if CONFIG_IDF_TARGET_LINUX
#define HA_TASK_STACK_SIZE 32768
#else
#define HA_TASK_STACK_SIZE 6144
#endif

/* Equal to the task that draws; see OPENHAB_CLIENT_TASK_PRIORITY. */
#define HA_TASK_PRIORITY 1

#define HA_REQUEST_QUEUE_DEPTH 12
#define HA_RESULT_QUEUE_DEPTH  4
#define HA_EVENT_QUEUE_DEPTH   8

/* Every wait inside one message, and the connect. */
#define HA_IO_TIMEOUT_MS 5000
/* The whole of a page: the dashboard, the subscription and its first state. */
#define HA_PAGE_TIMEOUT_MS 10000
/* After a failed connection. */
#define HA_RETRY_MS 10000
/* A ping when the connection has been quiet this long, and the connection is
 * given up when nothing at all arrived for HA_DEAD_MS. */
#define HA_PING_MS 30000
#define HA_DEAD_MS 75000

/* The tiles and the clock items of one page. */
#define HA_ENTITY_MAX (ITEM_COUNT_MAX + CLOCK_ITEM_COUNT)

static_assert(sizeof(struct ha_page_s) < CONNECTOR_PAGE_BUFFER_SIZE / 2,
              "a page leaves too little of the work buffer for the JSON");
static_assert(HA_ENTITY_LEN == CONNECTOR_EVENT_NAME_LEN, "entity id width");

/* ------------------------------------------------------- the configuration */

static SemaphoreHandle_t config_lock;

static struct
{
    char     host[32];
    int      port;
    char     token[256];
    char     clock_frame[STR_LABEL_LEN];
    char     bell[HA_ENTITY_LEN]; /* the ring entity, "" for no doorbell */
    bool     portrait;            /* the screen, for `screen` conditions */
    uint32_t revision;
} config_copy;

void connector_configure(const Config *config)
{
    if (config_lock == NULL)
        config_lock = xSemaphoreCreateMutex();

    if (config_lock == NULL)
        return;

    xSemaphoreTake(config_lock, portMAX_DELAY);

    bool changed = strcmp(config_copy.host, config->item.homeassistant.hostname) != 0
                || config_copy.port != config->item.homeassistant.port
                || strcmp(config_copy.token, config->item.homeassistant.token) != 0;

    strlcpy(config_copy.host, config->item.homeassistant.hostname, sizeof(config_copy.host));
    config_copy.port = config->item.homeassistant.port;
    strlcpy(config_copy.token, config->item.homeassistant.token, sizeof(config_copy.token));
    strlcpy(config_copy.clock_frame, config->item.backlight.clock_frame,
            sizeof(config_copy.clock_frame));
    config_copy.portrait = (config->item.ui.orientation == UI_ORIENTATION_PORTRAIT);

    if (changed)
        config_copy.revision++;

    xSemaphoreGive(config_lock);
}

struct connector_server_s connector_server(const Config *config)
{
    struct connector_server_s server;

    server.host = config->item.homeassistant.hostname;
    server.port = config->item.homeassistant.port;
    server.root = config->item.homeassistant.dashboard;

    return server;
}

bool connector_root_ref(char *out, size_t out_size, const char *website, const char *root)
{
    (void)website;

    int len = snprintf(out, out_size, "ha:%s", root);

    return (len > 0 && (size_t)len < out_size);
}

const char *connector_name(void)
{
    return "Home Assistant";
}

/* -------------------------------------------------------------- the queues */

enum ha_request_e
{
    HA_REQ_PAGE,
    HA_REQ_STATE,
    HA_REQ_COMMAND,
    HA_REQ_IMAGE,
};

struct ha_request_s
{
    uint8_t  type;       /* enum ha_request_e */
    uint8_t  slot;
    uint32_t generation;
    char     ref[HA_REF_LEN];
    char     body[CONNECTOR_BODY_LEN];
};

static QueueHandle_t requests;
static QueueHandle_t results;
static QueueHandle_t events;

/* The generation of the newest page request, read by the task to drop the
 * polls of a page the user has left. */
static volatile uint32_t page_generation;

/* Set by the task, taken by the UI. */
static volatile bool flag_streaming;
static volatile bool flag_resync;
static volatile bool flag_reload;
static volatile bool flag_link_reset;
static volatile bool flag_ring;

static void post_result(struct connector_result_s *res)
{
    /* Blocking when the UI is behind: the queue is the back-pressure, as on
     * the openHAB client. */
    xQueueSend(results, res, portMAX_DELAY);
}

static void post_failure(enum connector_request_e type, uint32_t generation, uint8_t slot)
{
    struct connector_result_s res = {};

    res.type       = type;
    res.generation = generation;
    res.slot       = slot;
    res.ok         = false;
    post_result(&res);
}

/* ------------------------------------------------------------ the JSON pool
 * Over the part of the work buffer the page does not use; see ha_arena.hpp. */

static HaArena arena;

/* ------------------------------------------------------------ the messages */

static struct ha_ws_s ws;
static uint32_t       next_id = 1;
static uint64_t       last_rx_ms;

static uint64_t now_ms(void)
{
    return (uint64_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* One message as a byte stream for ArduinoJson: first the few bytes already
 * read to learn its id and type, then the rest from the socket. One byte can
 * be pushed back, for the hand-walked parts of lovelace/config. */
class MessageReader
{
  public:
    void begin(const char *prefix, size_t prefix_len)
    {
        memcpy(head, prefix, prefix_len);
        head_len = prefix_len;
        head_pos = 0;
        pushed = -1;
        failed = false;
    }

    int read()
    {
        if (pushed >= 0)
        {
            int c = pushed;
            pushed = -1;
            return c;
        }

        if (head_pos < head_len)
            return (unsigned char)head[head_pos++];

        char c;
        int  n = ha_ws_read(&ws, &c, 1);

        if (n <= 0)
        {
            failed = (n < 0);
            return -1;
        }

        return (unsigned char)c;
    }

    size_t readBytes(char *buf, size_t len)
    {
        size_t done = 0;

        while (done < len && (pushed >= 0 || head_pos < head_len))
        {
            int c = read();

            if (c < 0)
                return done;

            buf[done++] = (char)c;
        }

        while (done < len)
        {
            int n = ha_ws_read(&ws, buf + done, len - done);

            if (n <= 0)
            {
                failed = (n < 0);
                break;
            }

            done += (size_t)n;
        }

        return done;
    }

    void unread(int c) { pushed = c; }

    /* The next byte that is not white space, consumed; -1 at the end. */
    int next_token()
    {
        for (;;)
        {
            int c = read();

            if (c != ' ' && c != '\n' && c != '\r' && c != '\t')
                return c;
        }
    }

    bool failed = false;

  private:
    char   head[64];
    size_t head_len = 0;
    size_t head_pos = 0;
    int    pushed = -1;
};

static MessageReader reader;

/* What a message is: its "id" and "type", read from its first bytes. Home
 * Assistant puts both first ({"id":5,"type":"event",...}); a message without
 * an id (auth) has id 0. */
struct message_s
{
    uint32_t id;
    char     type[24];
    bool     refused; /* a result with "success":false */
};

static void scan_head(const char *head, struct message_s *m)
{
    const char *id = strstr(head, "\"id\":");
    const char *type = strstr(head, "\"type\":\"");

    m->id = (id != NULL) ? (uint32_t)strtoul(id + 5, NULL, 10) : 0;
    m->type[0] = '\0';
    m->refused = (strstr(head, "\"success\":false") != NULL);

    if (type != NULL)
    {
        type += 8;
        const char *end = strchr(type, '"');

        if (end != NULL && (size_t)(end - type) < sizeof(m->type))
        {
            memcpy(m->type, type, (size_t)(end - type));
            m->type[end - type] = '\0';
        }
    }
}

/* Wait for the next message and learn its id and type. The message body is
 * then read through `reader`, or skipped. 1, 0 for none in time, -1 failed. */
static int next_message(uint32_t timeout_ms, struct message_s *m)
{
    int rc = ha_ws_begin_message(&ws, timeout_ms);

    if (rc <= 0)
        return rc;

    last_rx_ms = now_ms();

    char   head[64];
    size_t len = 0;

    /* Enough for the id and the type, and no further: the rest stays in the
     * socket for whoever reads the message. */
    while (len < 48)
    {
        int n = ha_ws_read(&ws, head + len, 48 - len);

        if (n < 0)
            return -1;
        if (n == 0)
            break;

        len += (size_t)n;
    }

    head[len] = '\0';
    scan_head(head, m);
    reader.begin(head, len);

    return 1;
}

/* On the heap, at its measured size: subscribe_entities names up to nine
 * entities of up to 63 characters each, more than a buffer on the task's
 * stack would fit. */
static bool send_json(JsonDocument &doc)
{
    size_t len = measureJson(doc);
    char  *buf = (char *)malloc(len + 1);

    if (buf == NULL)
    {
        ESP_LOGW(TAG, "no %u bytes for a message", (unsigned)len + 1);
        return false;
    }

    bool ok = serializeJson(doc, buf, len + 1) == len && ha_ws_send_text(&ws, buf, len);

    free(buf);

    return ok;
}

/* --------------------------------------------------------- the entity cache */

struct ha_slot_s
{
    struct ha_entity_s e;
    char               panel[STR_STATE_TEXT_LEN]; /* last state given to the UI */
};

static struct ha_slot_s slots[HA_ENTITY_MAX];
static size_t           slot_count;

/* The subscription that feeds them, and the one for dashboard changes. */
static uint32_t entities_sub_id;

/* The dashboard of the page on screen ("" for the default one), set by a
 * successful page load. */
static char page_dashboard[HA_REF_LEN];
static uint32_t lovelace_sub_id;

/* The doorbell's subscription, the entity it is for, and that entity's last
 * state. `bell_known` is false until the subscription's first message: the
 * state it brings is where the bell is, not a ring. Wider than a tile's
 * state: an input_button's time ("2026-11-28T02:29:37.291136+00:00") is 32
 * characters, and a time cut short would differ from every new one. */
static uint32_t bell_sub_id;
static char     bell_entity[HA_ENTITY_LEN];
static char     bell_state[48];
static bool     bell_known;

/* The visibility conditions of the page on screen, NULL until a view with a
 * condition loads. `vis_live` is true while they belong to the page on
 * screen and no reload for them is pending. The user id is the access
 * token's user, for `user` conditions, learnt at every connect. */
static struct ha_vis_s *vis;
static bool             vis_live;
static char             user_id[40];

static struct ha_slot_s *slot_find(const char *id)
{
    for (size_t i = 0; i < slot_count; i++)
        if (strcmp(slots[i].e.id, id) == 0)
            return &slots[i];

    return NULL;
}

static void post_item_event(struct ha_slot_s *s)
{
    char panel[STR_STATE_TEXT_LEN];

    ha_entity_panel_state(&s->e, panel, sizeof(panel));


    if (strcmp(panel, s->panel) == 0)
        return;

    strlcpy(s->panel, panel, sizeof(s->panel));

    struct connector_event_s ev = {};

    ev.kind = CONNECTOR_EVENT_KIND_ITEM;
    strlcpy(ev.item.name, s->e.id, sizeof(ev.item.name));
    strlcpy(ev.item.value, panel, sizeof(ev.item.value));

    /* A full queue loses the change; the resync polls answer from the cache,
     * which has it. */
    if (xQueueSend(events, &ev, 0) != pdTRUE)
        flag_resync = true;
}

/* The filter for an event message: its "id", and of a subscribe_entities
 * event the state and the attributes ha_model.cpp reads, of additions ("a")
 * and changes ("c"). Any other event keeps its id only.
 *
 * The id has to come from the document: Home Assistant puts it first in a
 * result and in a subscription's first event, and last in every change
 * ({"type":"event","event":{...},"id":10}). */
static void event_filter(JsonDocument &filter)
{
    static const char *const attrs[] = {
        "friendly_name", "unit_of_measurement", "device_class", "brightness",
        "supported_color_modes", "hs_color", "current_position", "temperature",
        "temperature_unit", "min_temp", "max_temp", "target_temp_step", "min", "max",
        "step", "mode", "options",
    };

    filter.clear();
    filter["id"] = true;

    JsonObject add = filter["event"]["a"]["*"].to<JsonObject>();
    JsonObject chg = filter["event"]["c"]["*"]["+"].to<JsonObject>();

    add["s"] = true;
    chg["s"] = true;

    for (const char *a : attrs)
    {
        add["a"][a] = true;
        chg["a"][a] = true;
    }

    filter["event"]["c"]["*"]["-"]["a"] = true;

    /* lovelace_updated names the dashboard that changed; null for the
     * default one. */
    filter["event"]["data"]["url_path"] = true;
}

/* Parse the rest of an event message into the pool at `mem`. */
static bool parse_event(JsonDocument &doc, void *mem, size_t size)
{
    JsonDocument filter;

    event_filter(filter);
    arena.begin(mem, size);

    /* Empties `doc` on an error: what a failed parse leaves is in the pool,
     * which a page load overwrites next (ha_json.hpp). */
    DeserializationError err = ha_json_parse(doc, reader, filter);

    ha_ws_skip_message(&ws);

    if (err)
    {
        ESP_LOGW(TAG, "event: %s (pool %u of %u)", err.c_str(), (unsigned)arena.peak(),
                 (unsigned)size);
        return false;
    }

    return true;
}

/* An event of the doorbell's subscription: its first message ("a") says
 * where the bell is, a change ("c") may be a ring. After a reconnect the
 * subscription starts again with an "a", which is no ring either. */
static void apply_bell_event(JsonDocument &doc)
{
    const char *now = doc["event"]["a"][bell_entity]["s"].as<const char *>();

    if (now != NULL)
    {
        strlcpy(bell_state, now, sizeof(bell_state));
        bell_known = true;
        return;
    }

    now = doc["event"]["c"][bell_entity]["+"]["s"].as<const char *>();

    if (now == NULL)
        return;

    if (bell_known && ha_bell_rings(bell_entity, bell_state, now))
    {
        ESP_LOGI(TAG, "doorbell: %s %s -> %s", bell_entity, bell_state, now);
        flag_ring = true;
    }

    strlcpy(bell_state, now, sizeof(bell_state));
    bell_known = true;
}

/* A parsed event: a change of the page's entities goes into the cache and to
 * the UI, a dashboard change asks for a reload, anything else is old. */
static void apply_event(JsonDocument &doc)
{
    uint32_t id = doc["id"] | 0u;

    if (id != 0 && id == lovelace_sub_id)
    {
        /* Home Assistant reports a change of any dashboard. Only the one on
         * screen is worth a reload: a reload fetches the whole dashboard and
         * rebuilds the page. */
        const char *changed = doc["event"]["data"]["url_path"] | "";

        if (strcmp(changed, page_dashboard) != 0)
            return;

        ESP_LOGI(TAG, "dashboard changed");
        flag_reload = true;
        return;
    }

    if (id != 0 && id == bell_sub_id)
    {
        apply_bell_event(doc);
        return;
    }

    if (id == 0 || id != entities_sub_id)
        return;

    bool vis_touched = false;

    for (JsonPairConst kv : doc["event"]["a"].as<JsonObjectConst>())
    {
        if (vis != NULL && ha_vis_set_state(vis, kv.key().c_str(), kv.value()["s"] | ""))
            vis_touched = true;

        struct ha_slot_s *s = slot_find(kv.key().c_str());

        if (s == NULL)
            continue;

        /* A full state, after a reconnect: everything is replaced but what the
         * page decided about the tile. The id is copied out first, since the
         * reset clears it before it copies. */
        char    id_copy[HA_ENTITY_LEN];
        uint8_t type = s->e.type;
        uint8_t words = s->e.binary_words;

        strlcpy(id_copy, s->e.id, sizeof(id_copy));
        ha_entity_reset(&s->e, id_copy);
        s->e.type = type;
        s->e.binary_words = words;
        ha_entity_update(&s->e, kv.value(), JsonVariantConst());
        post_item_event(s);
    }

    for (JsonPairConst kv : doc["event"]["c"].as<JsonObjectConst>())
    {
        const char *now = kv.value()["+"]["s"].as<const char *>();

        if (vis != NULL && now != NULL && ha_vis_set_state(vis, kv.key().c_str(), now))
            vis_touched = true;

        struct ha_slot_s *s = slot_find(kv.key().c_str());

        if (s == NULL)
            continue;

        ha_entity_update(&s->e, kv.value()["+"], kv.value()["-"]);
        post_item_event(s);
    }

    /* A card comes or goes: the page is built again. Once per change; the
     * page load makes the conditions live again. */
    if (vis_touched && vis_live && ha_vis_changed(vis))
    {
        ESP_LOGI(TAG, "visibility changed");
        vis_live = false;
        flag_reload = true;
    }
}

/* A result nobody waits for: a command's answer. A refused command is worth
 * a log line. */
static void log_result(const struct message_s *m)
{
    JsonDocument doc;
    JsonDocument filter;

    filter["success"] = true;
    filter["error"]["message"] = true;

    if (!deserializeJson(doc, reader, DeserializationOption::Filter(filter))
        && doc["success"] == false)
        ESP_LOGW(TAG, "message %u refused: %s", (unsigned)m->id, doc["error"]["message"] | "?");

    ha_ws_skip_message(&ws);
}

/* Any message, outside a page load or inside one. `pool` is the memory an
 * event is parsed into: inside a page load the part of the work buffer the
 * page does not use, outside one NULL, and the work buffer is claimed. */
static void dispatch(const struct message_s *m, void *pool, size_t pool_size)
{
    if (strcmp(m->type, "result") == 0)
    {
        log_result(m);
        return;
    }

    if (strcmp(m->type, "event") != 0)
    {
        ha_ws_skip_message(&ws);
        return;
    }

    bool claimed = false;

    if (pool == NULL)
    {
        pool = work_buf_claim(WORK_BUF_HA_READ);
        pool_size = work_buf_size();
        claimed = true;

        if (pool == NULL)
        {
            ha_ws_skip_message(&ws);
            return;
        }
    }

    {
        JsonDocument doc(&arena);

        if (parse_event(doc, pool, pool_size))
            apply_event(doc);
    }

    if (claimed)
        work_buf_release(WORK_BUF_HA_READ);
}

/* ------------------------------------------------------------- connecting */

static void unsubscribe(uint32_t *sub_id)
{
    if (*sub_id == 0)
        return;

    JsonDocument doc;

    doc["id"] = next_id++;
    doc["type"] = "unsubscribe_events";
    doc["subscription"] = *sub_id;
    send_json(doc);
    *sub_id = 0;
}

static bool subscribe_entities(void)
{
    JsonDocument doc;

    entities_sub_id = next_id++;
    doc["id"] = entities_sub_id;
    doc["type"] = "subscribe_entities";

    JsonArray ids = doc["entity_ids"].to<JsonArray>();

    for (size_t i = 0; i < slot_count; i++)
        ids.add(slots[i].e.id);

    /* The entities the page's conditions read, unless a tile has them. */
    for (size_t i = 0; vis != NULL && i < HA_VIS_ENTITY_MAX; i++)
        if ((vis->entities[i].flags & HA_VIS_F_USED) && slot_find(vis->entities[i].id) == NULL)
            ids.add(vis->entities[i].id);

    return send_json(doc);
}

/* Whether the page's conditions read any entity. */
static bool vis_reads_entities(void)
{
    for (size_t i = 0; vis != NULL && i < HA_VIS_ENTITY_MAX; i++)
        if (vis->entities[i].flags & HA_VIS_F_USED)
            return true;

    return false;
}

/* Follow the ring entity the UI asked for, or stop following one. Called on
 * every turn of the task: an unchanged entity costs a strcmp. */
static void bell_sync(void)
{
    char want[HA_ENTITY_LEN];

    xSemaphoreTake(config_lock, portMAX_DELAY);
    strlcpy(want, config_copy.bell, sizeof(want));
    xSemaphoreGive(config_lock);

    if (strcmp(want, bell_entity) == 0 && (bell_sub_id != 0 || want[0] == '\0'))
        return;

    unsubscribe(&bell_sub_id);
    strlcpy(bell_entity, want, sizeof(bell_entity));
    bell_known = false;
    bell_state[0] = '\0';

    if (want[0] == '\0')
        return;

    JsonDocument doc;

    bell_sub_id = next_id++;
    doc["id"] = bell_sub_id;
    doc["type"] = "subscribe_entities";
    doc["entity_ids"].to<JsonArray>().add(want);

    if (send_json(doc) == false)
        bell_sub_id = 0;
    else
        ESP_LOGI(TAG, "doorbell: following %s", want);
}

/* Read the next message, which has to be a small one, into `doc`; through
 * `filter` when it is not NULL. */
static bool read_small(JsonDocument &doc, uint32_t timeout_ms, JsonDocument *filter = NULL)
{
    struct message_s m;

    if (next_message(timeout_ms, &m) <= 0)
        return false;

    DeserializationError err =
        (filter != NULL) ? deserializeJson(doc, reader, DeserializationOption::Filter(*filter))
                         : deserializeJson(doc, reader);

    ha_ws_skip_message(&ws);

    return !err;
}

static uint32_t connected_revision;

static bool connect_and_auth(void)
{
    char     host[32];
    char     token[256];
    int      port;
    uint32_t revision;

    xSemaphoreTake(config_lock, portMAX_DELAY);
    strlcpy(host, config_copy.host, sizeof(host));
    strlcpy(token, config_copy.token, sizeof(token));
    port = config_copy.port;
    revision = config_copy.revision;
    xSemaphoreGive(config_lock);

    if (host[0] == '\0' || token[0] == '\0')
    {
        ESP_LOGW(TAG, "no Home Assistant host or access token configured");
        return false;
    }

    if (ha_ws_connect(&ws, host, (uint16_t)port, "/api/websocket", HA_IO_TIMEOUT_MS) == false)
        return false;

    JsonDocument doc;

    if (read_small(doc, HA_IO_TIMEOUT_MS) == false || doc["type"] != "auth_required")
    {
        ESP_LOGW(TAG, "%s:%d sent no auth_required", host, port);
        ha_ws_close(&ws);
        return false;
    }

    doc.clear();
    doc["type"] = "auth";
    doc["access_token"] = token;

    if (send_json(doc) == false)
        return false;

    doc.clear();

    if (read_small(doc, HA_IO_TIMEOUT_MS) == false || doc["type"] != "auth_ok")
    {
        ESP_LOGW(TAG, "%s:%d refused the access token", host, port);
        ha_ws_close(&ws);
        return false;
    }

    ESP_LOGI(TAG, "connected to Home Assistant %s at %s:%d", doc["ha_version"] | "?", host,
             port);

    connected_revision = revision;
    next_id = 1;
    last_rx_ms = now_ms();

    /* The token's user, for `user` conditions. Nothing else is subscribed
     * yet, so the next message is the answer. Without it, no `user`
     * condition holds. */
    {
        JsonDocument filter;

        filter["success"] = true;
        filter["result"]["id"] = true;

        doc.clear();
        doc["id"] = next_id++;
        doc["type"] = "auth/current_user";

        user_id[0] = '\0';

        if (send_json(doc))
        {
            doc.clear();

            if (read_small(doc, HA_IO_TIMEOUT_MS, &filter) && doc["success"] == true)
                strlcpy(user_id, doc["result"]["id"] | "", sizeof(user_id));
        }
    }

    /* A dashboard edited in Home Assistant reloads the page. */
    doc.clear();
    lovelace_sub_id = next_id++;
    doc["id"] = lovelace_sub_id;
    doc["type"] = "subscribe_events";
    doc["event_type"] = "lovelace_updated";
    send_json(doc);

    /* The page on screen keeps its tiles; its entities are listened for
     * again, and the UI polls them once. The doorbell is followed again by
     * the task's next turn. */
    entities_sub_id = 0;
    bell_sub_id = 0;

    if (slot_count > 0 || vis_reads_entities())
        subscribe_entities();

    flag_streaming = true;
    flag_resync = true;

    return true;
}

static void disconnect(void)
{
    ha_ws_close(&ws);
    entities_sub_id = 0;
    lovelace_sub_id = 0;
    bell_sub_id = 0;
    flag_streaming = false;
}

/* --------------------------------------------------------------- a page */

/* Wait for the result of message `id`, or with `want_event` for the first
 * event of subscription `id`, which is then parsed into `doc`. Everything else
 * that arrives meanwhile is handled with `pool` as the events' memory: the
 * page holds the work buffer, so nothing here may claim it.
 *
 * 1 found (a result's body unread), 0 timeout, -1 failed. */
static int await(uint32_t id, bool want_event, uint64_t deadline, void *pool, size_t pool_size,
                 JsonDocument &doc, struct message_s *m)
{
    for (;;)
    {
        uint64_t now = now_ms();

        if (now >= deadline)
            return 0;

        int rc = next_message((uint32_t)(deadline - now), m);

        if (rc <= 0)
            return rc;

        if (strcmp(m->type, "event") == 0)
        {
            doc.clear();

            if (parse_event(doc, pool, pool_size) == false)
                continue;

            if (want_event && (doc["id"] | 0u) == id)
                return 1;

            apply_event(doc);
            doc.clear();
            continue;
        }

        if (want_event == false && m->id == id && strcmp(m->type, "result") == 0)
            return 1;

        dispatch(m, pool, pool_size);
    }
}

/* Set the screen and the user the conditions are evaluated for. */
static void vis_setup(void)
{
    xSemaphoreTake(config_lock, portMAX_DELAY);
    bool portrait = config_copy.portrait;
    xSemaphoreGive(config_lock);

    vis->screen_w = PORT_DISPLAY_HOR_RES(portrait);
    vis->screen_h = portrait ? PORT_DISPLAY_WIDTH : PORT_DISPLAY_HEIGHT;
    strlcpy(vis->user_id, user_id, sizeof(vis->user_id));
}

/* The condition table, for the first view that has a condition. It stays:
 * the entity states in it pick the cards of the next load. Without memory,
 * every card is shown. */
static void vis_create(void)
{
    vis = (struct ha_vis_s *)malloc(sizeof(*vis));

    if (vis == NULL)
    {
        ESP_LOGW(TAG, "no %u bytes for the visibility conditions; every card is shown",
                 (unsigned)sizeof(*vis));
        return;
    }

    ha_vis_init(vis, 0, 0);
    vis_setup();
}

/* What ha_view_read() hands the parts of one view to: the page builder, for
 * a view that is or may be the wanted one. */
struct ViewSink
{
    enum match_e
    {
        NO,    /* another view: only its title and path are read */
        YES,
        MAYBE, /* wanted by its path, which the view has not given yet */
    };

    void       *pool_mem;
    size_t      pool_size;
    const char *want;
    match_e     match;
    bool        too_large;
    bool        vis_tried;

    struct ha_view_builder_s b;

    ArduinoJson::Allocator *pool()
    {
        arena.begin(pool_mem, pool_size);
        return &arena;
    }

    bool build() { return match != NO; }

    void path(const char *p)
    {
        if (match == MAYBE)
            match = (strcmp(p, want) == 0) ? YES : NO;
    }

    /* The condition table, when the view's first condition is met. */
    void need_vis()
    {
        if (b.vis != NULL || vis_tried)
            return;

        vis_tried = true;

        if (vis == NULL)
            vis_create();

        b.vis = vis;
    }

    void card(JsonVariantConst c)
    {
        if (ha_vis_card_has_conditions(c))
            need_vis();

        ha_view_add_card(&b, c);
    }

    void section_begin() { ha_view_section_begin(&b); }

    void section_visibility(JsonVariantConst list)
    {
        if (list.isNull() == false)
            need_vis();

        ha_view_section_visibility(&b, list);
    }

    void section_end() { ha_view_section_end(&b); }

    void no_memory()
    {
        too_large = true;
        ESP_LOGW(TAG, "a card does not fit the pool (%u of %u)", (unsigned)arena.peak(),
                 (unsigned)pool_size);
    }
};

/* Walk lovelace/config's views and build the wanted one into `page`. The
 * body of the result is read through `reader`. */
static bool read_dashboard(struct ha_page_s *page, const char *want_view, void *pool,
                           size_t pool_size)
{
    struct ha_view_s views[HA_VIEW_MAX];
    size_t           view_count = 0;
    bool             found = false;
    bool             root = false;
    char             clock_frame[STR_LABEL_LEN];

    xSemaphoreTake(config_lock, portMAX_DELAY);
    strlcpy(clock_frame, config_copy.clock_frame, sizeof(clock_frame));
    xSemaphoreGive(config_lock);

    if (ha_json_find_key(reader, "views") == false || reader.next_token() != '[')
    {
        ESP_LOGW(TAG, "the dashboard answer has no views");
        return false;
    }

    JsonDocument card_filter;

    ha_card_filter(card_filter);

    int c = reader.next_token();

    if (c != ']')
        reader.unread(c);

    for (size_t index = 0; c != ']'; index++)
    {
        struct ViewSink       sink = {};
        struct ha_view_head_s head;
        size_t                cut = 0;

        sink.pool_mem = pool;
        sink.pool_size = pool_size;
        sink.want = want_view;

        /* The wanted view is known by its number, or by its path. The path
         * is inside the view and can come after its cards: until it has
         * come, the view is built as if it were the wanted one. The next
         * view that is built starts the page again. */
        if (found)
            sink.match = ViewSink::NO;
        else if (want_view[0] == '\0' || want_view[0] == '#')
            sink.match = ha_view_matches(want_view, index, NULL) ? ViewSink::YES : ViewSink::NO;
        else
            sink.match = ViewSink::MAYBE;

        if (sink.match != ViewSink::NO)
        {
            if (vis != NULL)
                ha_vis_page_begin(vis);

            ha_view_begin(&sink.b, page, index == 0, clock_frame, views, view_count, vis);
        }

        if (ha_view_read(reader, sink, card_filter, &head, &cut) == false)
        {
            ESP_LOGW(TAG, "dashboard view %u: not read to its end", (unsigned)index);
            return false;
        }

        if (cut > 0)
            ESP_LOGI(TAG, "dashboard view %u: %u values deeper than %u levels left out",
                     (unsigned)index, (unsigned)cut, (unsigned)HA_JSON_DEPTH);

        if (view_count < HA_VIEW_MAX)
            ha_view_summary_of(head.title, head.has_path ? head.path : NULL, head.subview, index,
                               &views[view_count++]);

        if (sink.match == ViewSink::YES)
        {
            /* A card that is larger than the pool fails the page, as a view
             * that was larger did: a page without it would look complete. */
            if (sink.too_large)
            {
                ESP_LOGW(TAG, "dashboard view %u: NoMemory", (unsigned)index);
                return false;
            }

            found = true;
            root = (index == 0);
            /* The link tiles that need the later views are added below. */
            ha_view_end(&sink.b, head.title, views, view_count);
        }

        c = reader.next_token();

        if (c != ',' && c != ']')
        {
            ESP_LOGW(TAG, "dashboard: unexpected '%c' between views", (c > 0) ? c : '?');
            return false;
        }
    }

    if (found == false)
    {
        ESP_LOGW(TAG, "the dashboard has no view \"%s\"", want_view);
        return false;
    }

    /* The root page's links to the views after it, which the walk had not
     * seen when the page was built. */
    if (root)
        ha_page_add_view_links(page, views, view_count);
    else if (view_count > 0)
    {
        /* The back tile's name: the root view's title. */
        if (page->tile_count > 0 && page->tiles[0].kind == HA_TILE_BACK)
            strlcpy(page->tiles[0].name, views[0].title, sizeof(page->tiles[0].name));
    }

    return true;
}

static void slots_from_page(const struct ha_page_s *page)
{
    slot_count = 0;

    const struct ha_tile_s *lists[2] = {page->tiles, page->clock};
    size_t                  counts[2] = {page->tile_count, page->clock_count};

    for (size_t l = 0; l < 2; l++)
    {
        for (size_t i = 0; i < counts[l]; i++)
        {
            const struct ha_tile_s *t = &lists[l][i];

            if (t->kind != HA_TILE_ENTITY || slot_find(t->entity) != NULL
                || slot_count >= HA_ENTITY_MAX)
                continue;

            memset(&slots[slot_count], 0, sizeof(slots[slot_count]));
            ha_entity_reset(&slots[slot_count].e, t->entity);
            slot_count++;
        }
    }
}

static void page_apply_states(struct ha_page_s *page, JsonVariantConst added)
{
    struct ha_tile_s *lists[2] = {page->tiles, page->clock};
    size_t            counts[2] = {page->tile_count, page->clock_count};

    for (size_t l = 0; l < 2; l++)
    {
        for (size_t i = 0; i < counts[l]; i++)
        {
            struct ha_tile_s *t = &lists[l][i];

            if (t->kind != HA_TILE_ENTITY)
                continue;

            struct ha_slot_s *s = slot_find(t->entity);
            struct ha_entity_s scratch;

            ha_tile_apply_state(t, added[t->entity], (s != NULL) ? &s->e : &scratch);

            if (s != NULL)
                strlcpy(s->panel, t->state, sizeof(s->panel));
        }
    }
}

static void load_page(const struct ha_request_s *req)
{
    char dashboard[HA_REF_LEN];
    char view[HA_VIEW_LEN];

    /* "ha:<dashboard>[/<view>]" */
    const char *p = (strncmp(req->ref, "ha:", 3) == 0) ? req->ref + 3 : req->ref;
    const char *slash = strchr(p, '/');
    size_t      dash_len = (slash != NULL) ? (size_t)(slash - p) : strlen(p);

    if (dash_len >= sizeof(dashboard))
        dash_len = sizeof(dashboard) - 1;

    memcpy(dashboard, p, dash_len);
    dashboard[dash_len] = '\0';
    ha_ref_view(req->ref, view, sizeof(view));

    struct ha_page_s *page = (struct ha_page_s *)work_buf_claim(WORK_BUF_HA_READ);

    if (page == NULL)
    {
        post_failure(CONNECTOR_REQ_PAGE, req->generation, CONNECTOR_SLOT_NONE);
        return;
    }

    memset(page, 0, sizeof(*page));
    strlcpy(page->ref, req->ref, sizeof(page->ref));
    arena.reset_max();

    /* The conditions of the page on screen are given up: the new page's are
     * parsed into the same table. */
    vis_live = false;

    if (vis != NULL)
    {
        ha_vis_page_begin(vis);
        vis_setup();
    }

    uint8_t *pool = (uint8_t *)page + ((sizeof(*page) + 7u) & ~(size_t)7u);
    size_t   pool_size = work_buf_size() - (size_t)(pool - (uint8_t *)page);
    uint64_t deadline = now_ms() + HA_PAGE_TIMEOUT_MS;
    struct message_s m;
    bool     ok = false;
    bool     reload = false;

    JsonDocument doc;
    uint32_t     id = next_id++;

    doc["id"] = id;
    doc["type"] = "lovelace/config";

    if (dashboard[0] != '\0')
        doc["url_path"] = dashboard;

    JsonDocument event(&arena);

    if (send_json(doc) == false
        || await(id, false, deadline, pool, pool_size, event, &m) != 1)
    {
        ESP_LOGW(TAG, "no dashboard \"%s\"", dashboard[0] ? dashboard : "(default)");
        goto done;
    }

    if (m.refused)
    {
        /* config_not_found: no such dashboard, or one Home Assistant
         * generates itself and keeps no configuration for. */
        ESP_LOGW(TAG, "Home Assistant has no configuration for dashboard \"%s\"",
                 dashboard[0] ? dashboard : "(default)");
        ha_ws_skip_message(&ws);
        goto done;
    }

    if (read_dashboard(page, view, pool, pool_size) == false)
    {
        ha_ws_skip_message(&ws);
        goto done;
    }

    ha_ws_skip_message(&ws);

    /* Listen for the new page's entities, and no longer for the old one's. */
    unsubscribe(&entities_sub_id);
    slots_from_page(page);

    if (slot_count > 0 || vis_reads_entities())
    {
        if (subscribe_entities() == false
            || await(entities_sub_id, false, deadline, pool, pool_size, event, &m) != 1)
            goto done;

        ha_ws_skip_message(&ws);

        if (await(entities_sub_id, true, deadline, pool, pool_size, event, &m) != 1)
        {
            ESP_LOGW(TAG, "no states for the page's entities");
            goto done;
        }

        page_apply_states(page, event["event"]["a"]);

        if (vis != NULL)
        {
            /* The first message has every state Home Assistant has: an
             * entity it left out does not exist. */
            for (JsonPairConst kv : event["event"]["a"].as<JsonObjectConst>())
                ha_vis_set_state(vis, kv.key().c_str(), kv.value()["s"] | "");

            ha_vis_states_complete(vis);
            reload = ha_page_apply_visibility(page, vis);
        }

        event.clear();
    }

    ok = true;
    strlcpy(page_dashboard, dashboard, sizeof(page_dashboard));

done:
    /* `event` lives in the pool: empty it while the pool is still ours. */
    event.clear();

    if (ok == false)
    {
        /* The conditions of a page that is not shown are no reason for a
         * reload. */
        if (vis != NULL)
            ha_vis_page_begin(vis);

        work_buf_release(WORK_BUF_HA_READ);
        post_failure(CONNECTOR_REQ_PAGE, req->generation, CONNECTOR_SLOT_NONE);

        if (ha_ws_is_open(&ws) == false)
            disconnect();

        return;
    }

    struct connector_result_s res = {};

    res.type           = CONNECTOR_REQ_PAGE;
    res.generation     = req->generation;
    res.slot           = CONNECTOR_SLOT_NONE;
    res.ok             = true;
    res.payload        = (char *)page;
    res.payload_len    = sizeof(*page);
    res.payload_static = true;

    /* One line per page load, for the bench and for a report from the field.
     * A page load is the deepest the task's stack goes (ArduinoJson over the
     * nested cards), so its low-water mark says whether HA_TASK_STACK_SIZE has
     * to grow. The pool peak is the largest of the view and state documents
     * against the part of the work buffer the page leaves free: the margin a
     * bigger view has. Logged before the handover, while `page` is still ours. */
    ESP_LOGI(TAG, "page \"%s\": %u tiles, stack low water %u, pool peak %u of %u", page->ref,
             (unsigned)page->tile_count, (unsigned)uxTaskGetStackHighWaterMark(NULL),
             (unsigned)arena.max_peak(), (unsigned)pool_size);

    if (vis != NULL && vis->card_count > 0)
        ESP_LOGI(TAG, "visibility: %u cards followed, %u nodes, %u bytes of text, %u over the limits%s",
                 (unsigned)vis->card_count, (unsigned)vis->node_count,
                 (unsigned)vis->text_used, (unsigned)vis->overflow,
                 reload ? "; loading again" : "");

    work_buf_handover(WORK_BUF_HA_READ, WORK_BUF_HA_RESULT);
    post_result(&res);

    /* The page shown is right for the states it was built with; a card a
     * stale state left out, or the room a hidden tile left, needs one more
     * load. */
    vis_live = (vis != NULL && reload == false);

    if (reload)
        flag_reload = true;
}

/* ------------------------------------------------------------ the requests */

static void answer_state(const struct ha_request_s *req)
{
    struct connector_result_s res = {};
    struct ha_slot_s *s = slot_find(req->ref);

    res.type       = CONNECTOR_REQ_STATE;
    res.generation = req->generation;
    res.slot       = req->slot;

    if (s != NULL)
    {
        ha_entity_panel_state(&s->e, res.body, sizeof(res.body));
        res.ok             = true;
        res.payload        = res.body;
        res.payload_len    = strlen(res.body);
        res.payload_inline = true;
    }

    /* By value through the queue: connector_poll() points the payload at the
     * receiver's copy of the body. */
    post_result(&res);
}

static void send_command(const struct ha_request_s *req)
{
    struct ha_slot_s  *s = slot_find(req->ref);
    struct ha_entity_s scratch;
    char               msg[384];

    if (s == NULL)
        ha_entity_reset(&scratch, req->ref);

    size_t len = ha_command_message((s != NULL) ? &s->e : &scratch, req->body, next_id++, msg,
                                    sizeof(msg));

    if (len == 0)
    {
        ESP_LOGW(TAG, "no service for \"%s\" on %s", req->body, req->ref);
        return;
    }

    if (ha_ws_send_text(&ws, msg, len) == false)
        disconnect();
}

/* The box an image request was asked to fit, out of its body ("160x92"). */
static void image_box(const struct ha_request_s *req, uint16_t *max_w, uint16_t *max_h)
{
    unsigned w = 0, h = 0;

    if (sscanf(req->body, "%ux%u", &w, &h) != 2 || w == 0 || h == 0 || w > 1024 || h > 1024)
    {
        w = 160;
        h = 120;
    }

    *max_w = (uint16_t)w;
    *max_h = (uint16_t)h;
}

static struct ha_http_s http;

static size_t http_image_read(void *ctx, uint8_t *buf, size_t len)
{
    (void)ctx;

    uint8_t sink[64];
    size_t  done = 0;

    while (done < len)
    {
        size_t   want = len - done;
        uint8_t *to = buf;

        if (to == NULL)
        {
            to = sink;

            if (want > sizeof(sink))
                want = sizeof(sink);
        }
        else
        {
            to += done;
        }

        int n = ha_http_read(&http, to, want);

        if (n <= 0)
            break;

        done += (size_t)n;

        /* One read is enough for TJpgDec, which asks again itself; a skip
         * goes on until it is done. */
        if (buf != NULL)
            break;
    }

    return done;
}

static const char *image_decode_name(enum image_decode_e rc)
{
    switch (rc)
    {
    case IMAGE_DECODE_OK:          return "ok";
    case IMAGE_DECODE_UNSUPPORTED: return "not a baseline JPEG";
    case IMAGE_DECODE_NO_MEMORY:   return "out of memory";
    case IMAGE_DECODE_BROKEN:
    default:                       return "not a JPEG, or cut short";
    }
}

/* A camera's or an image entity's picture: GET it with the access token,
 * and decode it while it arrives. The WebSocket waits meanwhile; what Home
 * Assistant sends on it stays in the socket until the picture is done. */
static void perform_image(const struct ha_request_s *req)
{
    struct connector_result_s res = {};
    char     path[160];
    char     host[32];
    char     token[256];
    int      port;
    uint16_t max_w, max_h;

    res.type       = CONNECTOR_REQ_IMAGE;
    res.generation = CONNECTOR_GENERATION_ALWAYS;
    res.slot       = req->slot;

    image_box(req, &max_w, &max_h);

    xSemaphoreTake(config_lock, portMAX_DELAY);
    strlcpy(host, config_copy.host, sizeof(host));
    strlcpy(token, config_copy.token, sizeof(token));
    port = config_copy.port;
    xSemaphoreGive(config_lock);

    if (ha_image_path(req->ref, max_w, max_h, path, sizeof(path)) == false)
    {
        ESP_LOGW(TAG, "no picture for \"%s\"", req->ref);
        post_result(&res);
        return;
    }

    if (ha_http_get(&http, host, (uint16_t)port, path, token, "image/jpeg, image/*",
                    HA_IO_TIMEOUT_MS)
        == false)
    {
        post_result(&res);
        return;
    }

    if (http.head.status != 200)
    {
        ESP_LOGW(TAG, "GET %s: status %d", path, http.head.status);
        ha_http_close(&http);
        post_result(&res);
        return;
    }

    /* Kept for the log: the close blanks the head. A PNG says what it is in
     * its type; the decoder would only call it broken. */
    char type[sizeof(http.head.content_type)];

    strlcpy(type, http.head.content_type[0] ? http.head.content_type : "no type", sizeof(type));

    struct image_decode_s img;
    enum image_decode_e   rc = image_decode_jpeg(http_image_read, NULL, max_w, max_h, &img);

    ha_http_close(&http);

    if (rc != IMAGE_DECODE_OK)
    {
        ESP_LOGW(TAG, "GET %s: %s (%s)", path, image_decode_name(rc), type);
        post_result(&res);
        return;
    }

    /* The stack's low-water mark as at a page load: the request and the
     * decode are the task's second deepest path. */
    ESP_LOGI(TAG, "picture of %s: %ux%u shown at %ux%u, stack low water %u", req->ref,
             (unsigned)img.source_width, (unsigned)img.source_height, (unsigned)img.width,
             (unsigned)img.height, (unsigned)uxTaskGetStackHighWaterMark(NULL));

    res.ok          = true;
    res.payload     = (char *)img.pixels;
    res.payload_len = (size_t)img.width * img.height * sizeof(uint16_t);
    res.width       = img.width;
    res.height      = img.height;
    post_result(&res);
}

static void handle_request(const struct ha_request_s *req)
{
    bool open = ha_ws_is_open(&ws);

    switch (req->type)
    {
    case HA_REQ_PAGE:
        /* Only the newest page is worth loading. */
        if (req->generation != page_generation)
            post_failure(CONNECTOR_REQ_PAGE, req->generation, CONNECTOR_SLOT_NONE);
        else if (open)
            load_page(req);
        else
            post_failure(CONNECTOR_REQ_PAGE, req->generation, CONNECTOR_SLOT_NONE);
        break;

    case HA_REQ_STATE:
        if (req->generation == page_generation)
            answer_state(req);
        break;

    case HA_REQ_COMMAND:
        if (open)
            send_command(req);
        break;

    case HA_REQ_IMAGE:
        perform_image(req);
        break;

    default:
        break;
    }
}

/* ----------------------------------------------------------------- the task */

static void ha_task(void *arg)
{
    (void)arg;

    uint64_t retry_at = 0;
    uint64_t ping_at = 0;

    for (;;)
    {
        uint32_t revision;

        xSemaphoreTake(config_lock, portMAX_DELAY);
        revision = config_copy.revision;
        xSemaphoreGive(config_lock);

        /* Read and cleared in one step, as the take functions below do. */
        bool link_reset = __atomic_exchange_n(&flag_link_reset, false, __ATOMIC_ACQ_REL);

        if (ha_ws_is_open(&ws) && (link_reset || revision != connected_revision))
        {
            ESP_LOGI(TAG, "reconnecting");
            disconnect();
            retry_at = 0;
        }

        if (ha_ws_is_open(&ws))
            bell_sync();

        if (ha_ws_is_open(&ws) == false && now_ms() >= retry_at)
        {
            if (connect_and_auth() == false)
            {
                disconnect();
                retry_at = now_ms() + HA_RETRY_MS;
            }

            ping_at = now_ms() + HA_PING_MS;
        }

        struct ha_request_s req;

        if (xQueueReceive(requests, &req, 0) == pdTRUE)
        {
            handle_request(&req);
            continue;
        }

        if (ha_ws_is_open(&ws) == false)
        {
            /* Nothing to read; wait for a request instead. */
            if (xQueueReceive(requests, &req, pdMS_TO_TICKS(250)) == pdTRUE)
                handle_request(&req);
            continue;
        }

        struct message_s m;
        int              rc = next_message(50, &m);

        if (rc > 0)
            dispatch(&m, NULL, 0);
        else if (rc < 0)
            disconnect();

        if (ha_ws_is_open(&ws) && now_ms() >= ping_at)
        {
            if (now_ms() - last_rx_ms > HA_DEAD_MS)
            {
                ESP_LOGW(TAG, "no answer for %u s; reconnecting", (unsigned)(HA_DEAD_MS / 1000));
                disconnect();
                continue;
            }

            JsonDocument doc;

            doc["id"] = next_id++;
            doc["type"] = "ping";
            send_json(doc);
            ping_at = now_ms() + HA_PING_MS;
        }
    }
}

bool connector_setup(void)
{
    if (config_lock == NULL)
        config_lock = xSemaphoreCreateMutex();

    requests = xQueueCreate(HA_REQUEST_QUEUE_DEPTH, sizeof(struct ha_request_s));
    results  = xQueueCreate(HA_RESULT_QUEUE_DEPTH, sizeof(struct connector_result_s));
    events   = xQueueCreate(HA_EVENT_QUEUE_DEPTH, sizeof(struct connector_event_s));

    if (config_lock == NULL || requests == NULL || results == NULL || events == NULL)
    {
        ESP_LOGE(TAG, "no queues for the Home Assistant connector");
        return false;
    }

    if (work_buf_size() < sizeof(struct ha_page_s) * 2)
    {
        ESP_LOGE(TAG, "the work buffer is too small for a page");
        return false;
    }

    ha_ws_init(&ws);

    if (xTaskCreate(ha_task, "ha_client", HA_TASK_STACK_SIZE, NULL, HA_TASK_PRIORITY, NULL)
        != pdPASS)
    {
        ESP_LOGE(TAG, "cannot create the Home Assistant task");
        return false;
    }

    return true;
}

void connector_link_reset(void)
{
    flag_link_reset = true;
}

void connector_loop(void)
{
}

/* ------------------------------------------------------- the UI's requests */

static bool submit(uint8_t type, const char *ref, const char *body, uint8_t slot,
                   uint32_t generation, bool front)
{
    if (requests == NULL)
        return false;

    struct ha_request_s req = {};

    req.type = type;
    req.slot = slot;
    req.generation = generation;
    strlcpy(req.ref, ref ? ref : "", sizeof(req.ref));
    strlcpy(req.body, body ? body : "", sizeof(req.body));

    return (front ? xQueueSendToFront(requests, &req, 0) : xQueueSend(requests, &req, 0))
           == pdTRUE;
}

uint32_t connector_request_page(const char *ref)
{
    uint32_t next = page_generation + 1;

    if (next == CONNECTOR_GENERATION_ALWAYS)
        next++;

    page_generation = next;

    /* To the front, like the openHAB client's page: the polls it overtakes
     * belong to the page being left. */
    if (submit(HA_REQ_PAGE, ref, NULL, CONNECTOR_SLOT_NONE, next, true) == false)
        return 0;

    return next;
}

bool connector_request_icon(const char *ref, uint8_t slot, uint32_t generation)
{
    /* Home Assistant serves no icon pictures: a tile draws the panel's own set
     * (Item::iconUrl() names one of it) or the placeholder. */
    (void)ref;
    (void)slot;
    (void)generation;

    return false;
}

bool connector_request_state(const char *ref, uint8_t slot, uint32_t generation)
{
    return submit(HA_REQ_STATE, ref, NULL, slot, generation, false);
}

bool connector_command(const char *ref, const char *body)
{
    return submit(HA_REQ_COMMAND, ref, body, CONNECTOR_SLOT_NONE, CONNECTOR_GENERATION_ALWAYS,
                  false);
}

bool connector_request_image(const char *ref, uint16_t max_w, uint16_t max_h, uint8_t tag)
{
    char box[16];

    snprintf(box, sizeof(box), "%ux%u", (unsigned)max_w, (unsigned)max_h);

    return submit(HA_REQ_IMAGE, ref, box, tag, CONNECTOR_GENERATION_ALWAYS, false);
}

bool connector_poll(struct connector_result_s *out)
{
    if (results == NULL || xQueueReceive(results, out, 0) != pdTRUE)
        return false;

    /* A payload that rode inside the result points at the sender's copy. */
    if (out->payload_inline)
        out->payload = out->body;

    return true;
}

void connector_result_release(struct connector_result_s *res)
{
    if (res->payload_static && res->payload != NULL)
        work_buf_release(WORK_BUF_HA_RESULT);
    else if (res->payload_static == false && res->payload_inline == false)
        free(res->payload); /* a picture nobody took */

    res->payload        = NULL;
    res->payload_len    = 0;
    res->payload_static = false;
    res->payload_inline = false;
}

int connector_page_parse(Sitemap *sitemap, const char *payload, size_t payload_len,
                         char *scratch, size_t scratch_size)
{
    return sitemap->parse(payload, payload_len, scratch, scratch_size);
}

void connector_events_subscribe(const struct connector_subscription_s *sub)
{
    /* The task subscribes to the page's entities itself, when it loads it. */
    (void)sub;
}

bool connector_events_streaming(void)
{
    return flag_streaming;
}

/* Read and clear in one step: the connector task may set the flag between a
 * separate read and clear, and that request would be lost. */
bool connector_events_take_resync(void)
{
    return __atomic_exchange_n(&flag_resync, false, __ATOMIC_ACQ_REL);
}

bool connector_events_take_reload(void)
{
    return __atomic_exchange_n(&flag_reload, false, __ATOMIC_ACQ_REL);
}

bool connector_events_poll(struct connector_event_s *out)
{
    return events != NULL && xQueueReceive(events, out, 0) == pdTRUE;
}

/* ------------------------------------------------------------- the doorbell */

void connector_bell_follow(const char *website, const char *item)
{
    /* The UI calls this on every turn; the lock is taken for a change only.
     * The copy here is the UI task's own. */
    static char last[HA_ENTITY_LEN];

    (void)website;

    if (config_lock == NULL || strcmp(last, item) == 0)
        return;

    strlcpy(last, item, sizeof(last));

    xSemaphoreTake(config_lock, portMAX_DELAY);
    strlcpy(config_copy.bell, item, sizeof(config_copy.bell));
    xSemaphoreGive(config_lock);
}

/* Read and clear in one step, as connector_events_take_resync() does. */
bool connector_bell_take_ring(void)
{
    return __atomic_exchange_n(&flag_ring, false, __ATOMIC_ACQ_REL);
}

bool connector_item_link(char *out, size_t out_size, const char *website, const char *item)
{
    /* An entity's link is its id, as on a tile. */
    (void)website;

    return strlcpy(out, item, out_size) < out_size;
}

/* --------------------------------------------- the page model's four members */

/* The dashboard of page reference `ref`, as "ha:<dashboard>". */
static void ref_root(const char *ref, char *out, size_t out_size)
{
    const char *p = (strncmp(ref, "ha:", 3) == 0) ? ref + 3 : ref;
    const char *slash = strchr(p, '/');
    size_t      len = (slash != NULL) ? (size_t)(slash - p) : strlen(p);

    snprintf(out, out_size, "ha:%.*s", (int)len, p);
}

static void tile_to_item(const struct ha_tile_s *t, const char *root, Item *item)
{
    item->cleanItem();

    switch (t->kind)
    {
    case HA_TILE_BACK:
        /* No label, as openHAB's parent link has none: the tile draws the
         * back arrow at full size in the middle, and a label (the root
         * view's title) was written right across it. t->name stays in the
         * model. */
        item->setType(type_parent_link);
        item->setPageLink(root);
        return;

    case HA_TILE_LINK:
    {
        char link[STR_LINK_LEN];

        snprintf(link, sizeof(link), "%s/%s", root, t->view);
        item->setType(type_link);
        item->setLabel(t->name);
        item->setIconName((t->icon[0] && strncmp(t->icon, "mdi:", 4) != 0) ? t->icon : "group");
        item->setPageLink(link);
        return;
    }

    default:
        break;
    }

    item->setType((enum ItemType)t->type);
    item->setLabel(t->label);
    item->setIconName(t->icon_name);
    item->setLink(t->entity);
    item->setReadOnly(t->read_only);
    item->setRefreshMs((t->type == type_image) ? ha_picture_refresh_ms(t->entity) : 0);
    item->setNumberPattern(t->pattern);
    item->setMinVal(t->min);
    item->setMaxVal(t->max);
    item->setStep(t->step);

    for (size_t i = 0; i < t->option_count; i++)
    {
        item->setSelectionCommand(i, t->options[i]);
        item->setSelectionLabel(i, t->options[i]);
    }

    item->setSelectionCount(t->option_count);
    item->setStateText("");
    item->applyState(t->state, strlen(t->state));
}

int Sitemap::parse(const char *payload, size_t payload_len, char *scratch, size_t scratch_size)
{
    (void)scratch;
    (void)scratch_size;

    if (payload == NULL || payload_len != sizeof(struct ha_page_s))
        return -1;

    const struct ha_page_s *page = (const struct ha_page_s *)payload;
    char                    root[HA_REF_LEN];

    ref_root(page->ref, root, sizeof(root));

    strlcpy(title, page->title, sizeof(title));
    strlcpy(page_id, page->ref, sizeof(page_id));

    /* Every slot, not only the ones this page fills: the UI draws each slot
     * whose type is not type_unknown, so a shorter page would keep the tail
     * of the page before. */
    for (size_t i = 0; i < ITEM_COUNT_MAX; i++)
        item_array[i].cleanItem();

    for (size_t i = 0; i < CLOCK_ITEM_COUNT; i++)
        clock_items[i].cleanItem();

    item_count = page->tile_count;

    for (size_t i = 0; i < item_count; i++)
        tile_to_item(&page->tiles[i], root, &item_array[i]);

    clock_item_count = page->clock_count;

    for (size_t i = 0; i < clock_item_count; i++)
        tile_to_item(&page->clock[i], root, &clock_items[i]);

    /* No widget ids: the Home Assistant connector sends item events only, so
     * nothing asks whether the page knows a widget. "Full" means it knows all
     * of them, which never reloads a page for an unknown one. */
    widget_id_count = 0;
    widget_ids_full = true;

    return 0;
}

bool Item::stateUrl(char *out, size_t out_size) const
{
    if (link[0] == '\0')
        return false;

    return strlcpy(out, link, out_size) < out_size;
}

bool Item::iconUrl(const char *website, char *out, size_t out_size) const
{
    (void)website;

    if (icon_name[0] == '\0')
        return false;

    /* The form icon_set_get_by_url() reads. The state only where the icon set
     * has variants for it -- a switch's on, a dimmer's level, a shutter's
     * position -- since the panel draws from its own set. */
    bool with_state = (type == type_switch || type == type_slider
                       || type == type_rollershutter || type == type_colorpicker);
    int  len;

    if (with_state && state_text[0] != '\0' && strpbrk(state_text, "&? ") == NULL)
        len = snprintf(out, out_size, "ha:/icon/%s?state=%s&format=png", icon_name, state_text);
    else
        len = snprintf(out, out_size, "ha:/icon/%s?format=png", icon_name);

    return (len > 0 && (size_t)len < out_size);
}

bool Item::name(char *out, size_t out_size) const
{
    if (link[0] == '\0')
        return false;

    return strlcpy(out, link, out_size) < out_size;
}

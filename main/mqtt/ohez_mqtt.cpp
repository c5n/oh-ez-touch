/**
 * @file ohez_mqtt.cpp
 *
 * See ohez_mqtt.hpp.
 *
 * ------------------------------------------------------------------- topics
 *
 * Every topic starts with `<base topic>/<hostname>`, both settings, by default
 * `oheztouch/oheztouch-new`. Two segments rather than one because the default
 * has to be safe: a second panel out of the box would otherwise publish over
 * the first, and the symptom -- an uptime that jumps around -- says nothing
 * about the cause.
 *
 *   <prefix>/status                  online, and offline as the last will
 *   <prefix>/system/name             the hostname
 *   <prefix>/system/target           which board this firmware is for
 *   <prefix>/system/version          e.g. "0.20"
 *   <prefix>/system/build            compiler date and time
 *   <prefix>/system/git              the commit this was built from
 *   <prefix>/system/uptime           seconds since boot
 *   <prefix>/system/heap             free heap in bytes
 *   <prefix>/system/fps              frames per second, one decimal
 *   <prefix>/system/render_us        of a frame, in the software renderer
 *   <prefix>/system/wait_us          of a frame, waiting for the panel
 *   <prefix>/system/ip               the station address
 *   <prefix>/system/ssid             the network, or the interface name
 *   <prefix>/system/bssid            the access point's MAC, or the own one
 *   <prefix>/system/rssi             dBm -- absent on a wired host
 *   <prefix>/system/quality          the same as a percentage
 *   <prefix>/system/wlan_channel     the channel of the AP      -- absent wired
 *   <prefix>/system/wlan_online      seconds online in one piece
 *   <prefix>/system/wlan_disconnects APs lost since boot
 *   <prefix>/system/wlan_reason      802.11 reason of the last loss, 0: none
 *   <prefix>/system/wlan_roams       moves to a stronger AP since boot
 *   <prefix>/ui/night                ON while the night variant is in effect
 *   <prefix>/ui/backlight            ON awake, OFF while dimmed
 *   <prefix>/ui/brightness           the level in effect now, 0 to 100
 *   <prefix>/ui/activity             ON while somebody is using the panel
 *   <prefix>/sensor/temperature      the BME280, in C, %rH and hPa
 *   <prefix>/sensor/humidity
 *   <prefix>/sensor/pressure
 *   <prefix>/sensor/ds18b20/<rom>    a DS18B20, in C, one topic per sensor
 *   <prefix>/sensor/light            raw ADC, CYD only, Home Assistant build
 *   <prefix>/config/<field>          one topic per settings field
 *
 * plus three subtrees that are not fixed lists and so are not described here.
 * `<prefix>/ble/...` is one group of topics per BLE advertiser in range, and
 * ble/ble_scan.cpp owns both its shape and its lifetime through
 * ohez_mqtt_publish_value() and ohez_mqtt_clear_value(). `<prefix>/relay/...`
 * and `<prefix>/led/...` are one topic per output the board actually has, and
 * belong to peripherals/relay.cpp and peripherals/led.cpp the same way.
 *
 * And the subscriptions:
 *
 *   <prefix>/config/<field>/set      write that field
 *   <prefix>/relay/<n>/set           switch a relay      -- peripherals/relay.cpp
 *   <prefix>/led/<name>/set          set an LED          -- peripherals/led.cpp
 *   <prefix>/sound/set               play a themed sound -- ui/ui_beep.cpp
 *   <prefix>/update/install          install the announced release
 *                                                       -- mqtt/ohez_update.cpp
 *   <base>/release/<target>/latest   the release step's announcement -- ditto
 *   <discovery prefix>/status        Home Assistant's birth message
 *   <prefix>/message/set             a message for the screen
 *   <prefix>/message/clear           take messages down
 *   <prefix>/display/wake            wake the display     -- ui/ui_notify.cpp
 *
 * The three after sound/set only in a Home Assistant build, and there only
 * while discovery is on (OHEZ_MQTT_DISCOVERY). The last three in a Home
 * Assistant build, with or without discovery. With it on, the
 * panel also publishes one retained config per entity under the discovery
 * prefix -- mqtt/ohez_discovery.cpp says which, and doc/mqtt.md why.
 *
 * Only the first and the last of those are this file's own. The others are
 * registered by the modules that own what they drive, which is what keeps a
 * pin out of the MQTT client and a broker out of a driver; this file knows
 * only that something asked for `relay/+/set` and wants to be called back on
 * the application's task when one arrives.
 *
 * The sound and the install command are registered with OHEZ_MQTT_SUB_LIVE,
 * and they are the only ones: every other topic here carries the current
 * value of something, so a subscriber that missed an update wants the newest
 * one and a retained replay after a reconnect is exactly right. A sound is an
 * event. Replaying one means the panel beeps every time the broker comes
 * back, which is why retained deliveries are dropped for those subtrees and
 * only for them -- see ohez_mqtt_subscribe_live(). An install replayed after
 * every reconnect would be worse than a beep.
 *
 * The config/ half is not a hand-written list. It is config_fields[] -- the
 * same table the web form and the panel's settings screen walk -- so MQTT is a
 * third front end onto the settings rather than a second copy of them, and the
 * theme is settable over MQTT for the same reason its dropdown exists in the
 * browser. Publishing `<prefix>/config/theme` = "LCARS" changes the look of the
 * panel and is saved; the values, the ranges and the character rules are the
 * ones config_fields.cpp already enforces on the other two front ends.
 *
 * Two rules on that half. A SETTINGS_F_SECRET field is neither published nor
 * settable -- the broker password has no business travelling through the broker
 * it authenticates to. And a SETTINGS_F_RESTART field is stored and saved like
 * any other, but only takes effect on the next boot, exactly as it does from
 * the web form.
 *
 * ------------------------------------------------------------- both targets
 *
 * esp-mqtt, on the panel and in the simulator both. components/mqtt compiles
 * for the linux target as it stands, and every socket wait underneath it goes
 * through select(), which is the one thing the FreeRTOS simulator wraps -- so
 * this is the same client on both, the way openhab_http.cpp is the same HTTP
 * client on both. The one symbol IDF does not provide there is supplied by
 * port/linux/port_esp_timer.c, which is a good deal less than a second MQTT
 * implementation would have been.
 *
 * -------------------------------------------------------------------- tasks
 *
 * esp-mqtt runs a task of its own and calls the event handler on it. That task
 * must not touch Config, LVGL or the display, so the handler below does two
 * things and no more: it sets a flag, or it puts an arrived message on a queue.
 * Everything else happens in ohez_mqtt_loop(), on the task that owns all three.
 * Same reasoning, and the same shape, as openhab_ui_request_theme().
 *
 * ---------------------------------------------------------------------- TLS
 *
 * Only in a build with CONFIG_MQTT_TRANSPORT_SSL, which the defaults switch
 * off and sdkconfig.defaults.mqtt_tls switches on: the transport is flash,
 * and a handshake is some 30 KB of heap that not every panel has. Such a
 * build has two more settings. "Use TLS" selects the transport. "Verify the
 * broker's certificate" checks the broker against the CA certificate stored
 * as mqtt_ca.pem beside config.json, which POST /api/mqtt_ca writes; with
 * verifying on and no certificate stored the client does not start, rather
 * than connect to whoever answers. With verifying off the connection is
 * encrypted and the broker is taken at its word.
 */

#include "ohez_mqtt.hpp"

#include "config/config_fields.hpp"
#include "control/backlight_control.hpp"
#if OHEZ_MQTT_DISCOVERY
#include "mqtt/ha_discovery.hpp"
#include "mqtt/ohez_discovery.hpp"
#endif
#include "debug.h"
#include "net/wlan.hpp"
#include "port/port_net.h"
#if CONFIG_MQTT_TRANSPORT_SSL
#include "port/port_storage.h"
#endif
#if OHEZ_MQTT_DISCOVERY
#include "port/port_light.h"
#endif
#include "port/port_sys.h"
#include "ui/openhab_ui.hpp"
#include "ui/ui_activity.h"
#include "ui/ui_frame_stats.h"
#include "version.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include "esp_log.h"
#include "mqtt_client.h"

/* Set by the top-level CMakeLists.txt; the fallback is main.cpp's. */
#ifndef TARGET_NAME
#define TARGET_NAME "unknown"
#endif

static const char *TAG = "ohez_mqtt";

/* The prefix is `<base topic>/<hostname>`, both char[32] in Config. */
#define MQTT_PREFIX_MAX 72

/* A whole topic: the prefix, and the longest suffix below -- which is
 * "config/<field name>/set". Sized with room to spare, and separately from the
 * prefix so that appending a suffix to a full-length one is provably not a
 * truncation; the build treats -Wformat-truncation as an error. */
#define MQTT_TOPIC_MAX 128

/* Wide enough for every value published here: the longest is the build stamp,
 * "Mmm dd yyyy hh:mm:ss", and the longest that can arrive is a 63 character
 * text field. */
#define MQTT_VALUE_MAX 80

/* A topic with the prefix taken off, which is what a command is addressed by
 * and what a handler is given: the longest is "config/mqtt_interval/set". */
#define MQTT_SUFFIX_MAX 48

/* Arrived messages waiting for the application task. Eight is well past what
 * anyone sets by hand; the depth exists so that a broker replaying a handful of
 * retained commands at connect time does not lose any -- and with the relays
 * and the LEDs subscribing too there are now six more of those to replay. */
#define MQTT_COMMAND_QUEUE_DEPTH 8

/* How many modules may own a subtree of the command tree. Ten are taken in
 * a Home Assistant build: the settings and Home Assistant's birth message
 * here, the relays, the LEDs, the beeper, the release announcement and the
 * install command of the firmware update (mqtt/ohez_update.cpp), and the
 * message, its clear command and the display wake (ui/ui_notify.cpp). */
#if OHEZ_MQTT_DISCOVERY
#define MQTT_SUBSCRIPTIONS_MAX 12
#else
#define MQTT_SUBSCRIPTIONS_MAX 6
#endif

/* Half a minute, against esp-mqtt's 120 second default. The broker declares us
 * dead after one and a half of these, and a panel that has silently dropped off
 * the network should not still read as online for three minutes. */
#define MQTT_KEEPALIVE_S 30

/* One arrived message: the topic with the prefix taken off, and the payload.
 *
 * The topic rather than a parsed field name, because the client's task no
 * longer knows what a topic means -- working that out is the dispatch below,
 * and that runs on the application's task where the handlers do. */
struct mqtt_command_s
{
    char topic[MQTT_SUFFIX_MAX];
    char value[MQTT_VALUE_MAX];
    bool retained; /* the broker replayed this from its store, rather than
                    * somebody publishing it just now -- see
                    * ohez_mqtt_subscribe_live() */
    uint8_t root;  /* enum ohez_mqtt_root_e the topic is relative to */
};

#if OHEZ_MQTT_DISCOVERY
/* How many OHEZ_MQTT_SUB_WIDE subscriptions there can be: the release
 * announcement and the message for the screen. */
#define MQTT_WIDE_SLOTS 2

/* The same for an OHEZ_MQTT_SUB_WIDE subscription: one slot per
 * subscription, because each user is a document of a few hundred bytes, and
 * eight of these in the ordinary queue would cost four kilobytes for
 * nothing. A slot of its own per subscription, so that a burst of messages
 * for the screen cannot overwrite a release announcement the loop has not
 * taken yet. */
struct mqtt_wide_s
{
    char    topic[MQTT_SUFFIX_MAX];
    char    value[OHEZ_MQTT_WIDE_MAX];
    bool    retained;
    uint8_t root;
};

/* The slots and what guards them, on the heap and only once a client
 * starts: a panel with MQTT off does not pay their 1.1 KB.
 *
 * The newest message wins. The client's task overwrites a slot the loop has
 * not taken yet -- an announcement followed by a withdrawal must leave the
 * withdrawal, and of a burst of messages for the screen only the last one
 * matters -- and the lock is held only for a copy on either side. */
struct mqtt_wide_box_s
{
    SemaphoreHandle_t  lock;
    bool               full[MQTT_WIDE_SLOTS];
    struct mqtt_wide_s slot[MQTT_WIDE_SLOTS];
};
#endif

/* Who wants which subtree. Read by the client's task on connect and written
 * by ohez_mqtt_subscribe() during setup, which is before there is a client to
 * read it. */
struct mqtt_subscription_s
{
    const char          *filter;
    ohez_mqtt_command_fn handler;
    uint8_t              root;  /* enum ohez_mqtt_root_e */
    uint8_t              flags; /* OHEZ_MQTT_SUB_* */
    uint8_t              wide;  /* the wide slot, with OHEZ_MQTT_SUB_WIDE */
};

/* The settings the running client is working from: a snapshot rather than a
 * pointer into Config, so that publishing from this task cannot read a field
 * that the web server's task is halfway through writing.
 *
 * general is in here for its hostname, which is half of every topic and the
 * client id besides. */
struct mqtt_applied_s
{
    decltype(Config::item.mqtt)    mqtt;
    decltype(Config::item.general) general;
};

/* Whether the two would need different connections.
 *
 * Field by field rather than memcmp(), because the answer is not "did anything
 * change": the publish interval and the retain flag are read on every publish
 * and change nothing about the connection, so a save that touches only those
 * must not drop it. Everything else here either goes into the CONNECT packet or
 * into the topic names, and there is no way to change one of those without
 * reconnecting. */
static bool connection_differs(const struct mqtt_applied_s &a, const struct mqtt_applied_s &b)
{
    return a.mqtt.enabled != b.mqtt.enabled || a.mqtt.port != b.mqtt.port
           || strcmp(a.mqtt.hostname, b.mqtt.hostname) != 0
           || strcmp(a.mqtt.user, b.mqtt.user) != 0
           || strcmp(a.mqtt.password, b.mqtt.password) != 0
           || strcmp(a.mqtt.topic, b.mqtt.topic) != 0
           || strcmp(a.general.hostname, b.general.hostname) != 0
#if CONFIG_MQTT_TRANSPORT_SSL
           || a.mqtt.tls != b.mqtt.tls || a.mqtt.tls_verify != b.mqtt.tls_verify
#endif
#if OHEZ_MQTT_DISCOVERY
           /* Both decide what the client subscribes to. */
           || a.mqtt.ha_discovery != b.mqtt.ha_discovery
           || strcmp(a.mqtt.ha_prefix, b.mqtt.ha_prefix) != 0
#endif
        ;
}

#if OHEZ_MQTT_DISCOVERY
/* Whether the panel's discovery configs have to be removed before the client
 * changes from a to b: discovery switched off, or the configs would move to
 * other topics. Not for any other change -- removing a config removes the
 * entity, and with it whatever the user set on it in Home Assistant. MQTT
 * switched off is not a reason either: the last will makes the entities
 * unavailable, and they come back as they were. Nor is a new hostname: the
 * node id is the MAC (ohez_discovery_node()), and the configs stay where they
 * are, with the new prefix in them. */
static bool discovery_moves(const struct mqtt_applied_s &a, const struct mqtt_applied_s &b)
{
    if (a.mqtt.enabled == false || a.mqtt.ha_discovery == false)
        return false;

    char node_a[HA_NODE_MAX];
    char node_b[HA_NODE_MAX];

    ohez_discovery_node(a.general.hostname, node_a, sizeof(node_a));
    ohez_discovery_node(b.general.hostname, node_b, sizeof(node_b));

    return b.mqtt.ha_discovery == false || strcmp(a.mqtt.ha_prefix, b.mqtt.ha_prefix) != 0
           || strcmp(node_a, node_b) != 0;
}
#endif

static Config *mqtt_config = NULL;

static esp_mqtt_client_handle_t mqtt_client = NULL;
static struct mqtt_applied_s    applied;
static bool                     applied_valid = false;

static char mqtt_prefix[MQTT_PREFIX_MAX];
static char mqtt_will_topic[MQTT_TOPIC_MAX];

#if OHEZ_MQTT_DISCOVERY
/* The other two roots: the base topic alone, and the discovery prefix. Both
 * char[32] in Config. */
static char mqtt_base[MQTT_PREFIX_MAX];
static char mqtt_disc[MQTT_PREFIX_MAX];
#endif

static struct mqtt_subscription_s mqtt_subs[MQTT_SUBSCRIPTIONS_MAX];
static size_t                     mqtt_sub_count = 0;

static QueueHandle_t mqtt_commands = NULL;

#if OHEZ_MQTT_DISCOVERY
/* Allocated by client_start() on the loop's task before the client's task
 * exists, never freed: a pointer the client's task reads without a lock. */
static struct mqtt_wide_box_s *mqtt_wide = NULL;
#endif

/* Set by the settings handler when a command actually changed something, and
 * cleared by the loop once it has saved. A separate flag rather than a return
 * value because the handlers all share one signature, and only this one has
 * anything for the loop to do afterwards. */
static bool mqtt_config_dirty = false;

/* Written by the client's task, read by the application's. volatile because
 * that hand-off is the whole of what they share: without it the loop's read is
 * a candidate for being hoisted out of the loop it sits in. */
static volatile bool mqtt_online = false;
static volatile bool mqtt_announce_pending = false;

/* Set by ohez_mqtt_request_reconfigure(), which is reachable from the web
 * server's task. */
static volatile bool mqtt_reconfigure_pending = false;

#if CONFIG_MQTT_TRANSPORT_SSL
/* Set by ohez_mqtt_request_ca_reload(), from the web server's task too. */
static volatile bool mqtt_ca_reload_pending = false;

/* The CA certificate the running client was started with, as PEM text.
 * esp-mqtt keeps the pointer rather than a copy and reads it again at every
 * reconnect, so this lives as long as the client does. */
static char *mqtt_ca = NULL;
#endif

static uint64_t mqtt_system_deadline = 0;

/* ------------------------------------------------------------------- topics */

/* Make `s` usable as a published topic name, in place.
 *
 * '+' and '#' are the subscription wildcards; a broker rejects a PUBLISH whose
 * topic contains either, so a base topic with one in it would stop everything
 * with no obvious cause. Runs of '/' and a leading or trailing one go the same
 * way: they are legal MQTT, addressing an empty segment, and nobody who typed
 * "home/panels/" meant to.
 */
static void topic_sanitise(char *s)
{
    char *w = s;
    bool  after_slash = true; /* true at the start, so a leading '/' is dropped */

    for (const char *r = s; *r != '\0'; r++)
    {
        if (*r == '+' || *r == '#')
            continue;

        if (*r == '/')
        {
            if (after_slash == true)
                continue;

            after_slash = true;
        }
        else
        {
            after_slash = false;
        }

        *w++ = *r;
    }

    while (w > s && w[-1] == '/')
        w--;

    *w = '\0';
}

static void topics_build(const struct mqtt_applied_s &a)
{
    snprintf(mqtt_prefix, sizeof(mqtt_prefix), "%s/%s", a.mqtt.topic, a.general.hostname);
    topic_sanitise(mqtt_prefix);

    /* Both settings can be emptied, and a topic name may not be empty. */
    if (mqtt_prefix[0] == '\0')
        strlcpy(mqtt_prefix, "oheztouch", sizeof(mqtt_prefix));

    snprintf(mqtt_will_topic, sizeof(mqtt_will_topic), "%s/status", mqtt_prefix);

#if OHEZ_MQTT_DISCOVERY
    strlcpy(mqtt_base, a.mqtt.topic, sizeof(mqtt_base));
    topic_sanitise(mqtt_base);

    if (mqtt_base[0] == '\0')
        strlcpy(mqtt_base, "oheztouch", sizeof(mqtt_base));

    strlcpy(mqtt_disc, a.mqtt.ha_prefix, sizeof(mqtt_disc));
    topic_sanitise(mqtt_disc);

    if (mqtt_disc[0] == '\0')
        strlcpy(mqtt_disc, "homeassistant", sizeof(mqtt_disc));
#endif
}

/* The topic a root stands for, without a trailing '/'. An openHAB build has
 * the device prefix only. */
static const char *root_topic(uint8_t root)
{
    switch (root)
    {
#if OHEZ_MQTT_DISCOVERY
    case OHEZ_MQTT_ROOT_BASE:
        return mqtt_base;
    case OHEZ_MQTT_ROOT_DISCOVERY:
        return mqtt_disc;
#endif
    default:
        return mqtt_prefix;
    }
}

/* Does this topic match this filter?
 *
 * MQTT's own rules, less than they look: '+' stands for one whole segment and
 * '#' for the rest of the topic, and everything else is a literal. Written out
 * here rather than left to the broker because the broker only tells us that
 * *something* we asked for matched -- the filters registered below overlap in
 * their first segment, and this is what decides which handler gets the
 * message.
 *
 * Both sides are prefix-relative, so neither starts with a '/'.
 */
static bool topic_matches(const char *filter, const char *topic)
{
    while (*filter != '\0')
    {
        if (*filter == '#')
            return true;

        if (*filter == '+')
        {
            filter++;

            while (*topic != '\0' && *topic != '/')
                topic++;

            continue;
        }

        if (*filter != *topic)
            return false;

        filter++;
        topic++;
    }

    return *topic == '\0';
}

/* Ask the broker for one registered filter. Runs on the client's task, from
 * the connect event; `client` is the one the event came from rather than
 * mqtt_client, which client_stop() may already have cleared. */
static void subscribe_one(esp_mqtt_client_handle_t client,
                          const struct mqtt_subscription_s &sub)
{
    char topic[MQTT_TOPIC_MAX];

#if OHEZ_MQTT_DISCOVERY
    if ((sub.flags & OHEZ_MQTT_SUB_DISCOVERY) && applied.mqtt.ha_discovery == false)
        return;
#else
    /* Nothing in an openHAB build registers one; refused for certain. */
    if (sub.flags & OHEZ_MQTT_SUB_DISCOVERY)
        return;
#endif

    snprintf(topic, sizeof(topic), "%s/%s", root_topic(sub.root), sub.filter);

    if (esp_mqtt_client_subscribe(client, topic, 0) < 0)
        ESP_LOGW(TAG, "cannot subscribe to %s", topic);
}

/* ---------------------------------------------------------------- publishing */

/* QoS 0 throughout, and retained when the setting says so (the status topic
 * always is -- see publish_status()).
 *
 * Nothing published here is a command or an event: every topic carries the
 * current value of something, so a subscriber that missed an update wants the
 * newest one and not the one it missed. That is what retain gives it, at the
 * broker, for free. A QoS 1 outbox would instead hold readings back to
 * redeliver them, and a reading redelivered a minute late is worse than one
 * dropped -- it is indistinguishable from a fresh one.
 */
static bool publish_raw(const char *suffix, const char *value, bool retain)
{
    char topic[MQTT_TOPIC_MAX];

    if (mqtt_client == NULL)
        return false;

    snprintf(topic, sizeof(topic), "%s/%s", mqtt_prefix, suffix);

#if CONFIG_OHEZ_DEBUG_MQTT
    printf("ohez_mqtt: %s = %s\r\n", topic, value);
#endif

    /* A length of 0 tells esp-mqtt to take strlen(), which for the empty
     * string a clear sends is a genuinely zero-length payload -- the thing
     * that removes a retained message. */
    if (esp_mqtt_client_publish(mqtt_client, topic, value, 0, 0, retain ? 1 : 0) < 0)
    {
        ESP_LOGW(TAG, "cannot publish %s", topic);
        return false;
    }

    return true;
}

static void publish(const char *suffix, const char *value)
{
    publish_raw(suffix, value, applied.mqtt.retain);
}

/* The status topic is retained whatever the retain setting says, because the
 * last will is: an unretained "online" would leave the will's retained
 * "offline" on the broker for every later subscriber to read. */
static void publish_status(const char *value)
{
    publish_raw("status", value, true);
}

/* The settings, as the browser and the panel show them. Secrets excluded --
 * see SETTINGS_F_SECRET. */
static void publish_config(const config_item_t &item)
{
    for (size_t i = 0; i < config_field_count; i++)
    {
        const struct config_field_s *f = &config_fields[i];
        char                         suffix[40];
        char                         value[MQTT_VALUE_MAX];

        if (f->kind == SETTINGS_SECTION || (f->flags & SETTINGS_F_SECRET))
            continue;

        snprintf(suffix, sizeof(suffix), "config/%s", f->name);
        config_field_value_text(f, &item, value, sizeof(value));
        publish(suffix, value);
    }
}

/* What does not change while the firmware runs, plus the "online" that pairs
 * with the last will. Published once per connection. */
static void publish_identity(const config_item_t &item)
{
    char value[MQTT_VALUE_MAX];

    publish_status("online");
    publish("system/name", item.general.hostname);
    publish("system/target", TARGET_NAME);

    snprintf(value, sizeof(value), "%u.%02u", VERSION_MAJOR, VERSION_MINOR);
    publish("system/version", value);

    snprintf(value, sizeof(value), "%s %s", __DATE__, __TIME__);
    publish("system/build", value);

    publish("system/git", VERSION_GIT_HASH);
}

/* What the panel is doing with itself: the backlight, and whether somebody is
 * using it.
 *
 * Both are states rather than events, which is why they are published the same
 * way as everything else here -- retained, so a dashboard that subscribes
 * after the fact is told what is true now. The difference is *when*: the other
 * rows are sampled on the publish interval, and a minute is no use for either
 * of these. A backlight that comes up when somebody walks over to the panel
 * says so a minute later, and an interaction that lasts fifteen seconds could
 * be missed entirely.
 *
 * So this is called on every loop as well, and publishes only what moved.
 * Three comparisons per iteration against three cached values, and a message
 * only on an edge.
 *
 * `force` is what the interval publish passes: it repeats all three whatever
 * they are, which is what refreshes the retained copies and what a new session
 * needs. The cache is per session -- see mqtt_announce_pending -- because a
 * reconnected broker holds none of the last one.
 */
static int ui_published_backlight  = -1; /* 1 awake, 0 dimmed, -1 not yet said */
static int ui_published_brightness = -1;
static int ui_published_activity   = -1;

/* The panel's, from main.cpp. The settings screen and the test interface read
 * it the same way; there is one backlight and one object in front of it. */
extern BacklightControl tft_backlight;

static void publish_ui_state(bool force)
{
    int  awake      = (tft_backlight.isDimmed() == true) ? 0 : 1;
    int  brightness = (int)tft_backlight.currentBrightness();
    int  active     = (ui_activity_active() == true) ? 1 : 0;
    char value[MQTT_VALUE_MAX];

    if (force == true || awake != ui_published_backlight)
    {
        ui_published_backlight = awake;
        publish("ui/backlight", (awake == 1) ? "ON" : "OFF");
    }

    /* The level the backlight is being driven to, not a reading off the pin:
     * a fade is walked by the hardware and this is where it is headed. It
     * moves only when the panel dims, wakes, or the setting changes, so there
     * is nothing here to rate-limit. */
    if (force == true || brightness != ui_published_brightness)
    {
        ui_published_brightness = brightness;
        snprintf(value, sizeof(value), "%d", brightness);
        publish("ui/brightness", value);
    }

    if (force == true || active != ui_published_activity)
    {
        ui_published_activity = active;
        publish("ui/activity", (active == 1) ? "ON" : "OFF");
    }
}

static void publish_system(Config &config)
{
    char            value[MQTT_VALUE_MAX];
    port_net_info_t net;

    /* port_millis() is the uptime: monotonic since boot, and nothing resets
     * it. Same source as the Info tab's row and the web status page's. */
    snprintf(value, sizeof(value), "%llu", (unsigned long long)(port_millis() / 1000));
    publish("system/uptime", value);

    snprintf(value, sizeof(value), "%u", (unsigned)port_free_heap());
    publish("system/heap", value);

    /* And how much of that is in one piece, which is the figure a fragmented
     * heap shows a fleet by: the free total barely moves while this one falls.
     * Skipped where the target cannot answer it, like the frame topics below
     * and for the same reason -- a 0 meaning "not measured" arriving in a
     * Number item is worse than the topic not being there. */
    size_t largest = port_largest_free_block();

    if (largest > 0)
    {
        snprintf(value, sizeof(value), "%u", (unsigned)largest);
        publish("system/heapblock", value);
    }

    /* Three topics rather than one, and the two microsecond figures are the
     * reason: a frame rate on its own says a panel is slow, and these say which
     * half of it to go and look at. Skipped entirely until a window has closed,
     * for the reason the other absent topics here are skipped -- whatever
     * subscribes to these is typed, and a 0 that means "not measured" arriving
     * in a Number item is worse than the topic not being there yet. */
    ui_frame_stats_t frame;

    ui_frame_stats_get((uint32_t)port_millis(), &frame);

    if (frame.valid)
    {
        snprintf(value, sizeof(value), "%u.%u",
                 (unsigned)(frame.fps_x10 / 10), (unsigned)(frame.fps_x10 % 10));
        publish("system/fps", value);

        snprintf(value, sizeof(value), "%u", (unsigned)frame.render_us);
        publish("system/render_us", value);

        snprintf(value, sizeof(value), "%u", (unsigned)frame.wait_us);
        publish("system/wait_us", value);
    }

    port_net_info(&net);

    publish("system/ip", net.ip);
    publish("system/ssid", net.ssid);

    /* Always published, unlike the RSSI below: a string is honest on a wired
     * host too, where the port reports the own MAC in this field. */
    publish("system/bssid", net.bssid);

    /* Skipped rather than faked on a wired host. The topics are typed by
     * whatever subscribes to them -- an openHAB Number item, most likely -- and
     * a "wired" or a plausible 0 dBm arriving there is worse than the topic
     * simply not existing. port_net.h makes the same argument. */
    if (net.rssi != PORT_NET_RSSI_WIRED)
    {
        snprintf(value, sizeof(value), "%d", (int)net.rssi);
        publish("system/rssi", value);

        snprintf(value, sizeof(value), "%u", (unsigned)openhab_ui_signal_quality(net.rssi));
        publish("system/quality", value);

        /* The station's history: what a fleet's dropouts are analysed from.
         * Same reasoning for skipping them wired as for the RSSI. */
        struct wlan_stats_s ws;

        wlan_stats(&ws);

        snprintf(value, sizeof(value), "%u", (unsigned)ws.channel);
        publish("system/wlan_channel", value);
        snprintf(value, sizeof(value), "%lu", (unsigned long)ws.online_s);
        publish("system/wlan_online", value);
        snprintf(value, sizeof(value), "%lu", (unsigned long)ws.disconnects);
        publish("system/wlan_disconnects", value);
        snprintf(value, sizeof(value), "%u", (unsigned)ws.last_reason);
        publish("system/wlan_reason", value);
        snprintf(value, sizeof(value), "%lu", (unsigned long)ws.roams);
        publish("system/wlan_roams", value);
    }

    /* Not a setting, which is why it is not under config/: with the night mode
     * on "auto" this follows the clock, and a dashboard showing what the panel
     * looks like right now wants the answer rather than the rule. */
    publish("ui/night", openhab_ui_night_active(&config) ? "ON" : "OFF");

#if OHEZ_MQTT_DISCOVERY
    /* The light sensor, on the one board that has it: the raw ADC reading,
     * on the interval like the rest -- light changes slowly, and nothing
     * here reacts to it. */
    if (port_light_available())
    {
        int light = port_light_read();

        if (light >= 0)
        {
            snprintf(value, sizeof(value), "%d", light);
            publish("sensor/light", value);
        }
    }
#endif

    publish_ui_state(true);
}

void ohez_mqtt_publish_bme280(float temperature_c, float humidity_pct, float pressure_hpa)
{
    char value[MQTT_VALUE_MAX];

    if (mqtt_client == NULL || mqtt_online == false)
        return;

    /* "%.3f": three decimals is past what the chip resolves in any of the
     * three, and the broker is the only sink now, so this is the one place a
     * reading is formatted. */
    snprintf(value, sizeof(value), "%.3f", temperature_c);
    publish("sensor/temperature", value);

    snprintf(value, sizeof(value), "%.3f", humidity_pct);
    publish("sensor/humidity", value);

    snprintf(value, sizeof(value), "%.3f", pressure_hpa);
    publish("sensor/pressure", value);
}

void ohez_mqtt_publish_ds18b20(const char *id, float temperature_c)
{
    char topic[40];
    char value[MQTT_VALUE_MAX];

    if (mqtt_client == NULL || mqtt_online == false)
        return;

    /* Three decimals for a sixteenth of a degree, as for the BME280. */
    snprintf(topic, sizeof(topic), "sensor/ds18b20/%s", id);
    snprintf(value, sizeof(value), "%.3f", temperature_c);
    publish(topic, value);
}

bool ohez_mqtt_connected(void)
{
    return mqtt_client != NULL && mqtt_online;
}

bool ohez_mqtt_publish_value(const char *suffix, const char *value)
{
    if (mqtt_online == false)
        return false;

    return publish_raw(suffix, value, applied.mqtt.retain);
}

bool ohez_mqtt_clear_value(const char *suffix)
{
    if (mqtt_online == false)
        return false;

    return publish_raw(suffix, "", true);
}

/* ------------------------------------------------------------------ commands */

/* A checkbox over MQTT. Accepts what a broker's other publishers are likely to
 * be sending: openHAB's ON/OFF, a JSON true/false, and a bare 1/0. Anything
 * else is off, which is the same direction the web form's absent checkbox
 * takes. */
static bool value_is_on(const char *value)
{
    return strcasecmp(value, "ON") == 0 || strcasecmp(value, "true") == 0
           || strcasecmp(value, "yes") == 0 || strcmp(value, "1") == 0;
}

/* Runs on the client's task. Strips the prefix, copies what is left onto the
 * queue and returns; deciding what the topic means, and doing it, happens in
 * ohez_mqtt_loop().
 *
 * mqtt_prefix is read here and written by topics_build(), on the other task --
 * safely, because topics_build() only runs inside client_start(), and by then
 * the client that would have been calling this has been destroyed. */
static void command_enqueue(esp_mqtt_event_handle_t event)
{
    struct mqtt_command_s cmd;
    char                  topic[MQTT_TOPIC_MAX];
    size_t                len;

    /* A message split over several events carries its topic only in the first
     * one. Nothing published to these topics is anywhere near the 1 KB buffer,
     * so a continuation is a sign of something else entirely. */
    if (event->topic_len <= 0)
    {
        ESP_LOGW(TAG, "ignoring a message fragment (%d bytes)", event->data_len);
        return;
    }

    len = (size_t)event->topic_len;

    if (len >= sizeof(topic))
    {
        ESP_LOGW(TAG, "ignoring a %u byte topic", (unsigned)len);
        return;
    }

    memcpy(topic, event->topic, len);
    topic[len] = '\0';

    /* Which subscription asked for it decides which root the topic is
     * relative to. The roots overlap -- the device prefix is under the base
     * topic -- so the filter has to match too, not only the root. */
    const struct mqtt_subscription_s *sub = NULL;
    const char                       *rest = NULL;

    for (size_t i = 0; i < mqtt_sub_count && sub == NULL; i++)
    {
        const char *root = root_topic(mqtt_subs[i].root);
        size_t      root_len = strlen(root);

        if (strncmp(topic, root, root_len) != 0 || topic[root_len] != '/')
            continue;

        if (topic_matches(mqtt_subs[i].filter, topic + root_len + 1) == false)
            continue;

        sub = &mqtt_subs[i];
        rest = topic + root_len + 1;
    }

    /* This only fails if a broker sends something that does not match what
     * it was asked for. */
    if (sub == NULL)
    {
        ESP_LOGW(TAG, "unexpected topic %s", topic);
        return;
    }

    if (strlcpy(cmd.topic, rest, sizeof(cmd.topic)) >= sizeof(cmd.topic))
    {
        ESP_LOGW(TAG, "ignoring an over-long topic %s", topic);
        return;
    }

    cmd.root = sub->root;

#if OHEZ_MQTT_DISCOVERY
    if (sub->flags & OHEZ_MQTT_SUB_WIDE)
    {
        /* A message longer than the client's buffer arrives in pieces, and
         * only the first carries the topic; that is not one to take. */
        if (event->data_len >= OHEZ_MQTT_WIDE_MAX || event->data_len != event->total_data_len)
        {
            ESP_LOGW(TAG, "ignoring a %d byte message on %s", event->total_data_len, topic);
            return;
        }

        if (mqtt_wide == NULL || sub->wide >= MQTT_WIDE_SLOTS
            || xSemaphoreTake(mqtt_wide->lock, pdMS_TO_TICKS(200)) != pdTRUE)
        {
            ESP_LOGW(TAG, "no wide slot, dropped %s", cmd.topic);
            return;
        }

        struct mqtt_wide_s *w = &mqtt_wide->slot[sub->wide];

        memcpy(w->topic, cmd.topic, sizeof(w->topic));
        len = (event->data_len > 0) ? (size_t)event->data_len : 0;
        memcpy(w->value, event->data, len);
        w->value[len] = '\0';
        w->retained = event->retain;
        w->root = cmd.root;
        mqtt_wide->full[sub->wide] = true;

        xSemaphoreGive(mqtt_wide->lock);

        return;
    }
#endif

    len = (event->data_len > 0) ? (size_t)event->data_len : 0;

    if (len >= sizeof(cmd.value))
        len = sizeof(cmd.value) - 1;

    memcpy(cmd.value, event->data, len);
    cmd.value[len] = '\0';

    /* Carried rather than acted on here: whether it matters is the
     * subscriber's question, and the subscribers run on the other task. MQTT
     * sets this on delivery only for a message that came out of the broker's
     * store in answer to a fresh subscription -- a live publish to an
     * established subscription arrives with it clear -- so it reads as "this
     * is a replay", which is precisely the distinction
     * ohez_mqtt_subscribe_live() is about. */
    cmd.retained = event->retain;

    /* Dropped rather than waited for: this is the client's task, and blocking
     * it would stop the very loop that empties the queue. */
    if (mqtt_commands == NULL || xQueueSend(mqtt_commands, &cmd, 0) != pdTRUE)
        ESP_LOGW(TAG, "command queue full, dropped %s", cmd.topic);
}

/* `config/<field>/set`: this file's own handler, registered like any other.
 *
 * Sets mqtt_config_dirty only when the setting actually changed, which is what
 * decides whether the file is rewritten -- a broker replaying a retained
 * command on every reconnect must not mean a flash write on every reconnect. */
static void config_command(const char *topic, const char *value)
{
    char                         name[MQTT_SUFFIX_MAX];
    const struct config_field_s *f;
    char                         before[MQTT_VALUE_MAX];
    char                         after[MQTT_VALUE_MAX];

    if (mqtt_config == NULL)
        return;

    /* "config/" is 7 characters, and the filter guarantees the "/set" that
     * this cuts off. */
    {
        const char *from = topic + 7;
        const char *tail = strrchr(from, '/');

        if (tail == NULL || (size_t)(tail - from) >= sizeof(name))
        {
            ESP_LOGW(TAG, "unexpected topic %s", topic);
            return;
        }

        memcpy(name, from, (size_t)(tail - from));
        name[tail - from] = '\0';
    }

    f = config_field_by_name(name);

    if (f == NULL)
    {
        ESP_LOGW(TAG, "no setting called %s", name);
        return;
    }

    if (f->flags & SETTINGS_F_SECRET)
    {
        ESP_LOGW(TAG, "%s is a secret and is not settable over MQTT", name);
        return;
    }

    Config &config = *mqtt_config;

    config.lock();

    config_field_value_text(f, &config.item, before, sizeof(before));

    switch (f->kind)
    {
    case SETTINGS_TEXT:
    case SETTINGS_COLOR:
        /* False means the value contained '/' or ':' on a row that forbids
         * them, or was not a "#RRGGBB" colour, and the stored value is left
         * alone -- the same silent drop the web form and the settings screen
         * apply. */
        config_field_set_text(f, &config.item, value);
        break;

    case SETTINGS_BOOL:
        config_field_write(f, &config.item, value_is_on(value) ? 1 : 0);
        break;

    case SETTINGS_ENUM:
        config_field_set_number(f, &config.item, config_field_enum_from_name(f, value));
        break;

    default:
        config_field_set_number(f, &config.item, strtol(value, NULL, 10));
        break;
    }

    config_field_value_text(f, &config.item, after, sizeof(after));

    config.unlock();

    if (strcmp(before, after) != 0)
    {
        ESP_LOGI(TAG, "%s: %s -> %s", name, before, after);
        mqtt_config_dirty = true;
    }
}

/* Hand everything that arrived since the last call to whoever registered for
 * it. Runs on the application's task, which is the whole point of the queue.
 *
 * A message with no handler is logged rather than dropped silently: it means
 * a subscription outlived the module that asked for it, and the symptom
 * otherwise is a topic that does nothing. */
static void dispatch_one(uint8_t root, const char *topic, const char *value, bool retained)
{
    bool handled = false;

    for (size_t i = 0; i < mqtt_sub_count; i++)
    {
        if (mqtt_subs[i].root != root || topic_matches(mqtt_subs[i].filter, topic) == false)
            continue;

        /* Counted as handled either way: somebody owns this topic, and the
         * "nothing handles" warning below is about a subscription that
         * outlived its module rather than about a message that module
         * deliberately ignored. */
        handled = true;

        if (retained == true && (mqtt_subs[i].flags & OHEZ_MQTT_SUB_LIVE))
            continue;

        mqtt_subs[i].handler(topic, value);
    }

    if (handled == false)
        ESP_LOGW(TAG, "nothing handles %s", topic);
}

static void commands_dispatch(void)
{
    struct mqtt_command_s cmd;

    if (mqtt_commands == NULL)
        return;

    while (xQueueReceive(mqtt_commands, &cmd, 0) == pdTRUE)
        dispatch_one(cmd.root, cmd.topic, cmd.value, cmd.retained);

#if OHEZ_MQTT_DISCOVERY
    if (mqtt_wide == NULL)
        return;

    /* Copied out under the lock and handed on without it: the handler
     * publishes, and publishing waits for the client's task, which may be
     * waiting for this lock. On the loop task's stack for the moment of the
     * call only, one slot at a time. */
    for (size_t i = 0; i < MQTT_WIDE_SLOTS; i++)
    {
        struct mqtt_wide_s wide;
        bool               have = false;

        xSemaphoreTake(mqtt_wide->lock, portMAX_DELAY);

        if (mqtt_wide->full[i])
        {
            memcpy(&wide, &mqtt_wide->slot[i], sizeof(wide));
            mqtt_wide->full[i] = false;
            have = true;
        }

        xSemaphoreGive(mqtt_wide->lock);

        if (have)
            dispatch_one(wide.root, wide.topic, wide.value, wide.retained);
    }
#endif
}

#if OHEZ_MQTT_DISCOVERY
/* Set with mqtt_announce_pending when the discovery configs must go out
 * whatever they were before: a new session, or Home Assistant restarted. A
 * save of the settings sets mqtt_announce_pending alone, and the configs are
 * then published only if something in them changed -- see
 * ohez_discovery_announce(). */
static volatile bool mqtt_discovery_force = false;

/* `<discovery prefix>/status`: Home Assistant's birth message. Home Assistant
 * publishes `online` when it starts, and a device is expected to publish its
 * configs and states again: a state that was not retained is lost otherwise. */
static void ha_status_command(const char *topic, const char *value)
{
    (void)topic;

    if (strcasecmp(value, "online") == 0 && mqtt_online == true)
    {
        mqtt_discovery_force = true;
        mqtt_announce_pending = true;
    }
}
#endif

/* ------------------------------------------------------------------- events */

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id,
                               void *event_data)
{
    esp_mqtt_event_handle_t event = (esp_mqtt_event_handle_t)event_data;

    (void)handler_args;
    (void)base;

    switch ((esp_mqtt_event_id_t)event_id)
    {
    case MQTT_EVENT_CONNECTED:
        /* Subscribed from here and not once at start-up, because a
         * subscription belongs to the session: it does not survive a
         * reconnect, and esp-mqtt reconnects by itself. */
        for (size_t i = 0; i < mqtt_sub_count; i++)
            subscribe_one(event->client, mqtt_subs[i]);

        mqtt_online = true;
        mqtt_announce_pending = true;
#if OHEZ_MQTT_DISCOVERY
        mqtt_discovery_force = true;
#endif
        break;

    case MQTT_EVENT_DISCONNECTED:
        mqtt_online = false;
        break;

    case MQTT_EVENT_DATA:
        command_enqueue(event);
        break;

    case MQTT_EVENT_ERROR:
        /* One line, not the whole esp_mqtt_error_codes_t: the client retries by
         * itself, so this is a breadcrumb for "why is nothing arriving" rather
         * than something to act on. */
        ESP_LOGW(TAG, "transport error (type %d, TLS 0x%x)", (int)event->error_handle->error_type,
                 (unsigned)event->error_handle->esp_tls_last_esp_err);
        break;

    default:
        break;
    }
}

/* --------------------------------------------------------------- the client */

static void client_stop(void)
{
    if (mqtt_client == NULL)
        return;

    /* A clean disconnect does not fire the last will, so the status topic would
     * otherwise stay "online" after the client was switched off on purpose. */
    if (mqtt_online == true)
        publish_status("offline");

    esp_mqtt_client_stop(mqtt_client);
    esp_mqtt_client_destroy(mqtt_client);

#if CONFIG_MQTT_TRANSPORT_SSL
    /* Only now: the client's task read it until the destroy. */
    free(mqtt_ca);
    mqtt_ca = NULL;
#endif

    mqtt_client = NULL;
    mqtt_online = false;
    mqtt_announce_pending = false;
}

#if CONFIG_MQTT_TRANSPORT_SSL
/* The stored CA certificate as a string, or NULL if there is none or it does
 * not look like one. malloc()ed. */
static char *ca_load(void)
{
    ssize_t size = port_storage_size(OHEZ_MQTT_CA_FILE);

    if (size <= 0 || size > OHEZ_MQTT_CA_MAX)
        return NULL;

    char *pem = (char *)malloc((size_t)size + 1);

    if (pem == NULL)
        return NULL;

    ssize_t got = port_storage_read(OHEZ_MQTT_CA_FILE, pem, (size_t)size);

    if (got != size)
    {
        free(pem);
        return NULL;
    }

    /* esp-tls takes a PEM by its terminating zero. */
    pem[size] = '\0';

    if (strstr(pem, "-----BEGIN CERTIFICATE-----") == NULL)
    {
        free(pem);
        return NULL;
    }

    return pem;
}

/* False when the settings ask for a verified connection and there is nothing
 * to verify against. */
static bool tls_configure(const struct mqtt_applied_s &a, esp_mqtt_client_config_t *cfg)
{
    if (a.mqtt.tls == false)
        return true;

    cfg->broker.address.transport = MQTT_TRANSPORT_OVER_SSL;

    if (a.mqtt.tls_verify == false)
    {
        /* No certificate given: esp-tls, built with
         * CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY, then asks for none. */
        ESP_LOGW(TAG, "TLS without verifying the broker's certificate");
        return true;
    }

    mqtt_ca = ca_load();

    if (mqtt_ca == NULL)
    {
        ESP_LOGE(TAG, "TLS: no certificate stored as %s to verify the broker with; "
                      "not connecting", OHEZ_MQTT_CA_FILE);
        return false;
    }

    cfg->broker.verification.certificate = mqtt_ca;

    return true;
}
#endif

/* Takes the applied snapshot rather than Config, and takes it by reference to
 * the static copy: esp-mqtt does strdup() what it is given, but the client is
 * also the thing that decides when it is time to hand these settings back, and
 * a start from a caller's stack frame would make that a question. */
static void client_start(const struct mqtt_applied_s &a)
{
    esp_mqtt_client_config_t cfg = {};

    topics_build(a);

    cfg.broker.address.hostname = a.mqtt.hostname;
    cfg.broker.address.port = (uint32_t)a.mqtt.port;
    cfg.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;

#if CONFIG_MQTT_TRANSPORT_SSL
    if (tls_configure(a, &cfg) == false)
        return;
#endif

    /* The panel's own name, so that a broker's client list reads like the
     * installation rather than like a list of chip revisions -- esp-mqtt's
     * default is "ESP32_<3 MAC bytes>", and the simulator has no MAC to build
     * one from at all. */
    cfg.credentials.client_id = a.general.hostname;

    /* Left NULL when unset: esp-mqtt sends a CONNECT with no user name flag,
     * which is what an anonymous broker expects -- an empty string is a
     * zero-length user name, and some brokers reject that. */
    if (a.mqtt.user[0] != '\0')
        cfg.credentials.username = a.mqtt.user;

    if (a.mqtt.password[0] != '\0')
        cfg.credentials.authentication.password = a.mqtt.password;

    /* Always retained, whatever the retain setting says. The point of a last
     * will is to be found by a subscriber that connects after the panel died,
     * and an unretained one is delivered to nobody. */
    cfg.session.last_will.topic = mqtt_will_topic;
    cfg.session.last_will.msg = "offline";
    cfg.session.last_will.msg_len = (int)strlen("offline");
    cfg.session.last_will.qos = 0;
    cfg.session.last_will.retain = 1;
    cfg.session.keepalive = MQTT_KEEPALIVE_S;

#if OHEZ_MQTT_DISCOVERY
    /* Before the client's task exists, which then reads the pointer without
     * a lock. Kept once made: a second panel setting does not come back to
     * this, and 1.1 KB on and off the heap would only fragment it. With
     * discovery off too: the message for the screen is a wide subscription,
     * and it does not need discovery. */
    if (mqtt_wide == NULL)
    {
        struct mqtt_wide_box_s *box = (struct mqtt_wide_box_s *)calloc(1, sizeof(*box));

        if (box != NULL)
            box->lock = xSemaphoreCreateMutex();

        if (box != NULL && box->lock != NULL)
            mqtt_wide = box;
        else
        {
            free(box);
            ESP_LOGE(TAG, "no memory for the wide message slots");
        }
    }
#endif

    mqtt_client = esp_mqtt_client_init(&cfg);

    if (mqtt_client == NULL)
    {
        ESP_LOGE(TAG, "cannot create a client");
#if CONFIG_MQTT_TRANSPORT_SSL
        free(mqtt_ca);
        mqtt_ca = NULL;
#endif
        return;
    }

    esp_mqtt_client_register_event(mqtt_client, MQTT_EVENT_ANY, mqtt_event_handler, NULL);

    esp_err_t err = esp_mqtt_client_start(mqtt_client);

    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "cannot start: %s", esp_err_to_name(err));
        esp_mqtt_client_destroy(mqtt_client);
        mqtt_client = NULL;
#if CONFIG_MQTT_TRANSPORT_SSL
        free(mqtt_ca);
        mqtt_ca = NULL;
#endif
        return;
    }

    ESP_LOGI(TAG, "publishing to %s under %s", a.mqtt.hostname, mqtt_prefix);
}

/* Bring the client into line with the settings. Restarts it only when
 * something it was started with actually changed: settings_apply_live() runs on
 * every save from either front end, and a save on the openHAB tab must not
 * bounce the broker connection. */
static void reconfigure(Config &config)
{
    struct mqtt_applied_s wanted;

    config.lock();
    memcpy(&wanted.mqtt, &config.item.mqtt, sizeof(wanted.mqtt));
    memcpy(&wanted.general, &config.item.general, sizeof(wanted.general));
    config.unlock();

    bool restart = (applied_valid == false) || connection_differs(applied, wanted);

#if CONFIG_MQTT_TRANSPORT_SSL
    /* A new certificate is a new connection, if the certificate is used. */
    if (mqtt_ca_reload_pending == true)
    {
        mqtt_ca_reload_pending = false;

        if (wanted.mqtt.tls == true && wanted.mqtt.tls_verify == true)
            restart = true;
    }
#endif

#if OHEZ_MQTT_DISCOVERY
    /* Before the client stops and the snapshot is overwritten: the configs
     * are removed from the topics the old settings put them on. Only with a
     * connection: see doc/mqtt.md for what stays behind without one. */
    if (applied_valid == true && mqtt_online == true && discovery_moves(applied, wanted))
        ohez_discovery_remove();
#endif

    /* Before the snapshot is overwritten: the goodbye is published with the
     * prefix and the retain flag the connection was made with. */
    if (restart == true)
        client_stop();

    memcpy(&applied, &wanted, sizeof(applied));
    applied_valid = true;

    if (restart == false)
    {
        /* The connection stays up -- but the save may well have changed a
         * setting that is published, and the broker is holding the old value as
         * a retained message. */
        mqtt_announce_pending = mqtt_online;
        return;
    }

    if (applied.mqtt.enabled == false)
    {
        ESP_LOGI(TAG, "disabled");
        return;
    }

    if (applied.mqtt.hostname[0] == '\0')
    {
        ESP_LOGW(TAG, "enabled with no broker host; not connecting");
        return;
    }

    client_start(applied);
}

/* ---------------------------------------------------------------------- API */

static bool subscribe_add(enum ohez_mqtt_root_e root, const char *filter,
                          ohez_mqtt_command_fn handler, unsigned flags)
{
    if (filter == NULL || handler == NULL)
        return false;

    if (mqtt_sub_count >= MQTT_SUBSCRIPTIONS_MAX)
    {
        ESP_LOGE(TAG, "no room to subscribe to %s", filter);
        return false;
    }

    uint8_t wide = 0;

#if OHEZ_MQTT_DISCOVERY
    if (flags & OHEZ_MQTT_SUB_WIDE)
    {
        for (size_t i = 0; i < mqtt_sub_count; i++)
            wide += (mqtt_subs[i].flags & OHEZ_MQTT_SUB_WIDE) ? 1 : 0;

        if (wide >= MQTT_WIDE_SLOTS)
        {
            ESP_LOGE(TAG, "no wide slot for %s", filter);
            return false;
        }
    }
#else
    /* No slots in an openHAB build: such a subscription would never deliver. */
    if (flags & OHEZ_MQTT_SUB_WIDE)
        return false;
#endif

    mqtt_subs[mqtt_sub_count].filter = filter;
    mqtt_subs[mqtt_sub_count].handler = handler;
    mqtt_subs[mqtt_sub_count].root = (uint8_t)root;
    mqtt_subs[mqtt_sub_count].flags = (uint8_t)flags;
    mqtt_subs[mqtt_sub_count].wide = wide;
    mqtt_sub_count++;

    /* Registrations all happen during setup, before there is a client. This
     * is for the one that does not: without it the topic would be silently
     * dead until the next reconnect. */
    if (mqtt_client != NULL && mqtt_online == true)
        subscribe_one(mqtt_client, mqtt_subs[mqtt_sub_count - 1]);

    return true;
}

bool ohez_mqtt_subscribe(const char *filter, ohez_mqtt_command_fn handler)
{
    return subscribe_add(OHEZ_MQTT_ROOT_DEVICE, filter, handler, 0);
}

bool ohez_mqtt_subscribe_live(const char *filter, ohez_mqtt_command_fn handler)
{
    return subscribe_add(OHEZ_MQTT_ROOT_DEVICE, filter, handler, OHEZ_MQTT_SUB_LIVE);
}

bool ohez_mqtt_subscribe_at(enum ohez_mqtt_root_e root, const char *filter,
                            ohez_mqtt_command_fn handler, unsigned flags)
{
    return subscribe_add(root, filter, handler, flags);
}

bool ohez_mqtt_publish_topic(const char *topic, const char *value, bool retain)
{
    if (mqtt_client == NULL || mqtt_online == false)
        return false;

#if CONFIG_OHEZ_DEBUG_MQTT
    printf("ohez_mqtt: %s = %s\r\n", topic, value);
#endif

    if (esp_mqtt_client_publish(mqtt_client, topic, value, 0, 0, retain ? 1 : 0) < 0)
    {
        ESP_LOGW(TAG, "cannot publish %s", topic);
        return false;
    }

    return true;
}

const char *ohez_mqtt_prefix(void)
{
    return mqtt_prefix;
}

const char *ohez_mqtt_hostname(void)
{
    return applied.general.hostname;
}

#if OHEZ_MQTT_DISCOVERY
bool ohez_mqtt_discovery_enabled(void)
{
    return applied_valid == true && applied.mqtt.ha_discovery == true;
}

const char *ohez_mqtt_discovery_prefix(void)
{
    return mqtt_disc;
}
#endif

void ohez_mqtt_stop(void)
{
    client_stop();
}

void ohez_mqtt_setup(Config *config)
{
    mqtt_config = config;

    if (mqtt_commands == NULL)
        mqtt_commands = xQueueCreate(MQTT_COMMAND_QUEUE_DEPTH, sizeof(struct mqtt_command_s));

    if (mqtt_commands == NULL)
        ESP_LOGE(TAG, "no command queue; the broker cannot change settings");

    /* The settings are a subscriber like any other. Where in the table they
     * land does not matter -- the three filters registered by a full build
     * differ in their first segment, so no message matches two of them -- and
     * the dispatch offers a message to every filter that matches rather than
     * stopping at the first, which is what would make the order load-bearing.
     *
     * They are not first, as it happens: main.cpp brings the relays and the
     * LEDs up before the client, because a subscription registered after the
     * connect event would not reach the broker until the next reconnect. */
    ohez_mqtt_subscribe("config/+/set", config_command);

#if OHEZ_MQTT_DISCOVERY
    /* Only while discovery is on: without it nothing here is Home
     * Assistant's to ask for again. */
    ohez_mqtt_subscribe_at(OHEZ_MQTT_ROOT_DISCOVERY, "status", ha_status_command,
                           OHEZ_MQTT_SUB_DISCOVERY);

    /* The firmware update entity's two subscriptions. */
    ohez_discovery_setup(config);
#endif

    /* Connecting is left to the first loop, which main.cpp only reaches with
     * the link up. Starting here would mean a name resolution failure per
     * second from before the radio has associated. */
    mqtt_reconfigure_pending = true;
}

void ohez_mqtt_request_reconfigure(void)
{
    mqtt_reconfigure_pending = true;
}

#if CONFIG_MQTT_TRANSPORT_SSL
void ohez_mqtt_request_ca_reload(void)
{
    mqtt_ca_reload_pending = true;
    mqtt_reconfigure_pending = true;
}
#endif

void ohez_mqtt_loop(Config &config)
{
    if (mqtt_config == NULL)
        return;

    if (mqtt_reconfigure_pending == true)
    {
        mqtt_reconfigure_pending = false;
        reconfigure(config);
    }

    if (mqtt_client == NULL)
        return;

    /* Before the online check: a command that arrived just before the link
     * dropped is still worth applying, and dropping the queue on a
     * disconnection would lose it. */
    commands_dispatch();

    if (mqtt_config_dirty == true)
    {
        mqtt_config_dirty = false;

        config.lock();
        settings_apply_live(&config);
        config.saveConfig();
        config.unlock();

        /* settings_apply_live() has already asked for a reconfigure, which is
         * what republishes the settings and restarts the client if the broker
         * itself was what changed. */
    }

    if (mqtt_online == false)
        return;

    if (mqtt_announce_pending == true)
    {
        mqtt_announce_pending = false;

        /* A new session holds none of the last one's retained messages, so
         * what this client last said about the panel's own state is worth
         * nothing now. publish_system() below repeats all three anyway; this
         * is what stops a *changed* one being skipped because the cache says
         * the broker already knows. */
        ui_published_backlight  = -1;
        ui_published_brightness = -1;
        ui_published_activity   = -1;

        config.lock();
        publish_identity(config.item);
        publish_config(config.item);
        config.unlock();

#if OHEZ_MQTT_DISCOVERY
        /* After the status topic said "online": a config Home Assistant
         * reads names that topic as its availability. */
        bool force = mqtt_discovery_force;

        mqtt_discovery_force = false;

        if (applied.mqtt.ha_discovery == true)
            ohez_discovery_announce(force);
#endif

        /* Straight away rather than a minute from now: a subscriber that has
         * just seen "online" appear should not have to wait for the first
         * uptime. */
        mqtt_system_deadline = 0;
    }

    if (port_millis() >= mqtt_system_deadline)
    {
        int interval = applied.mqtt.interval;

        mqtt_system_deadline = port_millis() + (uint64_t)(interval > 0 ? interval : 60) * 1000;

        publish_system(config);
    }

    /* Every call, not every interval: the backlight and the interaction window
     * are the two things here that a rule reacts to rather than charts, and a
     * minute late is no answer. Publishes only what moved -- see
     * publish_ui_state(). */
    publish_ui_state(false);

#if OHEZ_MQTT_DISCOVERY
    /* The progress of a firmware install, which is as much an edge as the
     * backlight is. */
    if (applied.mqtt.ha_discovery == true)
        ohez_discovery_loop();
#endif
}

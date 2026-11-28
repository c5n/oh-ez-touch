/**
 * @file ohez_discovery.cpp
 *
 * See ohez_discovery.hpp.
 *
 * ----------------------------------------------------------------- entities
 *
 *   sensor  temperature, humidity, pressure  sensor/...      BME280 on
 *   sensor  ble_count                        ble/count       beacon scan on
 *   sensor  rssi                             system/rssi     a radio (diagnostic)
 *   sensor  heap                             system/heap     (diagnostic)
 *   sensor  uptime                           system/uptime   (diagnostic)
 *   switch  relay_<n>                        relay/<n>       per relay
 *   light   led_<name>                       led/<name>      per LED, 0..100
 *   button  chime                            sound/set       a buzzer
 *   notify  sound                            sound/set       a buzzer
 *   update  firmware                         update/...      always
 *
 * The beacon count only, not one entity per beacon: a beacon in range for a
 * minute would leave an entity behind for good, and the topics are there for
 * whoever wants one.
 *
 * Every config is built on the stack, published and forgotten. The device
 * block repeats in each of them, which costs about 200 bytes per config on
 * the wire and nothing in memory.
 */

#include "ohez_discovery.hpp"

#include "mqtt/ha_discovery.hpp"
#include "mqtt/ohez_mqtt.hpp"
#include "mqtt/ohez_update.hpp"
#include "peripherals/relay.hpp"
#include "port/port_led.h"
#include "port/port_net.h"
#include "version.h"

#include <stdio.h>
#include <string.h>

#include "esp_log.h"
#include "sdkconfig.h"

#ifndef TARGET_NAME
#define TARGET_NAME "unknown"
#endif

static const char *TAG = "ohez_discovery";

static Config *disc_config = NULL;

/* The device, as all configs of one announcement share it. */
struct disc_ctx_s
{
    char               node[HA_NODE_MAX];
    char               sw[32];
    char               url[32];
    struct ha_device_s dev;
};

static void ctx_build(struct disc_ctx_s *c)
{
    port_net_info_t net;

    ha_node_id(ohez_mqtt_hostname(), c->node, sizeof(c->node));
    ha_version_label(c->sw, sizeof(c->sw), VERSION_MAJOR, VERSION_MINOR, VERSION_GIT_HASH);

    port_net_info(&net);
    snprintf(c->url, sizeof(c->url), "http://%s/", net.ip);

    c->dev.node = c->node;
    c->dev.prefix = ohez_mqtt_prefix();
    c->dev.name = ohez_mqtt_hostname();
    c->dev.model = TARGET_NAME;
    c->dev.sw = c->sw;
    c->dev.url = (net.ip[0] != '\0') ? c->url : NULL;
}

/* Publish one config, or remove it when `present` is false. */
static void publish_entity(const struct disc_ctx_s *c, const struct ha_entity_s *ent,
                           bool present)
{
    char topic[128];

    /* Static rather than on the loop task's stack, which is 8 KB for
     * everything the panel draws. Only that task gets here. */
    static char payload[HA_CONFIG_MAX];

    if (ha_config_topic(topic, sizeof(topic), ohez_mqtt_discovery_prefix(), ent->component,
                        c->node, ent->object)
        == false)
    {
        ESP_LOGW(TAG, "topic too long for %s", ent->object);
        return;
    }

    if (present == false)
    {
        /* An empty retained payload removes the config, and with it the
         * entity. Harmless on a topic that holds nothing. */
        ohez_mqtt_publish_topic(topic, "", true);
        return;
    }

    if (ha_config_payload(payload, sizeof(payload), &c->dev, ent) == false)
    {
        ESP_LOGW(TAG, "config of %s does not fit %u bytes", ent->object,
                 (unsigned)sizeof(payload));
        return;
    }

    ohez_mqtt_publish_topic(topic, payload, true);
}

/* The entities with a fixed name. `has` is filled in per announcement. */
enum fixed_e
{
    E_TEMPERATURE,
    E_HUMIDITY,
    E_PRESSURE,
    E_BLE_COUNT,
    E_RSSI,
    E_HEAP,
    E_UPTIME,
    E_CHIME,
    E_SOUND,
    E_FIXED_COUNT
};

static const struct ha_entity_s fixed_entities[E_FIXED_COUNT] = {
    {"sensor", "temperature", "Temperature", "sensor/temperature", NULL, "temperature", "\xc2\xb0" "C",
     "measurement", NULL, NULL, "\"sug_dsp_prc\":1"},
    {"sensor", "humidity", "Humidity", "sensor/humidity", NULL, "humidity", "%", "measurement",
     NULL, NULL, "\"sug_dsp_prc\":1"},
    {"sensor", "pressure", "Pressure", "sensor/pressure", NULL, "atmospheric_pressure", "hPa",
     "measurement", NULL, NULL, "\"sug_dsp_prc\":1"},
    {"sensor", "ble_count", "BLE devices", "ble/count", NULL, NULL, NULL, "measurement", NULL,
     "mdi:bluetooth", NULL},
    {"sensor", "rssi", "Wi-Fi signal", "system/rssi", NULL, "signal_strength", "dBm",
     "measurement", "diagnostic", NULL, NULL},
    {"sensor", "heap", "Free heap", "system/heap", NULL, "data_size", "B", "measurement",
     "diagnostic", "mdi:memory", NULL},
    {"sensor", "uptime", "Uptime", "system/uptime", NULL, "duration", "s", "total_increasing",
     "diagnostic", NULL, NULL},
    /* The one sound nothing on the panel plays by itself (doc/mqtt.md). */
    {"button", "chime", "Door chime", NULL, "sound/set", NULL, NULL, NULL, NULL, "mdi:bell-ring",
     "\"pl_prs\":\"door_chime\""},
    /* Any sound of the theme: the message is its name, "notify" or "error". */
    {"notify", "sound", "Sound", NULL, "sound/set", NULL, NULL, NULL, NULL, "mdi:volume-high",
     NULL},
};

/* The entities, published (`remove` false) or removed. */
static void walk(bool remove)
{
    struct disc_ctx_s c;
    bool              has[E_FIXED_COUNT];
    port_net_info_t   net;

    ctx_build(&c);
    port_net_info(&net);

    bool bme = false;
    bool ble = false;

    if (disc_config != NULL)
    {
        disc_config->lock();
        bme = disc_config->item.sensors.bme280.use;
        ble = disc_config->item.ble.enabled;
        disc_config->unlock();
    }

    /* The Lanbon L8 has no buzzer (port_beeper.h). */
#if CONFIG_OHEZ_BOARD_LANBON
    bool buzzer = false;
#else
    bool buzzer = true;
#endif

    has[E_TEMPERATURE] = bme;
    has[E_HUMIDITY] = bme;
    has[E_PRESSURE] = bme;
    has[E_BLE_COUNT] = ble;
    /* ohez_mqtt.cpp publishes no RSSI where there is no radio. */
    has[E_RSSI] = (net.rssi != PORT_NET_RSSI_WIRED);
    has[E_HEAP] = true;
    has[E_UPTIME] = true;
    has[E_CHIME] = buzzer;
    has[E_SOUND] = buzzer;

    for (int i = 0; i < E_FIXED_COUNT; i++)
        publish_entity(&c, &fixed_entities[i], remove == false && has[i]);

    /* The relays: numbered from 1, as on the wall plate. A switch's payloads
     * are ON and OFF by default, which is what relay/<n> speaks. */
    for (unsigned i = 0; i < relay_count(); i++)
    {
        char object[24];
        char name[24];
        char state[24];
        char command[32];

        snprintf(object, sizeof(object), "relay_%u", i + 1);
        snprintf(name, sizeof(name), "Relay %u", i + 1);
        snprintf(state, sizeof(state), "relay/%u", i + 1);
        snprintf(command, sizeof(command), "relay/%u/set", i + 1);

        struct ha_entity_s ent = {"switch", object, name, state, command, "switch",
                                  NULL,     NULL,   NULL, NULL,  NULL};

        publish_entity(&c, &ent, remove == false);
    }

    /* The LEDs: a light with a brightness of 0..100 on the same two topics.
     * on_cmd_type "brightness" sends the level alone when the light is turned
     * on -- an "ON" after it, which is the default order, would set 100. */
    for (unsigned i = 0; i < port_led_count(); i++)
    {
        const char *led = port_led_name(i);
        char        object[24];
        char        name[24];
        char        state[24];
        char        command[32];
        char        extra[224];

        snprintf(object, sizeof(object), "led_%s", led);
        snprintf(name, sizeof(name), "LED %s", led);
        snprintf(state, sizeof(state), "led/%s", led);
        snprintf(command, sizeof(command), "led/%s/set", led);
        snprintf(extra, sizeof(extra),
                 "\"bri_cmd_t\":\"~/%s\",\"bri_stat_t\":\"~/%s\",\"bri_scl\":100,"
                 "\"on_cmd_type\":\"brightness\","
                 "\"stat_val_tpl\":\"{{ 'ON' if value|int(0) > 0 else 'OFF' }}\"",
                 command, state);

        struct ha_entity_s ent = {"light", object, name, state, command, NULL,
                                  NULL,    NULL,   NULL, NULL,  extra};

        publish_entity(&c, &ent, remove == false);
    }

    struct ha_entity_s update;

    ohez_update_entity(&update);
    publish_entity(&c, &update, remove == false);
}

void ohez_discovery_setup(Config *config)
{
    disc_config = config;

    ohez_update_setup();
}

void ohez_discovery_announce(void)
{
    walk(false);
    ohez_update_publish_state();

    ESP_LOGI(TAG, "configs published under %s", ohez_mqtt_discovery_prefix());
}

void ohez_discovery_remove(void)
{
    walk(true);

    ESP_LOGI(TAG, "configs removed from %s", ohez_mqtt_discovery_prefix());
}

void ohez_discovery_loop(void)
{
    ohez_update_loop();
}

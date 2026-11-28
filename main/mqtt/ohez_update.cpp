/**
 * @file ohez_update.cpp
 *
 * See ohez_update.hpp.
 *
 * Home Assistant decides "update available" by comparing two strings the
 * panel gives it: installed_version and latest_version. It compares them as
 * versions where it can and calls any difference an update where it cannot
 * -- "0.96 (23e865d)" is one it cannot. So the panel decides instead, with
 * ha_release_compare(): latest_version is the announced release only when
 * that is newer, and the installed version otherwise. An older release is
 * never offered, and neither is an announcement for another target.
 */

#include "ohez_update.hpp"

#include "mqtt/ohez_mqtt.hpp"
#include "ota/ota_fetch.hpp"
#include "port/port_sys.h"
#include "version.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_log.h"

#ifndef TARGET_NAME
#define TARGET_NAME "unknown"
#endif

static const char *TAG = "ohez_update";

/* The filters are kept, not copied, by ohez_mqtt_subscribe_at(). */
static const char release_filter[] = "release/" TARGET_NAME "/latest";
static const char install_filter[] = "update/install";

/* The state topic, under the device prefix. */
#define UPDATE_STATE_TOPIC "update/state"

/* Progress is published at most this often, and on every 5 %: Home
 * Assistant writes each state to its database. */
#define UPDATE_PROGRESS_MS   1000
#define UPDATE_PROGRESS_STEP 5

/* After the image is set to boot: time for the last state to leave before
 * the restart. */
#define UPDATE_RESTART_DELAY_MS 1500

/* On the heap once the first announcement arrives: a panel that never gets
 * one does not hold 330 bytes for it. */
static struct ha_release_s *release = NULL;
static bool                 release_valid = false;

/* The last failure, shown as the release summary until the next attempt. */
static char last_error[80];

static bool     installing = false;
static int      published_percent = -1;
static uint64_t published_ms = 0;
static uint64_t restart_at = 0;

static void installed_label(char *out, size_t size)
{
    ha_version_label(out, size, VERSION_MAJOR, VERSION_MINOR, VERSION_GIT_HASH);
}

/* The announced release, when it is one to offer. */
static bool release_offered(void)
{
    return release_valid
           && ha_release_compare(release, VERSION_MAJOR, VERSION_MINOR, VERSION_GIT_HASH)
                  == HA_RELEASE_NEWER;
}

static void publish_state(int percent)
{
    char installed[32];
    char latest[32];
    char summary[112];
    char json[400];

    installed_label(installed, sizeof(installed));

    struct ha_update_state_s st = {};

    st.installed = installed;
    st.latest = installed;
    st.title = "oh-ez-touch " TARGET_NAME;
    st.in_progress = installing;
    st.percent = installing ? percent : -1;

    if (release_offered())
    {
        ha_version_label(latest, sizeof(latest), release->major, release->minor, release->git);
        st.latest = latest;
    }

    if (last_error[0] != '\0')
    {
        snprintf(summary, sizeof(summary), "The last install failed: %s", last_error);
        st.summary = summary;
    }
    else if (release_offered())
    {
        snprintf(summary, sizeof(summary), "Release %s for %s", st.latest, TARGET_NAME);
        st.summary = summary;
    }

    if (ha_update_state_json(json, sizeof(json), &st) == false)
    {
        ESP_LOGW(TAG, "state does not fit %u bytes", (unsigned)sizeof(json));
        return;
    }

    ohez_mqtt_publish_value(UPDATE_STATE_TOPIC, json);

    published_percent = percent;
    published_ms = port_millis();
}

/* `<base>/release/<TARGET_NAME>/latest`. Retained, so it arrives on every
 * connect; an empty payload withdraws the release. */
static void release_command(const char *topic, const char *value)
{
    (void)topic;

    struct ha_release_s rel;

    if (value[0] == '\0')
    {
        release_valid = false;
    }
    else if (ha_release_parse(value, strlen(value), &rel) == false)
    {
        ESP_LOGW(TAG, "malformed release announcement on %s", topic);
        return;
    }
    else if (strcmp(rel.target, TARGET_NAME) != 0)
    {
        /* On this target's topic, so a release step that published the
         * wrong file there. Not installed, whatever else it says. */
        ESP_LOGW(TAG, "announcement for %s on the topic of %s", rel.target, TARGET_NAME);
        return;
    }
    else
    {
        /* Another image: the last failure was about the one before. */
        if (release == NULL)
            release = (struct ha_release_s *)malloc(sizeof(*release));

        if (release == NULL)
        {
            ESP_LOGE(TAG, "no memory for the release announcement");
            return;
        }

        if (release_valid == false || memcmp(rel.sha256, release->sha256, sizeof(rel.sha256)) != 0)
            last_error[0] = '\0';

        memcpy(release, &rel, sizeof(*release));
        release_valid = true;

        ESP_LOGI(TAG, "release %s (%s) announced%s", release->version, release->git,
                 release_offered() ? "" : ", not newer");
    }

    if (ohez_mqtt_discovery_enabled())
        publish_state(published_percent);
}

/* `<prefix>/update/install`, Home Assistant's install button. */
static void install_command(const char *topic, const char *value)
{
    (void)topic;

    if (ohez_mqtt_discovery_enabled() == false || strcasecmp(value, "install") != 0)
        return;

    if (installing)
    {
        ESP_LOGW(TAG, "install already running");
        return;
    }

    if (release_offered() == false)
    {
        ESP_LOGW(TAG, "install asked for, but no newer release is announced");
        snprintf(last_error, sizeof(last_error), "no newer release is announced");
        publish_state(-1);
        return;
    }

    struct ota_fetch_req_s req = {};

    strlcpy(req.url, release->url, sizeof(req.url));
    memcpy(req.sha256, release->sha256, sizeof(req.sha256));
    req.size = release->size;

    last_error[0] = '\0';

    if (ota_fetch_start(&req, last_error, sizeof(last_error)) == false)
    {
        publish_state(-1);
        return;
    }

    ESP_LOGI(TAG, "installing %s (%s) from %s", release->version, release->git, release->url);

    installing = true;
    restart_at = 0;
    publish_state(0);
}

void ohez_update_setup(void)
{
    ohez_mqtt_subscribe_at(OHEZ_MQTT_ROOT_BASE, release_filter, release_command,
                           OHEZ_MQTT_SUB_WIDE | OHEZ_MQTT_SUB_DISCOVERY);
    ohez_mqtt_subscribe_at(OHEZ_MQTT_ROOT_DEVICE, install_filter, install_command,
                           OHEZ_MQTT_SUB_LIVE | OHEZ_MQTT_SUB_DISCOVERY);
}

void ohez_update_entity(struct ha_entity_s *ent)
{
    memset(ent, 0, sizeof(*ent));

    ent->component = "update";
    ent->object = "firmware";
    ent->name = "Firmware";
    ent->state = UPDATE_STATE_TOPIC;
    ent->command = install_filter;
    ent->device_class = "firmware";
    ent->category = "config";
    ent->extra = "\"pl_inst\":\"install\"";
}

void ohez_update_publish_state(void)
{
    publish_state(installing ? published_percent : -1);
}

/* What the download took, as three diagnostic topics: the measurement the
 * task's stack size and the heap threshold in ota_fetch.cpp rest on. */
static void publish_stats(void)
{
    struct ota_fetch_stats_s st;
    char                     value[16];

    ota_fetch_stats(&st);

    snprintf(value, sizeof(value), "%u", (unsigned)st.stack_free);
    ohez_mqtt_publish_value("update/stack_free", value);
    snprintf(value, sizeof(value), "%u", (unsigned)st.heap_min);
    ohez_mqtt_publish_value("update/heap_min", value);
    snprintf(value, sizeof(value), "%u", (unsigned)st.block_min);
    ohez_mqtt_publish_value("update/block_min", value);
}

void ohez_update_loop(void)
{
    if (installing == false)
        return;

    int  percent = 0;
    char err[64];

    switch (ota_fetch_poll(&percent, err, sizeof(err)))
    {
    case OTA_FETCH_RUNNING:
        if (percent >= published_percent + UPDATE_PROGRESS_STEP
            && port_millis() - published_ms >= UPDATE_PROGRESS_MS)
            publish_state(percent);
        break;

    case OTA_FETCH_DONE:
        if (restart_at == 0)
        {
            publish_stats();
            publish_state(100);
            restart_at = port_millis() + UPDATE_RESTART_DELAY_MS;
            ESP_LOGI(TAG, "installed; restarting");
        }
        else if (port_millis() >= restart_at)
        {
            ohez_mqtt_stop();
            port_restart();
        }
        break;

    case OTA_FETCH_FAILED:
        installing = false;
        strlcpy(last_error, err, sizeof(last_error));
        ESP_LOGW(TAG, "install failed: %s", err);
        publish_stats();
        publish_state(-1);
        break;

    case OTA_FETCH_IDLE:
        installing = false;
        publish_state(-1);
        break;
    }
}

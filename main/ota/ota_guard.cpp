/**
 * @file ota_guard.cpp
 *
 * See ota_guard.hpp.
 */

#include "ota_guard.hpp"

#include "port/port_kv.h"
#include "port/port_sys.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "sdkconfig.h"

#if !CONFIG_IDF_TARGET_LINUX

#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"

static const char *TAG = "ota_guard";

#define GUARD_NS        "ota_guard"
#define GUARD_KEY_PREV  "prev"
#define GUARD_KEY_CRASH "crashes"

/* Armed in this boot: ota_guard_loop() has something to disarm. */
static bool guard_armed = false;

static void disarm(void)
{
    port_kv_erase(GUARD_NS, GUARD_KEY_PREV);
    port_kv_erase(GUARD_NS, GUARD_KEY_CRASH);
    guard_armed = false;
}

void ota_guard_arm(void)
{
    const esp_partition_t *running = esp_ota_get_running_partition();

    if (running == NULL)
        return;

    port_kv_set_str(GUARD_NS, GUARD_KEY_CRASH, "0");

    if (port_kv_set_str(GUARD_NS, GUARD_KEY_PREV, running->label) != ESP_OK)
        ESP_LOGW(TAG, "cannot record the way back to '%s'", running->label);
    else
        ESP_LOGI(TAG, "armed: back to '%s' if the new image keeps crashing", running->label);
}

void ota_guard_boot(void)
{
    char prev[17];
    char text[12];

    if (port_kv_get_str(GUARD_NS, GUARD_KEY_PREV, prev, sizeof(prev)) != ESP_OK)
        return;

    const esp_partition_t *running = esp_ota_get_running_partition();

    /* The bootloader refused the new image and booted the old one. */
    if (running == NULL || strcmp(running->label, prev) == 0)
    {
        ESP_LOGW(TAG, "the new image did not boot; still on '%s'", prev);
        disarm();
        return;
    }

    guard_armed = true;

    esp_reset_reason_t reason = esp_reset_reason();

    if (reason != ESP_RST_PANIC && reason != ESP_RST_INT_WDT && reason != ESP_RST_TASK_WDT
        && reason != ESP_RST_WDT)
        return;

    int crashes = 0;

    if (port_kv_get_str(GUARD_NS, GUARD_KEY_CRASH, text, sizeof(text)) == ESP_OK)
        crashes = atoi(text);

    crashes++;

    ESP_LOGW(TAG, "the new image crashed (%d of %d)", crashes, OTA_GUARD_CRASHES);

    if (crashes < OTA_GUARD_CRASHES)
    {
        snprintf(text, sizeof(text), "%d", crashes);
        port_kv_set_str(GUARD_NS, GUARD_KEY_CRASH, text);
        return;
    }

    const esp_partition_t *back =
        esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, prev);

    /* Disarmed either way: a way back that does not work must not be tried
     * on every boot. */
    disarm();

    if (back == NULL || esp_ota_set_boot_partition(back) != ESP_OK)
    {
        ESP_LOGE(TAG, "cannot go back to '%s'", prev);
        return;
    }

    ESP_LOGE(TAG, "going back to '%s'", prev);
    port_restart();
}

void ota_guard_loop(void)
{
    if (guard_armed == false || port_millis() < (uint64_t)OTA_GUARD_HEALTHY_S * 1000)
        return;

    disarm();
    ESP_LOGI(TAG, "the new image ran %d s; kept", OTA_GUARD_HEALTHY_S);
}

#else /* CONFIG_IDF_TARGET_LINUX: the simulator installs nothing */

void ota_guard_arm(void)
{
}

void ota_guard_boot(void)
{
}

void ota_guard_loop(void)
{
}

#endif

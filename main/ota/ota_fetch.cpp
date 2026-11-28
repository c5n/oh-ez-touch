/**
 * @file ota_fetch.cpp
 *
 * See ota_fetch.hpp.
 *
 * The other way in is POST /update (web/webui_ota.cpp), which a client
 * pushes an image to. This one pulls: the panel is told where the image is
 * and fetches it itself, which is what Home Assistant's install button needs
 * -- Home Assistant has no image to push, only a command to send.
 *
 * Memory: the task's stack (OTA_TASK_STACK, from the heap while it runs) and
 * esp_http_client's two buffers. The image streams through a 1 KB chunk on
 * that stack into flash; nothing holds more of it than that.
 */

#include "ota_fetch.hpp"

#include "ota/ota_check.h"
#include "port/port_sys.h"

#include <stdio.h>
#include <string.h>

#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "psa/crypto.h"
#include "sdkconfig.h"

#if !CONFIG_IDF_TARGET_LINUX
#include "esp_app_desc.h"
#include "esp_ota_ops.h"
#endif

#ifndef TARGET_NAME
#define TARGET_NAME "unknown"
#endif

static const char *TAG = "ota_fetch";

/* The one copy of this firmware's marker. It is also the needle, which is
 * what keeps it in the image: the linker drops what nothing references. */
const char ota_target_marker[] = OTA_TARGET_MARKER(TARGET_NAME);

#define OTA_CHUNK 1024

#if CONFIG_IDF_TARGET_LINUX
#define OTA_TASK_STACK 32768
#else
/* Measured on an ArduiTouch: see the high water mark the task logs. */
#define OTA_TASK_STACK 6144
#endif

#define OTA_HTTP_TIMEOUT_MS 15000

/* How long the task waits for the loop to restart the panel after the image
 * is set to boot. The loop publishes the last progress and says goodbye to
 * the broker first; if it does not get to it -- no MQTT connection any more
 * -- the task restarts the panel itself. */
#define OTA_RESTART_GRACE_MS 8000

static struct ota_fetch_req_s fetch_req;

/* Written by the task, read by the loop. */
static volatile enum ota_fetch_state_e fetch_state = OTA_FETCH_IDLE;
static volatile int                    fetch_percent = 0;
static char                            fetch_err[64];

static void fail(const char *fmt, const char *arg)
{
    snprintf(fetch_err, sizeof(fetch_err), fmt, arg);
    ESP_LOGE(TAG, "%s", fetch_err);
    fetch_state = OTA_FETCH_FAILED;
}

/* What receives the image: the inactive app partition on a panel, nothing in
 * the simulator. */
struct sink_s
{
#if !CONFIG_IDF_TARGET_LINUX
    const esp_partition_t *partition;
    esp_ota_handle_t       ota;
#endif
    bool open;
};

static bool sink_begin(struct sink_s *s, uint32_t size)
{
#if !CONFIG_IDF_TARGET_LINUX
    s->partition = esp_ota_get_next_update_partition(NULL);

    if (s->partition == NULL)
    {
        fail("%s", "no OTA partition to write to");
        return false;
    }

    if (size > s->partition->size)
    {
        fail("%s", "image larger than the app partition");
        return false;
    }

    esp_err_t err = esp_ota_begin(s->partition, OTA_WITH_SEQUENTIAL_WRITES, &s->ota);

    if (err != ESP_OK)
    {
        fail("esp_ota_begin: %s", esp_err_to_name(err));
        return false;
    }

    ESP_LOGI(TAG, "writing to partition '%s'", s->partition->label);
#else
    (void)size;
#endif

    s->open = true;

    return true;
}

static bool sink_write(struct sink_s *s, const char *data, size_t len)
{
#if !CONFIG_IDF_TARGET_LINUX
    esp_err_t err = esp_ota_write(s->ota, data, len);

    if (err != ESP_OK)
    {
        fail("esp_ota_write: %s", esp_err_to_name(err));
        return false;
    }
#else
    (void)s;
    (void)data;
    (void)len;
#endif

    return true;
}

static void sink_abort(struct sink_s *s)
{
#if !CONFIG_IDF_TARGET_LINUX
    if (s->open)
        esp_ota_abort(s->ota);
#endif

    s->open = false;
}

/* Close the partition and set it to boot. */
static bool sink_finish(struct sink_s *s)
{
#if !CONFIG_IDF_TARGET_LINUX
    s->open = false;

    esp_err_t err = esp_ota_end(s->ota);

    if (err == ESP_OK)
        err = esp_ota_set_boot_partition(s->partition);

    if (err != ESP_OK)
    {
        fail("finishing the update: %s", esp_err_to_name(err));
        return false;
    }

    return true;
#else
    s->open = false;
    fail("%s", "verified, but the simulator has no app partition");
    return false;
#endif
}

/* The head of the image: is it for this chip and this project? Not checked in
 * the simulator, which runs no ESP image of its own to compare with. */
static bool head_check(const uint8_t *head, size_t len)
{
#if !CONFIG_IDF_TARGET_LINUX
    enum ota_image_err_e err =
        ota_image_header_check(head, len, (uint16_t)CONFIG_IDF_FIRMWARE_CHIP_ID,
                               esp_app_get_description()->project_name);

    if (err != OTA_IMAGE_OK)
    {
        fail("%s", ota_image_err_text(err));
        return false;
    }
#else
    (void)head;
    (void)len;
#endif

    return true;
}

static void fetch_task(void *arg)
{
    (void)arg;

    struct sink_s       sink = {};
    struct ota_marker_s marker;
    char                chunk[OTA_CHUNK];
    uint8_t             digest[32];
    size_t              digest_len = 0;
    uint32_t            got = 0;
    uint32_t            total = fetch_req.size;
    bool                ok = false;
    bool                head_checked = false;
    psa_hash_operation_t hash = PSA_HASH_OPERATION_INIT;

    ota_marker_init(&marker, ota_target_marker, strlen(ota_target_marker));

    esp_http_client_config_t cfg = {};

    cfg.url = fetch_req.url;
    cfg.timeout_ms = OTA_HTTP_TIMEOUT_MS;
    cfg.buffer_size = OTA_CHUNK;

    esp_http_client_handle_t client = esp_http_client_init(&cfg);

    if (client == NULL)
    {
        fail("%s", "no memory for an HTTP client");
        goto out;
    }

    if (psa_crypto_init() != PSA_SUCCESS || psa_hash_setup(&hash, PSA_ALG_SHA_256) != PSA_SUCCESS)
    {
        fail("%s", "no SHA-256");
        goto out;
    }

    ESP_LOGI(TAG, "fetching %s", fetch_req.url);

    if (esp_http_client_open(client, 0) != ESP_OK)
    {
        fail("%s", "cannot connect to the image server");
        goto out;
    }

    {
        int64_t length = esp_http_client_fetch_headers(client);
        int     status = esp_http_client_get_status_code(client);

        if (status != 200)
        {
            char code[8];

            snprintf(code, sizeof(code), "%d", status);
            fail("image server answered HTTP %s", code);
            goto out;
        }

        if (length > 0)
        {
            if (total != 0 && (uint64_t)length != total)
            {
                fail("%s", "image size differs from the announcement");
                goto out;
            }

            total = (uint32_t)length;
        }
    }

    if (total == 0)
    {
        fail("%s", "image size unknown");
        goto out;
    }

    if (sink_begin(&sink, total) == false)
        goto out;

    /* The head is read into the chunk first and checked before a byte of it
     * reaches flash. */
    while (got < total)
    {
        size_t want = sizeof(chunk);
        size_t have = 0;

        if (head_checked == false)
            want = OTA_IMAGE_HEAD_LEN;

        if (want > total - got)
            want = total - got;

        while (have < want)
        {
            int n = esp_http_client_read(client, chunk + have, (int)(want - have));

            if (n < 0)
            {
                fail("%s", "connection lost");
                goto out;
            }

            if (n == 0)
            {
                if (esp_http_client_is_complete_data_received(client))
                    break;

                fail("%s", "download stalled");
                goto out;
            }

            have += (size_t)n;
        }

        if (have == 0)
            break;

        if (head_checked == false)
        {
            if (head_check((const uint8_t *)chunk, have) == false)
                goto out;

            head_checked = true;
        }

        psa_hash_update(&hash, (const uint8_t *)chunk, have);
        ota_marker_feed(&marker, (const uint8_t *)chunk, have);

        if (sink_write(&sink, chunk, have) == false)
            goto out;

        got += (uint32_t)have;
        fetch_percent = (int)((uint64_t)got * 100 / total);
    }

    if (got != total)
    {
        fail("%s", "image truncated");
        goto out;
    }

    if (psa_hash_finish(&hash, digest, sizeof(digest), &digest_len) != PSA_SUCCESS
        || digest_len != sizeof(digest) || memcmp(digest, fetch_req.sha256, sizeof(digest)) != 0)
    {
        fail("%s", "SHA-256 differs from the announcement");
        goto out;
    }

    if (ota_marker_found(&marker) == false)
    {
        fail("%s", "image is not for " TARGET_NAME);
        goto out;
    }

    ESP_LOGI(TAG, "%u bytes, SHA-256 and target verified", (unsigned)got);

    ok = sink_finish(&sink);

out:
    psa_hash_abort(&hash);
    sink_abort(&sink);

    if (client != NULL)
    {
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
    }

    ESP_LOGI(TAG, "stack high water: %u bytes", (unsigned)uxTaskGetStackHighWaterMark(NULL));

    if (ok)
    {
        fetch_percent = 100;
        fetch_state = OTA_FETCH_DONE;

        vTaskDelay(pdMS_TO_TICKS(OTA_RESTART_GRACE_MS));

        ESP_LOGW(TAG, "the loop did not restart the panel; restarting");
        port_restart();
    }

    vTaskDelete(NULL);
}

bool ota_fetch_start(const struct ota_fetch_req_s *req)
{
    if (fetch_state == OTA_FETCH_RUNNING || fetch_state == OTA_FETCH_DONE)
        return false;

    memcpy(&fetch_req, req, sizeof(fetch_req));
    fetch_percent = 0;
    fetch_err[0] = '\0';
    fetch_state = OTA_FETCH_RUNNING;

    /* The loop task's own priority: the download waits on the network and the
     * flash, and must not take the screen's share while it does. */
    if (xTaskCreate(fetch_task, "ota_fetch", OTA_TASK_STACK, NULL, tskIDLE_PRIORITY + 1, NULL)
        != pdPASS)
    {
        fetch_state = OTA_FETCH_IDLE;
        ESP_LOGE(TAG, "no memory for the task");
        return false;
    }

    return true;
}

enum ota_fetch_state_e ota_fetch_poll(int *percent, char *err, size_t err_size)
{
    enum ota_fetch_state_e state = fetch_state;

    if (percent != NULL)
        *percent = fetch_percent;

    if (state == OTA_FETCH_FAILED)
    {
        if (err != NULL && err_size > 0)
            snprintf(err, err_size, "%s", fetch_err);

        fetch_state = OTA_FETCH_IDLE;
    }

    return state;
}

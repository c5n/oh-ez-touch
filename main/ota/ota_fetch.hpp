/**
 * @file ota_fetch.hpp
 *
 * Install a firmware image from a URL: download it over HTTP into the
 * inactive app partition, check it, and boot it.
 *
 * The download runs on a task of its own, created for the purpose and gone
 * afterwards. Before the panel boots the image, it must have
 *
 * - the announced size and SHA-256,
 * - an image header for this chip and this project (ota_image_header_check()),
 * - this firmware's target marker (OTA_TARGET_MARKER(TARGET_NAME)),
 * - and pass esp_ota_end()'s own validation.
 *
 * The simulator downloads and checks the same way, and then reports that it
 * has nothing to install into.
 */
#ifndef OTA_FETCH_HPP
#define OTA_FETCH_HPP

#include <stddef.h>
#include <stdint.h>

/** What to install. */
struct ota_fetch_req_s
{
    char     url[192];
    uint8_t  sha256[32];
    uint32_t size; /**< 0: take the server's Content-Length */
};

enum ota_fetch_state_e
{
    OTA_FETCH_IDLE,      /**< nothing started, or a failure was taken */
    OTA_FETCH_RUNNING,   /**< downloading */
    OTA_FETCH_DONE,      /**< written and set to boot: restart now */
    OTA_FETCH_FAILED,    /**< see the error text */
};

/** The least stack and heap seen during the last download, in bytes. */
struct ota_fetch_stats_s
{
    uint32_t stack_free; /**< the task's stack never used */
    uint32_t heap_min;   /**< free heap */
    uint32_t block_min;  /**< largest free block; 0 where the port cannot say */
};

/**
 * Start an install. Returns at once.
 *
 * Refuses when the heap has less than the download needs, so that the
 * download cannot take the memory the screen and the network need.
 *
 * @param err why nothing was started, for the entity's release summary
 * @return false when one is running already, the heap is too small or there
 *   is no memory for the task; nothing was started then.
 */
bool ota_fetch_start(const struct ota_fetch_req_s *req, char *err, size_t err_size);

/** Whether a download runs, or its image waits for the restart. The web
 * upload refuses to start then: it would write the same partition. */
bool ota_fetch_busy(void);

/** The figures of the last download; valid once it ended. */
void ota_fetch_stats(struct ota_fetch_stats_s *out);

/**
 * Where the install is. A FAILED state is reported once and goes back to
 * IDLE, so the caller sees each failure exactly once.
 *
 * @param percent 0..100 of the image received; may be NULL
 * @param err     the failure, for FAILED; may be NULL
 */
enum ota_fetch_state_e ota_fetch_poll(int *percent, char *err, size_t err_size);

/** The marker this firmware carries, and searches an image for. */
extern const char ota_target_marker[];

#endif /* OTA_FETCH_HPP */

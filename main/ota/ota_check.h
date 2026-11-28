/**
 * @file ota_check.h
 *
 * The checks a downloaded firmware image must pass before the panel boots
 * it: is it an image for this chip and this project, and was it built for
 * this target.
 *
 * Pure -- libc only -- so that test/host reaches it. ota/ota_fetch.cpp feeds
 * it the bytes as they arrive.
 *
 * The target check is a marker string. Every firmware image contains exactly
 * one copy of OTA_TARGET_MARKER(TARGET_NAME), the needle the panel searches
 * the download for. An image for another board or for the other connector
 * contains a marker with another TARGET_NAME and does not match. So does an
 * image older than the marker: it is refused, and gets installed over
 * /update or a serial port instead.
 */
#ifndef OTA_CHECK_H
#define OTA_CHECK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** The marker for a target name. The delimiters make "ArduiTouch" not match
 * inside "ArduiTouch-HA". A literal: it lands in the image's rodata. */
#define OTA_TARGET_MARKER(target) "\x7fOHEZ-TARGET:" target "\x7f"

/** The longest needle ota_marker_init() accepts. */
#define OTA_MARKER_MAX 64

/** The bytes ota_image_header_check() needs: the image header, the first
 * segment header and the application description up to its project name. */
#define OTA_IMAGE_HEAD_LEN 112

/** A streaming search for one needle (Knuth-Morris-Pratt), so a marker split
 * over two reads is still found. */
struct ota_marker_s
{
    const char *needle;
    size_t      len;
    size_t      matched;
    bool        found;
    uint8_t     fail[OTA_MARKER_MAX];
};

/** @return false when the needle is empty or longer than OTA_MARKER_MAX. */
bool ota_marker_init(struct ota_marker_s *m, const char *needle, size_t len);

/** Search the next block of the stream. */
void ota_marker_feed(struct ota_marker_s *m, const uint8_t *data, size_t len);

/** Has the needle appeared anywhere in the stream so far? */
static inline bool ota_marker_found(const struct ota_marker_s *m)
{
    return m->found;
}

/** What ota_image_header_check() found wrong. */
enum ota_image_err_e
{
    OTA_IMAGE_OK = 0,
    OTA_IMAGE_SHORT,       /**< fewer than OTA_IMAGE_HEAD_LEN bytes */
    OTA_IMAGE_MAGIC,       /**< not an ESP application image */
    OTA_IMAGE_CHIP,        /**< built for another chip */
    OTA_IMAGE_DESC,        /**< no application description */
    OTA_IMAGE_PROJECT,     /**< another project's firmware */
};

/**
 * Check the head of an image: the image magic, the chip id, the
 * application description's magic word and its project name.
 *
 * @param head the first bytes of the image, at least OTA_IMAGE_HEAD_LEN
 * @param chip_id the running chip's esp_chip_id_t
 * @param project esp_app_get_description()->project_name of the running image
 */
enum ota_image_err_e ota_image_header_check(const uint8_t *head, size_t len,
                                            uint16_t chip_id, const char *project);

/** A short English text for an error, for the log and for Home Assistant. */
const char *ota_image_err_text(enum ota_image_err_e err);

#ifdef __cplusplus
}
#endif

#endif /* OTA_CHECK_H */

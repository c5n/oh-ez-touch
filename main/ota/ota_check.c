/**
 * @file ota_check.c
 *
 * See ota_check.h.
 */

#include "ota_check.h"

#include <string.h>

/* Offsets in an ESP application image (esp_app_format.h, esp_app_desc.h):
 * a 24 byte image header, an 8 byte segment header, then esp_app_desc_t.
 * Spelled out here rather than taken from the IDF headers, which do not
 * exist on the host the tests run on. */
#define IMG_MAGIC          0xE9
#define IMG_OFF_CHIP_ID    12
#define IMG_OFF_DESC       32
#define DESC_MAGIC_WORD    0xABCD5432u
#define DESC_OFF_PROJECT   48
#define DESC_PROJECT_LEN   32

bool ota_marker_init(struct ota_marker_s *m, const char *needle, size_t len)
{
    memset(m, 0, sizeof(*m));

    if (needle == NULL || len == 0 || len > OTA_MARKER_MAX)
        return false;

    m->needle = needle;
    m->len = len;

    /* fail[i]: the length of the longest proper prefix of needle[0..i] that
     * is also a suffix of it. */
    size_t k = 0;

    for (size_t i = 1; i < len; i++)
    {
        while (k > 0 && needle[i] != needle[k])
            k = m->fail[k - 1];

        if (needle[i] == needle[k])
            k++;

        m->fail[i] = (uint8_t)k;
    }

    return true;
}

void ota_marker_feed(struct ota_marker_s *m, const uint8_t *data, size_t len)
{
    if (m->needle == NULL || m->found)
        return;

    for (size_t i = 0; i < len; i++)
    {
        char c = (char)data[i];

        while (m->matched > 0 && c != m->needle[m->matched])
            m->matched = m->fail[m->matched - 1];

        if (c == m->needle[m->matched])
            m->matched++;

        if (m->matched == m->len)
        {
            m->found = true;
            return;
        }
    }
}

enum ota_image_err_e ota_image_header_check(const uint8_t *head, size_t len,
                                            uint16_t chip_id, const char *project)
{
    if (head == NULL || len < OTA_IMAGE_HEAD_LEN)
        return OTA_IMAGE_SHORT;

    if (head[0] != IMG_MAGIC)
        return OTA_IMAGE_MAGIC;

    uint16_t chip = (uint16_t)(head[IMG_OFF_CHIP_ID] | (head[IMG_OFF_CHIP_ID + 1] << 8));

    if (chip != chip_id)
        return OTA_IMAGE_CHIP;

    const uint8_t *d = head + IMG_OFF_DESC;
    uint32_t       magic = (uint32_t)d[0] | ((uint32_t)d[1] << 8) | ((uint32_t)d[2] << 16)
                     | ((uint32_t)d[3] << 24);

    if (magic != DESC_MAGIC_WORD)
        return OTA_IMAGE_DESC;

    if (project == NULL
        || strncmp((const char *)d + DESC_OFF_PROJECT, project, DESC_PROJECT_LEN) != 0)
        return OTA_IMAGE_PROJECT;

    return OTA_IMAGE_OK;
}

const char *ota_image_err_text(enum ota_image_err_e err)
{
    switch (err)
    {
    case OTA_IMAGE_OK:
        return "ok";
    case OTA_IMAGE_SHORT:
        return "image too short";
    case OTA_IMAGE_MAGIC:
        return "not a firmware image";
    case OTA_IMAGE_CHIP:
        return "image for another chip";
    case OTA_IMAGE_DESC:
        return "image has no application description";
    case OTA_IMAGE_PROJECT:
        return "image of another project";
    }

    return "unknown error";
}

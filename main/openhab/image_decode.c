/**
 * @file image_decode.c
 *
 * See image_decode.h. This file tells the formats apart and decodes the
 * baseline JPEG; the other two have files of their own.
 */

#include "image_decode.h"

#include <stdlib.h>
#include <string.h>

#include "image_in.h"
#include "tjpgd.h"

/* TJpgDec reads a JPEG from its first byte, and by the time the frame header
 * says "progressive" the tables in front of it have gone by -- on a socket,
 * for good. So the header is read here instead: the table segments are kept,
 * the application segments (an EXIF block can be 64 KB) are skipped, and at
 * the frame header the kept bytes go to whichever decoder the file needs.
 * For TJpgDec they are replayed in front of the rest of the stream. */
struct session_s
{
    struct image_in_s in;

    const uint8_t *replay;
    size_t replay_at;
    size_t replay_len;

    uint16_t *pixels;
    uint16_t width;  /* of the result */
    uint16_t height;
    uint16_t src_w;  /* of what TJpgDec hands over, descaled */
    uint16_t src_h;
};

/* TJpgDec reads a short count as the end of the stream -- "if (jd->infunc(jd,
 * seg, 4) != 4) return JDR_INP" -- and a socket hands over whatever the last
 * segment held. image_in_read() asks again until the request is filled or
 * the stream really has ended. */
static size_t in_func(JDEC *jd, uint8_t *buf, size_t len)
{
    struct session_s *s = (struct session_s *)jd->device;
    size_t done = s->replay_len - s->replay_at;

    if (done > len)
        done = len;

    if (buf != NULL)
        memcpy(buf, s->replay + s->replay_at, done);

    s->replay_at += done;

    if (done < len)
        done += image_in_read(&s->in, (buf != NULL) ? buf + done : NULL, len - done);

    return done;
}

/* One MCU, already descaled, as RGB565: keep the pixels of it that the
 * result shows.
 *
 * The rectangle is in descaled picture coordinates, and which pixel a result
 * pixel shows is decided on those rather than within the block -- so the
 * blocks need not line up with the reduction, and there are no seams. */
static int out_func(JDEC *jd, void *bitmap, JRECT *rect)
{
    struct session_s *s = (struct session_s *)jd->device;
    const uint16_t *src = (const uint16_t *)bitmap;
    unsigned int rw = rect->right - rect->left + 1u;

    for (uint32_t oy = image_first_out(rect->top, s->src_h, s->height); oy < s->height; ++oy)
    {
        uint32_t y = image_src_of(oy, s->src_h, s->height);

        if (y > rect->bottom)
            break;

        const uint16_t *row = src + (size_t)(y - rect->top) * rw;
        uint16_t *dst = s->pixels + (size_t)oy * s->width;

        for (uint32_t ox = image_first_out(rect->left, s->src_w, s->width); ox < s->width; ++ox)
        {
            uint32_t x = image_src_of(ox, s->src_w, s->width);

            if (x > rect->right)
                break;

            dst[ox] = row[x - rect->left];
        }
    }

    return 1;
}

void image_decode_fit(uint16_t width, uint16_t height, uint16_t max_w, uint16_t max_h,
                      uint16_t *out_w, uint16_t *out_h)
{
    uint32_t w = width, h = height;

    if (max_w == 0)
        max_w = 1;

    if (max_h == 0)
        max_h = 1;

    if (w == 0)
        w = 1;

    if (h == 0)
        h = 1;

    /* 32 bits are enough: the largest term below is a side times a side
     * plus half a side, 65535 * 65535 + 32767, which is below 2^32. */
    if (w > max_w || h > max_h)
    {
        /* Whichever side is further outside the box becomes the box's own,
         * and the other follows, rounded. It cannot round past the box: the
         * exact value is inside it. */
        if (w * max_h >= h * max_w)
        {
            h = (h * max_w + w / 2) / w;
            w = max_w;
        }
        else
        {
            w = (w * max_h + h / 2) / h;
            h = max_h;
        }

        if (w == 0)
            w = 1;

        if (h == 0)
            h = 1;
    }

    *out_w = (uint16_t)w;
    *out_h = (uint16_t)h;
}

uint8_t image_decode_jpeg_scale(uint16_t width, uint16_t height, uint16_t out_w, uint16_t out_h)
{
    uint8_t scale = 0;

    /* A descaled MCU skips most of the IDCT and averages the pixels it
     * drops, so as much of the reduction as possible is left to TJpgDec. */
    while (scale < 3 && (width >> (scale + 1)) >= out_w && (height >> (scale + 1)) >= out_h)
        ++scale;

    return scale;
}

static enum image_decode_e result_of(JRESULT rc)
{
    switch (rc)
    {
    case JDR_OK:
        return IMAGE_DECODE_OK;

    case JDR_MEM1:
    case JDR_MEM2:
        return IMAGE_DECODE_NO_MEMORY;

    case JDR_FMT2:
    case JDR_FMT3:
        return IMAGE_DECODE_UNSUPPORTED;

    case JDR_INP:
    case JDR_FMT1:
    default:
        return IMAGE_DECODE_BROKEN;
    }
}

/* The stream stands behind the frame header; `seg` holds everything TJpgDec
 * needs from in front of it. */
static enum image_decode_e jpeg_baseline(struct session_s *s, uint8_t **seg, size_t seg_len,
                                         uint16_t max_w, uint16_t max_h,
                                         struct image_decode_s *out)
{
    void *work = malloc(IMAGE_DECODE_WORK_SIZE);

    if (work == NULL)
        return IMAGE_DECODE_NO_MEMORY;

    JDEC jd;

    s->replay = *seg;
    s->replay_at = 0;
    s->replay_len = seg_len;

    JRESULT rc = jd_prepare(&jd, in_func, work, IMAGE_DECODE_WORK_SIZE, s);

    /* jd_prepare() returns at the start of the scan, which is behind the
     * frame header: the replay has been read, and its kilobyte is better
     * spent on the result. */
    free(*seg);
    *seg = NULL;
    s->replay_len = 0;
    s->replay_at = 0;

    if (rc != JDR_OK)
    {
        free(work);
        return result_of(rc);
    }

    out->source_width = jd.width;
    out->source_height = jd.height;

    image_decode_fit(jd.width, jd.height, max_w, max_h, &s->width, &s->height);

    uint8_t scale = image_decode_jpeg_scale(jd.width, jd.height, s->width, s->height);

    /* TJpgDec's descaled size: each MCU's width shifted down, and since an
     * MCU is 8 or 16 pixels that adds up to the whole width shifted down. */
    s->src_w = (uint16_t)(jd.width >> scale);
    s->src_h = (uint16_t)(jd.height >> scale);

    /* The second half is a JPEG of more than 32767 pixels a side into a box
     * that leaves it more than half of them: nothing a panel is ever asked
     * for, and beyond what the reduction's arithmetic is exact for. */
    if (s->src_w == 0 || s->src_h == 0 || s->src_w > IMAGE_REDUCE_SIDE_MAX ||
        s->src_h > IMAGE_REDUCE_SIDE_MAX)
    {
        free(work);
        return IMAGE_DECODE_UNSUPPORTED;
    }

    /* Asked for only now that the size is known, and before the decode is:
     * a picture that does not fit the heap fails in a millisecond, without
     * having read the whole stream first. */
    s->pixels = (uint16_t *)malloc((size_t)s->width * s->height * sizeof(uint16_t));

    if (s->pixels == NULL)
    {
        free(work);
        return IMAGE_DECODE_NO_MEMORY;
    }

    /* A stream cut short leaves the bottom of the picture undecoded; black is
     * what that should look like if the caller shows it anyway. */
    memset(s->pixels, 0, (size_t)s->width * s->height * sizeof(uint16_t));

    rc = jd_decomp(&jd, out_func, scale);

    free(work);

    if (rc != JDR_OK)
    {
        free(s->pixels);
        return result_of(rc);
    }

    out->pixels = s->pixels;
    out->width = s->width;
    out->height = s->height;

    return IMAGE_DECODE_OK;
}

static enum image_decode_e jpeg(struct session_s *s, uint16_t max_w, uint16_t max_h,
                                struct image_decode_s *out)
{
    uint8_t *seg = (uint8_t *)malloc(IMAGE_DECODE_SEGMENT_SIZE);

    if (seg == NULL)
        return IMAGE_DECODE_NO_MEMORY;

    size_t len = 0;
    enum image_decode_e rc = IMAGE_DECODE_BROKEN;

    seg[len++] = 0xFF;
    seg[len++] = 0xD8;

    for (;;)
    {
        int c = image_in_byte(&s->in);

        if (c != 0xFF)
            break;

        /* Any number of 0xFF may fill the space in front of a marker. */
        do
            c = image_in_byte(&s->in);
        while (c == 0xFF);

        if (c < 0)
            break;

        int hi = image_in_byte(&s->in);
        int lo = image_in_byte(&s->in);

        if (lo < 0)
            break;

        size_t body = ((size_t)hi << 8) | (size_t)lo;

        if (body < 2)
            break;

        body -= 2;

        /* The scan, or the end of the picture, with no frame in front. */
        if (c == 0xDA || c == 0xD9)
            break;

        bool frame = (c >= 0xC0 && c <= 0xCF && c != 0xC4 && c != 0xC8 && c != 0xCC);
        bool table = (c == 0xDB || c == 0xC4 || c == 0xDD);

        if (frame == false && table == false)
        {
            if (image_in_read(&s->in, NULL, body) != body)
                break;

            continue;
        }

        if (len + 4 + body > IMAGE_DECODE_SEGMENT_SIZE)
        {
            rc = IMAGE_DECODE_UNSUPPORTED;
            break;
        }

        seg[len++] = 0xFF;
        seg[len++] = (uint8_t)c;
        seg[len++] = (uint8_t)hi;
        seg[len++] = (uint8_t)lo;

        if (image_in_read(&s->in, seg + len, body) != body)
            break;

        len += body;

        if (frame == false)
            continue;

        if (c == 0xC0)
        {
            out->format = IMAGE_FORMAT_JPEG;
            rc = jpeg_baseline(s, &seg, len, max_w, max_h, out);
        }
        else if (c == 0xC2)
        {
            out->format = IMAGE_FORMAT_JPEG_PROGRESSIVE;
            rc = image_jpeg_progressive(&s->in, seg, len, IMAGE_DECODE_SEGMENT_SIZE, max_w, max_h,
                                        out);
        }
        else
        {
            /* Extended sequential, lossless, arithmetic coding. */
            out->format = IMAGE_FORMAT_JPEG;
            rc = IMAGE_DECODE_UNSUPPORTED;
        }

        break;
    }

    free(seg);

    return rc;
}

enum image_decode_e image_decode(image_decode_read_fn read, void *ctx,
                                 uint16_t max_w, uint16_t max_h,
                                 struct image_decode_s *out)
{
    struct session_s s;
    enum image_decode_e rc = IMAGE_DECODE_BROKEN;

    memset(out, 0, sizeof(*out));
    memset(&s, 0, sizeof(s));
    image_in_init(&s.in, read, ctx);

    if (max_w == 0)
        max_w = 1;

    if (max_h == 0)
        max_h = 1;

    int b0 = image_in_byte(&s.in);
    int b1 = image_in_byte(&s.in);

    if (b0 == 0xFF && b1 == 0xD8)
    {
        out->format = IMAGE_FORMAT_JPEG;
        rc = jpeg(&s, max_w, max_h, out);
    }
    else if (b0 == 0x89 && b1 == 'P')
    {
        out->format = IMAGE_FORMAT_PNG;
        rc = image_png(&s.in, max_w, max_h, out);
    }

    if (rc != IMAGE_DECODE_OK)
    {
        /* Whatever a decoder had got as far as filling in. */
        out->pixels = NULL;
        out->width = 0;
        out->height = 0;
    }

    return rc;
}

const char *image_decode_name(enum image_decode_e rc)
{
    switch (rc)
    {
    case IMAGE_DECODE_OK:          return "ok";
    case IMAGE_DECODE_UNSUPPORTED: return "a kind of file the panel cannot show";
    case IMAGE_DECODE_NO_MEMORY:   return "out of memory";
    case IMAGE_DECODE_BROKEN:
    default:                       return "neither JPEG nor PNG, or cut short";
    }
}

const char *image_format_name(uint8_t format)
{
    switch (format)
    {
    case IMAGE_FORMAT_JPEG:             return "JPEG";
    case IMAGE_FORMAT_JPEG_PROGRESSIVE: return "progressive JPEG";
    case IMAGE_FORMAT_PNG:              return "PNG";
    default:                            return "picture";
    }
}

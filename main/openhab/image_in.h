/**
 * @file image_in.h
 *
 * What the picture decoders share and nobody else sees: the stream as bytes,
 * and where a source pixel lands in a smaller picture.
 *
 * The caller's read function is a socket: it hands over whatever arrived and
 * costs a function call into the HTTP client each time. The parsers here want
 * single bytes -- a marker, a length, the next bits of a Huffman code -- so a
 * small buffer sits in between.
 */
#ifndef IMAGE_IN_H
#define IMAGE_IN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "image_decode.h"

#ifdef __cplusplus
extern "C" {
#endif

#define IMAGE_IN_BUF 128

struct image_in_s
{
    image_decode_read_fn read;
    void *ctx;
    uint16_t at;
    uint16_t len;
    bool end;
    uint8_t buf[IMAGE_IN_BUF];
};

static inline void image_in_init(struct image_in_s *in, image_decode_read_fn read, void *ctx)
{
    in->read = read;
    in->ctx = ctx;
    in->at = 0;
    in->len = 0;
    in->end = false;
}

/** The next byte, or -1 once the stream has ended. */
static inline int image_in_byte(struct image_in_s *in)
{
    if (in->at >= in->len)
    {
        if (in->end)
            return -1;

        size_t n = in->read(in->ctx, in->buf, sizeof(in->buf));

        if (n == 0)
        {
            in->end = true;
            return -1;
        }

        in->at = 0;
        in->len = (uint16_t)n;
    }

    return in->buf[in->at++];
}

/** `len` bytes into `dst`, or to nowhere if it is NULL: first what is
 *  buffered, then straight from the stream. Short only at its end. */
static inline size_t image_in_read(struct image_in_s *in, uint8_t *dst, size_t len)
{
    size_t done = (size_t)(in->len - in->at);

    if (done > len)
        done = len;

    if (dst != NULL)
        memcpy(dst, in->buf + in->at, done);

    in->at = (uint16_t)(in->at + done);

    while (done < len && in->end == false)
    {
        size_t n = in->read(in->ctx, (dst != NULL) ? dst + done : NULL, len - done);

        if (n == 0)
            in->end = true;

        done += n;
    }

    return done;
}

/* The longest side the two functions below are exact for. They work in 32
 * bits, because a 64 bit division per pixel is a library call on the ESP32:
 * with `o` < `out_len` <= `src_len` <= this, (2o + 1) * src_len and
 * 2 * out_len * src_pos stay below 2^31. A decoder refuses a picture whose
 * side, as it reduces it here, is longer. */
#define IMAGE_REDUCE_SIDE_MAX 32767u

/**
 * Nearest-neighbour reduction of `src_len` pixels to `out_len` (which is not
 * larger): output pixel `o` shows the source pixel under its centre.
 */
static inline uint32_t image_src_of(uint32_t o, uint32_t src_len, uint32_t out_len)
{
    return ((2u * o + 1u) * src_len) / (2u * out_len);
}

/** The first output pixel whose source pixel is `src_pos` or beyond. The
 *  decoders get the picture in blocks and ask this for each block's edge. */
static inline uint32_t image_first_out(uint32_t src_pos, uint32_t src_len, uint32_t out_len)
{
    uint32_t want = 2u * out_len * src_pos;

    if (want <= src_len)
        return 0;

    return (want - src_len + 2u * src_len - 1u) / (2u * src_len);
}

static inline uint16_t image_rgb565(unsigned r, unsigned g, unsigned b)
{
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

/**
 * A progressive JPEG, from its first DC scans. `seg` holds what the caller
 * has read so far -- the start-of-image marker and every table and frame
 * segment up to and including the SOF2 -- and is reused as the segment buffer
 * from there on. See image_jpeg_prog.c.
 */
enum image_decode_e image_jpeg_progressive(struct image_in_s *in, uint8_t *seg, size_t seg_len,
                                           size_t seg_size, uint16_t max_w, uint16_t max_h,
                                           struct image_decode_s *out);

/** A PNG whose first two signature bytes have been read. See image_png.c. */
enum image_decode_e image_png(struct image_in_s *in, uint16_t max_w, uint16_t max_h,
                              struct image_decode_s *out);

#ifdef __cplusplus
}
#endif

#endif /* IMAGE_IN_H */

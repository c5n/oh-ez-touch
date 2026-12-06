/**
 * @file image_decode.h
 *
 * A camera snapshot, decoded as it arrives and shrunk while it is decoded.
 *
 * The panel has no PSRAM. A doorbell's snapshot is 640x480 to 1920x1080 and
 * 50-200 KB of JPEG; even the screen's own 320x240 at RGB565 is 150 KB, more
 * than the heap has in one piece. So neither the file nor the full-size
 * picture is ever held. The one allocation that grows with the picture is the
 * result, and that is sized by the caller's box, not by the camera.
 *
 * Three kinds of file, told apart by their first bytes:
 *
 * - A baseline JPEG. TJpgDec pulls the stream through a 512 byte buffer,
 *   decodes one MCU at a time into a few kilobytes of work area and descales
 *   by 1/2, 1/4 or 1/8 on the way; the rest of the reduction, by any factor,
 *   is the nearest pixel picked as each block is written.
 * - A progressive JPEG. Its coefficients come spread over several scans, and
 *   holding them is a megabyte for a VGA picture. The first scans carry the
 *   DC coefficient of every block, which is the picture at an eighth of its
 *   size: that is what is shown, and nothing after those scans is read. See
 *   image_jpeg_prog.c.
 * - A PNG, not interlaced. Inflate needs its window -- up to 32 KB, taken in
 *   1 KB pieces and only as far as the file reaches back -- and one row of
 *   the picture. See image_png.c.
 *
 * Pure -- TJpgDec and libc -- so the host tests can reach it.
 */
#ifndef IMAGE_DECODE_H
#define IMAGE_DECODE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* TJpgDec's own figure is 3100 bytes "for most JPEG images" plus 320 for
 * JD_FASTDECODE 1; this is that with room for a file with unusual tables. */
#define IMAGE_DECODE_WORK_SIZE 3600

/* A JPEG's tables up to its frame header are kept until that header says
 * which decoder gets them: two quantisation tables are 138 bytes, and a file
 * that sends its four Huffman tables first adds 420. */
#define IMAGE_DECODE_SEGMENT_SIZE 1024

/* The inflate window of a PNG comes in pieces of this size. */
#define IMAGE_DECODE_PNG_SEGMENT_SIZE 1024

/* A PNG wider or higher than this is refused: its row alone would be 16 KB
 * and more. */
#define IMAGE_DECODE_PNG_MAX_SIDE 4096

enum image_decode_e
{
    IMAGE_DECODE_OK = 0,
    IMAGE_DECODE_BROKEN,      /* neither JPEG nor PNG, or one cut short */
    IMAGE_DECODE_UNSUPPORTED, /* a format inside those not handled here */
    IMAGE_DECODE_NO_MEMORY,   /* the work area or the result            */
};

enum image_format_e
{
    IMAGE_FORMAT_NONE = 0,
    IMAGE_FORMAT_JPEG,
    IMAGE_FORMAT_JPEG_PROGRESSIVE,
    IMAGE_FORMAT_PNG,
};

/**
 * Where the bytes come from.
 *
 * @param buf where to put them, or NULL to skip `len` bytes.
 * @return how many were read or skipped; less than `len` only at the end of
 *   the stream or on an error, which the decoders treat alike.
 */
typedef size_t (*image_decode_read_fn)(void *ctx, uint8_t *buf, size_t len);

struct image_decode_s
{
    uint16_t *pixels; /* RGB565, width * height, malloc()ed; free() it */
    uint16_t  width;
    uint16_t  height;
    uint16_t  source_width;
    uint16_t  source_height;
    uint8_t   format; /* enum image_format_e, also set when the decode failed */
};

/**
 * The size a `width` x `height` picture has once it is inside `max_w` x
 * `max_h`: the largest that fits with the aspect ratio kept, so one side is
 * the box's own unless the picture is smaller than the box. Never enlarges.
 */
void image_decode_fit(uint16_t width, uint16_t height, uint16_t max_w, uint16_t max_h,
                      uint16_t *out_w, uint16_t *out_h);

/**
 * TJpgDec's descale (0..3, a factor of 1 << scale) for a picture that ends
 * up `out_w` x `out_h`: the largest that leaves at least that many pixels to
 * pick from. Exposed for the tests.
 */
uint8_t image_decode_jpeg_scale(uint16_t width, uint16_t height, uint16_t out_w, uint16_t out_h);

/**
 * Decode one picture to at most `max_w` x `max_h`, keeping its aspect ratio.
 *
 * Reads only as far as it needs; the caller drains or drops the rest of the
 * stream. On anything but IMAGE_DECODE_OK, `out->pixels` is NULL and nothing
 * is left allocated.
 */
enum image_decode_e image_decode(image_decode_read_fn read, void *ctx,
                                 uint16_t max_w, uint16_t max_h,
                                 struct image_decode_s *out);

/** A result as a few words for the log. */
const char *image_decode_name(enum image_decode_e rc);

/** "JPEG", "progressive JPEG", "PNG", or "picture" for none of them. */
const char *image_format_name(uint8_t format);

#ifdef __cplusplus
}
#endif

#endif /* IMAGE_DECODE_H */

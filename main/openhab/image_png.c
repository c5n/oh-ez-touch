/**
 * @file image_png.c
 *
 * A PNG picture, decoded while it arrives.
 *
 * main/icons/icon_png.c decodes the server's icons, which are a few
 * kilobytes and already in memory. A picture is neither: it comes off a
 * socket and its inflated rows are 900 KB for 640x480. So this one is a
 * stream from end to end -- chunk by chunk in, row by row out -- and what it
 * holds is what the formats force it to:
 *
 * - The inflate window. Deflate may copy from up to 32 KB back, so the last
 *   32 KB of output have to be kept. They are kept in a ring of 1 KB
 *   segments, each allocated when the output first reaches it: a file that
 *   declares a smaller window, or a picture smaller than the window, takes
 *   only what it needs, and none of it has to be in one piece. A VGA
 *   snapshot still takes all 32 -- which is more than some panels have, and
 *   then the picture is IMAGE_DECODE_NO_MEMORY rather than shown.
 * - One row of the picture, because PNG's filters predict each byte from the
 *   row above. The row is unfiltered in place.
 * - A row of sums as wide as the result. The picture is reduced by
 *   averaging each result pixel's rectangle of source pixels, which costs
 *   twelve bytes a result pixel and is the difference between a line drawing
 *   and its remains.
 *
 * There is no alpha in the result, so a transparent pixel is shown as it
 * would look on black.
 *
 * Not interlaced PNGs: their rows come in seven passes, and nothing short of
 * the whole picture can put them together.
 *
 * The inflate follows the structure of Mark Adler's puff.c from the zlib
 * distribution (zlib licence), as icon_png.c does: canonical Huffman codes
 * decoded a bit at a time from a count and a symbol table.
 */

#include <stdlib.h>
#include <string.h>

#include "image_in.h"

#define SEGMENT      IMAGE_DECODE_PNG_SEGMENT_SIZE
#define MAX_WINDOW   32768u
#define MAX_SEGMENTS (MAX_WINDOW / SEGMENT)

#define MAX_BITS   15
#define MAX_LCODES 286
#define MAX_DCODES 30
#define FIX_LCODES 288

struct huffman_s
{
    short *count;
    short *symbol;
};

/* About 1.7 KB, allocated: the client task's stack has TJpgDec's needs to
 * cover already. */
struct png_s
{
    struct image_in_s *in;

    /* The image data chunks, read as one stream. */
    uint32_t chunk_left;
    bool     in_data;

    uint32_t bitbuf;
    unsigned bitcnt;

    /* The window. */
    uint8_t *seg[MAX_SEGMENTS];
    uint32_t window;  /* its size, a multiple of SEGMENT */
    uint32_t out;     /* bytes inflated so far */

    /* The picture. */
    uint32_t width;
    uint32_t height;
    uint8_t  depth;
    uint8_t  type;
    uint8_t  channels;
    uint8_t  bpp;       /* bytes from a byte to the one it is predicted from */
    uint32_t row_bytes; /* without the filter byte */

    uint8_t *row;
    uint8_t  above_left[8];
    uint8_t  filter;
    uint32_t row_at; /* 0 is the filter byte */
    uint32_t y;

    uint8_t *palette; /* 256 * 3, as it looks on black */

    /* The result. */
    uint16_t *pixels;
    uint32_t *sum;
    uint16_t  out_w;
    uint16_t  out_h;
    uint32_t  rows_in_sum;
    bool      done;

    enum image_decode_e error;

    short lencnt[MAX_BITS + 1];
    short lensym[FIX_LCODES];
    short distcnt[MAX_BITS + 1];
    short distsym[MAX_DCODES];
    short lengths[FIX_LCODES + MAX_DCODES];
};

static void fail(struct png_s *s, enum image_decode_e error)
{
    if (s->error == IMAGE_DECODE_OK)
        s->error = error;
}

static bool running(const struct png_s *s)
{
    return s->error == IMAGE_DECODE_OK && s->done == false;
}

static uint32_t be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

/* ------------------------------------------------------------------ */
/* The result                                                         */
/* ------------------------------------------------------------------ */

/* Pixel `x` of the unfiltered row, as it looks on black. */
static void pixel(const struct png_s *s, uint32_t x, unsigned rgb[3])
{
    const uint8_t *row = s->row;
    unsigned alpha = 255;

    if (s->depth < 8)
    {
        /* Grey or palette, several pixels to the byte, the first one in the
         * high bits. */
        uint32_t bit = x * s->depth;
        unsigned max = (1u << s->depth) - 1u;
        unsigned v = (row[bit >> 3] >> (8u - s->depth - (bit & 7u))) & max;

        if (s->type == 3)
        {
            rgb[0] = s->palette[v * 3];
            rgb[1] = s->palette[v * 3 + 1];
            rgb[2] = s->palette[v * 3 + 2];
            return;
        }

        rgb[0] = rgb[1] = rgb[2] = v * 255u / max;
        return;
    }

    /* Eight or sixteen bits a sample; of sixteen, the high byte. */
    unsigned step = s->depth / 8u;
    const uint8_t *p = row + (size_t)x * s->channels * step;

    switch (s->type)
    {
    case 0:
        rgb[0] = rgb[1] = rgb[2] = p[0];
        break;

    case 4:
        rgb[0] = rgb[1] = rgb[2] = p[0];
        alpha = p[step];
        break;

    case 3:
        rgb[0] = s->palette[p[0] * 3];
        rgb[1] = s->palette[p[0] * 3 + 1];
        rgb[2] = s->palette[p[0] * 3 + 2];
        break;

    case 6:
        alpha = p[3 * step];
        /* fall through */
    default:
        rgb[0] = p[0];
        rgb[1] = p[step];
        rgb[2] = p[2 * step];
        break;
    }

    if (alpha != 255)
    {
        rgb[0] = rgb[0] * alpha / 255u;
        rgb[1] = rgb[1] * alpha / 255u;
        rgb[2] = rgb[2] * alpha / 255u;
    }
}

/* The first source position that belongs to result position `o`, when `src`
 * positions are divided evenly among `out`. */
static uint32_t box_start(uint32_t o, uint32_t src, uint32_t out)
{
    return (uint32_t)(((uint64_t)o * src + out - 1u) / out);
}

/* A row of the picture is complete: add it to the sums, and if it was the
 * last one of a result row, write that. */
static void row_done(struct png_s *s)
{
    uint32_t oy = (uint32_t)((uint64_t)s->y * s->out_h / s->height);
    uint32_t x = 0;

    for (uint32_t ox = 0; ox < s->out_w; ++ox)
    {
        uint32_t end = box_start(ox + 1, s->width, s->out_w);
        uint32_t *sum = s->sum + (size_t)ox * 3;

        for (; x < end; ++x)
        {
            unsigned rgb[3];

            pixel(s, x, rgb);
            sum[0] += rgb[0];
            sum[1] += rgb[1];
            sum[2] += rgb[2];
        }
    }

    ++s->rows_in_sum;
    ++s->y;

    if (s->y < s->height && (uint32_t)((uint64_t)s->y * s->out_h / s->height) == oy)
        return;

    uint16_t *dst = s->pixels + (size_t)oy * s->out_w;

    for (uint32_t ox = 0; ox < s->out_w; ++ox)
    {
        uint32_t n = (box_start(ox + 1, s->width, s->out_w) - box_start(ox, s->width, s->out_w))
                     * s->rows_in_sum;
        uint32_t *sum = s->sum + (size_t)ox * 3;

        if (n == 0)
            n = 1;

        dst[ox] = image_rgb565((sum[0] + n / 2) / n, (sum[1] + n / 2) / n, (sum[2] + n / 2) / n);
        sum[0] = sum[1] = sum[2] = 0;
    }

    s->rows_in_sum = 0;

    if (s->y >= s->height)
        s->done = true;
}

/* One inflated byte: a row's filter type, or a byte of the row, which is
 * unfiltered into the place of the byte above it. */
static void scanline_byte(struct png_s *s, uint8_t value)
{
    if (s->row_at == 0)
    {
        if (value > 4)
        {
            fail(s, IMAGE_DECODE_BROKEN);
            return;
        }

        s->filter = value;
        s->row_at = 1;
        memset(s->above_left, 0, sizeof(s->above_left));
        return;
    }

    uint32_t i = s->row_at - 1;
    unsigned slot = i % s->bpp;
    unsigned a = (i >= s->bpp) ? s->row[i - s->bpp] : 0; /* left        */
    unsigned b = s->row[i];                              /* above       */
    unsigned c = s->above_left[slot];                    /* above, left */

    s->above_left[slot] = (uint8_t)b;

    switch (s->filter)
    {
    case 1:
        value = (uint8_t)(value + a);
        break;

    case 2:
        value = (uint8_t)(value + b);
        break;

    case 3:
        value = (uint8_t)(value + ((a + b) >> 1));
        break;

    case 4:
    {
        int p = (int)a + (int)b - (int)c;
        int pa = abs(p - (int)a);
        int pb = abs(p - (int)b);
        int pc = abs(p - (int)c);

        value = (uint8_t)(value + ((pa <= pb && pa <= pc) ? a : (pb <= pc) ? b : c));
        break;
    }

    default:
        break;
    }

    s->row[i] = value;

    if (++s->row_at > s->row_bytes)
    {
        s->row_at = 0;
        row_done(s);
    }
}

/* ------------------------------------------------------------------ */
/* Inflate                                                            */
/* ------------------------------------------------------------------ */

/* The next byte of image data. The IDAT chunks follow one another with only
 * a checksum and a header in between; the first chunk that is not one ends
 * the data. */
static uint8_t next_byte(struct png_s *s)
{
    while (s->chunk_left == 0)
    {
        uint8_t head[12];

        /* The checksum of the chunk that ended, and the next chunk's
         * length and type. */
        if (s->error != IMAGE_DECODE_OK || image_in_read(s->in, head, 12) != 12
            || memcmp(head + 8, "IDAT", 4) != 0)
        {
            fail(s, IMAGE_DECODE_BROKEN);
            return 0;
        }

        s->chunk_left = be32(head + 4);
    }

    int c = image_in_byte(s->in);

    if (c < 0)
    {
        fail(s, IMAGE_DECODE_BROKEN);
        return 0;
    }

    s->chunk_left--;

    return (uint8_t)c;
}

static unsigned bits(struct png_s *s, unsigned need)
{
    uint32_t value = s->bitbuf;

    while (s->bitcnt < need)
    {
        value |= (uint32_t)next_byte(s) << s->bitcnt;
        s->bitcnt += 8;
    }

    s->bitbuf = value >> need;
    s->bitcnt -= need;

    return value & ((1u << need) - 1);
}

static void put(struct png_s *s, uint8_t value)
{
    uint32_t at = s->out % s->window;
    uint32_t index = at / SEGMENT;

    if (s->seg[index] == NULL)
    {
        s->seg[index] = (uint8_t *)malloc(SEGMENT);

        if (s->seg[index] == NULL)
        {
            fail(s, IMAGE_DECODE_NO_MEMORY);
            return;
        }
    }

    s->seg[index][at % SEGMENT] = value;
    s->out++;

    scanline_byte(s, value);
}

static int decode(struct png_s *s, const struct huffman_s *h)
{
    int code = 0, first = 0, index = 0;

    for (int len = 1; len <= MAX_BITS; len++)
    {
        code |= (int)bits(s, 1);

        int count = h->count[len];

        if (code - count < first)
            return h->symbol[index + (code - first)];

        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }

    fail(s, IMAGE_DECODE_BROKEN);

    return -1;
}

/* False for an over-subscribed set of lengths. An incomplete one is accepted
 * and fails in decode() if a missing code turns up. */
static bool construct(struct huffman_s *h, const short *length, int n)
{
    short offs[MAX_BITS + 1];

    memset(h->count, 0, sizeof(short) * (MAX_BITS + 1));

    for (int symbol = 0; symbol < n; symbol++)
        h->count[length[symbol]]++;

    int left = 1;

    for (int len = 1; len <= MAX_BITS; len++)
    {
        left <<= 1;
        left -= h->count[len];

        if (left < 0)
            return false;
    }

    offs[1] = 0;

    for (int len = 1; len < MAX_BITS; len++)
        offs[len + 1] = (short)(offs[len] + h->count[len]);

    for (int symbol = 0; symbol < n; symbol++)
    {
        if (length[symbol] != 0)
            h->symbol[offs[length[symbol]]++] = (short)symbol;
    }

    return true;
}

static void codes(struct png_s *s, const struct huffman_s *lencode,
                  const struct huffman_s *distcode)
{
    static const short lbase[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,
                                    15, 17, 19, 23, 27, 31, 35, 43, 51,  59,
                                    67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const short lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                   2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const short dbase[30] = {1,    2,    3,    4,    5,    7,     9,     13,
                                    17,   25,   33,   49,   65,   97,    129,   193,
                                    257,  385,  513,  769,  1025, 1537,  2049,  3073,
                                    4097, 6145, 8193, 12289, 16385, 24577};
    static const short dext[30] = {0, 0, 0, 0, 1, 1, 2,  2,  3,  3,  4,  4,  5,  5,  6,
                                   6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

    while (running(s))
    {
        int symbol = decode(s, lencode);

        if (symbol < 0)
            return;

        if (symbol < 256)
        {
            put(s, (uint8_t)symbol);
            continue;
        }

        if (symbol == 256)
            return;

        symbol -= 257;

        if (symbol >= 29)
        {
            fail(s, IMAGE_DECODE_BROKEN);
            return;
        }

        uint32_t len = (uint32_t)lbase[symbol] + bits(s, (unsigned)lext[symbol]);

        symbol = decode(s, distcode);

        if (symbol < 0 || symbol >= 30)
        {
            fail(s, IMAGE_DECODE_BROKEN);
            return;
        }

        uint32_t dist = (uint32_t)dbase[symbol] + bits(s, (unsigned)dext[symbol]);

        /* Further back than there is output, or than the window the file
         * declared and the ring therefore holds. */
        if (dist > s->out || dist > s->window)
        {
            fail(s, IMAGE_DECODE_BROKEN);
            return;
        }

        while (len-- > 0 && running(s))
        {
            uint32_t from = (s->out - dist) % s->window;

            put(s, s->seg[from / SEGMENT][from % SEGMENT]);
        }
    }
}

static void stored(struct png_s *s)
{
    s->bitbuf = 0;
    s->bitcnt = 0;

    unsigned len = next_byte(s);
    len |= (unsigned)next_byte(s) << 8;

    unsigned nlen = next_byte(s);
    nlen |= (unsigned)next_byte(s) << 8;

    if (len != (~nlen & 0xffff))
    {
        fail(s, IMAGE_DECODE_BROKEN);
        return;
    }

    while (len-- > 0 && running(s))
        put(s, next_byte(s));
}

static void fixed(struct png_s *s)
{
    struct huffman_s lencode = {s->lencnt, s->lensym};
    struct huffman_s distcode = {s->distcnt, s->distsym};
    int symbol;

    for (symbol = 0; symbol < 144; symbol++)
        s->lengths[symbol] = 8;

    for (; symbol < 256; symbol++)
        s->lengths[symbol] = 9;

    for (; symbol < 280; symbol++)
        s->lengths[symbol] = 7;

    for (; symbol < FIX_LCODES; symbol++)
        s->lengths[symbol] = 8;

    construct(&lencode, s->lengths, FIX_LCODES);

    for (symbol = 0; symbol < MAX_DCODES; symbol++)
        s->lengths[symbol] = 5;

    construct(&distcode, s->lengths, MAX_DCODES);

    codes(s, &lencode, &distcode);
}

static void dynamic(struct png_s *s)
{
    static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                    11, 4, 12, 3, 13, 2, 14, 1, 15};
    struct huffman_s lencode = {s->lencnt, s->lensym};
    struct huffman_s distcode = {s->distcnt, s->distsym};

    int nlen = (int)bits(s, 5) + 257;
    int ndist = (int)bits(s, 5) + 1;
    int ncode = (int)bits(s, 4) + 4;
    int index;

    if (nlen > MAX_LCODES || ndist > MAX_DCODES)
    {
        fail(s, IMAGE_DECODE_BROKEN);
        return;
    }

    for (index = 0; index < ncode; index++)
        s->lengths[order[index]] = (short)bits(s, 3);

    for (; index < 19; index++)
        s->lengths[order[index]] = 0;

    /* The code lengths are themselves coded; that code has to be complete. */
    if (construct(&lencode, s->lengths, 19) == false)
    {
        fail(s, IMAGE_DECODE_BROKEN);
        return;
    }

    index = 0;

    while (index < nlen + ndist && s->error == IMAGE_DECODE_OK)
    {
        int symbol = decode(s, &lencode);

        if (symbol < 0)
            return;

        if (symbol < 16)
        {
            s->lengths[index++] = (short)symbol;
            continue;
        }

        int len = 0;
        int repeat;

        if (symbol == 16)
        {
            if (index == 0)
            {
                fail(s, IMAGE_DECODE_BROKEN);
                return;
            }

            len = s->lengths[index - 1];
            repeat = 3 + (int)bits(s, 2);
        }
        else if (symbol == 17)
        {
            repeat = 3 + (int)bits(s, 3);
        }
        else
        {
            repeat = 11 + (int)bits(s, 7);
        }

        if (index + repeat > nlen + ndist)
        {
            fail(s, IMAGE_DECODE_BROKEN);
            return;
        }

        while (repeat-- > 0)
            s->lengths[index++] = (short)len;
    }

    if (s->error != IMAGE_DECODE_OK)
        return;

    /* Without an end-of-block code the block could never end. */
    if (s->lengths[256] == 0 || construct(&lencode, s->lengths, nlen) == false
        || construct(&distcode, s->lengths + nlen, ndist) == false)
    {
        fail(s, IMAGE_DECODE_BROKEN);
        return;
    }

    codes(s, &lencode, &distcode);
}

/* The stream stands at the first byte of the first IDAT chunk's data. */
static void inflate_rows(struct png_s *s)
{
    unsigned cmf = next_byte(s);
    unsigned flg = next_byte(s);

    /* Deflate, a window of at most 32 KB, no preset dictionary. */
    if ((cmf & 15u) != 8 || (cmf >> 4) > 7 || ((cmf << 8) | flg) % 31u != 0 || (flg & 0x20u) != 0)
    {
        fail(s, IMAGE_DECODE_BROKEN);
        return;
    }

    /* No larger than the file says it reaches back, and no larger than all
     * there is to inflate. */
    uint64_t total = (uint64_t)(s->row_bytes + 1u) * s->height;
    uint32_t window = 1u << ((cmf >> 4) + 8);

    if (window > total)
        window = (uint32_t)total;

    s->window = (window + SEGMENT - 1u) / SEGMENT * SEGMENT;

    while (running(s))
    {
        unsigned last = bits(s, 1);
        unsigned type = bits(s, 2);

        if (type == 0)
            stored(s);
        else if (type == 1)
            fixed(s);
        else if (type == 2)
            dynamic(s);
        else
            fail(s, IMAGE_DECODE_BROKEN);

        if (last)
            break;
    }

    /* The data ended and the picture has not. */
    if (s->error == IMAGE_DECODE_OK && s->done == false)
        fail(s, IMAGE_DECODE_BROKEN);
}

/* ------------------------------------------------------------------ */
/* Chunks                                                             */
/* ------------------------------------------------------------------ */

static void header(struct png_s *s, const uint8_t *b, uint16_t max_w, uint16_t max_h)
{
    static const uint8_t channels[7] = {1, 0, 3, 1, 2, 0, 4};

    s->width = be32(b);
    s->height = be32(b + 4);
    s->depth = b[8];
    s->type = b[9];

    if (s->width == 0 || s->height == 0 || s->type > 6 || channels[s->type] == 0 || b[10] != 0
        || b[11] != 0 || b[12] > 1)
    {
        fail(s, IMAGE_DECODE_BROKEN);
        return;
    }

    bool depth_ok;

    switch (s->type)
    {
    case 0:
        depth_ok = (s->depth == 1 || s->depth == 2 || s->depth == 4 || s->depth == 8
                    || s->depth == 16);
        break;

    case 3:
        depth_ok = (s->depth == 1 || s->depth == 2 || s->depth == 4 || s->depth == 8);
        break;

    default:
        depth_ok = (s->depth == 8 || s->depth == 16);
        break;
    }

    if (depth_ok == false)
    {
        fail(s, IMAGE_DECODE_BROKEN);
        return;
    }

    if (b[12] != 0 || s->width > IMAGE_DECODE_PNG_MAX_SIDE || s->height > IMAGE_DECODE_PNG_MAX_SIDE)
    {
        fail(s, IMAGE_DECODE_UNSUPPORTED);
        return;
    }

    s->channels = channels[s->type];

    unsigned pixel_bits = (unsigned)s->channels * s->depth;

    s->bpp = (uint8_t)((pixel_bits + 7u) / 8u);
    s->row_bytes = (s->width * pixel_bits + 7u) / 8u;

    image_decode_fit((uint16_t)s->width, (uint16_t)s->height, max_w, max_h, &s->out_w, &s->out_h);

    /* The result first: it is the one that has to be in one piece. */
    s->pixels = (uint16_t *)calloc((size_t)s->out_w * s->out_h, sizeof(uint16_t));
    s->row = (uint8_t *)calloc(s->row_bytes, 1);
    s->sum = (uint32_t *)calloc((size_t)s->out_w * 3, sizeof(uint32_t));

    if (s->type == 3)
        s->palette = (uint8_t *)calloc(256, 3);

    if (s->pixels == NULL || s->row == NULL || s->sum == NULL
        || (s->type == 3 && s->palette == NULL))
        fail(s, IMAGE_DECODE_NO_MEMORY);
}

enum image_decode_e image_png(struct image_in_s *in, uint16_t max_w, uint16_t max_h,
                              struct image_decode_s *out)
{
    static const uint8_t signature[6] = {'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    uint8_t head[13];

    if (image_in_read(in, head, 6) != 6 || memcmp(head, signature, 6) != 0)
        return IMAGE_DECODE_BROKEN;

    struct png_s *s = (struct png_s *)calloc(1, sizeof(*s));

    if (s == NULL)
        return IMAGE_DECODE_NO_MEMORY;

    s->in = in;

    bool have_header = false;
    bool have_palette = false;

    while (running(s))
    {
        if (image_in_read(in, head, 8) != 8)
        {
            fail(s, IMAGE_DECODE_BROKEN);
            break;
        }

        uint32_t len = be32(head);
        const char *type = (const char *)head + 4;

        if (have_header == false)
        {
            if (memcmp(type, "IHDR", 4) != 0 || len != 13 || image_in_read(in, head, 13) != 13)
            {
                fail(s, IMAGE_DECODE_BROKEN);
                break;
            }

            header(s, head, max_w, max_h);
            have_header = true;
            len = 0;
        }
        else if (memcmp(type, "PLTE", 4) == 0 && s->type == 3)
        {
            uint32_t n = (len > 768) ? 768 : len;

            if (image_in_read(in, s->palette, n) != n)
                fail(s, IMAGE_DECODE_BROKEN);

            have_palette = true;
            len -= n;
        }
        else if (memcmp(type, "tRNS", 4) == 0 && s->type == 3 && have_palette)
        {
            /* An alpha per palette entry, for as many entries as the chunk
             * has: the entry as it looks on black. */
            uint32_t n = (len > 256) ? 256 : len;

            for (uint32_t i = 0; i < n; ++i)
            {
                int a = image_in_byte(in);

                if (a < 0)
                {
                    fail(s, IMAGE_DECODE_BROKEN);
                    break;
                }

                for (unsigned k = 0; k < 3; ++k)
                    s->palette[i * 3 + k] = (uint8_t)(s->palette[i * 3 + k] * (unsigned)a / 255u);
            }

            len -= n;
        }
        else if (memcmp(type, "IDAT", 4) == 0)
        {
            if (s->type == 3 && have_palette == false)
            {
                fail(s, IMAGE_DECODE_BROKEN);
                break;
            }

            s->chunk_left = len;
            inflate_rows(s);

            /* Nothing behind the picture is of interest. */
            break;
        }
        else if (memcmp(type, "IEND", 4) == 0)
        {
            fail(s, IMAGE_DECODE_BROKEN);
            break;
        }

        /* The rest of the chunk, if any, and its checksum. */
        if (running(s) && image_in_read(in, NULL, (size_t)len + 4u) != (size_t)len + 4u)
            fail(s, IMAGE_DECODE_BROKEN);
    }

    enum image_decode_e rc = s->error;

    if (rc == IMAGE_DECODE_OK && s->done == false)
        rc = IMAGE_DECODE_BROKEN;

    out->source_width = (uint16_t)s->width;
    out->source_height = (uint16_t)s->height;

    if (rc == IMAGE_DECODE_OK)
    {
        out->pixels = s->pixels;
        out->width = s->out_w;
        out->height = s->out_h;
    }
    else
    {
        free(s->pixels);
    }

    for (unsigned i = 0; i < MAX_SEGMENTS; ++i)
        free(s->seg[i]);

    free(s->row);
    free(s->sum);
    free(s->palette);
    free(s);

    return rc;
}

/**
 * @file image_jpeg_prog.c
 *
 * A progressive JPEG, shown from its DC coefficients.
 *
 * A baseline JPEG sends each 8x8 block whole, so a block can be decoded,
 * written and forgotten. A progressive one sends every block's first
 * coefficient, then in later scans the next few of each, and so on: no block
 * is complete before the end of the file, and a decoder has to hold all 64
 * coefficients of all blocks until then. For a 640x480 picture that is
 * 920 KB. The panel has 16 to 40.
 *
 * The first coefficient is the block's average, though, and the scans that
 * carry it come first. One value per 8x8 block is the picture at an eighth
 * of its size -- 80x60 out of 640x480, 240x135 out of full HD -- which is
 * about what a tile shows anyway. So only those scans are read: each value
 * goes straight into the result, and nothing but the result and a few
 * hundred bytes of tables is held.
 *
 * Two things follow from stopping there. The picture is never sharper than
 * an eighth of the file, however large the box is. And the DC values are
 * usually sent one bit short, the last bit following in a scan of its own
 * near the end of the file; without it a block is off by at most a quarter
 * of its quantiser step, which is a grey level or two.
 *
 * The DC scans are normally one, with all components interleaved. Encoders
 * that optimise their scans send luma and chroma separately; then the
 * result's own pixels hold the components that have arrived -- eight bits
 * each -- until the third one turns them into a colour.
 */

#include <stdlib.h>
#include <string.h>

#include "image_in.h"

#define MAX_COMPONENTS 3
#define DC_SYMBOLS     16

struct component_s
{
    uint8_t id;
    uint8_t h; /* sampling factors */
    uint8_t v;
    uint8_t tq;
    uint8_t td;
    uint8_t stage; /* 0, 1, 2: the order its DC scan came in */
    bool    seen;
    int32_t pred;
};

struct huffman_s
{
    uint8_t count[17];
    uint8_t symbol[DC_SYMBOLS];
    bool    set;
};

struct prog_s
{
    struct image_in_s *in;

    uint16_t width;
    uint16_t height;
    uint8_t  ncomp;
    uint8_t  hmax;
    uint8_t  vmax;
    uint8_t  arrived; /* components whose DC scan has been read */
    bool     frame;
    struct component_s comp[MAX_COMPONENTS];
    uint8_t  by_stage[MAX_COMPONENTS];

    uint16_t qdc[4];
    struct huffman_s dc[4];
    uint16_t restart;

    uint32_t bitbuf;
    uint8_t  bitcnt;
    uint8_t  marker; /* met inside a scan; the scan's data ended in front of it */
    bool     cut;    /* the stream ended inside a scan */
    bool     bad;

    uint16_t *pixels;
    uint16_t out_w;
    uint16_t out_h;

    enum image_decode_e error;
};

static unsigned bits(struct prog_s *p, unsigned need)
{
    while (p->bitcnt < need)
    {
        int c = 0;

        if (p->marker == 0 && p->cut == false)
        {
            c = image_in_byte(p->in);

            if (c == 0xFF)
            {
                /* 0xFF 0x00 is a 0xFF of data; anything else is a marker,
                 * and what the decoder asks for beyond it are zeroes. */
                int m;

                do
                    m = image_in_byte(p->in);
                while (m == 0xFF);

                if (m < 0)
                {
                    p->cut = true;
                    c = 0;
                }
                else if (m != 0)
                {
                    p->marker = (uint8_t)m;
                    c = 0;
                }
            }
            else if (c < 0)
            {
                p->cut = true;
                c = 0;
            }
        }

        p->bitbuf = (p->bitbuf << 8) | (uint32_t)c;
        p->bitcnt = (uint8_t)(p->bitcnt + 8);
    }

    p->bitcnt = (uint8_t)(p->bitcnt - need);

    return (p->bitbuf >> p->bitcnt) & ((1u << need) - 1u);
}

/* A canonical code, a bit at a time: slow, and a DC scan is one short code
 * per block. */
static int decode(struct prog_s *p, const struct huffman_s *h)
{
    int code = 0, first = 0, index = 0;

    for (int len = 1; len <= 16; ++len)
    {
        code |= (int)bits(p, 1);

        int count = h->count[len];

        if (code - count < first)
            return h->symbol[index + (code - first)];

        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }

    p->bad = true;

    return 0;
}

static unsigned clamp8(int v)
{
    return (v < 0) ? 0u : (v > 255) ? 255u : (unsigned)v;
}

/* One block's value, into the result pixels whose centre is inside it. */
static void place(struct prog_s *p, unsigned ci, uint32_t bx, uint32_t by, unsigned value)
{
    const struct component_s *c = &p->comp[ci];
    uint32_t bw = 8u * (p->hmax / c->h);
    uint32_t bh = 8u * (p->vmax / c->v);
    uint32_t x0 = bx * bw, y0 = by * bh;

    for (uint32_t oy = image_first_out(y0, p->height, p->out_h); oy < p->out_h; ++oy)
    {
        if (image_src_of(oy, p->height, p->out_h) >= y0 + bh)
            break;

        uint16_t *row = p->pixels + (size_t)oy * p->out_w;

        for (uint32_t ox = image_first_out(x0, p->width, p->out_w); ox < p->out_w; ++ox)
        {
            if (image_src_of(ox, p->width, p->out_w) >= x0 + bw)
                break;

            if (p->ncomp == 1)
            {
                row[ox] = image_rgb565(value, value, value);
            }
            else if (c->stage == 0)
            {
                row[ox] = (uint16_t)value;
            }
            else if (c->stage == 1)
            {
                row[ox] = (uint16_t)((row[ox] & 0xFFu) | (value << 8));
            }
            else
            {
                int v[MAX_COMPONENTS];

                v[p->by_stage[0]] = row[ox] & 0xFF;
                v[p->by_stage[1]] = row[ox] >> 8;
                v[ci] = (int)value;

                /* JFIF's YCbCr, in 16.16 fixed point. */
                int y = v[0] << 16;
                int cb = v[1] - 128;
                int cr = v[2] - 128;

                row[ox] = image_rgb565(clamp8((y + 91881 * cr + 32768) >> 16),
                                       clamp8((y - 22554 * cb - 46802 * cr + 32768) >> 16),
                                       clamp8((y + 116130 * cb + 32768) >> 16));
            }
        }
    }
}

static void block(struct prog_s *p, unsigned ci, uint32_t bx, uint32_t by, unsigned al)
{
    struct component_s *c = &p->comp[ci];
    int s = decode(p, &p->dc[c->td]);

    if (s > 15)
    {
        p->bad = true;
        return;
    }

    if (s != 0)
    {
        int v = (int)bits(p, (unsigned)s);

        if (v < (1 << (s - 1)))
            v -= (1 << s) - 1;

        c->pred += v;

        /* Twelve bits and a sign is all a real file reaches; a damaged one
         * must not run the sum into the arithmetic below. */
        if (c->pred > 32767 || c->pred < -32768)
        {
            p->bad = true;
            c->pred = 0;
        }
    }

    /* A block of nothing but its DC coefficient is flat, at an eighth of the
     * dequantised value, around mid-grey. */
    int level = ((c->pred * (1 << al)) * (int)p->qdc[c->tq] + 4) >> 3;

    place(p, ci, bx, by, clamp8(level + 128));
}

/* Between two restart intervals: the rest of the byte is padding, the
 * marker follows, and the predictions start again. */
static void restart(struct prog_s *p)
{
    p->bitcnt = 0;
    p->bitbuf = 0;

    if (p->marker == 0)
    {
        int c = image_in_byte(p->in);

        while (c == 0xFF)
            c = image_in_byte(p->in);

        if (c < 0)
            p->cut = true;
        else
            p->marker = (uint8_t)c;
    }

    if (p->marker >= 0xD0 && p->marker <= 0xD7)
        p->marker = 0;
    else
        p->bad = true;

    for (unsigned i = 0; i < p->ncomp; ++i)
        p->comp[i].pred = 0;
}

static uint32_t div_up(uint32_t a, uint32_t b)
{
    return (a + b - 1u) / b;
}

/* The first DC scan of the components in `list`. */
static void dc_scan(struct prog_s *p, const uint8_t *list, unsigned n, unsigned al)
{
    uint32_t cols, rows;

    p->bitbuf = 0;
    p->bitcnt = 0;
    p->marker = 0;

    for (unsigned i = 0; i < n; ++i)
    {
        struct component_s *c = &p->comp[list[i]];

        c->pred = 0;
        c->seen = true;
        c->stage = p->arrived;
        p->by_stage[p->arrived++] = list[i];
    }

    if (n == 1)
    {
        /* A scan of one component covers its own blocks and no padding. */
        const struct component_s *c = &p->comp[list[0]];

        cols = div_up(div_up((uint32_t)p->width * c->h, p->hmax), 8);
        rows = div_up(div_up((uint32_t)p->height * c->v, p->vmax), 8);
    }
    else
    {
        cols = div_up(p->width, 8u * p->hmax);
        rows = div_up(p->height, 8u * p->vmax);
    }

    uint32_t left = p->restart;

    for (uint32_t my = 0; my < rows; ++my)
    {
        for (uint32_t mx = 0; mx < cols; ++mx)
        {
            if (p->restart != 0)
            {
                if (left == 0)
                {
                    restart(p);
                    left = p->restart;
                }

                --left;
            }

            if (n == 1)
            {
                block(p, list[0], mx, my, al);
            }
            else
            {
                for (unsigned i = 0; i < n; ++i)
                {
                    const struct component_s *c = &p->comp[list[i]];

                    for (uint32_t v = 0; v < c->v; ++v)
                        for (uint32_t h = 0; h < c->h; ++h)
                            block(p, list[i], mx * c->h + h, my * c->v + v, al);
                }
            }
        }

        /* Checked once a row: a broken stream decodes as zeroes meanwhile. */
        if (p->bad || p->cut)
            return;
    }
}

/* The entropy-coded data of a scan that is not wanted: up to the next marker
 * that is not a restart. */
static void skip_scan(struct prog_s *p)
{
    p->marker = 0;

    for (;;)
    {
        int c = image_in_byte(p->in);

        if (c < 0)
        {
            p->cut = true;
            return;
        }

        if (c != 0xFF)
            continue;

        do
            c = image_in_byte(p->in);
        while (c == 0xFF);

        if (c < 0)
        {
            p->cut = true;
            return;
        }

        if (c != 0 && (c < 0xD0 || c > 0xD7))
        {
            p->marker = (uint8_t)c;
            return;
        }
    }
}

static void fail(struct prog_s *p, enum image_decode_e error)
{
    if (p->error == IMAGE_DECODE_OK)
        p->error = error;
}

static void frame(struct prog_s *p, const uint8_t *b, size_t len, uint16_t max_w, uint16_t max_h)
{
    if (len < 6 || p->frame)
    {
        fail(p, IMAGE_DECODE_BROKEN);
        return;
    }

    p->height = (uint16_t)((b[1] << 8) | b[2]);
    p->width = (uint16_t)((b[3] << 8) | b[4]);
    p->ncomp = b[5];

    /* Twelve bits a sample, or CMYK. */
    if (b[0] != 8 || (p->ncomp != 1 && p->ncomp != 3))
    {
        fail(p, IMAGE_DECODE_UNSUPPORTED);
        return;
    }

    if (p->width == 0 || p->height == 0 || len < 6u + 3u * p->ncomp)
    {
        fail(p, IMAGE_DECODE_BROKEN);
        return;
    }

    p->hmax = 1;
    p->vmax = 1;

    for (unsigned i = 0; i < p->ncomp; ++i)
    {
        struct component_s *c = &p->comp[i];

        c->id = b[6 + 3 * i];
        c->h = b[7 + 3 * i] >> 4;
        c->v = b[7 + 3 * i] & 15;
        c->tq = b[8 + 3 * i];

        if (c->h == 0 || c->v == 0 || c->h > 4 || c->v > 4 || c->tq > 3)
        {
            fail(p, IMAGE_DECODE_BROKEN);
            return;
        }

        if (c->h > p->hmax)
            p->hmax = c->h;

        if (c->v > p->vmax)
            p->vmax = c->v;
    }

    /* A grey picture's one component is never subsampled, whatever its
     * factors say. */
    if (p->ncomp == 1)
    {
        p->comp[0].h = 1;
        p->comp[0].v = 1;
        p->hmax = 1;
        p->vmax = 1;
    }

    /* 3:2 and the like, which nothing writes. */
    for (unsigned i = 0; i < p->ncomp; ++i)
    {
        if (p->hmax % p->comp[i].h != 0 || p->vmax % p->comp[i].v != 0)
        {
            fail(p, IMAGE_DECODE_UNSUPPORTED);
            return;
        }
    }

    /* What there is to show is one pixel per block. */
    image_decode_fit((uint16_t)div_up(p->width, 8), (uint16_t)div_up(p->height, 8), max_w, max_h,
                     &p->out_w, &p->out_h);

    size_t size = (size_t)p->out_w * p->out_h * sizeof(uint16_t);

    p->pixels = (uint16_t *)malloc(size);

    if (p->pixels == NULL)
    {
        fail(p, IMAGE_DECODE_NO_MEMORY);
        return;
    }

    memset(p->pixels, 0, size);
    p->frame = true;
}

static void tables(struct prog_s *p, unsigned marker, const uint8_t *b, size_t len)
{
    if (marker == 0xDD)
    {
        if (len < 2)
            fail(p, IMAGE_DECODE_BROKEN);
        else
            p->restart = (uint16_t)((b[0] << 8) | b[1]);

        return;
    }

    while (len > 0)
    {
        unsigned id = b[0] & 15;
        unsigned cls = b[0] >> 4;

        if (marker == 0xDB)
        {
            /* Class 1 is sixteen bits an entry. The DC entry is the first. */
            size_t size = 1u + ((cls != 0) ? 128u : 64u);

            if (id > 3 || cls > 1 || len < size)
            {
                fail(p, IMAGE_DECODE_BROKEN);
                return;
            }

            p->qdc[id] = (cls != 0) ? (uint16_t)((b[1] << 8) | b[2]) : b[1];
            b += size;
            len -= size;
        }
        else
        {
            if (len < 17)
            {
                fail(p, IMAGE_DECODE_BROKEN);
                return;
            }

            size_t n = 0;

            for (unsigned i = 1; i <= 16; ++i)
                n += b[i];

            if (id > 3 || cls > 1 || len < 17 + n)
            {
                fail(p, IMAGE_DECODE_BROKEN);
                return;
            }

            /* The AC tables are for the scans that are not read. */
            if (cls == 0)
            {
                struct huffman_s *h = &p->dc[id];

                if (n > DC_SYMBOLS)
                {
                    fail(p, IMAGE_DECODE_BROKEN);
                    return;
                }

                h->count[0] = 0;
                memcpy(h->count + 1, b + 1, 16);
                memcpy(h->symbol, b + 17, n);
                h->set = true;
            }

            b += 17 + n;
            len -= 17 + n;
        }
    }
}

static void scan(struct prog_s *p, const uint8_t *b, size_t len)
{
    if (p->frame == false || len < 1 || b[0] < 1 || b[0] > p->ncomp || len < 4u + 2u * b[0])
    {
        fail(p, IMAGE_DECODE_BROKEN);
        return;
    }

    unsigned n = b[0];
    unsigned ss = b[1 + 2 * n];
    unsigned ah = b[3 + 2 * n] >> 4;
    unsigned al = b[3 + 2 * n] & 15;

    /* A later coefficient, or a later bit of this one. */
    if (ss != 0 || ah != 0)
    {
        skip_scan(p);
        return;
    }

    uint8_t list[MAX_COMPONENTS];

    for (unsigned i = 0; i < n; ++i)
    {
        unsigned ci;

        for (ci = 0; ci < p->ncomp; ++ci)
            if (p->comp[ci].id == b[1 + 2 * i])
                break;

        if (ci == p->ncomp || p->comp[ci].seen)
        {
            fail(p, IMAGE_DECODE_BROKEN);
            return;
        }

        struct component_s *c = &p->comp[ci];

        c->td = b[2 + 2 * i] >> 4;

        if (c->td > 3 || p->dc[c->td].set == false || p->qdc[c->tq] == 0 || al > 13)
        {
            fail(p, IMAGE_DECODE_BROKEN);
            return;
        }

        /* Marked here already, so the same component twice in one scan is
         * caught by the test above. */
        c->seen = true;
        list[i] = (uint8_t)ci;
    }

    dc_scan(p, list, n, al);
}

/* A segment out of `b`, whichever way it got there. */
static void segment(struct prog_s *p, unsigned marker, const uint8_t *b, size_t len,
                    uint16_t max_w, uint16_t max_h)
{
    switch (marker)
    {
    case 0xC2:
        frame(p, b, len, max_w, max_h);
        break;

    case 0xDB:
    case 0xC4:
    case 0xDD:
        tables(p, marker, b, len);
        break;

    case 0xDA:
        scan(p, b, len);
        break;

    default:
        break;
    }
}

enum image_decode_e image_jpeg_progressive(struct image_in_s *in, uint8_t *seg, size_t seg_len,
                                           size_t seg_size, uint16_t max_w, uint16_t max_h,
                                           struct image_decode_s *out)
{
    struct prog_s *p = (struct prog_s *)calloc(1, sizeof(*p));

    if (p == NULL)
        return IMAGE_DECODE_NO_MEMORY;

    p->in = in;

    /* What was read before anybody knew the file was progressive: after the
     * two bytes of the start-of-image marker, whole segments. */
    for (size_t at = 2; at + 4 <= seg_len && p->error == IMAGE_DECODE_OK;)
    {
        size_t body = (((size_t)seg[at + 2] << 8) | seg[at + 3]) - 2u;

        segment(p, seg[at + 1], seg + at + 4, body, max_w, max_h);
        at += 4 + body;
    }

    if (p->error == IMAGE_DECODE_OK && p->frame == false)
        p->error = IMAGE_DECODE_BROKEN;

    while (p->error == IMAGE_DECODE_OK && p->arrived < p->ncomp)
    {
        int c = p->marker;

        p->marker = 0;

        if (c == 0)
        {
            c = image_in_byte(in);

            if (c != 0xFF)
            {
                fail(p, IMAGE_DECODE_BROKEN);
                break;
            }

            do
                c = image_in_byte(in);
            while (c == 0xFF);
        }

        /* The end of the stream or of the picture, with components missing. */
        if (c <= 0 || c == 0xD9)
        {
            fail(p, IMAGE_DECODE_BROKEN);
            break;
        }

        /* Markers that stand alone. */
        if (c == 0x01 || (c >= 0xD0 && c <= 0xD7))
            continue;

        int hi = image_in_byte(in);
        int lo = image_in_byte(in);
        size_t body = ((size_t)hi << 8) | (size_t)lo;

        if (lo < 0 || body < 2)
        {
            fail(p, IMAGE_DECODE_BROKEN);
            break;
        }

        body -= 2;

        if (c != 0xDB && c != 0xC4 && c != 0xDD && c != 0xDA)
        {
            /* A second frame header is not something to skip. */
            if (c >= 0xC0 && c <= 0xCF && c != 0xC8 && c != 0xCC)
                fail(p, IMAGE_DECODE_BROKEN);
            else if (image_in_read(in, NULL, body) != body)
                fail(p, IMAGE_DECODE_BROKEN);

            continue;
        }

        if (body > seg_size)
        {
            fail(p, IMAGE_DECODE_UNSUPPORTED);
            break;
        }

        if (image_in_read(in, seg, body) != body)
        {
            fail(p, IMAGE_DECODE_BROKEN);
            break;
        }

        segment(p, (unsigned)c, seg, body, max_w, max_h);

        if (p->bad || p->cut)
            fail(p, IMAGE_DECODE_BROKEN);
    }

    enum image_decode_e rc = p->error;

    out->source_width = p->width;
    out->source_height = p->height;

    if (rc == IMAGE_DECODE_OK)
    {
        out->pixels = p->pixels;
        out->width = p->out_w;
        out->height = p->out_h;
    }
    else
    {
        free(p->pixels);
    }

    free(p);

    return rc;
}

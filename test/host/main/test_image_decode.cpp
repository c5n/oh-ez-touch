/* Unit tests for image_decode().
 *
 * What a doorbell sends: a snapshot far larger than the screen, which has to
 * come out inside the box the caller asked for, the right way up and the
 * right colours, without the whole of it ever being in memory. The fixtures
 * in ../fixtures are four flat quadrants -- red, green / blue, white -- so a
 * pixel in the middle of each quadrant says whether the picture was placed
 * and coloured correctly. The baseline JPEGs were made with Pillow at quality
 * 75; the progressive ones and the PNGs by make_picture_fixtures.py there.
 *
 * The PNGs are also decoded by lodepng and reduced here by the average
 * image_png.c describes: the two have to agree pixel for pixel.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vector>

#include <unity.h>

#include "lodepng/lodepng.h"
#include "openhab/image_decode.h"
#include "openhab/image_in.h"
#include "test_suites.hpp"

/* A stream that hands the bytes over in reads of at most `chunk`, the way a
 * socket does, and can be told to end early. */
struct mem_stream_s
{
    std::vector<uint8_t> data;
    size_t at;
    size_t end;
    size_t chunk;
};

static size_t mem_read(void *ctx, uint8_t *buf, size_t len)
{
    struct mem_stream_s *m = (struct mem_stream_s *)ctx;
    size_t left = m->end - m->at;

    if (len > left)
        len = left;

    if (len > m->chunk)
        len = m->chunk;

    if (buf != NULL)
        memcpy(buf, m->data.data() + m->at, len);

    m->at += len;

    return len;
}

static struct mem_stream_s load(const char *name, size_t chunk = 1460)
{
    char path[512];
    struct mem_stream_s m = {};

    snprintf(path, sizeof(path), "%s/%s", TEST_FIXTURE_DIR, name);

    FILE *f = fopen(path, "rb");

    TEST_ASSERT_NOT_NULL_MESSAGE(f, path);

    int c;

    while ((c = fgetc(f)) != EOF)
        m.data.push_back((uint8_t)c);

    fclose(f);

    m.end = m.data.size();
    m.chunk = chunk;

    return m;
}

/* RGB565 back to 8 bit a channel, roughly. */
static void rgb_at(const struct image_decode_s *img, unsigned x, unsigned y,
                   unsigned *r, unsigned *g, unsigned *b)
{
    uint16_t p = img->pixels[y * img->width + x];

    *r = ((p >> 11) & 0x1F) * 255 / 31;
    *g = ((p >> 5) & 0x3F) * 255 / 63;
    *b = (p & 0x1F) * 255 / 31;
}

/* Each quadrant's middle is its colour, give or take JPEG's error. */
static void assert_quadrants(const struct image_decode_s *img, unsigned margin = 40)
{
    static const struct
    {
        unsigned fx, fy, r, g, b;
    } want[] = {
        {1, 1, 255, 0, 0},
        {3, 1, 0, 255, 0},
        {1, 3, 0, 0, 255},
        {3, 3, 255, 255, 255},
    };

    for (const auto &w : want)
    {
        unsigned r, g, b;

        rgb_at(img, img->width * w.fx / 4, img->height * w.fy / 4, &r, &g, &b);

        TEST_ASSERT_UINT_WITHIN(margin, w.r, r);
        TEST_ASSERT_UINT_WITHIN(margin, w.g, g);
        TEST_ASSERT_UINT_WITHIN(margin, w.b, b);
    }
}

static void test_fit_fills_one_side_of_the_box(void)
{
    uint16_t w, h;

    image_decode_fit(640, 480, 160, 120, &w, &h);
    TEST_ASSERT_EQUAL(160, w);
    TEST_ASSERT_EQUAL(120, h);

    image_decode_fit(1920, 1080, 160, 120, &w, &h);
    TEST_ASSERT_EQUAL(160, w);
    TEST_ASSERT_EQUAL(90, h);

    /* The landscape body. A whole factor was 6, and 107x80. */
    image_decode_fit(640, 480, 160, 92, &w, &h);
    TEST_ASSERT_EQUAL(123, w);
    TEST_ASSERT_EQUAL(92, h);

    /* The case the task list names: a small box, and a picture a whole
     * factor brought to 50x35. */
    image_decode_fit(150, 103, 90, 51, &w, &h);
    TEST_ASSERT_EQUAL(74, w);
    TEST_ASSERT_EQUAL(51, h);

    /* A picture already inside the box is left as it is. */
    image_decode_fit(100, 50, 160, 120, &w, &h);
    TEST_ASSERT_EQUAL(100, w);
    TEST_ASSERT_EQUAL(50, h);

    /* A strip: the short side does not vanish. */
    image_decode_fit(4000, 3, 160, 120, &w, &h);
    TEST_ASSERT_EQUAL(160, w);
    TEST_ASSERT_EQUAL(1, h);
}

/* Whatever the size, the result is inside the box, touches it on one side,
 * keeps the aspect ratio to within a pixel, and the descale leaves at least
 * the result's size and is the largest that does. */
static void test_fit_never_exceeds_the_box(void)
{
    static const uint16_t boxes[][2] = {{160, 120}, {90, 51}, {320, 240}, {1, 1}, {50, 200}};

    for (const auto &box : boxes)
    {
        for (unsigned w = 1; w < 4000; w += 37)
        {
            for (unsigned h = 1; h < 3000; h += 53)
            {
                uint16_t ow, oh;

                image_decode_fit(w, h, box[0], box[1], &ow, &oh);

                uint8_t scale = image_decode_jpeg_scale(w, h, ow, oh);

                TEST_ASSERT_LESS_OR_EQUAL(box[0], ow);
                TEST_ASSERT_LESS_OR_EQUAL(box[1], oh);
                TEST_ASSERT_GREATER_OR_EQUAL(1, ow);
                TEST_ASSERT_GREATER_OR_EQUAL(1, oh);
                TEST_ASSERT_LESS_OR_EQUAL(w, ow);
                TEST_ASSERT_LESS_OR_EQUAL(h, oh);

                if (w > box[0] || h > box[1])
                    TEST_ASSERT_TRUE(ow == box[0] || oh == box[1]);
                else
                    TEST_ASSERT_TRUE(ow == w && oh == h);

                /* |ow/oh - w/h| within the rounding of one side. */
                double want = (double)w / h;
                double lo = (double)(ow - 0.5) / (oh + 0.5);
                double hi = (double)(ow + 0.5) / ((oh > 1) ? oh - 0.5 : 0.5);

                if (ow > 1 && oh > 1)
                    TEST_ASSERT_TRUE(want >= lo && want <= hi);

                TEST_ASSERT_LESS_OR_EQUAL(3, scale);
                TEST_ASSERT_GREATER_OR_EQUAL(ow, w >> scale);
                TEST_ASSERT_GREATER_OR_EQUAL(oh, h >> scale);

                if (scale < 3)
                    TEST_ASSERT_TRUE((w >> (scale + 1)) < ow || (h >> (scale + 1)) < oh);
            }
        }
    }
}

/* The sides are 16 bit and the arithmetic 32: the largest values there are
 * must not wrap. */
static void test_fit_at_the_largest_sizes(void)
{
    uint16_t w, h;

    image_decode_fit(65535, 65535, 65535, 65534, &w, &h);
    TEST_ASSERT_EQUAL(65534, w);
    TEST_ASSERT_EQUAL(65534, h);

    image_decode_fit(65535, 65534, 65534, 65535, &w, &h);
    TEST_ASSERT_EQUAL(65534, w);
    TEST_ASSERT_EQUAL(65533, h);

    image_decode_fit(65535, 1, 3, 65535, &w, &h);
    TEST_ASSERT_EQUAL(3, w);
    TEST_ASSERT_EQUAL(1, h);

    /* The reduction's own two functions at the bound they are exact to. */
    const uint32_t n = IMAGE_REDUCE_SIDE_MAX;

    TEST_ASSERT_EQUAL_UINT32(n - 1, image_src_of(n - 1, n, n));
    TEST_ASSERT_EQUAL_UINT32(n - 1, image_first_out(n - 1, n, n));
    TEST_ASSERT_EQUAL_UINT32(n - 1, image_src_of(n - 2, n, n - 1));

    for (uint32_t out = n - 5; out <= n; ++out)
        for (uint32_t o = out - 40; o < out; ++o)
        {
            uint32_t src = image_src_of(o, n, out);

            TEST_ASSERT_EQUAL_UINT32((uint32_t)(((uint64_t)(2 * o + 1) * n) / (2ull * out)), src);
            TEST_ASSERT_LESS_THAN_UINT32(n, src);
            TEST_ASSERT_LESS_OR_EQUAL_UINT32(o, image_first_out(src, n, out));
            TEST_ASSERT_GREATER_THAN_UINT32(o, image_first_out(src + 1, n, out));
        }
}

/* A JPEG whose header claims more than the reduction is exact for, into a
 * box that would take it whole, is refused before anything of that size is
 * asked of the heap. The frame header of a real file, with other numbers. */
static void test_a_side_beyond_the_arithmetic_is_refused(void)
{
    struct mem_stream_s m = load("q640x480.jpg", 1460);
    struct image_decode_s img;
    bool patched = false;

    for (size_t i = 0; i + 8 < m.data.size(); ++i)
        if (m.data[i] == 0xFF && m.data[i + 1] == 0xC0)
        {
            m.data[i + 5] = 0x00; /* height 8 */
            m.data[i + 6] = 0x08;
            m.data[i + 7] = 0x9C; /* width 40000 */
            m.data[i + 8] = 0x40;
            patched = true;
            break;
        }

    TEST_ASSERT_TRUE(patched);
    TEST_ASSERT_EQUAL(IMAGE_DECODE_UNSUPPORTED, image_decode(mem_read, &m, 65535, 65535, &img));
    TEST_ASSERT_NULL(img.pixels);
}

/* TJpgDec does as much of the reduction as leaves enough pixels. */
static void test_jpeg_scale(void)
{
    TEST_ASSERT_EQUAL(2, image_decode_jpeg_scale(640, 480, 160, 120));
    TEST_ASSERT_EQUAL(2, image_decode_jpeg_scale(640, 480, 123, 92));
    TEST_ASSERT_EQUAL(3, image_decode_jpeg_scale(1920, 1080, 160, 90));
    TEST_ASSERT_EQUAL(2, image_decode_jpeg_scale(800, 600, 160, 120));
    TEST_ASSERT_EQUAL(1, image_decode_jpeg_scale(150, 103, 74, 51));
    TEST_ASSERT_EQUAL(0, image_decode_jpeg_scale(100, 50, 100, 50));
}

static void decode_and_check(const char *name, size_t chunk, uint16_t want_w, uint16_t want_h,
                             uint16_t max_w = 160, uint16_t max_h = 120,
                             uint8_t format = IMAGE_FORMAT_JPEG, unsigned margin = 40)
{
    struct mem_stream_s m = load(name, chunk);
    struct image_decode_s img;

    TEST_ASSERT_EQUAL_MESSAGE(IMAGE_DECODE_OK, image_decode(mem_read, &m, max_w, max_h, &img),
                              name);
    TEST_ASSERT_NOT_NULL(img.pixels);
    TEST_ASSERT_EQUAL_MESSAGE(want_w, img.width, name);
    TEST_ASSERT_EQUAL_MESSAGE(want_h, img.height, name);
    TEST_ASSERT_EQUAL_MESSAGE(format, img.format, name);

    assert_quadrants(&img, margin);
    free(img.pixels);
}

static void test_vga_snapshot(void)
{
    decode_and_check("q640x480.jpg", 1460, 160, 120);
    decode_and_check("q640x480.jpg", 1, 160, 120);
}

static void test_full_hd_snapshot(void)
{
    decode_and_check("q1920x1080.jpg", 1460, 160, 90);
}

/* Reductions that are no whole factor, which is where seams or shifted
 * quadrants would show: 800x600 is a quarter and then four fifths, 640x480
 * into the landscape body a quarter and then 123 of 160. */
static void test_fractional_reduction(void)
{
    decode_and_check("q800x600.jpg", 777, 160, 120);
    decode_and_check("q640x480.jpg", 300, 123, 92, 160, 92);
    decode_and_check("q640x480.jpg", 300, 67, 50, 67, 67);
    decode_and_check("q1920x1080.jpg", 1460, 300, 169, 300, 200);

    /* Larger than the picture: as it is. */
    decode_and_check("q640x480.jpg", 1460, 640, 480, 1024, 1024);
}

/* Every pixel of the result is written: a reduction that skipped a column
 * or a row would leave the black the result starts as. */
static void test_no_pixel_is_left_out(void)
{
    for (uint16_t box = 31; box < 400; box += 23)
    {
        struct mem_stream_s m = load("q800x600.jpg", 1460);
        struct image_decode_s img;

        TEST_ASSERT_EQUAL(IMAGE_DECODE_OK, image_decode(mem_read, &m, box, box, &img));
        TEST_ASSERT_EQUAL(box, img.width);

        for (unsigned i = 0; i < (unsigned)img.width * img.height; ++i)
            TEST_ASSERT_NOT_EQUAL_MESSAGE(0, img.pixels[i], "a black pixel in a picture without");

        free(img.pixels);
    }
}

/* The same for every fixture, into boxes that make every kind of factor,
 * each with the size image_decode_fit() promised, and the quadrants where
 * they belong. */
static void test_every_pixel_written(void)
{
    static const char *names[] = {"q640x480.jpg", "q800x600.jpg", "q1920x1080.jpg"};
    static const uint16_t boxes[][2] = {
        {90, 51}, {159, 119}, {37, 29}, {1, 1}, {320, 240}, {641, 481}, {300, 17}, {13, 200},
    };

    for (const char *name : names)
    {
        for (const auto &box : boxes)
        {
            struct mem_stream_s m = load(name, 1460);
            struct image_decode_s img;
            uint16_t fw, fh;
            char what[96];

            snprintf(what, sizeof(what), "%s into %ux%u", name, box[0], box[1]);

            TEST_ASSERT_EQUAL_MESSAGE(IMAGE_DECODE_OK,
                                      image_decode(mem_read, &m, box[0], box[1], &img), what);
            image_decode_fit(img.source_width, img.source_height, box[0], box[1], &fw, &fh);
            TEST_ASSERT_EQUAL_MESSAGE(fw, img.width, what);
            TEST_ASSERT_EQUAL_MESSAGE(fh, img.height, what);

            for (size_t i = 0; i < (size_t)img.width * img.height; ++i)
                if (img.pixels[i] == 0)
                {
                    snprintf(what, sizeof(what), "%s into %ux%u: (%u,%u) unwritten", name, box[0],
                             box[1], (unsigned)(i % img.width), (unsigned)(i / img.width));
                    TEST_FAIL_MESSAGE(what);
                }

            if (img.width >= 8 && img.height >= 8)
                assert_quadrants(&img);

            free(img.pixels);
        }
    }
}

/* A progressive JPEG is shown from its DC scans, an eighth of its size. */
static void test_progressive(void)
{
    const uint8_t p = IMAGE_FORMAT_JPEG_PROGRESSIVE;

    decode_and_check("q640x480p.jpg", 1460, 80, 60, 160, 120, p);
    decode_and_check("q640x480p.jpg", 1, 80, 60, 160, 120, p);

    /* A box smaller than the eighth. */
    decode_and_check("q640x480p.jpg", 333, 49, 37, 49, 49, p);
}

/* Luma in one scan and chroma in the next; then every component in a scan
 * of its own, chroma first. */
static void test_progressive_split_scans(void)
{
    const uint8_t p = IMAGE_FORMAT_JPEG_PROGRESSIVE;

    decode_and_check("q640x480p_split.jpg", 1460, 80, 60, 160, 120, p);
    decode_and_check("q640x480p_each.jpg", 1460, 80, 60, 160, 120, p);
    decode_and_check("q640x480p_each.jpg", 7, 61, 46, 61, 61, p);
}

static void test_progressive_restart_markers(void)
{
    decode_and_check("q640x480p_rst.jpg", 1460, 80, 60, 160, 120, IMAGE_FORMAT_JPEG_PROGRESSIVE);
}

/* No subsampling and a size that is no multiple of a block: 322x242 is 41x31
 * blocks. Then one component. */
static void test_progressive_444_and_grey(void)
{
    const uint8_t p = IMAGE_FORMAT_JPEG_PROGRESSIVE;

    decode_and_check("q322x242p_444.jpg", 1460, 41, 31, 160, 120, p);

    struct mem_stream_s m = load("q320x240p_grey.jpg");
    struct image_decode_s img;

    TEST_ASSERT_EQUAL(IMAGE_DECODE_OK, image_decode(mem_read, &m, 160, 120, &img));
    TEST_ASSERT_EQUAL(40, img.width);
    TEST_ASSERT_EQUAL(30, img.height);

    /* Pillow's luma of the four colours. */
    static const unsigned want[4] = {76, 150, 29, 255};

    for (unsigned q = 0; q < 4; ++q)
    {
        unsigned r, g, b;

        rgb_at(&img, img.width * (1 + 2 * (q % 2)) / 4, img.height * (1 + 2 * (q / 2)) / 4, &r, &g,
               &b);
        TEST_ASSERT_UINT_WITHIN(12, want[q], r);
        TEST_ASSERT_UINT_WITHIN(12, want[q], g);
        TEST_ASSERT_UINT_WITHIN(12, want[q], b);
    }

    free(img.pixels);
}

/* A progressive file cut anywhere fails or succeeds, and does neither by
 * reading outside its buffers: this is for the sanitizer build. Once the DC
 * scans are through, the rest of the file is not needed. */
static void test_progressive_truncated(void)
{
    static const char *const names[] = {"q640x480p.jpg", "q640x480p_each.jpg",
                                        "q640x480p_rst.jpg"};

    for (const char *name : names)
    {
        struct mem_stream_s m = load(name);
        bool ok_seen = false;

        for (size_t end = 0; end < m.data.size(); end += 1 + end / 16)
        {
            struct image_decode_s img;

            m.at = 0;
            m.end = end;

            enum image_decode_e rc = image_decode(mem_read, &m, 160, 120, &img);

            if (rc == IMAGE_DECODE_OK)
            {
                ok_seen = true;
                TEST_ASSERT_NOT_NULL(img.pixels);
                free(img.pixels);
            }
            else
            {
                TEST_ASSERT_FALSE_MESSAGE(ok_seen, "a longer file failed where a shorter did not");
                TEST_ASSERT_NULL(img.pixels);
            }
        }

        TEST_ASSERT_TRUE_MESSAGE(ok_seen, name);
    }
}

/* lodepng's RGBA, as it looks on black, averaged over each result pixel's
 * rectangle the way image_png.c does it. */
static std::vector<uint16_t> png_reference(const std::vector<uint8_t> &png, uint16_t max_w,
                                           uint16_t max_h, uint16_t *out_w, uint16_t *out_h)
{
    unsigned char *rgba;
    unsigned w, h;

    TEST_ASSERT_EQUAL_UINT(0, lodepng_decode32(&rgba, &w, &h, png.data(), png.size()));

    image_decode_fit((uint16_t)w, (uint16_t)h, max_w, max_h, out_w, out_h);

    unsigned ow = *out_w, oh = *out_h;
    std::vector<uint32_t> sum(ow * oh * 3, 0);
    std::vector<uint32_t> count(ow * oh, 0);

    for (unsigned y = 0; y < h; ++y)
    {
        unsigned oy = (unsigned)((uint64_t)y * oh / h);

        for (unsigned x = 0; x < w; ++x)
        {
            unsigned ox = (unsigned)((uint64_t)x * ow / w);
            const unsigned char *p = rgba + (size_t)(y * w + x) * 4;

            for (unsigned k = 0; k < 3; ++k)
                sum[(oy * ow + ox) * 3 + k] += (p[3] == 255) ? p[k] : p[k] * p[3] / 255u;

            ++count[oy * ow + ox];
        }
    }

    free(rgba);

    std::vector<uint16_t> out(ow * oh);

    for (unsigned i = 0; i < ow * oh; ++i)
    {
        uint32_t n = count[i];
        unsigned r = (sum[i * 3] + n / 2) / n;
        unsigned g = (sum[i * 3 + 1] + n / 2) / n;
        unsigned b = (sum[i * 3 + 2] + n / 2) / n;

        out[i] = (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
    }

    return out;
}

static void png_matches_lodepng(const char *name, uint16_t max_w, uint16_t max_h, size_t chunk,
                                bool quadrants = true)
{
    struct mem_stream_s m = load(name, chunk);
    uint16_t ref_w, ref_h;
    std::vector<uint16_t> ref = png_reference(m.data, max_w, max_h, &ref_w, &ref_h);
    struct image_decode_s img;

    TEST_ASSERT_EQUAL_MESSAGE(IMAGE_DECODE_OK, image_decode(mem_read, &m, max_w, max_h, &img),
                              name);
    TEST_ASSERT_EQUAL(IMAGE_FORMAT_PNG, img.format);
    TEST_ASSERT_EQUAL_MESSAGE(ref_w, img.width, name);
    TEST_ASSERT_EQUAL_MESSAGE(ref_h, img.height, name);
    TEST_ASSERT_EQUAL_HEX16_ARRAY_MESSAGE(ref.data(), img.pixels, ref.size(), name);

    if (quadrants)
        assert_quadrants(&img, 40);

    free(img.pixels);
}

/* 640x480 RGB: the inflate window is full and is referred back across. */
static void test_png_snapshot(void)
{
    png_matches_lodepng("q640x480.png", 160, 120, 1460);
    png_matches_lodepng("q640x480.png", 160, 92, 333);
    png_matches_lodepng("q640x480.png", 1024, 1024, 1460);
}

static void test_png_small_window_and_stored(void)
{
    png_matches_lodepng("q160x120_window512.png", 160, 120, 1460);
    png_matches_lodepng("q160x120_window512.png", 90, 51, 1);
    png_matches_lodepng("q80x60_stored.png", 53, 53, 1460);
}

/* Alpha, sixteen bits, grey with alpha, a two-bit palette with a
 * transparent entry. What is transparent comes out darker, so those are
 * checked against lodepng only. */
static void test_png_formats(void)
{
    png_matches_lodepng("q160x120_rgba.png", 90, 51, 1460, false);
    png_matches_lodepng("q160x120_rgba.png", 160, 120, 1460, false);
    png_matches_lodepng("q100x75_rgb16.png", 67, 67, 1460);
    png_matches_lodepng("q100x75_ga.png", 67, 67, 1460, false);
    png_matches_lodepng("q321x240_pal2.png", 160, 120, 1460, false);
    png_matches_lodepng("q321x240_pal2.png", 1024, 1024, 1460, false);
}

/* Single black and white pixels in turn are mid-grey once reduced. Picked
 * pixels would be all black, all white or stripes. */
static void test_png_reduction_averages(void)
{
    struct mem_stream_s m = load("checker256_grey1.png");
    struct image_decode_s img;

    TEST_ASSERT_EQUAL(IMAGE_DECODE_OK, image_decode(mem_read, &m, 32, 32, &img));
    TEST_ASSERT_EQUAL(32, img.width);
    TEST_ASSERT_EQUAL(32, img.height);

    for (unsigned i = 0; i < 32 * 32; ++i)
    {
        unsigned r, g, b;

        rgb_at(&img, i % 32, i / 32, &r, &g, &b);
        TEST_ASSERT_UINT_WITHIN(8, 128, r);
        TEST_ASSERT_UINT_WITHIN(8, 128, g);
        TEST_ASSERT_UINT_WITHIN(8, 128, b);
    }

    free(img.pixels);

    png_matches_lodepng("checker256_grey1.png", 100, 100, 1460, false);
}

static void test_png_interlaced_is_refused(void)
{
    struct mem_stream_s m = load("q64x48_interlaced.png");
    struct image_decode_s img;

    TEST_ASSERT_EQUAL(IMAGE_DECODE_UNSUPPORTED, image_decode(mem_read, &m, 160, 120, &img));
    TEST_ASSERT_NULL(img.pixels);
    TEST_ASSERT_EQUAL(IMAGE_FORMAT_PNG, img.format);
}

/* Cut anywhere, a PNG fails: its last row is at its end. And with a byte
 * changed it fails or shows something, without reading outside its buffers
 * -- for the sanitizer build. */
static void test_png_truncated_and_damaged(void)
{
    struct mem_stream_s m = load("q160x120_window512.png");
    struct image_decode_s img;

    for (size_t end = 0; end + 64 < m.data.size(); end += 1 + end / 8)
    {
        m.at = 0;
        m.end = end;

        TEST_ASSERT_EQUAL(IMAGE_DECODE_BROKEN, image_decode(mem_read, &m, 160, 120, &img));
        TEST_ASSERT_NULL(img.pixels);
    }

    static const char *const names[] = {"q160x120_window512.png", "q100x75_ga.png",
                                        "q321x240_pal2.png", "q640x480.png"};

    for (const char *name : names)
    {
        struct mem_stream_s d = load(name);

        for (size_t at = 8; at < d.data.size(); at += 1 + at / 5)
        {
            uint8_t keep = d.data[at];

            d.data[at] = (uint8_t)(keep ^ (0x01u << (at % 8)));
            d.at = 0;

            if (image_decode(mem_read, &d, 160, 120, &img) == IMAGE_DECODE_OK)
                free(img.pixels);
            else
                TEST_ASSERT_NULL(img.pixels);

            d.data[at] = keep;
        }
    }
}

static void test_truncated_and_garbage_fail(void)
{
    struct image_decode_s img;
    struct mem_stream_s m = load("q640x480.jpg");

    m.end = m.data.size() / 2;
    TEST_ASSERT_EQUAL(IMAGE_DECODE_BROKEN, image_decode(mem_read, &m, 160, 120, &img));
    TEST_ASSERT_NULL(img.pixels);

    /* A baseline JPEG cut anywhere in its header, and with a byte of the
     * header changed. */
    for (size_t end = 0; end < 700; ++end)
    {
        m.at = 0;
        m.end = end;

        TEST_ASSERT_NOT_EQUAL(IMAGE_DECODE_OK, image_decode(mem_read, &m, 160, 120, &img));
        TEST_ASSERT_NULL(img.pixels);
    }

    m.end = m.data.size();

    for (size_t at = 2; at < 700; ++at)
    {
        uint8_t keep = m.data[at];

        m.data[at] = (uint8_t)(keep ^ 0x40u);
        m.at = 0;

        if (image_decode(mem_read, &m, 160, 120, &img) == IMAGE_DECODE_OK)
            free(img.pixels);
        else
            TEST_ASSERT_NULL(img.pixels);

        m.data[at] = keep;
    }

    /* What openHAB answers for an Image item that has no picture yet, if the
     * caller did not catch it first. */
    struct mem_stream_s text = {};
    const char *undef = "UNDEF";

    text.data.assign(undef, undef + 5);
    text.end = text.data.size();
    text.chunk = 64;

    TEST_ASSERT_EQUAL(IMAGE_DECODE_BROKEN, image_decode(mem_read, &text, 160, 120, &img));
    TEST_ASSERT_NULL(img.pixels);
    TEST_ASSERT_EQUAL(IMAGE_FORMAT_NONE, img.format);

    struct mem_stream_s empty = {};

    empty.chunk = 64;
    TEST_ASSERT_EQUAL(IMAGE_DECODE_BROKEN, image_decode(mem_read, &empty, 160, 120, &img));
}

void test_image_decode_run(void)
{
    RUN_TEST(test_fit_fills_one_side_of_the_box);
    RUN_TEST(test_fit_never_exceeds_the_box);
    RUN_TEST(test_fit_at_the_largest_sizes);
    RUN_TEST(test_a_side_beyond_the_arithmetic_is_refused);
    RUN_TEST(test_jpeg_scale);
    RUN_TEST(test_vga_snapshot);
    RUN_TEST(test_full_hd_snapshot);
    RUN_TEST(test_fractional_reduction);
    RUN_TEST(test_no_pixel_is_left_out);
    RUN_TEST(test_every_pixel_written);
    RUN_TEST(test_progressive);
    RUN_TEST(test_progressive_split_scans);
    RUN_TEST(test_progressive_restart_markers);
    RUN_TEST(test_progressive_444_and_grey);
    RUN_TEST(test_progressive_truncated);
    RUN_TEST(test_png_snapshot);
    RUN_TEST(test_png_small_window_and_stored);
    RUN_TEST(test_png_formats);
    RUN_TEST(test_png_reduction_averages);
    RUN_TEST(test_png_interlaced_is_refused);
    RUN_TEST(test_png_truncated_and_damaged);
    RUN_TEST(test_truncated_and_garbage_fail);
}

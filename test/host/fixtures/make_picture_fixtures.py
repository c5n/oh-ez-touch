#!/usr/bin/env python3
"""Write the progressive JPEG and PNG fixtures for test_image_decode.cpp.

The baseline JPEGs (q640x480.jpg, q800x600.jpg, q1920x1080.jpg) and the
plain progressive one (q640x480p.jpg) are older than this script and are
left alone. All of them are the same picture: four flat quadrants -- red,
green / blue, white -- so a pixel in the middle of each says whether the
decode placed and coloured it correctly.

Needs Pillow, and jpegtran from libjpeg-turbo for the scan scripts and
restart intervals Pillow cannot be asked for.

    python3 test/host/fixtures/make_picture_fixtures.py
"""

import os
import random
import struct
import subprocess
import tempfile
import zlib

from PIL import Image

HERE = os.path.dirname(os.path.abspath(__file__))


def quadrants(w, h, mode="RGB"):
    img = Image.new("RGB", (w, h))
    img.paste((255, 0, 0), (0, 0, w // 2, h // 2))
    img.paste((0, 255, 0), (w // 2, 0, w, h // 2))
    img.paste((0, 0, 255), (0, h // 2, w // 2, h))
    img.paste((255, 255, 255), (w // 2, h // 2, w, h))
    return img.convert(mode)


def jpegtran(src, dst, *args):
    subprocess.run(["jpegtran", *args, "-outfile", os.path.join(HERE, dst), src], check=True)


def jpegs(tmp):
    base = os.path.join(tmp, "base.jpg")
    quadrants(640, 480).save(base, quality=75, subsampling=2)

    # The DC coefficients of luma and of chroma in scans of their own, the
    # way an encoder that optimises its scans writes them; then the rest,
    # which the decoder never reads.
    scans = os.path.join(tmp, "split.scans")
    with open(scans, "w") as f:
        f.write("0: 0-0, 0, 1;\n1,2: 0-0, 0, 1;\n"
                "0: 1-63, 0, 0;\n1: 1-63, 0, 0;\n2: 1-63, 0, 0;\n"
                "0: 0-0, 1, 0;\n1,2: 0-0, 1, 0;\n")
    jpegtran(base, "q640x480p_split.jpg", "-scans", scans)

    # Every component on its own, chroma first: the order the result's
    # pixels have to keep track of.
    with open(scans, "w") as f:
        f.write("2: 0-0, 0, 0;\n1: 0-0, 0, 0;\n0: 0-0, 0, 0;\n"
                "0: 1-63, 0, 0;\n1: 1-63, 0, 0;\n2: 1-63, 0, 0;\n")
    jpegtran(base, "q640x480p_each.jpg", "-scans", scans)

    # A restart marker every seven MCUs, which is not a whole row of them.
    jpegtran(base, "q640x480p_rst.jpg", "-progressive", "-restart", "7B")

    # No chroma subsampling, and a size that is not a multiple of a block.
    quadrants(322, 242).save(os.path.join(HERE, "q322x242p_444.jpg"), quality=75,
                             subsampling=0, progressive=True)

    quadrants(320, 240, "L").save(os.path.join(HERE, "q320x240p_grey.jpg"), quality=75,
                                  progressive=True)


def chunk(kind, data):
    return (struct.pack(">I", len(data)) + kind + data
            + struct.pack(">I", zlib.crc32(kind + data) & 0xFFFFFFFF))


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    return b if pb <= pc else c


def write_png(name, w, h, color_type, depth, rows, wbits=15, level=9, idat=8192, extra=b"",
              filters=(0, 1, 2, 3, 4)):
    """`rows` are unfiltered bytes; every row gets the next filter type."""
    channels = {0: 1, 2: 3, 3: 1, 4: 2, 6: 4}[color_type]
    bpp = max(1, channels * depth // 8)
    raw = bytearray()
    prev = bytearray(len(rows[0]))

    for y, row in enumerate(rows):
        f = filters[y % len(filters)]
        raw.append(f)
        for i, v in enumerate(row):
            a = row[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            pred = (0, a, b, (a + b) // 2, paeth(a, b, c))[f]
            raw.append((v - pred) & 0xFF)
        prev = row

    co = zlib.compressobj(level, zlib.DEFLATED, wbits)
    data = co.compress(bytes(raw)) + co.flush()

    out = b"\x89PNG\r\n\x1a\n"
    out += chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, depth, color_type, 0, 0, 0))
    out += chunk(b"tEXt", b"Comment\0a chunk nobody asked for")
    out += extra
    for at in range(0, len(data), idat):
        out += chunk(b"IDAT", data[at:at + idat])
    out += chunk(b"IEND", b"")

    with open(os.path.join(HERE, name), "wb") as f:
        f.write(out)


def pngs():
    rnd = random.Random(7)

    def noisy(img, amount):
        """Enough noise that the encoder needs literals, matches and every
        block type, little enough that the quadrants stay what they are."""
        px = img.load()
        for y in range(img.height):
            for x in range(img.width):
                p = px[x, y]
                if isinstance(p, int):
                    px[x, y] = max(0, min(255, p + rnd.randint(-amount, amount)))
                else:
                    px[x, y] = tuple(max(0, min(255, v + rnd.randint(-amount, amount)))
                                     for v in p[:3]) + tuple(p[3:])
        return img

    def rows_of(img):
        data = img.tobytes()
        n = len(data) // img.height
        return [bytearray(data[i * n:(i + 1) * n]) for i in range(img.height)]

    # A snapshot. The noise repeats every sixteen rows and so do the filters,
    # which is 30.7 KB of inflated data: the encoder refers back nearly the
    # whole window, sixty times over, and the file stays small.
    img = quadrants(640, 480)
    px = img.load()
    tile = [[tuple(rnd.randint(-12, 12) for _ in range(3)) for _ in range(640)]
            for _ in range(16)]
    for y in range(480):
        for x in range(640):
            px[x, y] = tuple(max(0, min(255, v + n)) for v, n in zip(px[x, y], tile[y % 16][x]))
    write_png("q640x480.png", 640, 480, 2, 8, rows_of(img), filters=(0, 1, 2, 4))

    # Through a 512 byte window, in small IDAT chunks.
    img = noisy(quadrants(160, 120), 12)
    write_png("q160x120_window512.png", 160, 120, 2, 8, rows_of(img), wbits=9, idat=97)

    # Stored blocks only.
    write_png("q80x60_stored.png", 80, 60, 2, 8, rows_of(noisy(quadrants(80, 60), 12)),
              level=0)

    # Alpha: a transparent band across the middle, which comes out black.
    img = noisy(quadrants(160, 120, "RGBA"), 12)
    px = img.load()
    for y in range(50, 70):
        for x in range(160):
            px[x, y] = px[x, y][:3] + (max(0, 255 - 26 * min(y - 50, 69 - y)),)
    write_png("q160x120_rgba.png", 160, 120, 6, 8, rows_of(img))

    # Sixteen bits a sample.
    img = noisy(quadrants(100, 75), 12)
    rows = []
    for row in rows_of(img):
        wide = bytearray()
        for v in row:
            wide += bytes((v, rnd.randint(0, 255)))
        rows.append(wide)
    write_png("q100x75_rgb16.png", 100, 75, 2, 16, rows)

    # Grey with alpha.
    img = noisy(quadrants(100, 75, "L"), 12)
    rows = []
    for y, row in enumerate(rows_of(img)):
        wide = bytearray()
        for x, v in enumerate(row):
            wide += bytes((v, 255 if (x // 25 + y // 25) % 2 else 128))
        rows.append(wide)
    write_png("q100x75_ga.png", 100, 75, 4, 8, rows)

    # A palette of four entries at two bits a pixel, one of them half
    # transparent, and a width that leaves the last byte of a row part used.
    w, h = 321, 240
    rows = []
    for y in range(h):
        row = bytearray((w * 2 + 7) // 8)
        for x in range(w):
            v = (1 if x >= w // 2 else 0) + (2 if y >= h // 2 else 0)
            row[x // 4] |= v << (6 - 2 * (x % 4))
        rows.append(row)
    plte = chunk(b"PLTE", bytes((255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255)))
    trns = chunk(b"tRNS", bytes((255, 255, 128)))
    write_png("q321x240_pal2.png", w, h, 3, 2, rows, extra=plte + trns)

    # One bit of grey: a checkerboard of single pixels, which averages to
    # mid-grey and which picking pixels would turn into stripes or a flat.
    w, h = 256, 256
    rows = []
    for y in range(h):
        rows.append(bytearray([0xAA if y % 2 else 0x55] * (w // 8)))
    write_png("checker256_grey1.png", w, h, 0, 1, rows)

    # Interlaced, which is refused.
    quadrants(64, 48).save(os.path.join(HERE, "q64x48_interlaced.png"))
    subprocess.run(["magick", os.path.join(HERE, "q64x48_interlaced.png"), "-interlace", "PNG",
                    os.path.join(HERE, "q64x48_interlaced.png")], check=True)


def main():
    with tempfile.TemporaryDirectory() as tmp:
        jpegs(tmp)
    pngs()


if __name__ == "__main__":
    main()

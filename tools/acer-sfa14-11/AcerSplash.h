// SPDX-License-Identifier: MIT
#pragma once

// Integer-only, shared by the firmware's GOP and the panel's write-only
// scanout. Scale from width so the mark keeps its size across the handoff.
static inline unsigned acerSplashSize(unsigned width) {
    return (width / 18u) & ~1u;
}

static inline unsigned acerSplashPixel(unsigned x, unsigned y, unsigned size) {
    // Four sub-pixel samples per axis in a 96-unit square.
    unsigned cover = 0;
    for (unsigned sy = 0; sy < 4; ++sy) {
        int v = (int)((8 * y + 2 * sy + 1) * 96 / size);
        for (unsigned sx = 0; sx < 4; ++sx) {
            int u = (int)((8 * x + 2 * sx + 1) * 96 / size) - 384;
            int edge = 2 * (u < 0 ? -u : u) - v;
            int leg = v >= 64 && v < 672 && edge >= -246 && edge <= 44;
            int bar = v >= 440 && v < 544 && u >= -112 && u <= 184;
            cover += leg || bar;
        }
    }
    return ((cover * 248u + 8u) / 16u) * 0x010101u;
}

static inline void acerSplashDraw(volatile unsigned *pixels, unsigned pitch, unsigned size) {
    for (unsigned y = 0; y < size; ++y)
        for (unsigned x = 0; x < size; ++x)
            pixels[y * pitch + x] = acerSplashPixel(x, y, size);
}

// WindowServer may select the native timing before its first surface exists.
// Keep the firmware mark centred even when the viewport changes underneath it.
static inline void acerSplashPlace(volatile unsigned *pixels, unsigned pitch, unsigned width,
                                   unsigned height, unsigned oldWidth, unsigned oldHeight) {
    if (oldWidth) {
        unsigned side = acerSplashSize(oldWidth);
        unsigned offset = ((oldHeight - side) / 2) * pitch + (oldWidth - side) / 2;
        for (unsigned y = 0; y < side; ++y)
            for (unsigned x = 0; x < side; ++x)
                pixels[offset + y * pitch + x] = 0;
    }
    unsigned size = acerSplashSize(width);
    unsigned origin = ((height - size) / 2) * pitch + (width - size) / 2;
    acerSplashDraw(pixels + origin, pitch, size);
}

// The owner's picture instead of the mark. boot-picture.sh writes it twice:
// as a BMP for the loader and as an entry of the firmware sidecar for the
// display driver. A file that is not exactly right leaves the screen alone.
static inline unsigned acerSplashRead(const unsigned char *at, unsigned bytes) {
    unsigned value = 0;
    while (bytes--) value = value << 8 | at[bytes];
    return value;
}

// Centre an uncompressed 24 or 32 bit BMP on a black screen.
static inline int acerSplashBmp(const unsigned char *file, unsigned long long size,
                                unsigned *pixels, unsigned width, unsigned height) {
    if (size < 54 || file[0] != 'B' || file[1] != 'M' || acerSplashRead(file + 2, 4) != size) return 0;
    const unsigned start = acerSplashRead(file + 10, 4), header = acerSplashRead(file + 14, 4);
    const unsigned w = acerSplashRead(file + 18, 4), tall = acerSplashRead(file + 22, 4);
    const unsigned topDown = tall >> 31, h = topDown ? 0u - tall : tall;
    const unsigned depth = acerSplashRead(file + 28, 2), image = acerSplashRead(file + 34, 4);
    if (header < 40 || start < 54 || start > size || header > start - 14) return 0;
    if (acerSplashRead(file + 26, 2) != 1 || (depth != 24 && depth != 32) || acerSplashRead(file + 30, 4)) return 0;
    if (!w || w > width || !h || h > height) return 0;
    const unsigned long long stride = ((unsigned long long)w * depth + 31) / 32 * 4;
    if (stride * h > size - start || (image && image != stride * h)) return 0;

    const unsigned left = (width - w) / 2, top = (height - h) / 2;
    for (unsigned y = 0; y < height; ++y, pixels += width) {
        for (unsigned x = 0; x < width; ++x) pixels[x] = 0;
        if (y < top || y - top >= h) continue;
        const unsigned char *in = file + start + stride * (topDown ? y - top : h - 1 - (y - top));
        for (unsigned x = 0; x < w; ++x, in += depth / 8) pixels[left + x] = acerSplashRead(in, 3);
    }
    return 1;
}

// Find an entry of the sidecar that tools/stage5-wifi/make-wifi-addon.py
// writes: the magic, u32 count, u64 length, then for each entry char
// name[48], u64 offset and u64 size.
static inline const unsigned char *acerSplashEntry(const unsigned char *sidecar, unsigned long long length,
                                                   const char *name, unsigned long long *size) {
    const char *magic = "NGPUADD2X1EW";
    if (length < 24 || length >> 32) return 0;
    if (acerSplashRead(sidecar + 16, 4) != length || acerSplashRead(sidecar + 20, 4)) return 0;
    for (unsigned i = 0; i < 12; ++i)
        if (sidecar[i] != magic[i]) return 0;
    const unsigned count = acerSplashRead(sidecar + 12, 4);
    if (count > (length - 24) / 64) return 0;
    for (unsigned e = 0; e < count; ++e) {
        const unsigned char *entry = sidecar + 24 + 64ull * e;
        unsigned i = 0;
        while (i < 48 && name[i] && entry[i] == name[i]) ++i;
        if (i == 48 || name[i] || entry[i]) continue;
        const unsigned offset = acerSplashRead(entry + 48, 4), bytes = acerSplashRead(entry + 56, 4);
        if (acerSplashRead(entry + 52, 4) || acerSplashRead(entry + 60, 4)) return 0;
        if (offset > length || bytes > length - offset) return 0;
        *size = bytes;
        return sidecar + offset;
    }
    return 0;
}

// The picture there: "ACERPIC1", u32 width, u32 height, a u32 offset for
// every row and one for the end, then the rows. A row is a list of spans from
// left to right: u16 column, u16 pixels, then blue, green and red of each.
// Everything else is black.
static inline int acerSplashValid(const unsigned char *picture, unsigned long long size,
                                  unsigned width, unsigned height) {
    const char *magic = "ACERPIC1";
    unsigned long long at = 20 + 4ull * height;
    if (size < at || size >> 32) return 0;
    for (unsigned i = 0; i < 8; ++i)
        if (picture[i] != magic[i]) return 0;
    if (acerSplashRead(picture + 8, 4) != width || acerSplashRead(picture + 12, 4) != height ||
        acerSplashRead(picture + 16, 4) != at) return 0;
    for (unsigned y = 0; y < height; ++y) {
        const unsigned end = acerSplashRead(picture + 20 + 4ull * y, 4);
        if (end < at || end > size) return 0;
        for (unsigned x = 0; at < end;) {
            if (end - at < 4) return 0;
            const unsigned first = acerSplashRead(picture + at, 2), count = acerSplashRead(picture + at + 2, 2);
            if (!count || first < x || first + count > width || 3 * count > end - at - 4) return 0;
            x = first + count;
            at += 4 + 3 * count;
        }
    }
    return at == size;
}

static inline void acerSplashRow(const unsigned char *picture, unsigned y, unsigned *line) {
    const unsigned char *at = picture + acerSplashRead(picture + 16 + 4ull * y, 4);
    const unsigned char *end = picture + acerSplashRead(picture + 20 + 4ull * y, 4);
    // Keep the compiler from using vector registers in the kernel.
#pragma clang loop vectorize(disable)
    for (unsigned x = acerSplashRead(picture + 8, 4); x--;) line[x] = 0;
    while (at < end) {
        unsigned *out = line + acerSplashRead(at, 2);
        unsigned count = acerSplashRead(at + 2, 2);
        at += 4;
#pragma clang loop vectorize(disable)
        for (; count--; at += 3) *out++ = acerSplashRead(at, 3);
    }
}

// The two source pixels next to the centre of target pixel i and the weight
// of the second in 1/256. The step is in 1/2^32 of a source pixel.
static inline unsigned acerSplashTap(unsigned i, unsigned long long step, unsigned count, unsigned *a, unsigned *b) {
    const unsigned long long centre = i * step + step / 2, half = 1ull << 31;
    const unsigned long long at = centre > half ? centre - half : 0;
    *a = (unsigned)(at >> 32);
    *b = *a + 1 < count ? *a + 1 : *a;
    return (unsigned)(at >> 24) & 255;
}

// Draw a valid picture over a whole canvas of pitch x rows: bilinear to
// width x height at the top left, black in the rest. The rows go from the last
// to the first: the loader's screen still shows the start of the same memory.
// `lines` holds two rows of the picture.
static inline void acerSplashPicture(const unsigned char *picture, unsigned *lines, volatile unsigned *pixels,
                                     unsigned pitch, unsigned rows, unsigned width, unsigned height) {
    const unsigned w = acerSplashRead(picture + 8, 4), h = acerSplashRead(picture + 12, 4);
    const unsigned long long stepX = ((unsigned long long)w << 32) / width;
    const unsigned long long stepY = ((unsigned long long)h << 32) / height;
    unsigned held[2] = {h, h};
    for (unsigned y = rows; y-- > 0;) {
        volatile unsigned *out = pixels + (unsigned long long)y * pitch;
        unsigned x = 0;
        if (y < height) {
            unsigned row[2];
            const unsigned v = acerSplashTap(y, stepY, h, &row[0], &row[1]);
            for (unsigned i = 0; i < 2; ++i) {
                if (held[row[i] & 1] == row[i]) continue;
                held[row[i] & 1] = row[i];
                acerSplashRow(picture, row[i], lines + (row[i] & 1) * w);
            }
            const unsigned *upper = lines + (row[0] & 1) * w, *lower = lines + (row[1] & 1) * w;
            for (; x < width; ++x) {
                unsigned a, b, pixel = 0;
                const unsigned u = acerSplashTap(x, stepX, w, &a, &b);
                if (upper[a] | upper[b] | lower[a] | lower[b])
                    for (unsigned c = 0; c < 24; c += 8) {
                        const unsigned over = (upper[a] >> c & 255) * (256 - u) + (upper[b] >> c & 255) * u;
                        const unsigned under = (lower[a] >> c & 255) * (256 - u) + (lower[b] >> c & 255) * u;
                        pixel |= (over * (256 - v) + under * v + 32768) >> 16 << c;
                    }
                out[x] = pixel;
            }
        }
        for (; x < pitch; ++x) out[x] = 0;
    }
}

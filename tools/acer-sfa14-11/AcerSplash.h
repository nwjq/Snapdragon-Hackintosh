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

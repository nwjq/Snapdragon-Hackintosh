// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdint>
#include <cstring>
#include "X1EScanoutUbwc.h"

int main()
{
    using x1e_gpu::validateScanoutUbwcGeom;
    // width, height, pixel offset, pixel stride, metadata stride, bytes: as computed by the Metal driver.
    struct { uint32_t w, h, off, pitch, meta; uint64_t size; } good[] = {
        {2944, 1840, 0x16000, 11776, 192, 21757952}, {3024, 1890, 0x17000, 12288, 192, 23490560},
        {2560, 1600, 0x13000, 10240, 192, 16461824}, {3456, 2160, 0x22000, 13824, 256, 29999104},
    };
    for (const auto &g : good) {
        assert(validateScanoutUbwcGeom(g.w, g.h, g.off, g.pitch, g.meta, g.size));
        assert(!validateScanoutUbwcGeom(g.w, g.h, g.off, g.pitch, g.meta, g.size - 4096));
        assert(!validateScanoutUbwcGeom(g.w, g.h, g.off - 0x8000, g.pitch, g.meta, g.size));
        assert(!validateScanoutUbwcGeom(g.w, g.h, g.off, g.w * 4 - 64, g.meta, g.size));
    }
    // 1890 rows occupy 1904: a buffer that ends at the last visible row is short.
    assert(!validateScanoutUbwcGeom(3024, 1890, 0x17000, 12288, 192, 0x17000 + 12288ull * 1890));
    assert(!validateScanoutUbwcGeom(4097, 1600, 0x40000, 16640, 320, 32u << 20));
    assert(!validateScanoutUbwcGeom(0xFFFFFFF0u, 16, 0x1000, 64, 64, 1u << 20));
    assert(!validateScanoutUbwcGeom(4096, 2560, 0x28000, 16384, 256, 42106880)); // over one 32 MiB slot
}

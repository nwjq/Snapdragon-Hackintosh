// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EDpuVideo.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <map>
#include <vector>
using namespace x1e_dpu_video;

static Frame nv12(uint32_t w, uint32_t h, uint32_t format = k420v)
{
    const uint64_t stride = (w * (tenBit(format) ? 2u : 1u) + 63) & ~63u;
    return {format, w, h, 0, stride * h, stride, stride};
}

int main()
{
    assert(frameBytes(nv12(1920, 1080)) == 1920u * 1620);
    assert(frameBytes(nv12(3840, 2160, kx420)) == 7680u * 3240);
    assert(!frameBytes(nv12(1920, 1080, 0x42475241)) && !frameBytes(nv12(1921, 1080)));
    Frame overlap = nv12(1920, 1080);
    overlap.chroma -= 64;
    assert(!frameBytes(overlap));

    // The halves cover the opening without gap or overlap, continue each other and keep even source columns.
    unsigned cases = 0;
    for (auto size : {Rect{0, 0, 1920, 1080}, Rect{0, 0, 3840, 2160}, Rect{0, 0, 1280, 720}, Rect{0, 0, 854, 480}})
        for (int x = 0; x < 1500; x += 37)
            for (int w = 300; x + w <= 3024; w += 91) {
                const Frame f = nv12(size.w, size.h);
                const int h = w * 9 / 16;
                if (h > 1800) continue;
                Plan p;
                if (!plan(f, size, {x, 20, w, h}, 3024, 1890, 2560, 1600, p)) { assert(size.w > w * 3); continue; }
                const Half &a = p.half[0], &b = p.half[1];
                assert(a.target.x * 3024 <= x * 2560 && (b.target.x + b.target.w) * 3024 >= (x + w) * 2560);
                assert(a.target.x + a.target.w == b.target.x && a.source.x + a.source.w == b.source.x);
                assert(!(b.source.x & 1) && !(a.source.w & 1) && !(b.source.w & 1));
                assert(a.source.x == 0 && b.source.x + b.source.w == size.w && a.source.h == size.h);
                // The join is within a pixel of where it belongs.
                const double at = double(b.target.x - a.target.x) * size.w / (a.target.w + b.target.w);
                assert(std::fabs(at - b.source.x) <= 0.51 * size.w / (a.target.w + b.target.w) + 1e-9);
                ++cases;
            }
    assert(cases > 1000);
    Plan p;
    assert(!plan(nv12(1920, 1080), {0, 0, 1920, 1080}, {2000, 0, 1100, 600}, 3024, 1890, 2560, 1600, p));
    assert(!plan(nv12(1920, 1080), {8, 0, 1920, 1080}, {0, 0, 1100, 600}, 3024, 1890, 2560, 1600, p));

    // Full screen 16:9, what the pipe gets.
    assert(plan(nv12(1920, 1080), {0, 0, 1920, 1080}, {0, 94, 3024, 1701}, 3024, 1890, 2560, 1600, p));
    std::map<uint32_t, uint32_t> reg;
    program(nv12(1920, 1080), p.half[1], 0x2000000, [&](uint32_t offset, uint32_t value) { reg[offset] = value; });
    assert(reg[0x00] == (1080u << 16 | 960) && reg[0x08] == 960 && reg[0x0c] >> 16 == 1441);
    assert((reg[0x10] & 0xffff) == 1280 && reg[0x18] == 0x2000000 + 1920 * 1080);
    assert(reg[0x30] == 0x0192923f && reg[0x118] == (540u << 16 | 480) && reg[0xa18] * 2 == reg[0xa10]);
    assert(reg[0xa04] == 0x83035001 && sourceFormat(kx420) == 0x0194d23f);

    // White, black and grey of either range come out as such, red as red.
    for (auto format : {k420v, k420f})
        for (uint32_t height : {1080u, 480u}) {
            const Matrix &m = matrix(nv12(height * 16 / 9 & ~1u, height, format));
            const bool full = fullRange(format);
            const double lo = full ? 0 : 64, range = full ? 1023 : 876, chroma = full ? 1023 : 896;
            const double kr = height >= 720 ? .2126 : .299, kb = height >= 720 ? .0722 : .114;
            for (double r : {0., .5, 1.})
                for (double g : {0., .5, 1.})
                    for (double b : {0., .5, 1.}) {
                        const double y = kr * r + (1 - kr - kb) * g + kb * b;
                        const double in[3] = {lo + y * range - lo, (b - y) / (2 - 2 * kb) * chroma, (r - y) / (2 - 2 * kr) * chroma};
                        const double want[3] = {r, g, b};
                        for (int i = 0; i < 3; ++i) {
                            double v = 0;
                            for (int j = 0; j < 3; ++j) v += m.m[i * 3 + j] / 512. * in[j];
                            assert(std::fabs(v / 1023 - want[i]) < .004);
                        }
                    }
        }
    for (int i = 0; i <= 256; ++i) {
        const double light = std::fmax(i / 256. / 16, std::pow(i / 256., 1.961));
        assert(std::fabs(kTone[i] / 4095. - (light <= .0031308 ? 12.92 * light : 1.055 * std::pow(light, 1 / 2.4) - .055)) < .0002);
    }
    std::vector<uint32_t> table[3];
    reg.clear();
    tone([&](uint32_t offset, uint32_t value) {
        reg[offset] = value;
        if (offset >= 0x1eb4 && offset <= 0x1ebc) table[(offset - 0x1eb4) / 4].push_back(value);
    });
    for (auto &channel : table) assert(channel.size() == 128 && channel[127] == (uint32_t(kTone[255]) << 16 | kTone[254]));
    assert(reg[0x1d00] == 0x100 && reg[0x1ec4] == 4095 && reg[0x1ecc] == 4095);
    printf("%u placements\n", cases);
}

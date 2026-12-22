// SPDX-License-Identifier: MIT
// Simulate the SFA14-11 boot framebuffer on the arm64 control Mac.
#include <array>
#include <cassert>
#include <cstdint>

static std::array<uint32_t, 0x46000/4> mdp;
static unsigned ticks;
static void IOSleep(unsigned) {
    if (++ticks >= 2) mdp[0x15018/4] = 0;
}
#define ACER_PANEL_TEST
#include "AcerPanel.h"
#include "AcerSplash.h"

int main()
{
    using namespace acer_panel;
    // Rendering a new timing into the same allocation must erase the old
    // mark without shifting it off centre or writing past the last row.
    static std::array<unsigned, largest.w * largest.h + 1> screen;
    screen.back() = 0x4321;
    Canvas previous{0, 0};
    for (const auto &next : presets) {
        acerSplashPlace(screen.data(), largest.w, next.w, next.h, previous.w, previous.h);
        const auto size = acerSplashSize(next.w);
        const auto origin = (next.h - size) / 2 * largest.w + (next.w - size) / 2;
        for (unsigned y = 0; y < size; ++y)
            for (unsigned x = 0; x < size; ++x) {
                auto &pixel = screen[origin + y * largest.w + x];
                assert(pixel == acerSplashPixel(x, y, size));
                pixel = 0;
            }
        for (unsigned i = 0; i < largest.w * largest.h; ++i)
            assert(!screen[i]);
        assert(screen.back() == 0x4321);
        acerSplashDraw(screen.data() + origin, largest.w, size);
        previous = next;
    }
    mdp[0x15000/4] = mdp[0x15004/4] = 0x100002d;
    mdp[0x44004/4] = mdp[0x45004/4] = 0x06400500;
    for (unsigned i = 0; i < 2; i++) {
        auto p = mdp.data() + (0x4000 + i*0x2000)/4;
        p[0] = 0x030b02a8;
        p[2] = i*680;
        p[3] = 0x05ba0500;
        p[4] = (67 << 16) | (i*1280);
        p[5] = base;
        p[9] = 5440;
        p[12] = 0x237ff;
    }
    const auto initial = mdp;
    assert(canvasFor(1).w == hidpi.w && canvasFor(1512).h == 1890);
    for (Canvas c : {native, hidpi, canvasFor(1800), canvasFor(1352), canvasFor(1144)}) {
        mdp = initial;
        ticks = 0;
        assert(!configure(mdp.data(), c));
        assert(ticks == 2);
        for (unsigned i = 0; i < 2; ++i) {
            auto p = mdp.data() + (0x4000 + i*0x2000)/4;
            assert(p[0] == ((c.h << 16) | (c.w/2)) && p[2] == i*(c.w/2));
            assert(p[3] == 0x06400500 && p[4] == i*1280);
            assert(p[5] == base && p[9] == c.stride());
            assert((p[0xa04/4] & 1) == (c.w != width));
            if (c.w != width) {
                assert(p[0xa40/4] == p[0] && p[0xa48/4] == p[3]);
                assert(p[0xa10/4] == p[0xa14/4] && p[0xa10/4] == (uint64_t(c.w) << 21)/width);
            }
        }
    }
    // One fixed-pitch allocation with the active image anchored at the top left.
    mdp = initial;
    assert(!configure(mdp.data(), hidpi, largest.stride()));
    const unsigned before = ticks;
    assert(!configure(mdp.data(), largest, largest.stride(), true, 0x100002d, 0x100002d, true, true));
    assert(ticks == before && !mdp[0x15018 / 4]);
    assert(mdp[0x4000 / 4] == (largest.h << 16 | largest.w / 2));
    assert(mdp[0x6008 / 4] == largest.w / 2);
    for (auto c : {presets[1], presets[3], presets[2], presets[0]}) {
        ticks = 0;
        assert(!configure(mdp.data(), c, largest.stride(), true));
        for (unsigned i = 0; i < 2; ++i) {
            auto p = mdp.data() + (0x4000 + i*0x2000)/4;
            assert(p[0] == ((c.h << 16) | c.w/2) && p[2] == i*c.w/2);
            assert(p[9] == 14400 && p[3] == 0x06400500 && p[4] == i*1280);
        }
    }
    for (unsigned i = 0; i < presetCount; ++i) {
        assert(presetIndex(presets[i].w, presets[i].h) == i && fetchSize(presets[i]) == (presets[i].h << 16 | presets[i].w / 2));
        const auto area = copyArea(i, largest);
        assert(area.w == presets[i].w && area.h == presets[i].h);
        assert((area.h - 1) * largest.stride() + area.stride() <= largest.h * largest.stride());
        assert(copyArea(i, native).w == native.w && copyArea(i, native).h == native.h);
        assert(scanRows(0, area.h, area.h).end == height);
        assert(scanRows(area.h, largest.h, area.h).end == 0);
        // For every physical line both contributing source rows must cover it.
        const auto step = (uint64_t(area.w) << 21) / width;
        for (unsigned line = 0; line < height; ++line) {
            const unsigned row = (step * line) >> 21;
            for (unsigned y : {row, row + 1}) {
                if (y >= area.h) continue;
                auto visible = scanRows(y, y + 1, area.h);
                assert(visible.first <= line && line < visible.end && visible.end <= height);
            }
        }
    }
    assert(copyArea(UINT32_MAX, largest).w == largest.w && copyArea(presetCount, largest).h == largest.h);
    assert(scanRows(35, 36, height).first == 35 && scanRows(35, 36, height).end == 36);
    assert(!scanRows(5, 5, 0).end && !scanRows(5, 4, 1430).end);
    const auto saved = mdp;
    assert(configure(mdp.data(), largest, hidpi.stride(), true) && mdp == saved);
    // A live flip can change the stride and enable overlays on both mixers.
    constexpr unsigned cursor = 0x100002d | 6u << 18;
    mdp[0x15000/4] = mdp[0x15004/4] = cursor;
    auto resize = [&]() {
        return configure(mdp.data(), largest, largest.stride(), true, cursor, cursor, true);
    };
    for (unsigned slot = 0; slot < 4; ++slot) {
        const unsigned address = 0x10000000 + (slot << 25);
        mdp[0x4014/4] = mdp[0x6014/4] = address;
        mdp[0x4024/4] = mdp[0x6024/4] = 14592;
        mdp[0x15018/4] = 3;
        ticks = 0;
        assert(!resize());
        for (auto pipe : {0x4000, 0x6000}) {
            assert(mdp[(pipe+20)/4] == address && mdp[(pipe+36)/4] == 14592);
        }
    }
    auto reject = [&]() {
        const auto before = mdp;
        assert(resize() && mdp == before);
    };
    mdp[0x6014/4] = 0x12000000;
    reject();
    mdp[0x4014/4] = mdp[0x6014/4] = 0x18000000; // cursor allocation
    reject();
    mdp[0x4014/4] = mdp[0x6014/4] = 0x10001000;
    reject();
    mdp[0x4014/4] = mdp[0x6014/4] = 0x10000000;
    mdp[0x4024/4] = mdp[0x6024/4] = 16384;
    reject();
    // Leaving a frame drawn for a smaller timing: only the flip that also brings a wider frame may do it.
    mdp[0x4024/4] = mdp[0x6024/4] = 9216;
    reject();
    assert(!configure(mdp.data(), largest, largest.stride(), true, cursor, cursor, true, true));
    assert(mdp[0x4000/4] == fetchSize(largest) && mdp[0x4014/4] == 0x10000000);
    mdp[0x4024/4] = mdp[0x6024/4] = 9088;
    assert(configure(mdp.data(), largest, largest.stride(), true, cursor, cursor, true, true));
    // A compressed frame starts at the slot base with its metadata.
    mdp[0x4024/4] = mdp[0x6024/4] = 14592;
    for (auto pipe : {0x4000, 0x6000}) {
        mdp[(pipe+20)/4] = 0x12025000;
        mdp[(pipe+28)/4] = 0x12000000;
        mdp[(pipe+48)/4] = ubwcFormat;
    }
    ticks = 0;
    assert(!resize());
    for (auto pipe : {0x4000, 0x6000})
        assert(mdp[(pipe+20)/4] == 0x12025000 && mdp[(pipe+28)/4] == 0x12000000 &&
               mdp[(pipe+36)/4] == 14592 && mdp[(pipe+48)/4] == ubwcFormat);
    mdp[0x6030/4] = 0x237ff; // one pipe of each kind
    reject();
    mdp[0x6030/4] = ubwcFormat;
    mdp[0x401c/4] = 0x12001000;
    reject();
    mdp[0x401c/4] = 0x14000000;
    reject();
    mdp = initial;
    mdp[0x6014/4] = 0;
    const auto unknown = mdp;
    assert(configure(mdp.data(), hidpi) && mdp == unknown);
}

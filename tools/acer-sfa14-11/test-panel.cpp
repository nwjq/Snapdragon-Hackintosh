// SPDX-License-Identifier: MIT
// Simulate the SFA14-11 boot framebuffer on the arm64 control Mac.
#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

static std::array<uint32_t, 0x46000/4> mdp;
static unsigned ticks;
static void IOSleep(unsigned) {
    if (++ticks >= 2) mdp[0x15018/4] = 0;
}
#define ACER_PANEL_TEST
#include "AcerPanel.h"
#include "AcerSplash.h"

using Bytes = std::vector<unsigned char>;
using Pixels = std::vector<unsigned>;
static void put(Bytes &b, size_t at, uint64_t value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; ++i) b.at(at + i) = value >> 8 * i;
}
static unsigned roll() {
    static unsigned state = 1;
    return (state = state * 1103515245u + 12345u) >> 8;
}

// Build with -fsanitize=address,undefined to see a read or write past the end:
// each file below is a copy of exactly its own size.
static void testBmp() {
    constexpr unsigned W = 16, H = 10, untouched = 0x5a5a5a5a;
    Pixels screen(W * H);
    auto load = [&](const Bytes &file) {
        const Bytes copy(file);
        std::fill(screen.begin(), screen.end(), untouched);
        const bool drawn = acerSplashBmp(copy.data(), copy.size(), screen.data(), W, H);
        for (auto pixel : screen) assert(drawn ? !(pixel >> 24) : pixel == untouched);
        return drawn;
    };
    auto colour = [](unsigned x, unsigned y) { return 0x102030u + x * 0x070503 + y * 0x010b0d; };
    auto make = [&](unsigned w, unsigned h, unsigned depth, bool topDown) {
        const unsigned stride = (w * depth + 31) / 32 * 4;
        Bytes file(54 + stride * h);
        file[0] = 'B', file[1] = 'M', file[26] = 1, file[28] = depth;
        put(file, 2, file.size(), 4), put(file, 10, 54, 4), put(file, 14, 40, 4);
        put(file, 18, w, 4), put(file, 22, topDown ? 0u - h : h, 4);
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x)
                put(file, 54 + stride * (topDown ? y : h - 1 - y) + x * depth / 8, colour(x, y) | 0xff000000, depth / 8);
        return file;
    };
    for (unsigned depth : {24, 32})
        for (bool topDown : {false, true})
            for (auto size : {std::array<unsigned, 2>{W, H}, {5, 3}, {1, 1}, {W - 1, H}}) {
                const auto [w, h] = size;
                const Bytes file = make(w, h, depth, topDown);
                assert(load(file));
                for (unsigned y = 0; y < H; ++y)
                    for (unsigned x = 0; x < W; ++x) {
                        const unsigned u = x - (W - w) / 2, v = y - (H - h) / 2;
                        assert(screen[y * W + x] == (u < w && v < h ? colour(u, v) : 0));
                    }
                for (size_t n = 0; n < file.size(); ++n) {
                    Bytes cut(file.begin(), file.begin() + n);
                    assert(!load(cut));
                    if (n < 6) continue;
                    put(cut, 2, n, 4); // the header agrees, the pixels do not
                    assert(!load(cut));
                }
                for (unsigned at = 0; at < 54; ++at)
                    for (unsigned value = 0; value < 256; ++value) {
                        Bytes bad(file);
                        bad[at] = value;
                        load(bad);
                    }
                for (unsigned i = 0; i < 2000; ++i) {
                    Bytes bad(file);
                    for (unsigned n = roll() % 6 + 1; n--;) bad[roll() % 54] = roll();
                    load(bad);
                }
            }
    assert(!load(make(W + 1, H, 24, false)) && !load(make(W, H + 1, 32, true)));
    struct { unsigned at, bytes; uint64_t value; } odd[] = {
        {0, 1, 'X'}, {2, 4, 0}, {10, 4, 53}, {10, 4, 0xffffffff}, {14, 4, 12}, {14, 4, 41}, {18, 4, 0}, {18, 4, 0xffffffff},
        {22, 4, 0}, {22, 4, 0x80000000}, {26, 2, 0}, {26, 2, 0x101}, {28, 2, 16}, {28, 2, 0x118}, {30, 4, 3}, {34, 4, 1}};
    for (const auto &field : odd) {
        Bytes bad = make(W, H, 24, false);
        put(bad, field.at, field.value, field.bytes);
        assert(!load(bad));
    }
}

static Bytes pack(const Pixels &pixels, unsigned w, unsigned h) {
    Bytes out(20 + 4 * h);
    std::copy_n("ACERPIC1", 8, out.begin());
    put(out, 8, w, 4), put(out, 12, h, 4), put(out, 16, out.size(), 4);
    for (unsigned y = 0; y < h; ++y) {
        const unsigned *row = &pixels[y * w];
        for (unsigned x = 0, end; x < w; x = end + 1) {
            for (end = x; end < w && row[end]; ++end) {}
            if (end == x) continue;
            const size_t at = out.size();
            out.resize(at + 4 + 3 * (end - x));
            put(out, at, x, 2), put(out, at + 2, end - x, 2);
            for (unsigned i = x; i < end; ++i) put(out, at + 4 + 3 * (i - x), row[i], 3);
        }
        put(out, 20 + 4 * y, out.size(), 4);
    }
    return out;
}
static Pixels unpack(const Bytes &picture, unsigned w, unsigned h) {
    Pixels out(w * h);
    for (unsigned y = 0; y < h; ++y) acerSplashRow(picture.data(), y, &out[y * w]);
    return out;
}

static void testPictureFile() {
    constexpr unsigned W = 12, H = 7;
    Pixels pixels(W * H);
    for (auto &pixel : pixels) pixel = roll() % 3 ? roll() & 0xffffff : 0;
    std::fill_n(&pixels[2 * W], W, 0u);        // an empty row
    std::fill_n(&pixels[3 * W], W, 0xffffffu); // a full one
    const Bytes file = pack(pixels, W, H);
    // Exact sizes again: two source rows, and a canvas a bit wider and higher than the picture on it.
    auto check = [](const Bytes &data) {
        const Bytes copy(data);
        if (!acerSplashValid(copy.data(), copy.size(), W, H)) return false;
        Pixels lines(2 * W), canvas(17 * 11);
        acerSplashPicture(copy.data(), lines.data(), canvas.data(), 17, 11, 15, 9);
        return true;
    };
    assert(check(file) && unpack(file, W, H) == pixels);
    assert(!acerSplashValid(file.data(), file.size(), W + 1, H) && !acerSplashValid(file.data(), file.size(), W, H - 1));
    for (size_t n = 0; n < file.size(); ++n) {
        Bytes cut(file.begin(), file.begin() + n);
        assert(!check(cut));
        if (n < 20 + 4 * H) continue;
        for (unsigned y = 0; y <= H; ++y) // offsets that agree with the shorter file
            if (acerSplashRead(&cut[16 + 4 * y], 4) > n) put(cut, 16 + 4 * y, n, 4);
        check(cut);
    }
    Bytes longer(file);
    longer.push_back(0);
    assert(!check(longer));
    for (size_t at = 0; at < file.size(); ++at)
        for (unsigned value = 0; value < 256; ++value) {
            Bytes bad(file);
            bad[at] = value;
            assert(!check(bad) || value == file[at] || at >= 20); // a moved row can be another valid picture
        }
    for (unsigned i = 0; i < 20000; ++i) {
        Bytes bad(file);
        for (unsigned n = roll() % 6 + 1; n--;) bad[roll() % bad.size()] = roll();
        check(bad);
    }

    // The same file as the second entry of a sidecar.
    Bytes sidecar(24 + 64 * 3 + 40 + file.size());
    std::copy_n("NGPUADD2X1EW", 12, sidecar.begin());
    put(sidecar, 12, 3, 4), put(sidecar, 16, sidecar.size(), 8);
    const char *names[] = {"amss.bin", "boot-picture.bin", "boot-picture.bin2"};
    const size_t offsets[] = {216, 256, 236}, sizes[] = {20, file.size(), 0};
    for (unsigned i = 0; i < 3; ++i) {
        std::copy_n(names[i], std::char_traits<char>::length(names[i]), &sidecar[24 + 64 * i]);
        put(sidecar, 72 + 64 * i, offsets[i], 8), put(sidecar, 80 + 64 * i, sizes[i], 8);
    }
    std::copy(file.begin(), file.end(), sidecar.begin() + 256);
    auto find = [](const Bytes &data, const char *name) {
        const Bytes copy(data);
        unsigned long long size = 0;
        const unsigned char *entry = acerSplashEntry(copy.data(), copy.size(), name, &size);
        if (!entry) return Bytes{};
        assert(entry >= copy.data() && entry + size <= copy.data() + copy.size());
        return Bytes(entry, entry + size);
    };
    assert(find(sidecar, names[1]) == file && find(sidecar, names[0]).size() == 20);
    assert(find(sidecar, "boot").empty() && find(sidecar, "").empty());
    for (size_t n = 0; n < sidecar.size(); ++n) {
        Bytes cut(sidecar.begin(), sidecar.begin() + n);
        assert(find(cut, names[1]).empty());
        if (n < 24) continue;
        put(cut, 16, n, 8);
        assert(find(cut, names[1]).empty());
    }
    for (size_t at = 0; at < 216; ++at)
        for (unsigned value = 0; value < 256; ++value) {
            Bytes bad(sidecar);
            bad[at] = value;
            find(bad, names[1]);
        }
}

// Compare the canvas with plain floating point, then shrink it to the panel
// again by area and compare that with the picture.
static void testScale(const Bytes &file, acer_panel::Canvas canvas, unsigned pitch, unsigned rows, bool print) {
    using namespace acer_panel;
    constexpr unsigned guard = 0xdeadbeef, stale = 0x123456;
    assert(acerSplashValid(file.data(), file.size(), width, height));
    const Pixels source = unpack(file, width, height);
    Pixels lines(2 * width), screen(pitch * (rows + 2), stale);
    std::fill_n(screen.begin(), pitch, guard);
    std::fill_n(screen.end() - pitch, pitch, guard);
    unsigned *top = &screen[pitch];
    acerSplashPicture(file.data(), lines.data(), top, pitch, rows, canvas.w, canvas.h);
    assert(std::count(screen.begin(), screen.begin() + pitch, guard) == pitch);
    assert(std::count(screen.end() - pitch, screen.end(), guard) == pitch);
    auto axis = [](unsigned i, unsigned from, unsigned to) {
        const double at = std::clamp((i + 0.5) * from / to - 0.5, 0.0, from - 1.0);
        const unsigned a = at;
        return std::pair<std::array<unsigned, 2>, double>{{a, std::min(a + 1, from - 1)}, at - a};
    };
    const unsigned skip = print ? 1 : 3;
    for (unsigned y = 0; y < rows; y += skip)
        for (unsigned x = 0; x < pitch; x += skip) {
            const unsigned pixel = top[y * pitch + x];
            if (x >= canvas.w || y >= canvas.h) {
                assert(!pixel);
                continue;
            }
            const auto [column, u] = axis(x, width, canvas.w);
            const auto [row, v] = axis(y, height, canvas.h);
            const unsigned near[] = {source[row[0] * width + column[0]], source[row[0] * width + column[1]],
                                     source[row[1] * width + column[0]], source[row[1] * width + column[1]]};
            assert((near[0] | near[1] | near[2] | near[3]) || !pixel);
            for (unsigned c = 0; c < 24; c += 8) {
                auto level = [c](unsigned p) { return double(p >> c & 255); };
                const double exact = (level(near[0]) * (1 - u) + level(near[1]) * u) * (1 - v) +
                                     (level(near[2]) * (1 - u) + level(near[3]) * u) * v;
                assert(std::fabs(level(pixel) - exact) < 2);
            }
        }
    assert(top[0] == source.front() && top[canvas.w - 1] == source[width - 1]);
    assert(top[(canvas.h - 1) * pitch] == source[(height - 1) * width]);
    assert(top[(canvas.h - 1) * pitch + canvas.w - 1] == source.back());
    if (!print) return;

    std::vector<double> back(width * height * 3);
    for (unsigned y = 0; y < canvas.h; ++y)
        for (unsigned x = 0; x < canvas.w; ++x) {
            const unsigned pixel = top[y * pitch + x];
            if (!pixel) continue;
            auto share = [](unsigned i, unsigned from, unsigned to, unsigned part) { // of target pixel i / from * to + part
                const double a = double(i) * to / from, b = double(i + 1) * to / from, edge = std::floor(a) + part;
                return std::max(0.0, std::min(b, edge + 1) - std::max(a, edge));
            };
            for (unsigned j = 0; j < 3; ++j)
                for (unsigned i = 0; i < 3; ++i) {
                    const unsigned q = unsigned(double(x) * width / canvas.w) + i, r = unsigned(double(y) * height / canvas.h) + j;
                    const double weight = share(x, canvas.w, width, i) * share(y, canvas.h, height, j);
                    if (weight > 0 && q < width && r < height)
                        for (unsigned c = 0; c < 3; ++c) back[(r * width + q) * 3 + c] += weight * (pixel >> 8 * c & 255);
                }
        }
    double sum = 0, lit = 0, worst = 0;
    size_t count = 0;
    for (size_t i = 0; i < source.size(); ++i)
        for (unsigned c = 0; c < 3; ++c) {
            const double error = std::fabs(back[i * 3 + c] - (source[i] >> 8 * c & 255));
            sum += error, worst = std::max(worst, error);
            if (source[i]) lit += error, ++count;
        }
    printf("%ux%u: mean error %.3f, %.2f where the picture is not black, maximum %.0f of 255\n",
           canvas.w, canvas.h, sum / back.size(), lit / count, worst);
}

int main(int argc, char **argv)
{
    using namespace acer_panel;
    testBmp();
    testPictureFile();
    // Coloured blocks in the corners and the centre, and a line of almost black.
    Pixels picture(width * height);
    auto block = [&](unsigned x, unsigned y, unsigned w, unsigned h, unsigned colour) {
        for (unsigned i = 0; i < w * h; ++i) picture[(y + i / w) * width + x + i % w] = colour;
    };
    block(0, 0, 40, 30, 0xff0000), block(width - 40, 0, 40, 30, 0x00ff00);
    block(0, height - 30, 40, 30, 0x0000ff), block(width - 40, height - 30, 40, 30, 0xffff00);
    block(width / 2 - 20, height / 2 - 20, 40, 40, 0xffffff), block(300, 200, 1960, 1, 0x010203);
    const Bytes blocks = pack(picture, width, height);
    testScale(blocks, native, native.w, native.h, false);
    for (auto canvas : presets) {
        testScale(blocks, canvas, largest.w, largest.h, false);
        Pixels lines(2 * width), screen(canvas.w * canvas.h);
        acerSplashPicture(blocks.data(), lines.data(), screen.data(), canvas.w, canvas.h, canvas.w, canvas.h);
        // Where a pixel of the picture lands on the canvas.
        auto at = [&](unsigned x, unsigned y) {
            return screen[(2 * y + 1) * canvas.h / (2 * height) * canvas.w + (2 * x + 1) * canvas.w / (2 * width)];
        };
        assert(at(20, 15) == 0xff0000 && at(width - 21, 15) == 0x00ff00 && at(20, height - 16) == 0x0000ff);
        assert(at(width - 21, height - 16) == 0xffff00 && at(width / 2, height / 2) == 0xffffff);
        for (unsigned d : {22, 18}) // just outside and just inside of the centre block, on all four sides
            for (auto side : {at(width / 2 - 1 - d, height / 2), at(width / 2 + d, height / 2),
                              at(width / 2, height / 2 - 1 - d), at(width / 2, height / 2 + d)})
                assert(side == (d > 20 ? 0 : 0xffffff));
    }
    if (argc > 1) { // boot-picture.bin from boot-picture.sh
        std::ifstream in(argv[1], std::ios::binary);
        const Bytes file{std::istreambuf_iterator<char>(in), {}};
        for (auto canvas : presets) testScale(file, canvas, largest.w, largest.h, true);
    }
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

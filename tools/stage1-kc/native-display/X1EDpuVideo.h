// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// A 4:2:0 video frame on two display pipes of its own. CoreAnimation can hand the frames of a video over as they come from the
// decoder and leave a transparent opening in the desktop above them. Then neither the GPU nor the desktop has to be touched
// for a new frame. The pipes convert the colours and scale.
//
// Two pipes, because one cannot fetch and scale a full screen picture within a scan line. The halves meet on an even source
// column, and each gets the scale that makes its own ends exact, so that they are continuous where they meet.
namespace x1e_dpu_video {

struct Rect { int32_t x, y, w, h; };

struct Frame {
    uint32_t format, width, height;
    uint64_t luma, chroma;                  // from the start of the mapping
    uint64_t lumaStride, chromaStride;
};

constexpr uint32_t k420v = 0x34323076, k420f = 0x34323066, kx420 = 0x78343230, kxf20 = 0x78663230;

constexpr bool supported(uint32_t format)
{
    return format == k420v || format == k420f || format == kx420 || format == kxf20;
}
constexpr bool tenBit(uint32_t format) { return format == kx420 || format == kxf20; }
constexpr bool fullRange(uint32_t format) { return format == k420f || format == kxf20; }

// Bytes to map, 0 if the pipes cannot fetch the frame.
constexpr uint64_t frameBytes(const Frame &f)
{
    const uint64_t row = uint64_t(f.width) * (tenBit(f.format) ? 2 : 1);
    if (!supported(f.format) || f.width < 64 || f.height < 64 || f.width > 4096 || f.height > 4096 ||
        ((f.width | f.height) & 1) || f.lumaStride < row || f.chromaStride < row || f.lumaStride > 0xffff ||
        f.chromaStride > 0xffff || f.luma >= 1ull << 28 || f.chroma >= 1ull << 28 || ((f.luma | f.chroma) & 63) ||
        f.chroma < f.luma + f.lumaStride * f.height)
        return 0;
    return f.chroma + f.chromaStride * (f.height / 2);
}

// Plain layout of what one pipe shows: a part of the frame, and where on the panel.
struct Half { Rect source, target; };
struct Plan { Half half[2]; };

// `target` is in the coordinates of a desktop of `desktopW` by `desktopH`, which the panel shows scaled as a whole.
inline bool plan(const Frame &f, Rect source, Rect target, uint32_t desktopW, uint32_t desktopH, uint32_t panelW,
                 uint32_t panelH, Plan &out)
{
    if (!frameBytes(f) || !desktopW || !desktopH || desktopW > 8192 || desktopH > 8192 || !panelW || !panelH ||
        source.x < 0 || source.y < 0 || source.w < 64 || source.h < 64 || source.w > 8192 || source.h > 8192 ||
        uint32_t(source.x + source.w) > f.width || uint32_t(source.y + source.h) > f.height || target.w < 1 ||
        target.h < 1 || target.x < 0 || target.y < 0 || target.x > int32_t(desktopW) - target.w ||
        target.y > int32_t(desktopH) - target.h)
        return false;
    // Outwards, so that no edge of the opening stays uncovered.
    auto down = [](int32_t v, uint32_t to, uint32_t from) { return int32_t(uint64_t(v) * to / from); };
    auto up = [](int32_t v, uint32_t to, uint32_t from) { return int32_t((uint64_t(v) * to + from - 1) / from); };
    const int32_t x0 = down(target.x, panelW, desktopW), x1 = up(target.x + target.w, panelW, desktopW);
    const int32_t y0 = down(target.y, panelH, desktopH), y1 = up(target.y + target.h, panelH, desktopH);
    const int32_t sx = source.x & ~1, sy = source.y & ~1;
    const int32_t sw = (source.x + source.w - sx) & ~1, sh = (source.y + source.h - sy) & ~1;
    const int32_t sourceMid = (sw / 2) & ~1;
    const int32_t mid = x0 + int32_t((int64_t(sourceMid) * (x1 - x0) + sw / 2) / sw);
    out.half[0] = {{sx, sy, sourceMid, sh}, {x0, y0, mid - x0, y1 - y0}};
    out.half[1] = {{sx + sourceMid, sy, sw - sourceMid, sh}, {mid, y0, x1 - mid, y1 - y0}};
    for (const Half &h : out.half)      // within what the bilinear filter can do: a quarter to eight times the size
        if (h.target.w < 16 || h.target.h < 16 || h.source.w > h.target.w * 4 || h.source.h > h.target.h * 4 ||
            h.target.w > h.source.w * 8 || h.target.h > h.source.h * 8)
            return false;
    return true;
}

// Colour conversion for the pipe's 10 bit CSC block, 4.9 fixed point, rows R G B, columns Y Cb Cr.
struct Matrix { int16_t m[9]; };
constexpr Matrix k709Limited{{596, 0, 918, 596, -109, -273, 596, 1082, 0}};
constexpr Matrix k709Full{{512, 0, 806, 512, -96, -240, 512, 950, 0}};
constexpr Matrix k601Limited{{596, 0, 817, 596, -201, -416, 596, 1033, 0}};
constexpr Matrix k601Full{{512, 0, 718, 512, -176, -366, 512, 907, 0}};

constexpr const Matrix &matrix(const Frame &f)
{
    return f.height >= 720 ? (fullRange(f.format) ? k709Full : k709Limited) : (fullRange(f.format) ? k601Full : k601Limited);
}

constexpr uint32_t sourceFormat(uint32_t format)
{
    // 4:2:0 in two planes, two bytes a chroma pair, through the CSC. 10 bit samples are in the upper bits of 16.
    return 0x01800000u | 0x00100000u | 0x9000u | 0x200u | 0x3fu | (tenBit(format) ? 0x44000u : 0x20000u);
}

// Every register of a pipe that depends on the frame. `write` takes the offset in the pipe and the value.
template <typename Write>
inline void program(const Frame &f, const Half &h, uint32_t iova, Write write)
{
    auto pack = [](uint32_t high, uint32_t low) { return high << 16 | low; };
    const uint32_t size = pack(h.source.h, h.source.w), chroma = pack(h.source.h / 2, h.source.w / 2);
    const uint32_t out = pack(h.target.h, h.target.w);
    const uint32_t stepX = uint32_t((uint64_t(h.source.w) << 21) / uint32_t(h.target.w));
    const uint32_t stepY = uint32_t((uint64_t(h.source.h) << 21) / uint32_t(h.target.h));
    write(0x00u, size);
    write(0x04u, pack(f.height, f.width));
    write(0x08u, pack(h.source.y, h.source.x));
    write(0x0cu, out);
    write(0x10u, pack(h.target.y, h.target.x));
    write(0x14u, iova + uint32_t(f.luma));
    write(0x18u, iova + uint32_t(f.chroma));
    write(0x1cu, 0u);
    write(0x20u, 0u);
    write(0x24u, pack(uint32_t(f.chromaStride), uint32_t(f.lumaStride)));
    write(0x28u, 0u);
    write(0x30u, sourceFormat(f.format));
    write(0x34u, 0x0201u);                  // Cb, then Cr
    write(0x38u, 1u << 31);                 // the pixel counts below apply
    write(0x44u, 0u);                       // not compressed
    for (uint32_t plane = 0; plane < 3; ++plane) {
        write(0x100u + plane * 0x10u, 0u);
        write(0x104u + plane * 0x10u, 0u);
        write(0x108u + plane * 0x10u, plane == 1 ? chroma : size);
    }
    write(0x170u, 0u);                      // one rectangle
    // The scaler, bilinear, also when the size stays the same, because the chroma always has to be doubled.
    write(0xa10u, stepX);
    write(0xa14u, stepY);
    write(0xa18u, stepX / 2);
    write(0xa1cu, stepY / 2);
    write(0xa20u, 0x02040204u);
    write(0xa40u, size);
    write(0xa44u, chroma);
    write(0xa48u, out);
    for (uint32_t phase = 0xa90u; phase < 0xaa0u; phase += 4) write(phase, 0u);
    write(0xa04u, 1u << 31 | 3u << 24 | 3u << 16 | 1u << 12 | 1u | (tenBit(f.format) ? 0u : 1u << 14));
    // The colours: matrix, limits before and after it, offsets before and after it, all in 10 bits.
    const Matrix &m = matrix(f);
    auto coefficient = [&m](unsigned i) { return uint32_t(m.m[i]) & 0x1fffu; };
    for (uint32_t i = 0; i < 4; ++i) write(0x1a04u + i * 4, pack(coefficient(i * 2 + 1), coefficient(i * 2)));
    write(0x1a14u, coefficient(8));
    const bool full = fullRange(f.format);
    write(0x1a18u, full ? 0x3ffu : pack(0x40u, 0x3acu));
    write(0x1a1cu, full ? 0x3ffu : pack(0x40u, 0x3c0u));
    write(0x1a20u, full ? 0x3ffu : pack(0x40u, 0x3c0u));
    for (uint32_t i = 0; i < 3; ++i) write(0x1a24u + i * 4, 0x3ffu);
    write(0x1a30u, full ? 0u : 0xffc0u);
    write(0x1a34u, 0xfe00u);
    write(0x1a38u, 0xfe00u);
    for (uint32_t i = 0; i < 3; ++i) write(0x1a3cu + i * 4, 0u);
    write(0x1a00u, 3u);                     // on, the source is YCbCr
}

// What CoreAnimation makes of the levels of a video, 256 steps and the end, 12 bits: BT.709 read as a power of 1.961 with a
// straight start of 1/16, then encoded for the sRGB desktop. Without it the shadows are darker than in a window without a layer.
constexpr uint16_t kTone[257] = {
    0, 13, 26, 39, 52, 65, 78, 90, 103, 116, 129, 142, 155, 168, 180, 200, 223, 246, 268, 291,
    313, 335, 356, 378, 399, 420, 441, 462, 483, 504, 524, 545, 565, 585, 605, 625, 645, 664, 684, 703,
    723, 742, 761, 780, 800, 818, 837, 856, 875, 894, 912, 931, 949, 968, 986, 1004, 1023, 1041, 1059, 1077,
    1095, 1113, 1131, 1149, 1167, 1184, 1202, 1220, 1237, 1255, 1272, 1290, 1307, 1325, 1342, 1359, 1376, 1394, 1411, 1428,
    1445, 1462, 1479, 1496, 1513, 1530, 1547, 1563, 1580, 1597, 1614, 1630, 1647, 1664, 1680, 1697, 1713, 1730, 1746, 1763,
    1779, 1795, 1812, 1828, 1844, 1860, 1877, 1893, 1909, 1925, 1941, 1957, 1973, 1989, 2005, 2021, 2037, 2053, 2069, 2085,
    2101, 2117, 2133, 2148, 2164, 2180, 2196, 2211, 2227, 2243, 2258, 2274, 2289, 2305, 2320, 2336, 2351, 2367, 2382, 2398,
    2413, 2429, 2444, 2459, 2475, 2490, 2505, 2520, 2536, 2551, 2566, 2581, 2597, 2612, 2627, 2642, 2657, 2672, 2687, 2702,
    2717, 2732, 2747, 2762, 2777, 2792, 2807, 2822, 2837, 2852, 2867, 2882, 2896, 2911, 2926, 2941, 2956, 2970, 2985, 3000,
    3015, 3029, 3044, 3059, 3073, 3088, 3103, 3117, 3132, 3146, 3161, 3175, 3190, 3205, 3219, 3234, 3248, 3263, 3277, 3291,
    3306, 3320, 3335, 3349, 3363, 3378, 3392, 3407, 3421, 3435, 3449, 3464, 3478, 3492, 3507, 3521, 3535, 3549, 3563, 3578,
    3592, 3606, 3620, 3634, 3648, 3663, 3677, 3691, 3705, 3719, 3733, 3747, 3761, 3775, 3789, 3803, 3817, 3831, 3845, 3859,
    3873, 3887, 3901, 3915, 3929, 3943, 3957, 3970, 3984, 3998, 4012, 4026, 4040, 4054, 4067, 4081, 4095};

// The table behind the colour matrix. Only while the pipe is off, it is not double buffered.
template <typename Write>
inline void tone(Write write)
{
    constexpr uint32_t base = 0x1d00u;
    for (uint32_t channel = 0; channel < 3; ++channel) {
        write(base + 0x1b0u, 0u);           // from the first entry, two a write
        for (uint32_t i = 0; i < 256; i += 2) write(base + 0x1b4u + channel * 4, uint32_t(kTone[i + 1]) << 16 | kTone[i]);
        write(base + 0x1c4u + channel * 4, kTone[256]);
    }
    write(base + 0x1c0u, 0u);               // no dither
    write(base, 1u << 8);                   // on, the first of the two tables
}

// VIG_2 and VIG_3: register blocks, and their bits in CTL_LAYER, CTL_FETCH_PIPE_ACTIVE and CTL_FLUSH.
constexpr uint32_t kPipe[2] = {0x8000u, 0xa000u};
constexpr uint32_t kLayerMask = 7u << 6 | 7u << 26, kFetch = 1u << 18 | 1u << 19, kFlush = 1u << 2 | 1u << 18;
constexpr uint32_t layerBits(uint32_t stage) { return (stage + 2) << 6 | (stage + 2) << 26; }
}

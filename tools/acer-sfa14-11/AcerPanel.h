// SPDX-License-Identifier: MIT
#pragma once

// SFA14-11 / BOE NE140QDM-NX2. The firmware already drives a 2560x1600
// link, but its two VIG pipes scale a letterboxed 1360x779 GOP surface.
// Keep the running eDP link, clocks, mixers, format and physical address.
namespace acer_panel {
// Mode 1 is 1:1. Mode 2 presents a 2x 1512x945 desktop and downsamples
// both halves in the DPU, keeping the software cursor in canvas coordinates.
constexpr unsigned width = 2560, height = 1600;
struct Canvas {
    unsigned w, h;
    constexpr unsigned stride() const { return w * 4; }
};
constexpr Canvas native{width, height}, hidpi{3024, 1890};
// Logical widths follow the four reference presets, rounded to multiples
// of eight so both axes have integral points and an exact 16:10 aspect.
constexpr Canvas presets[] = {hidpi, {3600, 2250}, {2704, 1690}, {2288, 1430}};
constexpr unsigned presetCount = sizeof(presets) / sizeof(presets[0]);
constexpr Canvas largest = presets[1];
constexpr Canvas smallest = presets[3];
// The timing a frame was drawn for, presetCount if none has its size.
constexpr unsigned presetIndex(uint64_t w, uint64_t h) {
    for (unsigned i = 0; i < presetCount; ++i)
        if (presets[i].w == w && presets[i].h == h) return i;
    return presetCount;
}
// SSPP_SRC_SIZE of one VIG, which fetches half of the canvas.
constexpr uint32_t fetchSize(Canvas c) { return (c.h << 16) | (c.w / 2); }
constexpr unsigned base = 0xe4800000;
constexpr uint32_t ubwcFormat = 0x800237ff; // SSPP_SRC_FORMAT, UBWC BGRA8
// Only the fixed-size, unscaled workspace can contain unused rows and columns.
constexpr Canvas copyArea(unsigned index, Canvas source) {
    return index < presetCount && source.w == largest.w && source.h == largest.h
        ? presets[index] : source;
}
// The DPU line counter is in panel rows. Map [first, end) from the active
// VIG source, including the preceding bilinear tap and rounding outwards.
struct Rows { unsigned first, end; };
constexpr Rows scanRows(unsigned first, unsigned end, unsigned sourceHeight) {
    if (first >= end || first >= sourceHeight) return {0, 0};
    if (end > sourceHeight) end = sourceHeight;
    if (sourceHeight == height) return {first, end};
    // Use the same truncated Q21 step as the hardware, including at exact
    // rational boundaries where ideal scaling would miss a contributing row.
    const unsigned step = (uint64_t(sourceHeight) << 21) / height;
    auto boundary = [step](unsigned y) {
        const unsigned line = ((uint64_t(y) << 21) + step - 1) / step;
        return line < height ? line : height;
    };
    return {boundary(first ? first - 1 : 0), boundary(end)};
}
constexpr Canvas canvasFor(unsigned logicalWidth) {
    for (auto c : presets)
        if (c.w / 2 == logicalWidth) return c;
    return hidpi;
}
constexpr bool validPresets() {
    for (auto c : presets)
        if ((c.w % 16) || (c.h % 2) || c.w * height != c.h * width ||
            c.w > largest.w || c.h > largest.h || c.w < smallest.w || c.stride() * c.h > 0x21c0000) return false;
    return true;
}
static_assert(validPresets(), "unsupported GOP canvas");

inline const char *configure(volatile uint32_t *mdp, Canvas canvas, unsigned stride = 0, bool resize = false,
                             unsigned left = 0x100002d, unsigned right = 0x100002d, bool flip = false,
                             bool stageForFlip = false)
{
    auto reg = [mdp](unsigned offset) -> volatile uint32_t & { return mdp[offset / 4]; };
    constexpr unsigned flush = 0x15018, half = (height << 16) | (width / 2);
    if (flip)
        for (unsigned i = 0; i < 40 && reg(flush); ++i) IOSleep(1);
    if (reg(flush) || reg(0x15000) != left || reg(0x15004) != right ||
        reg(0x44004) != half || reg(0x45004) != half)
        return "unexpected mixer";

    if (!stride) stride = canvas.stride();
    if (stride < canvas.stride() || stride > largest.stride() || canvas.h > largest.h)
        return "invalid canvas";
    // Preserve the live slot, its format and its pitch across a viewport switch.
    // A compressed frame keeps its metadata at the slot base, pixels after it.
    const bool compressed = resize && flip && reg(0x4030) == ubwcFormat;
    unsigned addr = base;
    if (resize && flip && reg(0x4014) != base) {
        addr = reg(0x4014);
        stride = reg(0x4024);
        const unsigned slot = compressed ? reg(0x401c) : addr;
        if (addr < 0x10000000 || addr >= 0x18000000 || (slot & 0x1ffffff) ||
            (compressed && (addr <= slot || addr - slot >= 0x1000000 || (addr & 0xfff))) ||
            // The caller of a staged change replaces address and pitch before the flush.
            stride < (stageForFlip ? smallest : canvas).stride() || stride > (32u << 20) / largest.h)
            return "unexpected slot";
    }
    const bool scale = canvas.w != width;
    const uint32_t src = fetchSize(canvas);
    // QSEED 3.3 RGB bilinear filter, 21 fractional bits. Identical phase
    // steps for both axes, one local origin for each half of the panel.
    const uint32_t step = static_cast<uint32_t>((uint64_t(canvas.w) << 21) / width);
    struct Setting { unsigned offset; uint32_t next; };
    const Setting settings[] = {
        {0,src}, {8,0}, {12,half}, {16,0}, {36,stride},
        {0x100,0}, {0x104,0}, {0x108,src}, {0x110,0}, {0x114,0}, {0x118,src},
        {0x120,0}, {0x124,0}, {0x128,src},
        {0xa04,scale ? 0xa0034401u : 0x4000u}, // blend, alpha/RGB bilinear, 8 bpc
        {0xa10,step}, {0xa14,step}, {0xa18,step}, {0xa1c,step},
        {0xa20,0x02040204}, {0xa40,src}, {0xa44,src}, {0xa48,half},
        {0xa90,0}, {0xa94,0}, {0xa98,0}, {0xa9c,0}
    };
    constexpr unsigned count = sizeof(settings) / sizeof(settings[0]);
    uint32_t saved[2][count];
    for (unsigned i = 0; i < 2; ++i) {
        unsigned p = 0x4000 + i * 0x2000;
        for (unsigned j = 0; j < count; ++j)
            saved[i][j] = reg(p + settings[j].offset);
        if (resize) {
            if (reg(p+12) != half || reg(p+16) != i*1280 || reg(p+20) != addr ||
                reg(p+36) != stride || reg(p+48) != (compressed ? ubwcFormat : 0x237ff))
                return "unexpected canvas";
        } else if (reg(p) != 0x030b02a8 || reg(p+8) != i*680 || reg(p+12) != 0x05ba0500 ||
            reg(p+16) >> 16 != 67 || reg(p+20) != base || reg(p+36) != 5440 || reg(p+48) != 0x237ff)
            return "unexpected VIG";
    }
    auto commit = [&]() {
        __asm__ volatile("dsb sy" ::: "memory");
        reg(flush) = 3; // VIG0 and VIG1 together at the next frame boundary.
        __asm__ volatile("dsb sy" ::: "memory");
        for (unsigned i = 0; i < 60; ++i) {
            IOSleep(1);
            if (!(reg(flush) & 3)) return true;
        }
        return false;
    };
    for (unsigned i = 0; i < 2; ++i) {
        for (unsigned j = 0; j < count; ++j) {
            unsigned off = settings[j].offset;
            uint32_t value = settings[j].next;
            if (off == 8) value = i * (canvas.w / 2);
            if (off == 16) value = saved[i][j] & 0xffff;
            if (off == 0xa04 && !scale) value |= saved[i][j] & 0x400;
            if (scale || off <= 0xa04) reg(0x4000 + i * 0x2000 + off) = value;
        }
    }
    // The flip path latches geometry and the new buffer in one CTL flush.
    if (stageForFlip || commit()) return nullptr;
    for (unsigned i = 0; i < 2; ++i)
        for (unsigned j = 0; j < count; ++j)
            reg(0x4000 + i * 0x2000 + settings[j].offset) = saved[i][j];
    commit();
    return "VIG flush timeout";
}

#ifndef ACER_PANEL_TEST
inline const char *activate(Canvas canvas, unsigned stride = 0)
{
    IODeviceMemory *memory = IODeviceMemory::withRange(0x0ae01000ULL, 0x8f000ULL);
    if (!memory) return "no DPU descriptor";
    IOMemoryMap *map = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
    memory->release();
    if (!map) return "no DPU mapping";
    const char *error = configure(reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress()), canvas, stride);
    map->release();
    return error;
}
#endif
}

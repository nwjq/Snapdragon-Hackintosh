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
static_assert(hidpi.w * height == hidpi.h * width, "square pixels");
constexpr unsigned base = 0xe4800000;
static_assert(hidpi.stride() * hidpi.h <= 0x21c0000, "reserved GOP region");

inline const char *configure(volatile uint32_t *mdp, Canvas canvas)
{
    auto reg = [mdp](unsigned offset) -> volatile uint32_t & { return mdp[offset / 4]; };
    constexpr unsigned flush = 0x15018, half = (height << 16) | (width / 2);
    if (reg(flush) || reg(0x15000) != 0x100002d || reg(0x15004) != 0x100002d ||
        reg(0x44004) != half || reg(0x45004) != half)
        return "unexpected mixer";

    const bool scale = canvas.w != width;
    const uint32_t src = (canvas.h << 16) | (canvas.w / 2);
    // QSEED 3.3 RGB bilinear filter, 21 fractional bits. Identical phase
    // steps for both axes, one local origin for each half of the panel.
    const uint32_t step = static_cast<uint32_t>((uint64_t(canvas.w) << 21) / width);
    struct Setting { unsigned offset; uint32_t next; };
    const Setting settings[] = {
        {0,src}, {8,0}, {12,half}, {16,0}, {36,canvas.stride()},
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
        if (reg(p) != 0x030b02a8 || reg(p+8) != i*680 || reg(p+12) != 0x05ba0500 ||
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
    if (commit()) return nullptr;
    for (unsigned i = 0; i < 2; ++i)
        for (unsigned j = 0; j < count; ++j)
            reg(0x4000 + i * 0x2000 + settings[j].offset) = saved[i][j];
    commit();
    return "VIG flush timeout";
}

#ifndef ACER_PANEL_TEST
inline const char *activate(Canvas canvas)
{
    IODeviceMemory *memory = IODeviceMemory::withRange(0x0ae01000ULL, 0x8f000ULL);
    if (!memory) return "no DPU descriptor";
    IOMemoryMap *map = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
    memory->release();
    if (!map) return "no DPU mapping";
    const char *error = configure(reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress()), canvas);
    map->release();
    return error;
}
#endif
}

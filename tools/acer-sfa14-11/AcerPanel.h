#pragma once

// SFA14-11 / BOE NE140QDM-NX2. The firmware already drives a 2560x1600
// link, but its two VIG pipes scale a letterboxed 1360x779 GOP surface.
// Keep the running eDP link, clocks, mixers, format and physical address.
namespace acer_panel {
constexpr unsigned width = 2560, height = 1600, stride = width * 4;
constexpr unsigned base = 0xe4800000;
static_assert(stride * height <= 0x21c0000, "reserved GOP region");

inline const char *configure(volatile uint32_t *mdp)
{
    auto reg = [mdp](unsigned offset) -> volatile uint32_t & { return mdp[offset / 4]; };
    constexpr unsigned flush = 0x15018, half = (height << 16) | (width / 2);
    if (reg(flush) || reg(0x15000) != 0x100002d || reg(0x15004) != 0x100002d ||
        reg(0x44004) != half || reg(0x45004) != half)
        return "unexpected mixer";

    // SRC_SIZE/XY, OUT_SIZE/XY, STRIDE, pixel extensions and QSEED3 OP_MODE.
    constexpr unsigned offsets[] = {0,8,12,16,36,0x100,0x104,0x108,0x110,0x114,0x118,0x120,0x124,0x128,0xa04};
    constexpr unsigned count = sizeof(offsets) / sizeof(offsets[0]);
    uint32_t saved[2][count];
    for (unsigned i = 0; i < 2; ++i) {
        unsigned p = 0x4000 + i * 0x2000;
        for (unsigned j = 0; j < count; ++j)
            saved[i][j] = reg(p + offsets[j]);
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
        const uint32_t values[count] = {half, i * (width/2), half, saved[i][3] & 0xffff, stride,
                                        0,0,half, 0,0,half, 0,0,half, 0x4000 | (saved[i][14] & 0x400)};
        for (unsigned j = 0; j < count; ++j)
            reg(0x4000 + i * 0x2000 + offsets[j]) = values[j];
    }
    if (commit()) return nullptr;
    for (unsigned i = 0; i < 2; ++i)
        for (unsigned j = 0; j < count; ++j)
            reg(0x4000 + i * 0x2000 + offsets[j]) = saved[i][j];
    commit();
    return "VIG flush timeout";
}

inline const char *activate()
{
    IODeviceMemory *memory = IODeviceMemory::withRange(0x0ae01000ULL, 0x8f000ULL);
    if (!memory) return "no DPU descriptor";
    IOMemoryMap *map = memory->map(kIOMapAnywhere | kIOMapInhibitCache);
    memory->release();
    if (!map) return "no DPU mapping";
    const char *error = configure(reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress()));
    map->release();
    return error;
}
}

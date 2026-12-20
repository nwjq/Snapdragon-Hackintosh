// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// BOE0AF2, eDP 1.4 at HBR2 x4. Keep firmware clocks, lane settings and
// AUX alive. DPCD addresses per DisplayPort, MMIO per drm/msm/dp/dp_reg.h.
namespace acer_edp {
constexpr uint32_t hw = 0, intr = 0x24, main = 0x400, state = 0x404, ready = 0x440;
constexpr uint32_t idleSent = 8, maskBits = 0x24924924, enable = 1;
constexpr uint32_t pushIdle = 0x100, sendVideo = 0x80;
constexpr uint32_t power = 0x600, laneStatus = 0x202, d0 = 1, d3 = 2;

struct Sleep {
    bool off = false;
    unsigned entries = 0, exits = 0, errors = 0;
    uint32_t sink = 0, lane = 0, link = 0;

    template<class IO> bool wake(IO &io)
    {
        if (!off) return true;
        for (unsigned attempt = 0; attempt < 2; ++attempt) {
            io.setPower(d0);
            io.pause(5);
            io.write(main, io.read(main) | enable);
            io.write(state, sendVideo);
            link = io.read(main);
            for (unsigned i = 0; i < 10; ++i) {
                io.pause(4);
                if (!(io.read(ready) & 1)) continue;
                sink = io.dpcd(power, 1);
                lane = io.dpcd(laneStatus, 3);
                if (sink == d0 && (link & enable) && lane != UINT32_MAX &&
                    (lane & 0x17777) == 0x17777) {
                    off = false;
                    ++exits;
                    return true;
                }
            }
        }
        ++errors;
        return false;
    }

    template<class IO> bool suspend(IO &io)
    {
        if (off) return true;
        if (errors || io.read(hw) != 0x10040001 || !(io.read(main) & enable) ||
            !(io.read(ready) & 1) || io.dpcd(0, 4) != 0xc1c41414 ||
            io.dpcd(0x100, 2) != 0x8414 || io.dpcd(power, 1) != d0)
            return false;
        // A write may take effect even when its reply is lost.
        off = true;
        if (io.setPower(d3)) {
            if (io.read(intr) & idleSent)
                io.write(intr, (io.read(intr) & maskBits) | (idleSent << 1));
            io.write(state, pushIdle);
            for (unsigned i = 0; i < 25 && !(io.read(intr) & idleSent); ++i)
                io.pause(1);
            io.write(state, 0);
            if (io.read(intr) & idleSent) {
                io.write(main, io.read(main) & ~enable);
                link = io.read(main);
                sink = io.dpcd(power, 1);
                lane = io.dpcd(laneStatus, 3);
                if (sink == d3 && !(link & enable)) {
                    ++entries;
                    return true;
                }
            }
        }
        ++errors;
        wake(io);
        return false;
    }
};

#ifndef ACER_EDP_TEST
struct Panel {
    Sleep session;
    IOMemoryMap *map = nullptr;

    struct IO {
        volatile uint8_t *base;
        uint32_t read(uint32_t offset) { return x1e_edp_aux::rd32(base, offset); }
        void write(uint32_t offset, uint32_t val)
        {
            x1e_edp_aux::wr32(base, offset, val);
            __asm__ volatile("dsb sy" ::: "memory");
        }
        void pause(unsigned ms) { IOSleep(ms); }
        static void delay(uint32_t us) { IODelay(us); }
        uint32_t dpcd(uint32_t address, unsigned count)
        {
            uint32_t result = 0;
            auto *data = reinterpret_cast<uint8_t *>(&result);
            if (count > sizeof(result) || x1e_edp_aux::dpcdRead(base, address, data, count, delay).rc)
                return UINT32_MAX;
            return result;
        }
        bool setPower(uint8_t mode)
        {
            return !x1e_edp_aux::dpcdWrite(base, power, &mode, 1, delay).rc;
        }
    };

    void setSleep(IOService *display, IOLock *lock, bool sleep)
    {
        if (!lock || (!sleep && !map)) return;
        if (!map) {
            auto *mem = IODeviceMemory::withRange(x1e_dpu::kEdpPhysBase, x1e_dpu::kEdpPhysSize);
            if (!mem) return;
            map = mem->map(kIOMapAnywhere | kIOMapInhibitCache);
            mem->release();
            if (!map) return;
        }
        IO io{reinterpret_cast<volatile uint8_t *>(map->getVirtualAddress())};
        IOLockLock(lock);
        bool ok = sleep ? session.suspend(io) : session.wake(io);
        IOLockUnlock(lock);
        if (!session.off) OSSafeReleaseNULL(map);
        char info[150];
        snprintf(info, sizeof(info), "off=%u ok=%u entries=%u exits=%u errors=%u power=%#x link=%#x lanes=%#x",
                 session.off, ok, session.entries, session.exits, session.errors,
                 session.sink, session.link, session.lane);
        display->setProperty("AcerEdpSleep", info);
    }
};
#endif
} // namespace acer_edp

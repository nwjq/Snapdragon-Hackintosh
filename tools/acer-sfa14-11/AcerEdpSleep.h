// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// BOE0AF2, eDP 1.4 at HBR2 x4. Keep firmware clocks, lane settings and
// AUX alive. DPCD addresses per DisplayPort, MMIO per drm/msm/dp/dp_reg.h.
// TLMM pin 54 feeds the panel. Windows cuts it whenever the display is off,
// which saves about 1 W. The panel then forgets its link configuration, so
// save what the firmware trained and repeat that training at power on.
// The microphones in the lid hang on the same pin. It stays on, or comes back
// without a link, for as long as something records.
namespace acer_edp {
constexpr uint32_t hw = 0, intr = 0x24, main = 0x400, state = 0x404, ready = 0x440;
constexpr uint32_t idleSent = 8, maskBits = 0x24924924, enable = 1;
constexpr uint32_t pushIdle = 0x100, sendVideo = 0x80;
constexpr uint32_t power = 0x600, laneStatus = 0x202, d0 = 1, d3 = 2;
constexpr uint32_t linkConfig = 0x100, pattern = 0x102, configBytes = 11;
constexpr uint32_t tps1 = 1, tps3 = 4, trained = 0x17777;
// Panel power sequencing: at least 500 ms off, ready within 200 ms of power on.
constexpr uint32_t minOffMs = 500, readyMs = 300;

struct Sleep {
    bool off = false;
    unsigned entries = 0, exits = 0, errors = 0;
    uint32_t sink = 0, lane = 0, link = 0;
    bool cut = false;                    // the panel lost its link configuration
    bool mic = false;                    // something records
    bool spared = false, fed = false;    // off with the supply on, for the microphones: never cut, or back on
    unsigned cuts = 0, retries = 0, stage = 0; // stage: where the last power on got to
    uint64_t cutAt = 0;
    uint32_t answerMs = 0, wakeMs = 0;
    uint8_t config[configBytes] = {};

    template<class IO> void drop(IO &io)
    {
        io.supply(false);
        cutAt = io.now();
        if (!cut) ++cuts;
        cut = true;
        spared = fed = false;
    }

    template<class IO> void waitDark(IO &io)
    {
        const uint64_t dark = io.now() - cutAt;
        if (dark < minOffMs) io.pause(static_cast<unsigned>(minOffMs - dark));
    }

    // True: the microphones had no power until now.
    template<class IO> bool recording(IO &io, bool on)
    {
        mic = on;
        if (!on && (spared || fed)) drop(io);
        if (!on || !cut || fed) return false;
        waitDark(io);
        io.supply(true);
        return fed = true;
    }

    template<class IO> bool train(IO &io, uint32_t bit, uint8_t code, uint32_t want)
    {
        io.write(state, 0);
        io.write(state, bit);
        for (unsigned i = 0; i < 10 && !(io.read(ready) & (bit << 3)); ++i) io.pause(1);
        if (!(io.read(ready) & (bit << 3))) return false;
        // Same drive levels the firmware settled on. The PHY still has them.
        const uint8_t set[] = {code, config[3], config[4], config[5], config[6]};
        if (!io.put(pattern, set, sizeof(set))) return false;
        for (unsigned i = 0; i < 5; ++i) {
            io.pause(1);
            lane = io.dpcd(laneStatus, 3);
            if (lane != UINT32_MAX && (lane & want) == want) return true;
        }
        return false;
    }

    template<class IO> bool bringUp(IO &io)
    {
        const uint8_t done = 0;
        stage = 2;
        io.pause(1);
        if (!io.put(linkConfig + 7, config + 7, 2) || !io.put(linkConfig + 10, config + 10, 1) ||
            !io.put(linkConfig, config, 2)) return false;
        io.write(main, io.read(main) | enable);
        link = io.read(main);
        stage = 3;
        bool ok = train(io, tps1, 0x21, 0x1111);
        if (ok) {
            stage = 4;
            ok = train(io, tps3, 0x23, trained);
        }
        const bool ended = io.put(pattern, &done, 1);
        io.write(state, 0);
        if (!ok || !ended) return false;
        stage = 5;
        io.write(state, sendVideo);
        for (unsigned i = 0; i < 40 && !(io.read(ready) & 1); ++i) io.pause(1);
        sink = io.dpcd(power, 1);
        lane = io.dpcd(laneStatus, 3);
        return (io.read(ready) & 1) && sink == d0 && lane != UINT32_MAX && (lane & trained) == trained;
    }

    template<class IO> bool powerUp(IO &io)
    {
        const uint64_t begin = io.now();
        for (unsigned attempt = 0; attempt < 3; ++attempt) {
            if (attempt) {
                ++retries;
                io.supply(false);
                cutAt = io.now();
            }
            waitDark(io);
            io.supply(true);
            const uint64_t on = io.now();
            // HPD can pulse about 20 ms after power on, long before the panel
            // answers. Trust the first acknowledged AUX write instead.
            stage = 1;
            bool answered = false;
            while (!answered && io.now() - on < readyMs) {
                io.pause(5);
                answered = io.present() && io.setPower(d0);
            }
            answerMs = static_cast<uint32_t>(io.now() - on);
            if (answered && bringUp(io)) {
                cut = off = fed = false;
                ++exits;
                wakeMs = static_cast<uint32_t>(io.now() - begin);
                return true;
            }
        }
        ++errors;
        return false;
    }

    template<class IO> bool wake(IO &io)
    {
        if (!off) return true;
        if (cut) return powerUp(io);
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
                    (lane & trained) == trained) {
                    off = spared = false;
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
        const bool saved = io.get(linkConfig, config, configBytes);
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
                    if (saved && io.supplied()) {
                        if (mic) spared = true;
                        else drop(io);
                    }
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
// TLMM: one 4 KiB block per pin, control at 0 and input/output at 4.
constexpr uint64_t supplyPin = 0xf100000 + 54 * 0x1000, hpdPin = 0xf100000 + 119 * 0x1000;
constexpr uint32_t supplyOn = 0x3c3, supplyOff = 0x001; // driven high, or input with pull down

struct Panel {
    // One internal panel. Static, as the display class is at its size limit.
    inline static Sleep session;
    inline static unsigned logged = 0;
    inline static IOMemoryMap *map = nullptr, *supply = nullptr, *hpd = nullptr;

    static IOMemoryMap *open(uint64_t address, uint64_t size)
    {
        auto *mem = IODeviceMemory::withRange(address, size);
        if (!mem) return nullptr;
        auto *result = mem->map(kIOMapAnywhere | kIOMapInhibitCache);
        mem->release();
        return result;
    }
    static volatile uint8_t *at(IOMemoryMap *m)
    {
        return m ? reinterpret_cast<volatile uint8_t *>(m->getVirtualAddress()) : nullptr;
    }

    struct IO {
        volatile uint8_t *base, *pin, *detect;
        uint64_t now() const
        {
            uint64_t ns;
            absolutetime_to_nanoseconds(mach_continuous_time(), &ns);
            return ns / 1000000;
        }
        bool supplied() const
        {
            return pin && detect && (x1e_edp_aux::rd32(pin, 0) & 0x3ff) == supplyOn &&
                   (x1e_edp_aux::rd32(pin, 4) & 2) && present();
        }
        bool present() const { return x1e_edp_aux::rd32(detect, 4) & 1; }
        void supply(bool on)
        {
            x1e_edp_aux::wr32(pin, 4, on ? 2 : 0);
            x1e_edp_aux::wr32(pin, 0, on ? supplyOn : supplyOff);
        }
        bool get(uint32_t address, uint8_t *data, unsigned count)
        {
            return !x1e_edp_aux::dpcdRead(base, address, data, count, delay).rc;
        }
        bool put(uint32_t address, const uint8_t *data, unsigned count)
        {
            return !x1e_edp_aux::dpcdWrite(base, address, data, count, delay).rc;
        }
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

    // For x1e_audio::gMicSupply. Without a pin the supply was never cut.
    static bool recording(IOLock *lock, bool on)
    {
        if (!lock) return false;
        IOLockLock(lock);
        bool back = false;
        if (supply && hpd) {
            IO io{nullptr, at(supply), at(hpd)};
            back = session.recording(io, on);
        } else {
            session.mic = on;
        }
        IOLockUnlock(lock);
        return back;
    }

    void setSleep(IOService *display, IOLock *lock, bool sleep)
    {
        if (!lock || (!sleep && !map)) return;
        if (!map) {
            map = open(x1e_dpu::kEdpPhysBase, x1e_dpu::kEdpPhysSize);
            if (!map) return;
        }
        if (!supply) supply = open(supplyPin, 0x1000);
        if (!hpd) hpd = open(hpdPin, 0x1000);
        IO io{at(map), at(supply), at(hpd)};
        IOLockLock(lock);
        bool ok = sleep ? session.suspend(io) : session.wake(io);
        IOLockUnlock(lock);
        if (session.errors != logged)
            IOLog("[x1e-dpu] panel %s failed at stage %u, %u since boot. It keeps its power from now on\n",
                  sleep ? "sleep" : "wake", session.stage, logged = session.errors);
        if (!session.off) OSSafeReleaseNULL(map);
        char info[230];
        snprintf(info, sizeof(info), "off=%u ok=%u entries=%u exits=%u errors=%u power=%#x link=%#x lanes=%#x "
                 "cut=%u cuts=%u mic=%u%s retries=%u stage=%u ready=%ums wake=%ums",
                 session.off, ok, session.entries, session.exits, session.errors,
                 session.sink, session.link, session.lane, session.cut, session.cuts,
                 session.mic, session.spared || session.fed ? " powered" : "", session.retries, session.stage,
                 session.answerMs, session.wakeMs);
        display->setProperty("AcerEdpSleep", info);
    }
};
#endif
} // namespace acer_edp

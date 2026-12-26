// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1ESoundWireLink.h"
#include <cassert>
#include <utility>
#include <vector>

using namespace x1e_audio;

struct FakeBus {
    bool link = true, stops = true, starts = true;
    unsigned queued = 0, us = 0, bank = 0;
    uint8_t wire = 0x21; // what a read returns when no device answers
    struct { bool there; uint8_t interval[2], slot[2]; } amp[3] = {{}, {true, {7, 7}, {1, 1}}, {true, {7, 7}, {2, 2}}};
    unsigned reads = 0;
    std::vector<std::pair<uint32_t, uint32_t>> writes;
    int stopIn = -1, startIn = -1;

    uint32_t read(uint32_t off)
    {
        if (off == 0x5050u) return queued << 8;
        if (off == 0x5064u) return link ? 0x2081u : 0x480u;
        assert(off == 0x104cu);
        return bank;
    }
    void write(uint32_t off, uint32_t v)
    {
        writes.push_back({off, v});
        if (off == 0x5020u) {
            assert(link && !queued && v == 0x02ff0044u);
            if (stops) stopIn = 90; // about two frames
        }
        if (off == 0x5060u && v == 1u && starts) startIn = 250;
    }
    void delay(uint32_t t)
    {
        us += t;
        if (queued) --queued;
        if (stopIn > 0 && (stopIn -= (int)t) <= 0) link = false;
        if (startIn > 0 && (startIn -= (int)t) <= 0) link = true;
    }
    bool readReg(uint8_t dev, uint16_t reg, uint8_t *v)
    {
        ++reads;
        const auto &a = amp[dev];
        if (a.there) {
            const unsigned b = (reg >> 4) & 1u;
            assert((reg & ~0x10u) == 0x122u || (reg & ~0x10u) == 0x124u);
            wire = (reg & 6u) == 2u ? a.interval[b] : a.slot[b];
        }
        *v = wire;
        return true;
    }
};

int main()
{
    { // the stop is announced after the last queued command, and the clock waits for it
        FakeBus bus;
        bus.queued = 8;
        assert(stopSoundWire(bus) && !bus.link && bus.writes.size() == 1 && bus.us < 1000);
        // Stopped already: a command left in the queue would stop the next start.
        assert(stopSoundWire(bus) && bus.writes.size() == 1);
        bus.writes.clear();
        assert(startSoundWire(bus) && bus.link && bus.us < 1500);
        assert((bus.writes == std::vector<std::pair<uint32_t, uint32_t>>{{0x018u, 1u}, {0x5060u, 1u}, {0x5008u, 8u}}));
        assert(amplifiersAnswer(bus));
    }
    { // a link that does not follow costs a few milliseconds, not more
        FakeBus bus;
        bus.stops = false;
        assert(!stopSoundWire(bus) && bus.us <= 5000);
        bus.link = bus.starts = false;
        bus.us = 0;
        assert(!startSoundWire(bus) && bus.us <= 5000);
        assert(!amplifiersAnswer(bus) && !bus.reads);
    }
    for (unsigned bank = 0; bank < 2; ++bank) {
        FakeBus good;
        good.bank = bank;
        assert(amplifiersAnswer(good) && good.reads == 4);
        for (unsigned byte = 0; byte < 256; ++byte) // both gone, whatever is left on the wire
            for (unsigned gone = 1; gone < 4; ++gone) {
                FakeBus bus = good;
                bus.wire = (uint8_t)byte;
                if (gone & 1u) bus.amp[1].there = false;
                if (gone & 2u) bus.amp[2].there = false;
                assert(!amplifiersAnswer(bus));
            }
        for (unsigned dev = 1; dev < 3; ++dev) { // back on the bus, with nothing set up
            FakeBus bus = good;
            bus.amp[dev] = {true, {}, {}};
            assert(!amplifiersAnswer(bus));
        }
        FakeBus swapped = good;
        std::swap(swapped.amp[1], swapped.amp[2]);
        assert(!amplifiersAnswer(swapped));
    }
}

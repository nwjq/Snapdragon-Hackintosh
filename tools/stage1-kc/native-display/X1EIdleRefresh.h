// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Fewer panel scans while a 120 Hz picture stands still or changes slowly. Every scan reads the whole picture from memory,
// 7.8 GB a second at 120 Hz, and 60 Hz takes 0.7 W less on an otherwise idle machine.
//
// Only the length of the vertical blanking changes: line rate, link and pixel clock stay, and the panel takes any rate from
// 48 to 120 Hz without training. A still picture and one that changes 60, 30, 20 times a second and so on get 60 Hz, a video
// of 25 or 24 frames 50 or 48 Hz, where each of its frames stays for the same time.
//
// The period register is double buffered and latched at the next scan. The first new frame can be 8.3 ms later than at
// 120 Hz, and the following ones are not. Only the display's own thread enters, any thread may leave. The system still gets
// about 120 ticks a second while the picture changes, so that content which wants more shows itself by its frames, the first
// two after input. At half rate the panel takes a frame only every other tick, so 120 frames a second can settle into 60 that
// look like a 60 Hz picture. A steady 60 is therefore given the full rate for half a second now and then.
namespace x1e_display {
class IdleRefresh {
public:
    static constexpr uint64_t idleMs = 200, pacedMs = 500, tickUs = 8333;
    static constexpr uint64_t firstProbe = 15, lastProbe = 240; // frames, a quarter of a second to four

    // Hw: void lock(), unlock(); void period(unsigned tenths of the 120 Hz period); bool allowed().
    template<class Hw>
    bool still(Hw &hw, uint64_t nowMs)
    {
        const uint64_t seen = load(last), now = load(tenths);
        const bool quiet = since(nowMs, load(shown)) >= idleMs;
        const uint64_t want = quiet ? quietTenths : load(cadence);
        if (now == want || (now && !quiet && since(nowMs, load(changed)) < pacedMs) || !hw.allowed() ||
            since(nowMs, seen) < (quiet ? idleMs : pacedMs))
            return false;
        hw.lock();
        store(tenths, want);
        // Activity is noted before the rate is read, so one of both sides sees the other.
        const bool stay = load(last) == seen && hw.allowed();
        if (stay) { hw.period(static_cast<unsigned>(want)); store(changed, nowMs); ++entries; }
        else if (now) { hw.period(10); store(tenths, 0); }
        else store(tenths, 0);
        hw.unlock();
        return stay;
    }

    template<class Hw>
    void active(Hw &hw, uint64_t nowMs)
    {
        store(last, nowMs);
        if (!load(tenths)) return;
        hw.lock();
        if (load(tenths)) { hw.period(10); store(tenths, 0); }
        hw.unlock();
    }

    // A new frame. Another window's frame between those of a steady picture makes two short distances, so without input it
    // takes three to leave.
    template<class Hw>
    uint64_t frame(Hw &hw, uint64_t nowUs, bool input)
    {
        const uint64_t gap = since(nowUs, load(frameUs)), ticks = (gap + tickUs / 2) / tickUs;
        store(frameUs, nowUs);
        store(shown, nowUs / 1000);
        const uint64_t scan = measure(gap, ticks);
        store(cadence, scan);
        const uint64_t run = ticks < 2 || (scan == 20 && (ticks == 3 || ticks == 5)) ? load(odd) + 1 : 0;
        store(odd, run);
        if (gap >= idleMs * 1000) store(probe, firstProbe);
        const uint64_t steady = slow() && ticks == 2 ? load(held) + 1 : 0;
        store(held, steady);
        const bool ask = steady >= load(probe);
        if (ask) { store(held, 0); store(probe, load(probe) < lastProbe ? load(probe) * 4 : lastProbe); }
        if (run >= 3 || (input && ticks < 2) || ask) active(hw, nowUs / 1000);
        return ticks;
    }

    unsigned rate() const { return static_cast<unsigned>(load(tenths)); }
    bool slow() const { return rate() != 0; }
    // Slow with a picture that changes.
    bool paced(uint64_t nowMs) const { return slow() && since(nowMs, load(shown)) < idleMs; }

    // The panel latches at line 0. By this line the flip has been taken.
    static constexpr uint32_t afterLatch = 16;

    // Lines until the next tick: just after the latch, and while the picture changes every 120th of a second from there.
    static uint32_t toTick(uint32_t line, uint32_t total, unsigned tenths, bool paced)
    {
        const uint32_t scan = total * tenths / 10, step = paced ? total : scan, soon = step / 4;
        line %= scan;
        uint32_t next = afterLatch;
        while (next < line + soon && next + step + step / 2 < scan + afterLatch) next += step;
        if (next < line + soon) next = scan + afterLatch;
        if (next < line + soon) next += step;
        return next - line;
    }

    uint32_t entries = 0;
    unsigned quietTenths = 20;

private:
    // The scan length on which a video sits evenly, from its last frames four and five ticks apart. Faster ones are left out:
    // 60 frames a second held back by a scan at 50 Hz would look like 50.
    uint64_t measure(uint64_t gap, uint64_t ticks)
    {
        gaps[at++ & 15u] = ticks == 4 || ticks == 5 ? static_cast<uint32_t>(gap) : 0;
        uint64_t sum = 0;
        unsigned count = 0;
        for (uint32_t g : gaps)
            if (g) { sum += g; ++count; }
        if (count < 11) return 20;
        const uint64_t mean = sum * 50 / (count * tickUs); // hundredths of a tick per scan, two scans a frame
        return mean >= 236 && mean < 245 ? 24 : mean >= 245 && mean < 255 ? 25 : 20;
    }

    static uint64_t load(const uint64_t &v) { return __atomic_load_n(&v, __ATOMIC_SEQ_CST); }
    static void store(uint64_t &v, uint64_t value) { __atomic_store_n(&v, value, __ATOMIC_SEQ_CST); }
    static uint64_t since(uint64_t now, uint64_t then) { return now > then ? now - then : 0; }
    uint64_t last = 0, tenths = 0, shown = 0, changed = 0, cadence = 20, frameUs = 0, odd = 0, held = 0, probe = firstProbe;
    uint32_t gaps[16] = {}, at = 0; // only from frame(), one swap at a time
};
} // namespace x1e_display

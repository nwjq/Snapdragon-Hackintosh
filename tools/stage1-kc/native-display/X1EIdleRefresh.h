// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Fewer panel scans while a 120 Hz picture stands still or only a video plays. Every scan reads the whole picture from memory,
// 7.8 GB a second at 120 Hz, and 60 Hz takes 0.7 W less on an otherwise idle machine.
//
// Only the length of the vertical blanking changes: line rate, link and pixel clock stay, and the panel takes any rate from
// 48 to 120 Hz without training. A still picture gets 60 Hz, and so does one that changes 30 times a second or less. A
// video of 25 or 24 frames gets 50 or 48 Hz, where each of its frames stays for the same time.
//
// A desktop that moves gets 120 Hz, however few of its frames arrive. A busy machine shows a page that scrolls at every other
// beat, which looks like 60 frames a second by choice. Taking it for that held the panel at 60 Hz for a third to a half of the
// time on Bilibili, and the page could not get faster again. Only the frames of a video that the display engine blends by
// itself can be told from motion, so 60 of those a second stay at 60 Hz.
//
// The period register is double buffered and latched at the next scan. The first new frame can be 8.3 ms later than at
// 120 Hz, and the following ones are not. Only the display's own thread enters, any thread may leave. The system still gets
// about 120 ticks a second while the picture changes, so that motion shows itself by its second frame, or by its third where
// the panel holds it back.
namespace x1e_display {
class IdleRefresh {
public:
    static constexpr uint64_t idleMs = 200, pacedMs = 1000, tickUs = 8333;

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

    // A new frame of the desktop, or of a video over it. One a beat after the last, or two of 40 or more a second, are motion.
    // A video asks for more only above 60 frames a second. Returns the beats since the last one of its kind.
    template<class Hw>
    uint64_t frame(Hw &hw, uint64_t nowUs, bool video)
    {
        const uint64_t gap = since(nowUs, frameUs), own = since(nowUs, ownUs[video]), ticks = (own + tickUs / 2) / tickUs;
        frameUs = ownUs[video] = nowUs;
        store(shown, nowUs / 1000);
        store(cadence, measure(gap, (gap + tickUs / 2) / tickUs));
        uint32_t &m = motion[video];
        m = ticks < 2 ? 2 : ticks < 4 && !video ? m + 1 : 0;
        if (m >= 2) active(hw, nowUs / 1000);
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
    uint64_t last = 0, tenths = 0, shown = 0, changed = 0, cadence = 20;
    uint64_t frameUs = 0, ownUs[2] = {}; // from here only frame(), one swap at a time
    uint32_t motion[2] = {}, gaps[16] = {}, at = 0;
};
} // namespace x1e_display

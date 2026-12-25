// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// The panel follows a program that draws 27 to 112 frames a second on the whole screen.
//
// At a fixed 120 Hz most of these rates come out as frames of 8.3 and 16.7 ms in turn. For an adaptive screen the system plans its
// frames on a grid of 4.17 ms, half a scan, and the display controller can end its scans on that same grid: at the first step after
// it was told that a frame is there, no sooner than 8.3 ms, and after 20.8 ms (48 Hz, the longest that the panel takes) by itself.
//
// Some programs draw when the system tells them to, or say how long a frame is to stay. The system composes their frames at its
// own ticks, some 15 ms ahead of the time that it asks for. An odd number of steps between two such times is what a fixed 120 Hz
// cannot show. None of 1,500 frames had one while scrolling, typing, playing a video and switching spaces, so a few of them turn
// this on, and every frame gets the step that it is due at.
//
// Most games draw when they like. When one has the whole screen, the system composes a frame of its as it comes in and asks for the
// next tick but one, 7 to 15.7 ms ahead: a time that says nothing about the game. These frames appear at the first step after they
// are finished, or in the game's own rhythm if that is even. In a window such programs are composed at the ticks like all others.
//
// All other work keeps the fixed rate, with its slower scans of a still picture (X1EIdleRefresh.h).
namespace x1e_display {
class VariableRefresh {
public:
    static constexpr uint64_t stepNs = 4166667, guardNs = 300000, quietNs = 250000000, farNs = 60000000, stuckNs = 45000000;
    static constexpr uint32_t shortest = 2, longest = 5;            // steps in a scan
    static constexpr uint32_t enter = 15, full = 30, oddWeight = 6; // three odd distances in, 30 even ones out
    static constexpr uint64_t tickedNs = 12200000;                  // frames composed at a tick were 12.6 to 15.4 ms ahead
    static constexpr uint32_t loose = 4, eagerly = 24, surely = 120; // a loose frame, a few of them, and two seconds to forget
    static constexpr uint64_t fastNs = 8920000, slowNs = 9 * stepNs, slackNs = 420000; // 112 to 27 frames a second
    static constexpr uint64_t tightNs = 800000, wideNs = 3000000;   // to spare before a step
    static constexpr uint32_t patience = 60;                        // frames

    // ---- The display's own thread.

    // A frame of the desktop, handed in at sentNs, that is to appear at atNs, aheadNs after the system began to compose it. Longer
    // distances are left to the slower fixed rates, which are exact for videos of 24 and 25 frames. When a full screen program has
    // quit, the system may ask for its last time again with every frame, for seconds (aheadNs is 0). That counts as an even one.
    void frame(uint64_t atNs, uint64_t sentNs, uint64_t aheadNs)
    {
        const uint64_t steps = atNs > lastAt ? (atNs - lastAt + stepNs / 2) / stepNs : 0;
        const uint64_t since = sentNs > lastFrame ? sentNs - lastFrame : 0;
        lastAt = atNs;
        lastFrame = sentNs;
        // While the panel follows, a frame of an even game comes just as long after each scan and may always look like one composed
        // at a tick. But the system counts its times from the scan it was last told about, by two steps: an odd number says that
        // the program has times of its own.
        uint32_t free = load(untimed), more = 0, less = 1;
        if (aheadNs && aheadNs < tickedNs) more = loose, less = 0;
        else if (steps && on() && free >= eagerly) more = 1, less = saidAt && ((atNs - saidAt + stepNs / 2) / stepNs & 1) ? 3 : 0;
        free = free + more > less ? free + more - less : 0;
        store(untimed, free < surely ? free : surely);
        apart = apart - apart / 4 + (since < 16 * stepNs ? since : 16 * stepNs) / 4;
        listen(since);
        if (steps > 7) score = score > oddWeight ? score - oddWeight : 0;
        else if (steps > 1 && steps & 1) score = score + oddWeight < full ? score + oddWeight : full;
        else if (score) --score;
        const uint64_t slack = wanted ? slackNs : 0;
        if (eager() ? apart > fastNs - slack && apart < slowNs + slack : score >= enter) wanted = true;
        else if (eager() || !score) wanted = false;
    }

    // Every tick. Hw: void lock(), unlock(); bool possible(); uint32_t scans(); void prepare(); void follow(bool); void go().
    // The controller obeys the switch at once but takes the longest scan with the next one. Switched on before that it never
    // ends the scan, and after a second or so only turning the panel off and on helps. So the length goes first, by two scans.
    template<class Hw>
    void tick(Hw &hw, uint64_t nowNs)
    {
        const uint32_t scans = hw.scans();
        if (scans != seen || !load(state)) { seen = scans; seenAt = nowNs; }
        if (nowNs > lastFrame && nowNs - lastFrame >= quietNs) { wanted = false; score = 0; store(untimed, 0); }
        if (nowNs - seenAt >= stuckNs) { ++stuck; seenAt = nowNs; leave(hw); return; }
        if (!asks() || !hw.possible()) { leave(hw); return; }
        if (load(state) == Off) {
            store(state, Ready);
            // The other side raises its flag and then looks at this one, so one of both gives way.
            if (!hw.possible()) { store(state, Off); return; }
            hw.lock();
            if (load(state) == Ready) hw.prepare();
            hw.unlock();
            mark = scans;
        } else if (load(state) == Ready && scans - mark >= 2) {
            hw.lock();
            if (load(state) == Ready) { hw.follow(true); store(state, On); ++entries; }
            hw.unlock();
        }
    }

    // Every look, with the time of the last step. Whether it is a tick for the system. Those stay 8.3 ms apart while the scans do
    // not: display links and the system's plans are timed by them, and with a tick for each scan both went astray.
    bool tells(uint64_t stepAtNs)
    {
        const uint64_t steps = stepAtNs > told ? (stepAtNs - told + stepNs / 2) / stepNs : 0;
        if (steps < 2) return false;
        told = stepAtNs - (steps & 1) * stepNs;
        return true;
    }
    void toldAt(uint64_t scanAtNs) { told = scanAtNs; } // a tick at the fixed rate

    // Whether this look is the first one of a scan.
    bool begins(uint32_t scans)
    {
        if (scans == looked) return false;
        looked = scans;
        return true;
    }

    // The time that the system was given for a frame that appeared.
    void said(uint64_t atNs) { saidAt = atNs; }

    // A frame appeared with this scan, which began at beganNs.
    void shown(uint32_t scans, uint64_t beganNs) { shownScan = scans; __atomic_store_n(&shownNs, beganNs, __ATOMIC_SEQ_CST); }

    // Every look. Whether the old picture should come once more with the next step. A program that draws 27 to 55 frames a second
    // when it likes would often be a little too late for the longest scan, and then wait for all of the next one. The picture comes
    // three steps before the next frame is expected: that one can then be a step early or two late.
    bool repeats(uint32_t scans, uint32_t line, uint32_t total) const
    {
        if (!eager() || scans != shownScan || apart < 17 * stepNs / 4) return false;
        const uint64_t next = (apart + stepNs / 2) / stepNs;
        return line / (total / 2) + 1 == (next > 5 ? next - 3 : 2);
    }

    // Lines until the next look: just after each step, where a scan may have begun.
    static uint32_t toTick(uint32_t line, uint32_t total, uint32_t afterLatch)
    {
        const uint32_t step = total / 2, past = line % step;
        return past + step / 4 < step + afterLatch ? step - past + afterLatch : 2 * step - past + afterLatch;
    }

    // ---- Any thread.

    bool asks() const { return wanted && stuck < 2; }
    bool on() const { return load(state) == On; }
    bool eager() const { return load(untimed) >= eagerly; } // the times asked for say nothing
    bool busy() const { return load(state) != Off; }

    // Before the timing is changed or stopped.
    template<class Hw>
    void leave(Hw &hw)
    {
        if (!busy()) return;
        hw.lock();
        if (on()) hw.follow(false);
        store(state, Off);
        hw.unlock();
    }

    // With the controller's lock held, after the registers of a frame.
    template<class Hw>
    void handOver(Hw &hw) { if (on()) hw.go(); }

    // Copy thread, for a finished frame that is to appear at atNs, in a scan that began sinceNs ago. When it should appear, or 0
    // for as soon as it can.
    uint64_t when(uint64_t atNs, uint64_t nowNs, uint64_t sinceNs)
    {
        const uint64_t began = nowNs - sinceNs, next = (sinceNs + guardNs) / stepNs + 1;
        const uint64_t first = next > shortest ? next : shortest;       // the first step that is left
        if (eager()) {
            // A program with an even rhythm of its own keeps it. Some of its frames are a millisecond or two late, and where its clock
            // and the panel's meet they would go a step back and forth. So one that is a little early for its step waits for that,
            // until for a second there was time to spare for the step before.
            const uint64_t due = __atomic_load_n(&shownNs, __ATOMIC_SEQ_CST) + load(rhythm) * stepNs, left = first * stepNs - sinceNs;
            const uint64_t own = due > began ? (due - began + stepNs / 2) / stepNs : 0;
            const bool sooner = own == first + 1;
            kept = sooner && left >= tightNs ? kept + 1 : 0;
            if (own > longest || (own != first && !sooner) || (sooner && (left > wideNs || kept > patience))) {
                kept = 0;
                return 0;
            }
            return began + own * stepNs;
        }
        // At the fixed rate frames appear as soon as they can, some 10 ms before the time asked for, and a display link that allows
        // for one frame of latency waits for that: with frames on time it made only every other one. So they are two to three steps
        // early. The times may lie anywhere between two steps, so each is as early as the last one.
        if (atNs <= nowNs || atNs - nowNs > farNs || atNs < began + early + stepNs) return 0;
        const uint64_t until = atNs - began;
        uint64_t step = (until - early + stepNs / 2) / stepNs, by = until - step * stepNs;
        if (by < 19 * stepNs / 10 || by > 31 * stepNs / 10) {
            step = until / stepNs - 2;
            by = until - step * stepNs;
        }
        early = by;
        return step < first ? 0 : began + step * stepNs;
    }

    struct Plan {
        uint64_t waitNs; // before the frame is handed over
        bool again;      // then ask again: another scan comes first
        bool repeat;     // and have that one begin early
    };

    // When to hand over a frame that is to appear at atNs, in a scan that began sinceNs ago. The scan ends at the first step after
    // that, so not before the step in front of the right one.
    static Plan plan(uint64_t atNs, uint64_t nowNs, uint64_t sinceNs)
    {
        const uint64_t began = nowNs - sinceNs;
        if (atNs <= nowNs || atNs - nowNs > farNs) return {0, false, false};
        const uint64_t steps = (atNs - began + stepNs / 2) / stepNs;
        const auto until = [sinceNs](uint64_t step) {
            const uint64_t from = step * stepNs + guardNs;
            return from > sinceNs ? from - sinceNs : 0;
        };
        if (steps <= shortest) return {0, false, false};
        if (steps <= longest) return {until(steps - 1), false, false};
        // Longer than the panel waits. The old picture comes once more, as soon as it can if that leaves this frame its place.
        const uint64_t next = sinceNs / stepNs + 1, end = next > shortest ? next : shortest;
        const bool early = end < longest && steps - end >= shortest;
        return {until(early ? end : longest), true, early};
    }

    uint32_t entries = 0, stuck = 0;

private:
    enum State : uint32_t { Off, Ready, On };
    static uint32_t load(const uint32_t &v) { return __atomic_load_n(&v, __ATOMIC_SEQ_CST); }
    static void store(uint32_t &v, uint32_t value) { __atomic_store_n(&v, value, __ATOMIC_SEQ_CST); }
    // The rhythm in steps, if it is even and falls on the grid: the middle one of the last seven distances, and four more near it.
    void listen(uint64_t sinceNs)
    {
        distances[heard++ % 7] = sinceNs;
        uint64_t v[7];
        for (uint32_t i = 0; i < 7; ++i) {
            uint32_t at = i;
            for (; at && v[at - 1] > distances[i]; --at) v[at] = v[at - 1];
            v[at] = distances[i];
        }
        uint64_t sum = 0;
        uint32_t near = 0;
        for (uint64_t one : v)
            if (one + 2000000 > v[3] && one < v[3] + 2000000) { sum += one; ++near; }
        const uint64_t mean = sum / near, steps = (mean + stepNs / 2) / stepNs;
        const uint64_t off = mean > steps * stepNs ? mean - steps * stepNs : steps * stepNs - mean;
        store(rhythm, near >= 5 && off < stepNs / 10 ? static_cast<uint32_t>(steps) : 0);
    }

    uint32_t state = Off;
    bool wanted = false;
    uint32_t score = 0, mark = 0, seen = 0, looked = 0, untimed = 0, shownScan = 0, rhythm = 0, heard = 0, kept = 0;
    uint64_t lastAt = 0, lastFrame = 0, seenAt = 0, apart = 0, told = 0, saidAt = 0, shownNs = 0, early = 2 * stepNs, distances[7] = {};
};
} // namespace x1e_display

// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// The panel follows a program that draws 45 to 110 frames a second on the whole screen.
//
// At a fixed 120 Hz such frames stay for 8.3 and 16.7 ms in turn. For an adaptive screen the system plans its frames on a grid
// of 4.17 ms, half a scan, and the display controller can end its scans on that same grid: at the first step after it was told
// that a frame is there, no sooner than 8.3 ms, and after 20.8 ms (48 Hz, the longest that the panel takes) by itself. Frames
// planned 12.5 ms apart then all stay for 12.5 ms.
//
// An odd number of steps between two frames is what a fixed 120 Hz cannot show. None of 1,500 frames had one while scrolling,
// typing, playing a video and switching spaces, so a few of them turn this on. All other work keeps the fixed rate, with its
// phase and its slower scans of a still picture (X1EIdleRefresh.h).
//
// Most games do not say when a frame is due. The system then plans for 120 a second until one is late, puts that one a single
// step after the last, which no panel can do, and starts over: 2, 2, 2, 1, 5 steps for an even 100 frames a second. Such times
// are not worth waiting for. These frames appear at the first step after they are finished.
namespace x1e_display {
class VariableRefresh {
public:
    static constexpr uint64_t stepNs = 4166667, guardNs = 300000, quietNs = 250000000, farNs = 60000000, stuckNs = 45000000;
    static constexpr uint32_t shortest = 2, longest = 5;            // steps in a scan
    static constexpr uint32_t enter = 15, full = 30, oddWeight = 6; // three odd distances in, 30 even ones out
    static constexpr uint32_t guessed = 40, guesses = 60;           // two single steps within 40 frames

    // ---- The display's own thread.

    // A frame of the desktop, handed in at sentNs, that is to appear at atNs. Longer distances are left to the slower fixed rates,
    // which are exact for videos of 24 and 25 frames.
    void frame(uint64_t atNs, uint64_t sentNs)
    {
        const uint64_t steps = atNs > lastAt ? (atNs - lastAt + stepNs / 2) / stepNs : 0;
        const uint64_t since = sentNs > lastFrame ? sentNs - lastFrame : 0;
        lastAt = atNs;
        lastFrame = sentNs;
        uint32_t guess = load(loose);
        if (steps == 1) guess = guess + guessed < guesses ? guess + guessed : guesses;
        else if (guess) --guess;
        store(loose, guess);
        apart = apart - apart / 4 + (since < 16 * stepNs ? since : 16 * stepNs) / 4;
        if (eager() ? since > 9 * stepNs : steps > 7) score = score > oddWeight ? score - oddWeight : 0;
        else if (eager()) score = full;
        else if (steps > 1 && steps & 1) score = score + oddWeight < full ? score + oddWeight : full;
        else if (steps && score) --score;
        if (score >= enter) wanted = true;
        else if (!score) wanted = false;
    }

    // Every tick. Hw: void lock(), unlock(); bool possible(); uint32_t scans(); void prepare(); void follow(bool); void go().
    // The controller obeys the switch at once but takes the longest scan with the next one. Switched on before that it never
    // ends the scan, and after a second or so only turning the panel off and on helps. So the length goes first, by two scans.
    template<class Hw>
    void tick(Hw &hw, uint64_t nowNs)
    {
        const uint32_t scans = hw.scans();
        if (scans != seen || !load(state)) { seen = scans; seenAt = nowNs; }
        if (nowNs > lastFrame && nowNs - lastFrame >= quietNs) { wanted = false; score = 0; store(loose, 0); }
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
            if (load(state) == Ready) { ahead = 2; steady = 0; patience = 30; hw.follow(true); store(state, On); ++entries; }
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

    // A frame appeared with this scan.
    void shown(uint32_t scans) { shownScan = scans; }

    // Every look. Whether the old picture should come once more with the next step. A program that draws 35 to 55 frames a second
    // when it likes would often be a little too late for the longest scan, and then wait for all of the next one.
    bool repeats(uint32_t scans, uint32_t line, uint32_t total) const
    {
        return eager() && scans == shownScan && apart >= 17 * stepNs / 4 && line / (total / 2) + 1 == apart / (2 * stepNs);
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
    bool eager() const { return load(loose) > guessed; } // the times asked for are guesses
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

    // Copy thread, for a finished frame. At the fixed rate frames appear as soon as they can, some 10 ms before the time asked for,
    // and a display link that allows for one frame of latency waits for that: with frames on time it made only every other one.
    // So all of them are up to two steps early, by the same amount. One that does not fit moves the ones after it too, and
    // the next try to be earlier comes later each time.
    uint64_t early(uint64_t atNs, uint64_t nowNs, uint64_t sinceNs)
    {
        if (atNs <= nowNs || atNs - nowNs > farNs) return atNs;
        const uint64_t due = (atNs - (nowNs - sinceNs) + stepNs / 2) / stepNs, next = (sinceNs + guardNs) / stepNs + 1;
        const uint64_t first = next > shortest ? next : shortest;
        const auto fits = [due, first](uint32_t by) {
            const uint64_t at = due > by ? due - by : 0;
            return at <= longest ? at >= first : first <= longest && first + shortest <= at; // the latter after a repeat
        };
        if (ahead && !fits(ahead)) {
            do --ahead; while (ahead && !fits(ahead));
            steady = 0;
            if (patience < 1000) patience *= 2;
        } else if (ahead < 2 && fits(ahead + 1)) {
            if (++steady >= patience) { ++ahead; steady = 0; }
        } else steady = 0;
        return atNs - ahead * stepNs;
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
    uint32_t state = Off;
    bool wanted = false;
    uint32_t score = 0, mark = 0, seen = 0, looked = 0, loose = 0, shownScan = 0, ahead = 0, steady = 0, patience = 30;
    uint64_t lastAt = 0, lastFrame = 0, seenAt = 0, apart = 0, told = 0;
};
} // namespace x1e_display

// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EVariableRefresh.h"
#include <cassert>
#include <cstdio>
#include <vector>
using x1e_display::VariableRefresh;
static constexpr uint64_t kLine = 1000000000ULL / 120 / 1650, kStep = 825 * kLine, kMs = 1000000;

// The controller as measured: scans of 1650 lines; while it follows, of 1650, 2475, 3300 or 4125, ended at the first step after a
// frame is handed over. The longest scan counts from the scan after the one in which it was set.
struct Panel {
    uint64_t now = 1000 * kMs, began = 1000 * kMs;
    uint32_t count = 0, longest = 0, nextLongest = 0;
    bool ok = true, following = false, told = false, locked = false, dead = false;
    std::vector<uint32_t> lengths;
    void lock() { assert(!locked); locked = true; }
    void unlock() { assert(locked); locked = false; }
    bool possible() const { return ok; }
    uint32_t scans() const { return count; }
    void prepare() { assert(locked); nextLongest = 4125; }
    void follow(bool on) { assert(locked); following = on; if (on && longest != 4125) dead = true; }
    void go() { assert(locked); told = true; }
    uint32_t line() const { return static_cast<uint32_t>((now - began) / kLine); }
    void run(uint64_t until)
    {
        for (; now < until; now += kLine) {
            const uint32_t l = line();
            const bool step = l >= 1650 && (l - 1650) % 825 == 0;
            if (dead || !(following ? step && (told || l >= longest) : l >= 1650)) continue;
            lengths.push_back(l);
            began = now; ++count; told = false; longest = nextLongest;
        }
    }
};

// A program whose frames are due at these times, each announced two scans ahead, through the driver's two threads.
struct Bench {
    Panel hw; VariableRefresh v;
    uint64_t nextTick = 0;
    unsigned told = 0, looks = 0, repeated = 0;
    uint64_t lastTold = 0;
    bool waiting = false;
    void tickUntil(uint64_t t)
    {
        if (!nextTick) nextTick = hw.now + 1000;
        while (nextTick <= t) {
            hw.run(nextTick);
            v.tick(hw, hw.now);
            ++looks;
            if (v.on()) {
                if (!waiting && v.repeats(hw.scans(), hw.line(), 1650)) { ++repeated; hw.lock(); v.handOver(hw); hw.unlock(); }
                if (v.tells(hw.now - hw.line() % 825 * kLine)) {
                    // Even ticks, whatever the scans are.
                    const uint64_t at = hw.now - hw.line() % 825 * kLine;
                    if (lastTold) { assert(at - lastTold > 2 * kStep - kLine * 40 && at - lastTold < 2 * kStep + kLine * 40); }
                    lastTold = at;
                    ++told;
                }
                nextTick = hw.now + VariableRefresh::toTick(hw.line(), 1650, 16) * kLine + 100000;
            } else { v.toldAt(hw.now - hw.line() * kLine); lastTold = 0; ++told; nextTick = hw.now + (1650 + 16 - hw.line() % 1650) * kLine; }
        }
        hw.run(t);
    }
    // The time at which it was on the screen.
    uint64_t show(uint64_t due, uint64_t announced, uint64_t drawn)
    {
        tickUntil(announced);
        waiting = true;
        v.frame(due, hw.now);
        tickUntil(announced + drawn);
        for (unsigned n = 0; n < 3 && v.on() && !v.eager(); ++n) {
            if (!n) due = v.early(due, hw.now, hw.now - hw.began);
            const auto p = VariableRefresh::plan(due, hw.now, hw.now - hw.began);
            assert(p.waitNs <= 21 * kMs);
            if (p.repeat) { hw.lock(); v.handOver(hw); hw.unlock(); }
            tickUntil(hw.now + p.waitNs);
            if (!p.again) break;
        }
        hw.lock(); v.handOver(hw); hw.unlock();
        const uint32_t scan = hw.count;
        while (hw.count == scan) tickUntil(hw.now + kMs / 10);
        v.shown(hw.count);
        waiting = false;
        return hw.began;
    }
};

int main()
{
    // 80, 60, 48 and 96 frames a second, a mixture, and 40 to 45: evenly, all as early as the last one.
    const std::vector<std::vector<uint32_t>> plans = {{3}, {5}, {2, 3}, {3, 4}, {3, 5, 2, 4}, {5, 6, 5}, {7}, {5, 7, 6}};
    for (const auto &steps : plans) {
        Bench b;
        b.tickUntil(b.hw.now + 180 * kMs);
        // The grid is the panel's own: it starts with one of its scans.
        uint64_t due = b.hw.began + 4 * kStep;
        int64_t last = 0;
        unsigned moved = 0;
        for (unsigned n = 0; n < 600; ++n) {
            due += steps[n % steps.size()] * kStep;
            const uint64_t shown = b.show(due, due - 13 * kMs > b.hw.now ? due - 13 * kMs : b.hw.now, 2 * kMs);
            const int64_t off = static_cast<int64_t>(shown - due);
            if (n >= 40) moved += off - last > 400000 || last - off > 400000;
            assert(off < 400000);
            last = off;
        }
        printf("steps %u,%u..: moved %u times, %u scans, entries %u, %u of %u looks told\n", steps[0], steps[steps.size() - 1], moved,
               b.hw.count, b.v.entries, b.told, b.looks);
        assert(b.v.on() && b.v.entries == 1 && !b.v.stuck && moved <= (steps[0] < 5 ? 0u : 8u));
        for (uint32_t l : b.hw.lengths) assert(l >= 1649 && l <= 4126);
        // It ends when the frames do.
        b.tickUntil(b.hw.now + 400 * kMs);
        assert(!b.v.busy() && !b.hw.following);
        const uint32_t at = b.hw.count;
        b.tickUntil(b.hw.now + 1000 * kMs);
        assert(b.hw.count - at >= 119 && b.hw.count - at <= 121);
    }
    // 120, 60, 40, 30, 25 and 24 frames a second keep the fixed rate.
    for (const auto &steps : std::vector<std::vector<uint32_t>>{{2}, {4}, {6}, {8}, {10, 9, 10, 9, 10}, {10}}) {
        Bench b;
        uint64_t due = b.hw.began + 100 * kMs;
        for (unsigned n = 0; n < 300; ++n) { due += steps[n % steps.size()] * kStep; b.show(due, due - 13 * kMs > b.hw.now ? due - 13 * kMs : b.hw.now, kMs); }
        assert(!b.v.entries && !b.v.busy());
    }
    // A slower program is less early, just as evenly. One frame that takes too long moves the rest, and they come back a step at a time.
    {
        Bench b;
        uint64_t due = b.hw.began + 100 * kMs;
        int64_t last = 0;
        unsigned moved = 0;
        for (unsigned n = 0; n < 400; ++n) {
            due += 3 * kStep;
            const uint64_t shown = b.show(due, due - 13 * kMs > b.hw.now ? due - 13 * kMs : b.hw.now, n == 200 ? 16 * kMs : 6 * kMs);
            while (shown > due + kStep / 2) due += kStep; // the system plans on from a late one
            const int64_t off = static_cast<int64_t>(shown - due);
            if (n >= 40) moved += off - last > 400000 || last - off > 400000;
            last = off;
        }
        const int steps = static_cast<int>((static_cast<int64_t>(kStep / 2) - last) / static_cast<int64_t>(kStep));
        printf("drawn in 6 ms: %d steps early, moved %u times\n", steps, moved);
        assert(b.v.on() && steps == 1 && moved <= 3);
    }
    { // Not while the timing is being changed, and out at once when it is about to be.
        Bench b; b.hw.ok = false;
        uint64_t due = b.hw.began + 100 * kMs;
        auto play = [&](unsigned frames) { for (unsigned n = 0; n < frames; ++n) { due += 3 * kStep; b.show(due, due - 13 * kMs > b.hw.now ? due - 13 * kMs : b.hw.now, kMs); } };
        play(50); assert(!b.v.busy());
        b.hw.ok = true; play(20); assert(b.v.on());
        b.v.leave(b.hw); assert(!b.v.busy() && !b.hw.following);
        play(5); assert(b.v.on());
        // A scan that never ends: off within 50 ms, and for good the second time.
        for (unsigned n = 1; n <= 2; ++n) {
            b.hw.dead = true;
            const uint64_t from = b.hw.now;
            while (b.v.busy()) { b.tickUntil(b.hw.now + kMs); assert(b.hw.now - from < 60 * kMs); }
            assert(b.v.stuck == n && !b.hw.following);
            b.hw.dead = false; b.tickUntil(b.hw.now + 10 * kMs); due = b.hw.now + 20 * kMs;
            play(30); assert(b.v.on() == (n == 1));
        }
    }
    // Programs that do not say when a frame is due, with the times that the system then asks for.
    for (unsigned hz : {110u, 100u, 90u, 80u, 72u, 65u, 60u, 55u, 50u, 45u, 40u}) {
        Bench b;
        uint64_t at = b.hw.now + 50 * kMs, plan = at + 13 * kMs;
        bool again = false;
        unsigned late = 0, all = 0, noise = 1;
        for (unsigned n = 0; n < 600; ++n) {
            at += 1000 * kMs / hz;
            noise = noise * 1103515245u + 12345u;
            const uint64_t sent = at + (noise >> 16) % (2 * kMs);
            if (again || plan + 7 * kStep < sent) { plan = b.hw.began + (sent + 10 * kMs - b.hw.began) / kStep * kStep + kStep; again = false; }
            else if (plan + 2 * kStep < sent + kMs) { plan += kStep; again = true; }
            else plan += 2 * kStep;
            const uint64_t from = sent > b.hw.now ? sent : b.hw.now, shown = b.show(plan, from, kMs);
            if (n >= 150) { ++all; late += shown > from + kMs + kStep + 400000; }
        }
        printf("%u a second at any time: on %d, eager %d, %u of %u more than a step after they were finished, %u repeats, entries %u\n", hz, b.v.on(),
               b.v.eager(), late, all, b.repeated, b.v.entries);
    }
    puts("ok");
}

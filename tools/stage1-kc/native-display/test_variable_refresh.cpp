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

static constexpr uint64_t kAhead = 14900000; // a frame composed at one of the system's ticks is due so long after it is handed in
static constexpr uint64_t kSaid = 1833333;   // the time that the system is told for a scan is so long after it began

// A program whose frames are due at these times, each handed in at some time before, through the driver's two threads.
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
        v.frame(due, hw.now, due + kMs / 10 > hw.now ? due + kMs / 10 - hw.now : 0);
        tickUntil(announced + drawn);
        for (unsigned n = 0; n < 3 && v.on(); ++n) {
            if (!n && !(due = v.when(due, hw.now, hw.now - hw.began))) break;
            const auto p = VariableRefresh::plan(due, hw.now, hw.now - hw.began);
            assert(p.waitNs <= 21 * kMs);
            if (p.repeat) { hw.lock(); v.handOver(hw); hw.unlock(); }
            tickUntil(hw.now + p.waitNs);
            if (!p.again) break;
        }
        hw.lock(); v.handOver(hw); hw.unlock();
        const uint32_t scan = hw.count;
        while (hw.count == scan) tickUntil(hw.now + kMs / 10);
        v.shown(hw.count, hw.began);
        v.said(hw.began + kSaid);
        waiting = false;
        return hw.began;
    }
};

int main()
{
    // 80, 48 and 96 frames a second and mixtures: evenly, all as early as the last one. Those further apart than the panel waits, 34
    // to 45 a second, which the system never asked for, are at least not late.
    const std::vector<std::vector<uint32_t>> plans = {{3}, {5}, {2, 3}, {3, 4}, {3, 5, 2, 4}, {5, 6, 5}, {7}, {5, 7, 6}};
    for (const auto &steps : plans) {
        Bench b;
        b.tickUntil(b.hw.now + 180 * kMs);
        // The grid is the panel's own: it starts with one of its scans.
        uint64_t due = b.hw.began + kSaid + 4 * kStep;
        int64_t last = 0;
        unsigned moved = 0;
        for (unsigned n = 0; n < 600; ++n) {
            due += steps[n % steps.size()] * kStep;
            const uint64_t shown = b.show(due, due - kAhead > b.hw.now ? due - kAhead : b.hw.now, 2 * kMs);
            const int64_t off = static_cast<int64_t>(shown - due);
            if (n >= 40) moved += off - last > 400000 || last - off > 400000;
            assert(off < 400000);
            last = off;
        }
        printf("steps %u,%u..: moved %u times, %u scans, entries %u, %u of %u looks told\n", steps[0], steps[steps.size() - 1], moved,
               b.hw.count, b.v.entries, b.told, b.looks);
        bool within = true;
        for (uint32_t one : steps) within = within && one <= VariableRefresh::longest;
        assert(b.v.on() && b.v.entries == 1 && !b.v.stuck && (!within || !moved));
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
        for (unsigned n = 0; n < 300; ++n) { due += steps[n % steps.size()] * kStep; b.show(due, due - kAhead > b.hw.now ? due - kAhead : b.hw.now, kMs); }
        assert(!b.v.entries && !b.v.busy());
    }
    // A slower program is less early, just as evenly. One frame that takes too long does not move the rest.
    for (uint64_t drawn : {2 * kMs, 8 * kMs}) {
        Bench b;
        uint64_t due = b.hw.began + kSaid + 24 * kStep;
        int64_t last = 0;
        unsigned moved = 0;
        for (unsigned n = 0; n < 400; ++n) {
            due += 3 * kStep;
            const uint64_t shown = b.show(due, due - kAhead > b.hw.now ? due - kAhead : b.hw.now, n == 200 ? 16 * kMs : drawn);
            while (shown > due + kStep / 2) due += kStep; // the system plans on from a late one
            const int64_t off = static_cast<int64_t>(shown - due);
            if (n >= 40) moved += off - last > 400000 || last - off > 400000;
            last = off;
        }
        const int steps = static_cast<int>(-last / static_cast<int64_t>(kStep)); // due = scan + steps + kSaid
        printf("drawn in %llu ms: %d steps early, moved %u times\n", drawn / kMs, steps, moved);
        assert(b.v.on() && !b.v.eager() && steps == (drawn < 5 * kMs ? 2 : 1) && moved <= 3);
    }
    // Whenever it is finished: also just before a step that is one too early.
    for (uint64_t drawn = kMs / 20; drawn < 4 * kMs; drawn += kMs / 20) {
        Bench b;
        uint64_t due = b.hw.began + kSaid + 24 * kStep, last = 0;
        unsigned uneven = 0;
        for (unsigned n = 0; n < 200; ++n) {
            due += 3 * kStep;
            const uint64_t shown = b.show(due, due - kAhead > b.hw.now ? due - kAhead : b.hw.now, drawn + (n % 7 == 3 ? 150000 : 0));
            if (n >= 40) uneven += (shown - last + kStep / 2) / kStep != 3;
            last = shown;
        }
        if (uneven) printf("drawn in %.2f ms: %u of 160 uneven\n", static_cast<double>(drawn) / 1e6, uneven);
        assert(b.v.on() && !b.v.eager() && !uneven);
    }
    // The times that the system asks for lie anywhere between two steps, always the same and to 0.1 ms.
    for (unsigned part = 0; part < 20; ++part) {
        Bench b;
        uint64_t due = b.hw.began + 24 * kStep + part * kStep / 20, last = 0;
        unsigned uneven = 0, noise = part + 1;
        int64_t least = 1000 * kMs;
        for (unsigned n = 0; n < 200; ++n) {
            due += 3 * kStep;
            noise = noise * 1103515245u + 12345u;
            const uint64_t asked = due + (noise >> 16) % 200000;
            const uint64_t shown = b.show(asked, due - kAhead > b.hw.now ? due - kAhead : b.hw.now, kMs / 10);
            if (n >= 40) {
                uneven += (shown - last + kStep / 2) / kStep != 3;
                if (static_cast<int64_t>(asked - shown) < least) least = static_cast<int64_t>(asked - shown);
            }
            last = shown;
        }
        if (uneven || least < 7900000) printf("%u/20 of a step off: %u of 160 uneven, %lld us early at least\n", part, uneven, least / 1000);
        assert(b.v.on() && !b.v.eager() && !uneven && least >= 7900000);
    }
    { // Not while the timing is being changed, and out at once when it is about to be.
        Bench b; b.hw.ok = false;
        uint64_t due = b.hw.began + 100 * kMs;
        auto play = [&](unsigned frames) { for (unsigned n = 0; n < frames; ++n) { due += 3 * kStep; b.show(due, due - kAhead > b.hw.now ? due - kAhead : b.hw.now, kMs); } };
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
    // Programs that draw when they like. The system asks for one of its ticks, 7.3 ms or more after it began to compose the frame. The
    // ticks are 8.3 ms apart, counted from the last frame's scan when it is told about that, or else on a grid of their own.
    for (bool told : {true, false}) for (unsigned hz : {110u, 100u, 90u, 80u, 72u, 65u, 60u, 55u, 50u, 45u, 40u, 30u}) {
        Bench b;
        uint64_t at = b.hw.now + 50 * kMs, grid = b.hw.began;
        unsigned late = 0, all = 0, noise = 1;
        for (unsigned n = 0; n < 600; ++n) {
            at += 1000 * kMs / hz;
            noise = noise * 1103515245u + 12345u;
            const uint64_t sent = at + (noise >> 16) % (2 * kMs), from = sent > b.hw.now ? sent : b.hw.now;
            if (told) grid = b.hw.began;
            const uint64_t plan = grid + kSaid + (from + 7300000 - grid - kSaid) / (2 * kStep) * 2 * kStep + 2 * kStep;
            const uint64_t shown = b.show(plan, from, kMs / 10);
            if (n >= 150) { ++all; late += shown > from + kStep + 400000 + (hz == 60 || hz == 80 ? 1500000 : 0) && shown > from + 2 * kMs; }
        }
        printf("%u a second when it likes, %s: on %d, eager %d, %u of %u more than a step after they were finished, %u repeats, entries %u\n", hz,
               told ? "ticks from the last scan" : "ticks of their own", b.v.on(), b.v.eager(), late, all, b.repeated, b.v.entries);
        assert(b.v.on() && b.v.eager() && b.v.entries == 1 && !late);
    }
    // One with an even rhythm keeps it, wherever its clock is against the panel's, though its frames are up to 0.4 ms off and one in
    // thirty is late by up to 2 ms. Those cost a step only once a second or so.
    for (unsigned rhythm : {3u, 4u, 5u, 6u, 8u}) for (bool lates : {false, true}) {
        unsigned worst = 0, sum = 0, followed = 0;
        uint64_t waited = 0;
        for (unsigned phase = 0; phase < 42; ++phase) {
            Bench b;
            uint64_t at = b.hw.began + 50 * kStep + phase * 100000, last = 0;
            unsigned uneven = 0, noise = phase + 1;
            for (unsigned n = 0; n < 700; ++n) {
                at += rhythm * kStep;
                noise = noise * 1103515245u + 12345u;
                const uint64_t sent = at + (noise >> 16) % 400000 + (lates && n % 30 == 7 ? (noise >> 8) % 2000000 : 0);
                const uint64_t from = sent > b.hw.now ? sent : b.hw.now;
                const uint64_t plan = b.hw.began + kSaid + (from + 7300000 - b.hw.began - kSaid) / (2 * kStep) * 2 * kStep + 2 * kStep;
                const uint64_t shown = b.show(plan, from, kMs / 10);
                if (n >= 100) { uneven += (shown - last + kStep / 2) / kStep != rhythm; waited += shown - from; }
                last = shown;
            }
            followed += b.v.on();
            sum += uneven;
            if (uneven > worst) worst = uneven;
        }
        printf("every %u steps%s: %u of 42 phases followed, at most %u of 600 uneven, %u in all, shown after %.1f ms\n", rhythm,
               lates ? ", some late" : "", followed, worst, sum, static_cast<double>(waited) / 42 / 600 / 1e6);
        assert(worst <= (lates ? 12u : 0u) && (rhythm & 1 ? followed == 42 : followed > 15));
    }
    // A full screen program quits, and with every frame of the page behind it the system asks for the last time of that program.
    for (bool likes : {false, true}) for (unsigned page : {2u, 4u}) {
        Bench b;
        uint64_t at = b.hw.began + 50 * kStep, due = 0;
        for (unsigned n = 0; n < 200; ++n) {
            at += likes ? 1000 * kMs / 90 : 3 * kStep;
            const uint64_t from = at > b.hw.now ? at : b.hw.now;
            due = likes ? b.hw.began + kSaid + (from + 7300000 - b.hw.began - kSaid) / (2 * kStep) * 2 * kStep + 2 * kStep : at + kAhead;
            b.show(due, from, kMs / 10);
        }
        assert(b.v.on() && b.v.eager() == likes);
        const uint64_t quit = b.hw.now;
        unsigned frames = 0;
        for (at = quit; b.v.on() && frames < 1000; ++frames) { at += page * kStep; b.show(due, at > b.hw.now ? at : b.hw.now, kMs); }
        printf("%s quits, a page of %u a second with its last time: %u frames until the fixed rate\n", likes ? "one that draws when it likes" :
               "a timed one", 240 / page, frames);
        assert(frames < 110);
    }
    puts("ok");
}

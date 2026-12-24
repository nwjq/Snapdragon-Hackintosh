// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EIdleRefresh.h"
#include <atomic>
#include <cassert>
#include <mutex>
#include <thread>
struct Hw {
    std::mutex m;
    unsigned scans = 10, writes = 0;
    bool ok = true;
    void lock() { m.lock(); }
    void unlock() { m.unlock(); }
    void period(unsigned n) { assert(scans != n); scans = n; ++writes; }
    bool allowed() { return ok; }
};
int main()
{
    Hw hw; x1e_display::IdleRefresh r;
    r.active(hw, 1000);
    assert(!r.still(hw, 1199) && hw.writes == 0);
    hw.ok = false; assert(!r.still(hw, 1200)); hw.ok = true;
    assert(r.still(hw, 1200) && hw.scans == 20 && r.slow());
    assert(!r.still(hw, 5000) && hw.writes == 1);
    r.active(hw, 5001); assert(hw.scans == 10 && !r.slow());
    r.active(hw, 5002); assert(hw.writes == 2);
    // Frames 1, 2, 3, 4, 5 ticks apart, and typing.
    auto play = [&](uint64_t startMs, uint64_t gapUs) {
        r.active(hw, startMs);
        unsigned half = 0;
        for (uint64_t us = startMs * 1000, end = us + 2000000, next = us; us < end; us += 8333) {
            if (us >= next) { r.frame(hw, us, false); next += gapUs; }
            if ((us / 8333) % 120 == 1) r.frame(hw, us, false); // something else once a second
            r.still(hw, us / 1000);
            half = r.rate();
            assert(!half || r.paced(us / 1000));
        }
        return half;
    };
    assert(!play(10000, 8333) && play(20000, 16667) == 20 && !play(30000, 25000) && play(40000, 33333) == 20);
    assert(play(50000, 41667) == 25 && play(53000, 41708) == 25 && play(56000, 40000) == 24); // 24, 23.976 and 25 frames a second
    assert(play(60000, 120000) && hw.scans == 20);
    r.frame(hw, 70000000, true); assert(r.slow());       // the first frame of scrolling
    r.frame(hw, 70008333, true); assert(!r.slow() && hw.scans == 10);
    assert(play(80000, 120000));
    for (uint64_t i = 0; i < 4; ++i) { assert(r.slow()); r.frame(hw, 90000000 + i * 8333, false); } // of an animation
    assert(!r.slow() && hw.scans == 10);
    assert(!r.still(hw, 90100) && r.still(hw, 90300) && !r.paced(90300));
    r.active(hw, 90400);                                 // the cursor
    assert(hw.scans == 10);
    // From 25 frames a second to a still picture, to 60 held back to 50, and to 120.
    assert(play(91000, 40000) == 24);
    const unsigned before = hw.writes;
    assert(!r.still(hw, 93100) && r.still(hw, 93300) && r.rate() == 20 && hw.writes == before + 1);
    assert(play(94000, 40000) == 24);
    for (uint64_t us = 96000000; us < 97000000; us += 20000) { r.frame(hw, us, false); r.still(hw, us / 1000); }
    assert(r.rate() == 20);
    assert(play(98000, 40000) == 24);
    for (uint64_t i = 0; i < 4; ++i) r.frame(hw, 100000000 + i * 8333, false);
    assert(!r.slow() && hw.scans == 10);
    // 120 frames a second that start on a still picture, where the panel takes one a scan: full rate within half a second,
    // and it stays. A real 60 is at half rate most of the time.
    auto run = [&](uint64_t startMs, uint64_t wantUs) {
        r.active(hw, startMs - 5000);
        assert(r.still(hw, startMs - 1000) && r.slow());
        uint64_t slowMs = 0, lastSlow = 0;
        for (uint64_t us = startMs * 1000, end = us + 20000000; us < end;) {
            r.frame(hw, us, false);
            r.still(hw, us / 1000);
            const uint64_t scanUs = r.slow() ? 16667 : 8333, step = wantUs > scanUs ? wantUs : scanUs;
            if (r.slow()) { slowMs += step / 1000; lastSlow = us / 1000 - startMs; }
            us += step;
        }
        return wantUs < 10000 ? lastSlow : slowMs;
    };
    assert(run(300000, 8333) < 500);
    assert(run(400000, 16667) > 16000);
    r.active(hw, 500000);
    // Ticks: at line 16 of every scan, and evenly from there.
    using R = x1e_display::IdleRefresh;
    assert(R::toTick(16, 1000, 20, false) == 2000 && R::toTick(1900, 1000, 20, false) == 2116 && R::toTick(0, 1000, 20, false) == 2016);
    assert(R::toTick(16, 1000, 20, true) == 1000 && R::toTick(1016, 1000, 20, true) == 1000 && R::toTick(1990, 1000, 20, true) == 1026);
    assert(R::toTick(16, 1000, 24, true) == 1000 && R::toTick(1016, 1000, 24, true) == 1400 && R::toTick(1016, 1000, 25, true) == 1500);
    for (unsigned tenths : {20u, 24u, 25u})
        for (uint32_t line = 0; line < 100 * tenths; ++line)
            for (bool paced : {false, true}) {
                const uint32_t scan = 100 * tenths, next = R::toTick(line, 1000, tenths, paced);
                assert(next >= (paced ? 250 : scan / 4) && next < scan + scan / 4 + 16);
                assert((line + next) % scan == 16 || (paced && (line + next) % scan == 1016));
            }
    // Two threads: after the last activity the panel is never left at half rate.
    std::atomic<uint64_t> t{600000}; std::atomic<bool> stop{false};
    std::thread tick([&] { while (!stop) r.still(hw, t + 1000000); });
    for (int i = 0; i < 200000; ++i) { r.active(hw, ++t); }
    stop = true; tick.join(); r.active(hw, ++t); assert(hw.scans == 10 && !r.slow());
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EPowerPolicy.h"
#include <cassert>
#include <initializer_list>

int main()
{
    using namespace x1e_power;
    const uint32_t khz[] = {710400,806400,998400,1190400,1440000,1670400,1920000,
                            2188800,2515200,2707200,2976000,3206400,3417600};
    assert(interactionNs(normal) < interactionNs(legacy));
    assert(interactionNs(saver) < interactionNs(normal));
    // Exercise the actual 8/16 ms feedback loop at different scan phases.
    for (unsigned phase = 0; phase < 16000; phase += 500) {
        for (unsigned hz : {24u, 30u, 60u, 120u}) {
            for (bool high : {false, true}) {
                Animation anim;
                for (unsigned t = phase; t < 1000000;) {
                    unsigned dt = anim.active ? 8000 : 16000;
                    unsigned frames = ((t + dt) * hz) / 1000000 - (t * hz) / 1000000;
                    bool enabled = anim.sample(frames, dt, high);
                    if (t >= 250000) assert(enabled == (hz == 120 || (hz == 60 && !high)));
                    t += dt;
                }
                assert(!anim.sample(0, 48000, high));
            }
        }
    }
    Animation burst;
    assert(!burst.sample(1, 8000, false) && burst.sample(1, 8000, false));
    assert(burst.sample(0, 16000, false));
    assert(!burst.sample(1, 80000, false));
    assert(!burst.sample(UINT64_MAX, 8000, false));
    GpuBudget gpu;
    const auto tick = [&](uint32_t pct, bool video = true, bool input = false,
                          uint32_t maxOpp = 11, unsigned mode = normal) {
        return gpu.limit(mode, input, video, 0, 10000000, pct * 100000, maxOpp);
    };
    for (int i = 0; i < 15; ++i) assert(tick(i % 3 ? 0 : 33) == 11);
    assert(tick(0) == 4);
    assert(tick(0, true, false, 8, saver) == 3);
    assert(tick(0, true, false, 2) == 2);
    for (int i = 0; i < 32; ++i) assert(tick(i % 3 ? 0 : 55) == 4);
    assert(tick(95) == 4);
    assert(tick(85) == 11);
    for (int i = 0; i < 32; ++i) assert(tick(12, false) == 11);
    for (int i = 0; i < 16; ++i)
        gpu.limit(normal, false, false, i % 3 == 0, 10000000, 1000000, 11);
    assert(tick(0) == 4);
    assert(tick(0, true, true) == 11);
    for (int i = 0; i < 16; ++i) tick(10);
    assert(gpu.limit(normal, false, true, 0, 90000000, 0, 11) == 11);
    for (int i = 0; i < 16; ++i) tick(10);
    assert(tick(10, true, false, 11, legacy) == 11);
    for (int i = 0; i < 16; ++i)
        gpu.limit(normal, false, false, i % 2, 10000000, 3100000, 11);
    assert(tick(31) == 6);
    assert(tick(31, true, false, 8, saver) == 4);
    for (int i = 0; i < 16; ++i)
        gpu.limit(normal, false, false, 1, 10000000, 2000000, 11);
    assert(tick(31) == 11);
    constexpr uint64_t ms = CpuBudget::ms;
    CpuBudget budget;
    // Input wakes at 4 ms and regular timer intervals must reach the same
    // limits at the same elapsed time, including fractional milliseconds.
    for (uint64_t dt : {4 * ms, 8 * ms, 16 * ms, uint64_t(4250000)}) {
        budget = {};
        for (uint64_t t = 0; t < 1700 * ms; t += dt) {
            assert(budget.limit(normal, true, false) == (t < 300 * ms ? 12u : 11u));
            budget.sample(350, dt, 66000);
        }
        assert(budget.limit(normal, true, false) == 8);
        budget.sample(350, UINT64_MAX, 66000);
        assert(budget.busyNs == 2200 * ms);
        budget.sample(0, UINT64_MAX, 66000);
        assert(!budget.busyNs);
    }
    budget = {};
    budget.sample(1200, 16 * ms, 54000);
    assert(budget.limit(normal, true, false) == 9);
    assert(budget.limit(normal, true, true) == 10);
    assert(budget.limit(saver, true, false) == 8);
    budget.sample(850, 16 * ms, 73000);
    assert(budget.limit(normal, false, false) == 8);
    budget.sample(800, 16 * ms, 78000);
    assert(budget.limit(normal, true, true) == 7);
    budget.sample(580, 16 * ms, 72000);
    assert(budget.limit(normal, false, false) == 7);
    budget.sample(550, 16 * ms, 69000);
    assert(budget.limit(normal, false, false) == 8);
    budget = {};
    for (int i = 0; i < 18; ++i) budget.sample(350, 16 * ms, 60000);
    assert(budget.limit(normal, true, false) == 12);
    budget.sample(350, 16 * ms, 60000);
    assert(budget.limit(normal, true, false) == 12);
    assert(budget.limit(normal, true, true) == 12);
    budget.sample(350, 8 * ms, 66000);
    assert(budget.limit(normal, false, false) == 11);
    for (int i = 0; i < 90; ++i) budget.sample(350, 16 * ms, 66000);
    assert(budget.limit(normal, false, false) == 8);
    budget.sample(350, 8 * ms, 78000);
    assert(budget.limit(normal, false, true) == 7);
    assert(budget.limit(normal, true, true) == 10);
    assert(budget.limit(saver, false, false) == 6);
    assert(budget.limit(legacy, false, false) == 12);
    budget.sample(0, 8 * ms, 67000);
    assert(budget.hot);
    for (int i = 0; i < 140; ++i) budget.sample(50, 16 * ms, 55000);
    assert(!budget.warm && !budget.hot && !budget.busyNs);
    assert(budget.limit(normal, true, false) == 12);
    for (unsigned m = normal; m <= saver; ++m) {
        for (unsigned i = 0; i <= 12; ++i) {
            // Only the active cluster needs the HID floor, and none goes below 998 MHz, idle or busy.
            assert(cpuLevel(m,khz,i,0,0,false,true,false,0) == cpuFloor);
            assert(cpuLevel(m,khz,i,0,0,false,false,true,0) == cpuFloor);
            // After a late frame no cluster goes below 1.44 GHz.
            for (unsigned u = 0; u <= 100; ++u)
                assert(m == saver || khz[cpuLevel(m,khz,i,u,u,u & 1,u & 2,true,0,true)] >= 1440000);
            assert(cpuLevel(saver,khz,i,0,0,true,true,true,0,true) == cpuFloor);
            assert(cpuLevel(m,khz,i,0,0,true,false,false,0) == cpuFloor && khz[cpuFloor] == 998400);
            assert(cpuLevel(m,khz,i,5,10,true,true,false,0) == (m == saver ? 2u : 3u));
            // One full 8 ms sample moves up two points, only the third in a row gets the highest clock.
            const uint32_t top = m == saver ? 8 : 12, middle = m == saver ? 5 : 9;
            const uint32_t once = cpuLevel(m,khz,i,100,100,true,true,true,8200);
            assert(once >= (i + 2 > 3 ? (i + 2 < top ? i + 2 : top) : 3) && (i > 3 || once <= 6));
            assert(cpuLevel(m,khz,i,100,100,true,true,true,16400) >= middle);
            assert(cpuLevel(m,khz,i,100,100,true,false,false,24600) == top);
            assert(cpuLevel(m,khz,i,50,240,true,false,false,0) == top);
            unsigned previous = 0;
            for (unsigned u = 0; u <= 100; ++u) {
                auto level = cpuLevel(m,khz,i,u,u,true,true,true,saturated(u) * 8300);
                assert(level >= previous && level <= (m == saver ? 8u : 12u));
                previous = level;
            }
        }
    }
    // A page scrolling at 3.42 GHz keeps one core 58% busy, at 1.67 GHz 64%, and settles at a moderate clock.
    unsigned settled = 12;
    for (unsigned i = 0; i < 12; ++i) settled = cpuLevel(normal,khz,settled,settled > 5 ? 58 : 64,80,true,true,true,0);
    assert(settled <= 5);
    // Only a stream at every beat can be late. 60, 30 and 25 frames a second, a pause and a second frame within a beat are not.
    {
        FrameBeat beat;
        auto count = [&](std::initializer_list<unsigned> distances, unsigned times) {
            unsigned n = 0;
            while (times--) for (unsigned d : distances) n += beat.late(d);
            return n;
        };
        assert(count({1}, 100) == 0 && count({2}, 1) == 1 && count({1}, 7) == 0 && count({3}, 1) == 1 && count({1}, 8) == 0);
        assert(count({4}, 1) == 0 && count({1}, 8) == 0 && count({40}, 1) == 0 && count({1, 0}, 8) == 0);
        assert(count({2}, 100) == 5 && count({4}, 100) == 0 && count({5, 5, 4}, 100) == 0 && count({2, 1, 2, 2}, 100) == 0);
        assert(count({1, 1, 1, 2}, 100) >= 98); // 96 frames a second are a stream that misses a beat all the time
    }
    const uint32_t atFloor[3] = {1440, 1440, 1440}, busy[3] = {0, 90, 0};
    assert(memoryMhz(normal, atFloor, busy, false, true, 0, false, true) == 1555 && memoryMhz(normal, atFloor, busy, false, true, 0, false) == 2736);
    const uint32_t slow[3] = {710, 710, 710}, fast[3] = {710, 3417, 710}, none[3] = {}, one[3] = {0, 80, 0}, full[3] = {0, 90, 0};
    assert(memoryMhz(normal, slow, none, false, false, false, false) == 547);
    assert(memoryMhz(normal, fast, one, false, false, false, false) == 2092);
    assert(memoryMhz(normal, fast, full, false, false, false, false) == 4224);
    const uint32_t mid[3] = {710, 1440, 710};
    assert(memoryMhz(normal, slow, one, false, false, false, false) == 547);
    assert(memoryMhz(normal, mid, one, false, false, false, false) == 1555);
    assert(memoryMhz(normal, mid, full, false, false, false, false) == 2736);
    assert(memoryMhz(normal, slow, none, false, true, false, false) == 1555);
    assert(memoryMhz(normal, slow, none, true, true, false, false) == 2092);
    assert(memoryMhz(saver, slow, none, false, false, false, true) == 4224);
    assert(memoryMhz(normal, slow, none, false, true, 52, false) == 1555 && memoryMhz(normal, slow, none, false, true, 498, false) == 2092);
    assert(memoryMhz(normal, slow, none, false, true, 995, false) == 2736 && memoryMhz(normal, slow, none, false, true, ~0u, false) == 2736);
    VideoRate rate; uint32_t mpps = 0; unsigned news = 0;
    for (uint64_t t = 1; t < 3000; t += 40) news += rate.frame(t * ms, 1920 * 1088, &mpps);
    assert(news >= 5 && mpps >= 51 && mpps <= 54);
    assert(!rate.frame(9000 * ms, 1, &mpps) && !rate.frame(9040 * ms, 1, &mpps));
    assert(videoLoad(1, 52, 40 * ms) == 52 && !videoLoad(1, 52, 1000 * ms) && !videoLoad(0, 52, 0));
    for (unsigned bits = 0; bits < 64; ++bits) { // the saver never asks for more
        const uint32_t *clock = bits & 16 ? fast : slow, *used = bits & 32 ? full : one;
        assert(memoryMhz(saver, clock, used, bits & 1, bits & 2, bits & 4 ? 600 : 0, bits & 8) <=
               memoryMhz(normal, clock, used, bits & 1, bits & 2, bits & 4 ? 600 : 0, bits & 8));
    }
    assert(gpuLoad(50, 550, 1250) == 22 && gpuLoad(50, 1250, 1250) == 50 && gpuLoad(50, 550, 0) == 50);
    VideoClock video; // a stream starts at the top, 1080p25 then goes to the lowest clock, 4K60 to the middle one, 4K120 stays
    assert(video.step(52, 1, false) == 481 && video.step(52, 1, false) == 481 && video.step(52, 1, false) == 192);
    assert(video.step(500, 1, false) == 366 && video.step(995, 1, false) == 481 && video.step(995, 1, false) == 481);
    assert(video.step(500, 1, false) == 481 && video.step(500, 1, false) == 366 && video.step(52, 1, false) == 366);
    assert(video.step(52, 1, false) == 192 && video.step(52, 2, false) == 481 && video.step(52, 2, true) == 481);
    MemoryHold hold;
    assert(hold.step(547, 0) == 547 && hold.step(4224, 8 * ms) == 4224);
    for (int i = 0; i < 3; ++i) assert(hold.step(547, 16 * ms) == 4224);
    assert(hold.step(4224, 16 * ms) == 4224);
    for (int i = 0; i < 3; ++i) assert(hold.step(547, 16 * ms) == 4224);
    assert(hold.step(547, 16 * ms) == 547);
}

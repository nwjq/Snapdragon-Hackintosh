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
    CpuBudget budget;
    budget.sample(1200, 16, 54000);
    assert(budget.limit(normal, true, false) == 9);
    assert(budget.limit(normal, true, true) == 10);
    assert(budget.limit(saver, true, false) == 8);
    budget.sample(850, 16, 73000);
    assert(budget.limit(normal, false, false) == 8);
    budget.sample(800, 16, 78000);
    assert(budget.limit(normal, true, true) == 7);
    budget.sample(580, 16, 72000);
    assert(budget.limit(normal, false, false) == 7);
    budget.sample(550, 16, 69000);
    assert(budget.limit(normal, false, false) == 8);
    budget = {};
    for (int i = 0; i < 18; ++i) budget.sample(350, 16, 60000);
    assert(budget.limit(normal, true, false) == 12);
    budget.sample(350, 16, 60000);
    assert(budget.limit(normal, true, false) == 12);
    assert(budget.limit(normal, true, true) == 12);
    budget.sample(350, 8, 66000);
    assert(budget.limit(normal, false, false) == 11);
    for (int i = 0; i < 90; ++i) budget.sample(350, 16, 66000);
    assert(budget.limit(normal, false, false) == 8);
    budget.sample(350, 8, 78000);
    assert(budget.limit(normal, false, true) == 7);
    assert(budget.limit(normal, true, true) == 10);
    assert(budget.limit(saver, false, false) == 6);
    assert(budget.limit(legacy, false, false) == 12);
    budget.sample(0, 8, 67000);
    assert(budget.hot);
    for (int i = 0; i < 140; ++i) budget.sample(50, 16, 55000);
    assert(!budget.warm && !budget.hot && !budget.busyMs);
    assert(budget.limit(normal, true, false) == 12);
    for (unsigned m = normal; m <= saver; ++m) {
        for (unsigned i = 0; i <= 12; ++i) {
            // Only the active cluster needs the HID floor.
            assert(cpuLevel(m,khz,i,0,0,false,true,true,true,true) == 0);
            assert(cpuLevel(m,khz,i,0,0,true,false,false,false,false) == 0);
            assert(cpuLevel(m,khz,i,5,10,true,false,true,false,true) >= 5);
            unsigned previous = 0;
            for (unsigned u = 0; u <= 100; ++u) {
                auto level = cpuLevel(m,khz,i,u,u,true,false,true,true,true);
                assert(level >= previous && level <= (m == saver ? 8u : 12u));
                previous = level;
                assert(gpuFloor(saver,u,true) <= gpuFloor(normal,u,true));
                assert(gpuFloor(saver,u,false) <= 8);
            }
            assert(previous == (m == saver ? 8u : 12u));
        }
    }
}

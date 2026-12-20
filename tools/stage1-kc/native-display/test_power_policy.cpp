// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EPowerPolicy.h"
#include <cassert>

int main()
{
    using namespace x1e_power;
    const uint32_t khz[] = {710400,806400,998400,1190400,1440000,1670400,1920000,
                            2188800,2515200,2707200,2976000,3206400,3417600};
    assert(interactionNs(normal) < interactionNs(legacy));
    assert(interactionNs(saver) < interactionNs(normal));
    CpuBudget budget;
    for (int i = 0; i < 18; ++i) budget.sample(850, 16, 60000);
    assert(budget.limit(normal, true, false) == 12);
    budget.sample(850, 16, 60000);
    assert(budget.limit(normal, true, false) == 12);
    assert(budget.limit(normal, true, true) == 12);
    budget.sample(850, 8, 66000);
    assert(budget.limit(normal, false, false) == 11);
    for (int i = 0; i < 90; ++i) budget.sample(850, 16, 66000);
    assert(budget.limit(normal, false, false) == 8);
    budget.sample(850, 8, 78000);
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

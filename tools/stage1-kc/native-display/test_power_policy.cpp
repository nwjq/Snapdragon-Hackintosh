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

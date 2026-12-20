// SPDX-License-Identifier: MIT
#include "AcerBattery.h"
#include <cassert>
#include <initializer_list>

int main() {
    using acer_battery::flow;
    // 95 -> 96 -> 97 percent on the laptop. Values are raw mW, not signed mA.
    for (int pct : {95, 96, 97}) {
        auto s = flow(0, 1, 2, 10076, pct, 97);
        assert(s.external && s.charging && !s.discharging && !s.held);
    }
    auto tail = flow(0, 1, 2, 207, 97, 97);
    assert(tail.charging && !tail.held);
    auto stopped = flow(0, 1, 2, 0, 97, 97);
    assert(!stopped.charging && stopped.held);
    assert(!flow(0, 1, 2, 0, 96, 97).held);
    for (auto invalid : {0x80000000u, 0xffffffffu}) {
        auto s = flow(0, 1, 2, invalid, 97, 97);
        assert(!s.charging && !s.held);
    }
    assert(flow(2, 1, 1, 0, 50, 95).charging);
    assert(flow(0, 5, 2, 0, 50, 95).charging);
    assert(!flow(0, 1, 1, 50, 95, 95).charging);
    auto offline = flow(1, 2, 0, 12000, 97, 97);
    assert(!offline.external && offline.discharging && !offline.charging && !offline.held);
    auto drain = flow(0, 3, 2, 1550, 98, 97);
    assert(drain.external && drain.discharging && !drain.charging && !drain.held);
    assert(!flow(1, 5, 2, 1234, 97, 97).charging);

    using acer_battery::magnitude;
    using acer_battery::currentMa;
    assert(magnitude(0xffff8836u, true) == 30666);
    assert(currentMa(30666, 0, 11039, true) == -2777);
    assert(currentMa(10076, 0, 12000, false) == 839);
    assert(currentMa(1200, 1, 0, true) == -1200);
    assert(!currentMa(1200, 0, 0, true));
    assert(!magnitude(0xffff8836u, false));
    assert(!magnitude(0xffffffffu, true) && !magnitude(0x80000000u, true));
    assert(magnitude(10076, false) == 10076 && magnitude(12000, true) == 12000);

    acer_battery::Discharge gauge;
    assert(!gauge.sample(35000, 25000, 0));
    assert(!gauge.sample(35000, 18000, 5));
    assert(!gauge.sample(35000, 12000, 10));
    assert(gauge.sample(35000, 15000, 15) == 8400);
    assert(gauge.sample(35000, 60000, 15) == 8400); // duplicate notification
    for (int t = 20; t <= 60; t += 5) assert(gauge.sample(35000, 15000, t) == 8400);
    assert(gauge.sample(35000, 27000, 65) == 7875);
    assert(!gauge.sample(35000, 25000, 90)); // sampling gap
    assert(!gauge.sample(35000, 25000, 4));  // clock rollback
    assert(!gauge.sample(35000, 0, 5) && !gauge.mean);
    assert(!gauge.sample(0, 20000, 6) && !gauge.mean);
}

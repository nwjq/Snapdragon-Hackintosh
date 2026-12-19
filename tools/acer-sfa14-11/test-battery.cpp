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
}

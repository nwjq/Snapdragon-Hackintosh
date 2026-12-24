// SPDX-License-Identifier: MIT
#include <cassert>
#include "X1EAdrenoPreempt.h"

using namespace x1e_gpu;

int main()
{
    PreemptScheduler s;
    uint32_t target = 0;
    assert(!s.chooseTargetRing(true, false, 1000, &target));
    assert(s.chooseTargetRing(false, true, 1000, &target) && target == 1);
    s.beginSwitch(1, 1000);
    assert(s.checkInFlight(1100, true, false) == PreemptAction::Completed && s.loadedRing == 1 && s.lastSwitchUs == 100);

    // A switch that does not start is nudged after 10 ms and after 50 ms, and given up after a second.
    s.beginSwitch(0, 0);
    assert(s.checkInFlight(9000, false, true) == PreemptAction::None);
    assert(s.checkInFlight(11000, false, true) == PreemptAction::Nudge);
    assert(s.checkInFlight(12000, false, true) == PreemptAction::None);
    assert(s.checkInFlight(51000, false, true) == PreemptAction::Nudge);
    assert(s.checkInFlight(1000000, false, true) == PreemptAction::TimeoutDead && s.dead);

    // Nobody looked for longer than that: the nudge still comes first, with another second to work.
    s.reset(0);
    s.beginSwitch(1, 0);
    assert(s.checkInFlight(3000000, false, true) == PreemptAction::Nudge && !s.dead);
    assert(s.checkInFlight(3000100, false, true) == PreemptAction::None && !s.dead);
    assert(s.checkInFlight(3000200, true, true) == PreemptAction::Completed && s.loadedRing == 1);
    s.beginSwitch(0, 4000000);
    assert(s.checkInFlight(7000000, false, true) == PreemptAction::Nudge);
    assert(s.checkInFlight(8000000, false, true) == PreemptAction::TimeoutDead);

    // Busy with something for seconds: nothing to nudge, it may still end.
    assert(s.timeoutsInRow == 1);
    s.reset(0);
    s.beginSwitch(1, 0);
    assert(s.checkInFlight(4900000, false, false) == PreemptAction::None);
    assert(s.checkInFlight(5000000, false, false) == PreemptAction::TimeoutDead && s.timeoutsInRow == 2);
    s.reset(0);
    s.beginSwitch(1, 0);
    assert(s.checkInFlight(4900000, true, false) == PreemptAction::Completed && s.timeoutsInRow == 0 && s.timeouts == 3);
    return 0;
}

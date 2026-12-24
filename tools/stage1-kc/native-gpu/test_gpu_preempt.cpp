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
    assert(s.checkInFlight(1100, true, true, false) == PreemptAction::Completed && s.loadedRing == 1 && s.lastSwitchUs == 100);

    // One that does not start, looked at whenever the scheduler asks for it: nudged when the CP was idle on two looks, and given
    // up well before anyone takes it for a hang of the machine.
    auto run = [&s](uint64_t now, uint32_t *nudges) {
        *nudges = 0;
        for (;;) {
            now += s.nextLookUs(now);
            const PreemptAction act = s.checkInFlight(now, false, false, true);
            if (act == PreemptAction::Nudge) ++*nudges;
            if (act == PreemptAction::TimeoutDead) return now;
        }
    };
    uint32_t nudges = 0;
    s.beginSwitch(0, 0);
    assert(s.nextLookUs(0) == 4000);
    assert(s.checkInFlight(4000, false, false, true) == PreemptAction::None && s.nextLookUs(4000) == 2000);
    assert(s.checkInFlight(6000, false, false, true) == PreemptAction::Nudge);
    const uint64_t end = run(6000, &nudges);
    assert(nudges == 3 && s.dead && end > 60000 && end < 100000);

    // Nobody looked for a long time: the nudges still come first.
    s.reset(0);
    s.beginSwitch(1, 0);
    assert(s.checkInFlight(3000000, false, false, true) == PreemptAction::None && !s.dead);
    assert(s.checkInFlight(3002000, false, false, true) == PreemptAction::Nudge && !s.dead);
    assert(s.checkInFlight(3002100, true, true, true) == PreemptAction::Completed && s.loadedRing == 1 && s.nudgeCount == 1);
    s.beginSwitch(0, 4000000);
    assert(!s.nudgeCount && run(7000000, &nudges) < 7150000 && nudges == 4);

    // Something still runs in between: not stuck.
    s.reset(0);
    s.beginSwitch(1, 0);
    for (uint64_t now = 4000; now < 1000000; now += 4000)
        assert(s.checkInFlight(now, false, false, now % 8000 == 0) == PreemptAction::None);
    assert(s.nextLookUs(20000) == 10000 && s.nextLookUs(400000) == 50000);
    assert(s.checkInFlight(1000000, true, true, false) == PreemptAction::Completed && s.timeoutsInRow == 0);
    // The stop bit goes first, the interrupt says that the CP is done. Without one the bit has to stay clear.
    s.reset(0);
    s.beginSwitch(1, 0);
    assert(s.checkInFlight(200, true, false, false) == PreemptAction::None && s.armed && s.nextLookUs(200) == 2000);
    assert(s.checkInFlight(230, true, true, false) == PreemptAction::Completed && s.loadedRing == 1 && s.lastSwitchUs == 230);
    s.beginSwitch(0, 1000);
    assert(s.checkInFlight(1200, true, false, true) == PreemptAction::None);
    assert(s.checkInFlight(1300, false, false, false) == PreemptAction::None);
    assert(s.checkInFlight(3250, true, false, true) == PreemptAction::None && s.loadedRing == 1);
    assert(s.checkInFlight(53000, true, false, true) == PreemptAction::None && s.nextLookUs(53000) == 2000);
    assert(s.checkInFlight(53250, true, false, true) == PreemptAction::Completed && s.loadedRing == 0 && s.untold == 1);
    s.untoldUs = 2000;
    s.beginSwitch(1, 60000);
    assert(s.checkInFlight(64000, true, false, true) == PreemptAction::None);
    assert(s.checkInFlight(66000, true, false, true) == PreemptAction::Completed && s.untold == 2);
    s.timeoutsInRow = 1;

    // Busy with something for seconds: nothing to nudge, it may still end.
    assert(s.timeoutsInRow == 1);
    s.reset(0);
    s.beginSwitch(1, 0);
    assert(s.checkInFlight(4900000, false, false, false) == PreemptAction::None);
    assert(s.checkInFlight(5000000, false, false, false) == PreemptAction::TimeoutDead && s.timeoutsInRow == 2);
    s.reset(0);
    s.beginSwitch(1, 0);
    assert(s.checkInFlight(4900000, true, true, false) == PreemptAction::Completed && s.timeoutsInRow == 0 && s.timeouts == 3);
    return 0;
}

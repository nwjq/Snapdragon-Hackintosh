// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AcerBlank.h"
#include <cassert>

using namespace acer_blank;

struct Display {
    uint32_t values[ctlFlush / 4 + 1] = {};
    unsigned flushes = 0, waits = 0;
    bool missFirst = false;

    Display() {
        write(vig(0) + format, 0x237ff);
        write(vig(1) + format, 0x236ff);
        write(vig(0) + color, 42);
    }
    void barrier() {}
    void pause() {
        ++waits;
        if (!missFirst || flushes > 1) values[ctlFlush / 4] = 0;
    }
    uint32_t read(uint32_t off) { return values[off / 4]; }
    void write(uint32_t off, uint32_t val) {
        if (off == ctlFlush) {
            assert(val == pipes);
            ++flushes;
        }
        values[off / 4] = val;
    }
};

struct Pipe {
    unsigned te = 1, count = 1300, ms = 0;
    bool busy = false, ignoreOff = false, stalled = false;
    bool idle() const { return !busy; }
    uint32_t engine() const { return te; }
    void engine(uint32_t value) { if (value || !ignoreOff) te = value; }
    uint32_t frame() const { return count; }
    void pause() { if (++ms % 17 == 0 && te && !stalled) ++count; }
};

static void checkTiming()
{
    Timing t;
    Pipe p;
    p.busy = true;
    t.set(p, true);
    assert(!t.stopped && p.te);
    p.busy = false;
    t.set(p, true);
    t.set(p, true);
    for (int i = 0; i < 1700; ++i) p.pause();
    assert(t.stopped && !p.te && p.count == t.stopFrame);
    t.set(p, false);
    t.set(p, false);
    assert(p.te && !t.stopped && t.stops == 1 && t.starts == 1);
    assert(t.restartFrame == t.stopFrame && p.count == t.stopFrame + 1);
    p.stalled = true;
    t.set(p, true);
    const auto start = p.ms;
    t.set(p, false);
    assert(p.ms - start == 42 && t.faults == 1 && !t.stopped && p.te);
    t.set(p, true);
    assert(!t.stopped && p.te);
    Timing refused;
    p.ignoreOff = true;
    refused.set(p, true);
    assert(p.te && !refused.stopped && refused.faults == 1);
}

int main()
{
    checkTiming();
    WakeLight light;
    light.off(10000);
    assert(!light.defer(10001, 20, 7, 221)); // display only
    assert(!light.defer(9999, 20, 7, 221));
    assert(light.defer(70000, 20, 7, 221));
    assert(!light.tick(4, 7));
    assert(!light.tick(50, 8));
    assert(!light.tick(229, 9));
    assert(light.tick(230, 10) == 221 && !light.tick(231, 11));
    assert(light.defer(70000, 30, 7, 222));
    assert(!light.tick(449, 7) && light.tick(450, 7) == 222);
    assert(light.defer(70000, 40, 7, 223));
    light.off(70000);
    assert(!light.tick(500, 8)); // screen turned off again
    State s;
    Display d;
    assert(s.change(d, true) && s.change(d, true) && d.flushes == 1);
    for (unsigned i = 0; i < 2; ++i) {
        assert(d.read(vig(i) + format) & solid);
        assert(d.read(vig(i) + color) == 0xff000000);
    }
    d.write(vig(1) + format, 0x277ff); // subsequent flip
    assert(s.change(d, false) && s.change(d, false) && d.flushes == 2);
    assert(!s.active && d.read(vig(0) + format) == 0x237ff && d.read(vig(0) + color) == 42);
    assert(d.read(vig(1) + format) == 0x277ff && d.read(vig(1) + color) == 0);
    assert(!s.change(d, true) && d.flushes == 2);
    d.write(vig(1) + format, 0x236ff);
    d.values[ctlFlush / 4] = 1;
    assert(s.change(d, true) && d.flushes == 3 && d.waits == 4);
    assert(s.change(d, false));

    Display pending;
    pending.missFirst = true;
    pending.values[ctlFlush / 4] = 8;
    assert(!s.change(pending, true) && pending.waits == 24);
    assert(!s.active && pending.flushes == 0 && pending.read(ctlFlush) == 8);
    assert(pending.read(vig(0) + color) == 42 && pending.read(vig(0) + format) == 0x237ff);

    Display delayed;
    delayed.missFirst = true;
    assert(!s.change(delayed, true) && !s.active && s.failures == 1);
    assert(delayed.waits == 25 && delayed.read(vig(0) + color) == 42);
    assert(delayed.read(vig(0) + format) == 0x237ff && delayed.read(vig(1) + format) == 0x236ff);
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AcerBlank.h"
#include <cassert>
#include <initializer_list>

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

static void checkScaledBlank()
{
    for (unsigned width : {2288u, 2704u, 3024u, 3600u}) {
        Display d;
        State s;
        const unsigned src = (width * 5 / 8 << 16) | (width / 2);
        const unsigned dst = (1600u << 16) | 1280u;
        for (unsigned i = 0; i < 2; ++i) {
            d.write(vig(i) + 0xc, dst);
            d.write(vig(i) + 0x10, i * 1280);
            for (auto off : State::geometry)
                d.write(vig(i) + off, off == 8 ? i * (width / 2) : off == 0xa04 ? 0xa0034401u : src);
        }
        assert(s.change(d, true));
        for (unsigned i = 0; i < 2; ++i) {
            assert(d.read(vig(i) + 0x10) == i * 1280);
            for (auto off : State::geometry)
                assert(d.read(vig(i) + off) == (off == 8 ? 0 : off == 0xa04 ? 0x4400u : dst));
        }
        assert(s.change(d, false));
        for (unsigned i = 0; i < 2; ++i)
            for (auto off : State::geometry)
                assert(d.read(vig(i) + off) == (off == 8 ? i * (width / 2) : off == 0xa04 ? 0xa0034401u : src));
    }
}

static void checkCompressedBlank()
{
    Display d;
    State s;
    for (unsigned i = 0; i < 2; ++i) {
        d.write(vig(i) + format, compressed);
        d.write(vig(i) + opMode, 0x80000001);
    }
    assert(s.change(d, true) && s.active);
    for (unsigned i = 0; i < 2; ++i)
        assert(d.read(vig(i) + format) == (linear | solid) && d.read(vig(i) + opMode) == 0x80000000);
    // One pipe untouched, the other already showing a new linear frame.
    d.write(vig(1) + format, linear);
    assert(s.change(d, false) && !s.active);
    assert(d.read(vig(0) + format) == compressed && d.read(vig(0) + opMode) == 0x80000001);
    assert(d.read(vig(1) + format) == linear && d.read(vig(1) + opMode) == 0x80000000);
    // The next blank starts from linear pipes and must not bring compression back.
    d.write(vig(0) + format, linear);
    d.write(vig(0) + opMode, 0x80000000);
    assert(s.change(d, true) && s.change(d, false));
    assert(d.read(vig(0) + format) == linear && d.read(vig(0) + opMode) == 0x80000000);
}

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
    checkScaledBlank();
    checkCompressedBlank();
    WakeLight light;
    assert(!light.defer(0, 1, 0, 221)); // initial boot
    light.off(10000);
    assert(light.defer(10001, 20, 7, 221)); // display only
    assert(!light.tick(10, 8) && !light.tick(339, 9) && !light.step);
    assert(!light.tick(340, 10) && light.step == 1);
    assert(light.tick(485, 14) == 221);
    light.off(10000);
    assert(!light.defer(9999, 20, 7, 221));
    assert(light.defer(70000, 20, 7, 221));
    assert(!light.tick(4, 7));
    assert(!light.tick(50, 8));
    assert(!light.tick(1029, 9) && !light.step);
    assert(!light.tick(1030, 10) && light.step == 1);
    assert(light.tick(1174, 10) == 221 && !light.tick(1190, 11));
    light.off(10000);
    assert(light.defer(70000, 30, 7, 222));
    assert(!light.tick(1279, 7) && !light.step);
    assert(!light.tick(1280, 7) && light.tick(1424, 7) == 222);
    light.off(10000);
    assert(light.defer(24000, 40, 7, 223));
    assert(!light.tick(10, 8) && !light.tick(549, 9) && !light.step);
    assert(!light.tick(550, 9) && light.step == 1);
    assert(!light.tick(630, 9) && light.step == 6);
    light.off(70000);
    assert(!light.started && !light.tick(800, 8)); // screen turned off mid-ramp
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

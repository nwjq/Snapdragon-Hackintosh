#include "AcerUsbResume.h"
#include <cassert>
#include <cstdio>
using namespace acer_usb;
static uint32_t port(unsigned state, bool on = true) { return (on ? 0xe03u : 0x200u) | (state << 5); }

int main()
{
    // Whatever the polling phase, the bus stays quiet and the signal lasts long enough.
    for (unsigned period = 1; period <= 7; ++period) {
        for (unsigned phase = 0; phase < period; ++phase) {
            Resume r;
            unsigned state = 0;
            uint64_t signal = 0, finish = 0;
            for (uint64_t t = 1000 - phase; t < 1100; t += period) {
                if (t >= 1000 && !signal) state = 3;
                const auto a = r.step(port(state), t, false);
                if (a == Resume::Signal) { assert(!signal); signal = t; state = 15; }
                if (a == Resume::Finish) { assert(!finish); finish = t; state = 0; }
            }
            assert(signal >= 1012 && signal <= 1012 + 2 * period);
            assert(finish - signal >= 20 && finish - signal <= 22 + period);
        }
    }
    // A real sleep, an unplug and a resume the device started are left alone.
    Resume r;
    for (uint64_t t = 1; t < 100; ++t) assert(r.step(port(3), t, true) == Resume::None);
    for (uint64_t t = 100; t < 200; ++t) assert(r.step(port(3, false), t, false) == Resume::None);
    for (uint64_t t = 200; t < 300; ++t) assert(r.step(port(15), t, false) == Resume::None);
    // An unplug in the middle starts over.
    assert(r.step(port(3), 300, false) == Resume::None && r.step(port(3), 312, false) == Resume::Signal);
    assert(r.step(port(5, false), 320, false) == Resume::None && r.step(port(3), 400, false) == Resume::None);
    assert(r.step(port(3), 411, false) == Resume::None && r.step(port(3), 412, false) == Resume::Signal);

    // Lost after the wake: two resets, 2 and 5 seconds in, then stop.
    const auto run = [](bool before, uint64_t backAt) {
        Rescue s;
        unsigned resets = 0;
        for (uint64_t t = 1; t < 100; ++t) assert(!s.step(port(before ? 0 : 5, before), t, false));
        for (uint64_t t = 100; t < 200; ++t) assert(!s.step(port(5, false), t, true));
        for (uint64_t t = 200; t < 20000; ++t) {
            if (s.step(port(t >= backAt ? 0 : 5, t >= backAt), t, false)) {
                assert(t == (resets ? 5200u : 2200u));
                ++resets;
            }
        }
        return resets;
    };
    assert(run(true, 700) == 0);
    assert(run(true, 3000) == 1);
    assert(run(true, 100000) == 2);
    assert(run(false, 100000) == 0);
    puts("usb resume timing OK");
}

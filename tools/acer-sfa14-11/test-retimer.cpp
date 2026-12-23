// SPDX-License-Identifier: BSD-2-Clause-Patent
#define ACER_RETIMER_TEST
#include "AcerRetimer.h"
#include <cassert>
#include <map>

using namespace acer_retimer;

struct Board {
    std::map<uint16_t, bool> level{{reset, true}, {v33, true}, {v18, true}, {v115, true}};
    unsigned clock = 0, resetAt = 0, railAt = 0, configs = 0, failConfig = 0, failSet = 0;
    bool configured = true;

    bool high(uint16_t pin) { return level.at(pin); }
    bool set(uint16_t pin, bool on)
    {
        if (failSet && !--failSet) return false;
        // Reset is held whenever a supply changes, and 3.3 V comes first.
        if (pin != reset) assert(!level[reset] || level[pin] == on);
        if (on && (pin == v18 || pin == v115)) assert(level[v33] && clock - railAt >= railMs);
        if (on && pin == v33) railAt = clock;
        if (on && pin == reset) { assert(level[v33] && level[v18] && level[v115]); resetAt = clock; }
        if (!on) configured = false;
        level[pin] = on;
        return true;
    }
    void pause(unsigned ms) { clock += ms; }
    bool configure()
    {
        assert(level[reset] && clock - resetAt >= bootMs);
        ++configs;
        if (failConfig) { --failConfig; return false; }
        return configured = true;
    }
    bool all(bool on) const
    {
        for (auto &p : level) if (p.second != on) return false;
        return true;
    }
};

int main()
{
    Board io;
    Power p;
    assert(p.set(io, true) && !io.configs);
    for (unsigned n = 1; n <= 4; ++n) {
        assert(p.set(io, false) && p.off && io.all(false) && p.set(io, false) && p.offs == n);
        assert(p.set(io, true) && !p.off && io.all(true) && io.configured && p.ons == n && !p.retries);
    }
    // One bad start is retried from cold. Two leave it powered for good.
    io.failConfig = 1;
    assert(p.set(io, false) && p.set(io, true) && p.retries == 1 && !p.bad);
    io.failConfig = 2;
    assert(p.set(io, false) && !p.set(io, true) && p.bad && !p.off && io.all(true));
    assert(!p.set(io, false) && io.all(true));
    // A failed write while cutting brings everything back.
    Board half;
    Power q;
    half.failSet = 3;
    assert(q.set(half, false) && !q.off && half.all(true) && half.configured && !q.offs);
    // Never start from an unknown state.
    Board other;
    other.level[v18] = false;
    Power r;
    assert(!r.set(other, false) && r.bad && other.level[v33]);
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EAudioStandby.h"
#include <cassert>

using namespace x1e_audio;

static void one(uint32_t mask, int failOff, int failOn)
{
    AudioClocks clocks{};
    for (unsigned i = 0; i < AudioClocks::count; ++i)
        clocks.rate[i] = {i == 4 ? 9600000u : 19200000u, i == 3 ? 0u : 1u};
    uint32_t live = mask | 3u;
    unsigned prevOff = AudioClocks::count, nextOn = 0;
    bool hitOff = false, hitOn = false;
    auto vote = [&](unsigned i, uint32_t hz, uint32_t attr) {
        const auto bit = AudioClocks::bit(i);
        assert(mask & bit);
        if (!hz) {
            assert(!attr && (live & bit) && i < prevOff);
            prevOff = i;
            if ((int)i == failOff) {
                hitOff = true;
                return false;
            }
            live &= ~bit;
        } else {
            assert(hz == clocks.rate[i].hz && attr == clocks.rate[i].attr);
            assert(!(live & bit) && i >= nextOn);
            if ((int)i == failOn && !hitOn) {
                hitOn = true;
                return false;
            }
            nextOn = i + 1;
            live |= bit;
        }
        return true;
    };
    assert(!clocks.release(mask, vote)); // no MACRO or DCODEC
    const bool released = clocks.release(live, vote);
    assert(released == !hitOff);
    if (!hitOff) {
        assert(live == 3 && clocks.pending == mask);
        if (mask) assert(!clocks.release(mask | 3u, vote));
    }
    assert((live | clocks.pending) == (mask | 3u));
    if (!clocks.restore(vote)) assert(clocks.pending && clocks.restore(vote));
    assert(!clocks.pending && live == (3u | mask));
    assert(clocks.restore(vote));
}

int main()
{
    for (unsigned m = 0; m < 2048; ++m) one(m << 2u, -1, -1);
    for (int i = -1; i < 11; ++i)
        for (int j = -1; j < 11; ++j)
            one(0x1ffc, i, j);
}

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
    unsigned prevOff = AudioClocks::count + 2, nextOn = 0;
    bool hitOff = false, hitOn = false;
    auto vote = [&](unsigned i, uint32_t hz, uint32_t attr) {
        const bool core = i >= AudioClocks::count;
        const auto bit = core ? 1u << (i - AudioClocks::count) : AudioClocks::bit(i);
        assert(core || (mask & bit));
        if (!hz) {
            // Clocks in reverse, then DCODEC, then MACRO.
            const unsigned at = core ? i - AudioClocks::count : i + 2;
            assert(!attr && (live & bit) && at < prevOff);
            assert(!core || !(live & ~3u));
            prevOff = at;
            if ((int)i == failOff) {
                hitOff = true;
                return false;
            }
            live &= ~bit;
        } else {
            const unsigned at = core ? i - AudioClocks::count : i + 2;
            if (core) assert(hz == 1 && !attr);
            else assert((live & 3u) == 3u && hz == clocks.rate[i].hz && attr == clocks.rate[i].attr);
            assert(!(live & bit) && at >= nextOn);
            if ((int)i == failOn && !hitOn) {
                hitOn = true;
                return false;
            }
            nextOn = at + 1;
            live |= bit;
        }
        return true;
    };
    assert(!clocks.release(mask, vote)); // no MACRO or DCODEC
    const bool released = clocks.release(live, vote);
    assert(released == !hitOff);
    if (!hitOff) {
        assert(!live && clocks.pending == (mask | 3u));
        assert(!clocks.release(mask | 3u, vote));
    }
    assert((live | clocks.pending) == (mask | 3u));
    if (!clocks.restore(vote)) assert(clocks.pending && clocks.restore(vote));
    assert(!clocks.pending && live == (3u | mask));
    assert(clocks.restore(vote));
}

int main()
{
    for (unsigned m = 0; m < 2048; ++m) one(m << 2u, -1, -1);
    for (int i = -1; i < 13; ++i)
        for (int j = -1; j < 13; ++j)
            one(0x1ffc, i, j);
}

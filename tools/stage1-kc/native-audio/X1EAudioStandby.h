// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace x1e_audio {
// MACRO and DCODEC (bits 0 and 1) keep LPASS register access valid, and
// while either is held the ADSP keeps CX and the crystal on for the whole
// SoC. Drop them last, once no clock needs them, and take them back first.
// Only release clocks we acquired. Resume with the accepted rate/attribute
// in the original order, before touching SoundWire or restarting a graph.
// vote(i, hz, attr) gets count + 0 for MACRO and count + 1 for DCODEC, with
// hz 1 to hold and 0 to release.
struct AudioClocks {
    static constexpr unsigned count = 11;
    static constexpr uint32_t bit(unsigned i) { return 4u << i; }
    struct Rate { uint32_t hz, attr; } rate[count]{};
    uint32_t pending = 0;

    template<class Vote>
    bool restore(Vote vote)
    {
        for (unsigned i = 0; i < 2; ++i) {
            if (!(pending & (1u << i))) continue;
            if (!vote(count + i, 1, 0)) return false;
            pending &= ~(1u << i);
        }
        for (unsigned i = 0; i < count; ++i) {
            if (!(pending & bit(i))) continue;
            if (!vote(i, rate[i].hz, rate[i].attr)) return false;
            pending &= ~bit(i);
        }
        return true;
    }

    template<class Vote>
    bool release(uint32_t active, Vote vote)
    {
        if (pending || (active & 3u) != 3u) return false;
        for (unsigned i = count; i-- > 0;) {
            if (!(active & bit(i))) continue;
            if (!rate[i].hz || !vote(i, 0, 0)) {
                restore(vote);
                return false;
            }
            pending |= bit(i);
        }
        for (unsigned i = 2; i-- > 0;) {
            if (!vote(count + i, 0, 0)) {
                restore(vote);
                return false;
            }
            pending |= 1u << i;
        }
        return true;
    }
};
}

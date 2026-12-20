// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace x1e_power {
enum Mode : uint32_t { legacy = 0, normal = 1, saver = 2 };

inline uint64_t interactionNs(uint32_t mode)
{
    return mode == saver ? 96000000ULL : mode == normal ? 160000000ULL : 550000000ULL;
}

// A busy core determines the latency budget. Keep spare clusters free
// to idle even when the compositor is presenting at 120 Hz.
inline uint32_t cpuLevel(uint32_t mode, const uint32_t khz[13], uint32_t current,
                         uint32_t peak, uint32_t sum, bool first, bool second,
                         bool input, bool animation, bool frame)
{
    const bool eco = mode == saver;
    const uint32_t cap = eco ? 8u : 12u;
    if (peak >= 85u || sum >= 240u)
        return cap;
    const bool interactive = input || animation;
    // Scale demand with the actual operating point. Re-evaluate the
    // busiest core independently on each 4-core frequency domain.
    const uint32_t margin = eco ? 135u : 160u;
    const uint64_t need = (uint64_t)khz[current] * peak * margin / 10000u;
    uint32_t level = 0;
    while (level < cap && khz[level] < need)
        ++level;
    uint32_t floor = 0;
    if (interactive && first) {
        floor = eco ? (peak >= 55u ? 8u : 5u) : (peak >= 55u ? 12u : 8u);
    } else if (interactive && second && (sum >= 12u || peak >= 8u)) {
        floor = eco ? 4u : 6u;
    } else if (frame && first) {
        floor = eco ? 3u : 5u;
    }
    return level < floor ? floor : level;
}

inline uint32_t gpuFloor(uint32_t mode, uint32_t busyPct, bool input)
{
    if (mode == saver)
        return busyPct >= 40u ? 8u : input ? 6u : 4u;
    return busyPct >= 40u ? 11u : busyPct >= 22u ? 9u : input ? 8u : 6u;
}
} // namespace x1e_power

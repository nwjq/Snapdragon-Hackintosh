/* SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 * X1EDecSlots.h — decoder session placement in the VPU IOVA space.
 * Two windows fit one 4K session each. A session up to 1920x1088 takes half a window, so paused
 * wallpaper video and several web players can keep hardware decode at the same time.
 */
#pragma once

#include <stdint.h>

namespace x1e_vpu33 {

static constexpr uint32_t kDecWindows     = 2u;
static constexpr uint32_t kMaxDecSessions = kDecWindows * 2u;   /* slot = half * kDecWindows + window */
static constexpr uint32_t kDecWinBase[kDecWindows] = { 0x40000000u, 0xAA000000u };
static constexpr uint32_t kDecWinEnd[kDecWindows]  = { 0x7E000000u, 0xE0000000u }; /* 992 MiB + 864 MiB */
static constexpr uint32_t kDecHalfPixels  = 1920u * 1088u;

struct DecPlace {
    uint32_t slot = kMaxDecSessions;
    uint32_t base = 0u, end = 0u;
};

/* used[i]: 0 free, 1 half window, 2 whole window. Closed sessions whose DMA is still pinned count as used. */
static inline bool decPlaceSession(const uint8_t (&used)[kMaxDecSessions], uint32_t codedW, uint32_t codedH,
                                   DecPlace &out)
{
    const bool whole = uint64_t(codedW) * codedH > kDecHalfPixels;
    uint32_t best = kDecWindows;
    for (uint32_t w = 0; w < kDecWindows; ++w) {
        const uint8_t lo = used[w], hi = used[w + kDecWindows];
        if (lo == 2u || (lo && hi) || (whole && (lo || hi))) continue;
        if (best == kDecWindows) best = w;
        if (!whole && (lo || hi)) { best = w; break; }   /* share a window, keep the other free for 4K */
    }
    if (best == kDecWindows) return false;
    const uint32_t mid = kDecWinBase[best] + (kDecWinEnd[best] - kDecWinBase[best]) / 2u;
    const bool high = !whole && used[best];
    out.slot = high ? best + kDecWindows : best;
    out.base = high ? mid : kDecWinBase[best];
    out.end  = (whole || high) ? kDecWinEnd[best] : mid;
    return true;
}

} /* namespace x1e_vpu33 */

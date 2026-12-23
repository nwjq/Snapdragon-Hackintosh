/* SPDX-License-Identifier: BSD-2-Clause-Patent
 *
 * X1EDecSlots.h — where a decoder session goes in the address space of the video engine. A session takes what its pictures need, so
 * that how many fit depends on their size: three of 4K, or eight of 1080p, paused ones included.
 */
#pragma once

#include <stdint.h>

namespace x1e_vpu33 {

static constexpr uint32_t kDecWindows     = 2u;
static constexpr uint32_t kMaxDecSessions = 8u;                  /* the firmware takes 16 (Linux iris, max_session_count) */
static constexpr uint32_t kDecWinBase[kDecWindows] = { 0x40000000u, 0xAA000000u };
static constexpr uint32_t kDecWinEnd[kDecWindows]  = { 0x7E000000u, 0xE0000000u }; /* 992 MiB + 864 MiB */

struct DecSpan {
    uint32_t base = 0u, end = 0u;
};

/* The first gap of that many bytes between the spans in use, 0 if there is none. Closed sessions whose DMA is still pinned count as
 * in use. */
static inline uint32_t decFindRoom(const DecSpan *used, uint32_t count, uint32_t bytes)
{
    for (uint32_t w = 0; bytes && w < kDecWindows; ++w) {
        uint64_t at = kDecWinBase[w];
        for (uint32_t i = 0; i < count && at + bytes <= kDecWinEnd[w];) {
            if (used[i].base < at + bytes && at < used[i].end) {
                at = used[i].end;
                i = 0;
            } else {
                ++i;
            }
        }
        if (at + bytes <= kDecWinEnd[w]) return static_cast<uint32_t>(at);
    }
    return 0u;
}

} /* namespace x1e_vpu33 */

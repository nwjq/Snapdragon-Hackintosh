// SPDX-License-Identifier: MIT
// X1E80100 firmware power records. The power firmware keeps two rings in the
// reserved "pld-pep" region that the public x1e80100 device tree names at
// 0x81f30000: one record every 100 ms and one every second, 10 mW per count.
// Read only. Layout checked on the SFA14-11 against the battery gauge.
#pragma once
#include <stdint.h>

namespace x1e_power_meter {

constexpr uint64_t kPhys = 0x81f30000ULL;
constexpr uint32_t kSize = 0x6000u;
constexpr uint32_t kRecordBytes = 40u;
constexpr uint32_t kRecordHalves = kRecordBytes / 2u;
constexpr uint16_t kInvalid = 0xffffu;

struct Ring {
    uint32_t head;     // records written since boot, not wrapped
    uint32_t records;
    uint32_t capacity;
    uint32_t periodMs;
};
constexpr Ring kFast = { 0x0130u, 0x0138u, 256u, 100u };
constexpr Ring kSlow = { 0x2938u, 0x2940u, 128u, 1000u };
static_assert(kSlow.records + kSlow.capacity * kRecordBytes <= kSize, "ring leaves the region");

enum Channel : unsigned { Cpu0, Cpu1, Cpu2, Gpu, Sys, Psu, Usbc, kChannels };
constexpr uint8_t kHalf[kChannels] = { 4, 5, 6, 7, 12, 13, 14 };

struct Average {
    uint32_t head;
    uint32_t samples;
    uint32_t mw[kChannels];
};

// Mean of the newest `want` records. One record of margin at the old end keeps
// the producer from overwriting what is being read; a moved head is accepted
// as long as the span stayed inside the ring.
template <typename Read32>
bool average(const Ring &ring, uint32_t want, Average &out, Read32 read32)
{
    out = {};
    if (!want || want > ring.capacity - 2u) return false;
    const uint32_t head = read32(ring.head);
    if (head == 0u || head == 0xffffffffu) return false;
    if (want > head) want = head;
    uint64_t sum[kChannels] = {};
    for (uint32_t n = 1; n <= want; ++n) {
        const uint32_t base = ring.records + ((head - n) % ring.capacity) * kRecordBytes;
        for (unsigned c = 0; c < kChannels; ++c) {
            const uint32_t word = read32(base + (kHalf[c] / 2u) * 4u);
            const uint16_t raw = (uint16_t)(word >> ((kHalf[c] & 1u) * 16u));
            if (raw == kInvalid) return false;
            sum[c] += raw;
        }
    }
    if (read32(ring.head) - head > ring.capacity - want - 1u) return false;
    out.head = head;
    out.samples = want;
    for (unsigned c = 0; c < kChannels; ++c)
        out.mw[c] = (uint32_t)((sum[c] * 10u + want / 2u) / want);
    return true;
}

} // namespace x1e_power_meter

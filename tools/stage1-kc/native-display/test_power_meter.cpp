// SPDX-License-Identifier: MIT
#include "X1EPowerMeter.h"
#include <cassert>
#include <cstring>
#include <cstdio>
using namespace x1e_power_meter;

static uint32_t mem[kSize / 4];
static void put16(uint32_t off, uint16_t v) { memcpy((char *)mem + off, &v, 2); }
static uint32_t load(uint32_t off) { assert(off % 4 == 0 && off < kSize); return mem[off / 4]; }

int main()
{
    Average a;
    assert(!average(kSlow, 1, a, load)); // never written
    // 300 records, so the ring has wrapped twice; SYS counts 1000 + n.
    for (uint32_t n = 0; n < 300; ++n) {
        const uint32_t base = kSlow.records + (n % kSlow.capacity) * kRecordBytes;
        for (unsigned c = 0; c < kChannels; ++c) put16(base + kHalf[c] * 2, (uint16_t)(c == Sys ? 1000 + n : c));
    }
    mem[kSlow.head / 4] = 300;
    assert(average(kSlow, 1, a, load) && a.mw[Sys] == 12990 && a.mw[Usbc] == Usbc * 10 && a.samples == 1);
    assert(average(kSlow, 10, a, load) && a.mw[Sys] == 12945 && a.head == 300);
    assert(!average(kSlow, 0, a, load) && !average(kSlow, 127, a, load));
    // The producer ran past the oldest record being read.
    unsigned reads = 0;
    auto racing = [&](uint32_t off) { return off == kSlow.head && reads++ ? 300u + 10u : load(off); };
    assert(!average(kSlow, 120, a, racing));
    reads = 0;
    assert(average(kSlow, 60, a, racing));
    put16(kSlow.records + (299 % kSlow.capacity) * kRecordBytes + kHalf[Gpu] * 2, kInvalid);
    assert(!average(kSlow, 1, a, load));
    puts("power meter: ok");
}

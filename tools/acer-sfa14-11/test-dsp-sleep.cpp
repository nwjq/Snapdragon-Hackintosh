// SPDX-License-Identifier: BSD-2-Clause-Patent
#define ACER_DSP_HOST_TEST
#include <cassert>
#include "AcerDspSleep.h"
using namespace acer_dsp;
int main()
{
    const uint64_t hz = 19200000;
    uint32_t rpm[0x400/4]{};
    auto read = [&](unsigned off) { assert(off < sizeof(rpm) && !(off & 3)); return rpm[off/4]; };
    assert(!rpmSample(read, 0, hz).now && !rpmSample(read, 3, hz).now);
    auto *row = rpm + 0x88/4;
    row[0] = 0x20726464;
    auto empty = rpmSample(read, 2, hz);
    assert(interval(empty, rpmSample(read, 2, 2*hz), hz).windowMs == 1000);
    row[1] = 1;
    row[2] = hz;
    row[4] = 2*hz;
    row[6] = hz;
    auto delta = interval(empty, rpmSample(read, 2, 3*hz), hz);
    assert(delta.idleMs == 1000 && delta.entries == 1);
    auto unstable = [&](unsigned off) { return off == 0x8c ? ++row[1] : read(off); };
    assert(!rpmSample(unstable, 2, 3*hz).now);
    // One open interval spans both samples. No new entries over 8 hours.
    auto a = sample({1, hz, hz / 2, 0}, hz * 2);
    auto b = sample({1, hz, hz / 2, 0}, hz * (2 + 28800));
    auto t = interval(a, b, hz);
    assert(t.idleMs == 28800000 && t.windowMs == t.idleMs && !t.entries);
    // Exit or exit followed by another entry.
    assert(interval(a, sample({1, hz, hz * 4, hz * 3}, hz * 5), hz).idleMs == 2000);
    auto c = interval(a, sample({2, hz * 7, hz * 4, hz * 3}, hz * 9), hz);
    assert(c.windowMs == 7000 && c.idleMs == 4000 && c.entries == 1);
    // Missing, reset, inconsistent or overflowing counters.
    assert(!sample({0, hz, 0, hz}, hz).now);
    assert(!sample({2, 0, hz, 0}, hz).now);
    assert(!interval({hz, 0, 23}, {2 * hz, 0, 1}, hz).windowMs);
    assert(!interval(b, a, hz).windowMs && !interval(a, b, 0).windowMs);
    assert(!sample({1, 1, 0, UINT64_MAX}, hz).now);
    assert(!sample({1, 2, 0, 0}, 1).now);
    assert(!interval(a, {3 * hz, 3 * hz, 3}, hz).windowMs);
    assert(!interval(a, {3 * hz, 0, 2}, hz).windowMs);
}

// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// A still picture does not need 120 scans a second. Linux's i915 calls this seamless DRRS. Here the line rate stays, only
// the vertical front porch gets one more frame long, so the panel runs at half its rate, every scan still starts where one
// of the 120 Hz scans would have, and the system never notices. The next frame or cursor move puts the porch back.
//
// The period register is double buffered and latched at the next scan. The first new frame can be 8.3 ms later than at
// 120 Hz, and the following ones are not. Only the display's own thread enters, any thread may leave.
namespace x1e_display {
class IdleRefresh {
public:
    static constexpr uint64_t idleMs = 200;

    // Hw: void lock(), unlock(); void period(unsigned scans); bool allowed().
    template<class Hw>
    bool still(Hw &hw, uint64_t nowMs)
    {
        const uint64_t seen = load(last);
        if (load(half) || nowMs - seen < idleMs || !hw.allowed()) return false;
        hw.lock();
        store(half, 1);
        // Activity is noted before half is read, so one of both sides sees the other.
        const bool keep = load(last) == seen && hw.allowed();
        if (keep) { hw.period(2); ++entries; }
        else store(half, 0);
        hw.unlock();
        return keep;
    }

    template<class Hw>
    void active(Hw &hw, uint64_t nowMs)
    {
        store(last, nowMs);
        if (!load(half)) return;
        hw.lock();
        if (load(half)) { hw.period(1); store(half, 0); }
        hw.unlock();
    }

    bool slow() const { return load(half) != 0; }
    uint32_t entries = 0;

private:
    static uint64_t load(const uint64_t &v) { return __atomic_load_n(&v, __ATOMIC_SEQ_CST); }
    static void store(uint64_t &v, uint64_t value) { __atomic_store_n(&v, value, __ATOMIC_SEQ_CST); }
    uint64_t last = 0, half = 0;
};
} // namespace x1e_display

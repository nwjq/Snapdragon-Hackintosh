// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "X1EIdleRefresh.h"
#include <atomic>
#include <cassert>
#include <mutex>
#include <thread>
struct Hw {
    std::mutex m;
    unsigned scans = 1, writes = 0;
    bool ok = true;
    void lock() { m.lock(); }
    void unlock() { m.unlock(); }
    void period(unsigned n) { assert(scans != n); scans = n; ++writes; }
    bool allowed() { return ok; }
};
int main()
{
    Hw hw; x1e_display::IdleRefresh r;
    r.active(hw, 1000);
    assert(!r.still(hw, 1199) && hw.writes == 0);
    hw.ok = false; assert(!r.still(hw, 1200)); hw.ok = true;
    assert(r.still(hw, 1200) && hw.scans == 2 && r.slow());
    assert(!r.still(hw, 5000) && hw.writes == 1);
    r.active(hw, 5001); assert(hw.scans == 1 && !r.slow());
    r.active(hw, 5002); assert(hw.writes == 2);
    // Two threads: after the last activity the panel is never left at half rate.
    std::atomic<uint64_t> t{10000}; std::atomic<bool> stop{false};
    std::thread tick([&] { while (!stop) r.still(hw, t + 1000000); });
    for (int i = 0; i < 200000; ++i) { r.active(hw, ++t); }
    stop = true; tick.join(); r.active(hw, ++t); assert(hw.scans == 1 && !r.slow());
}

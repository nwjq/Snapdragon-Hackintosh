// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "AcerUsbGate.h"
#include <assert.h>
#include <atomic>
#include <stdio.h>
#include <thread>
#include <vector>

struct Clock {
    std::atomic<bool> running{true};
    void on() { std::this_thread::yield(); assert(!running.exchange(true)); }
    void off() { assert(running.exchange(false)); std::this_thread::yield(); }
    uintptr_t mask() { return 0; }
    void unmask(uintptr_t) {}
    void relax() { std::this_thread::yield(); }
};

int main()
{
    acer_usb::ClockGate gate;
    Clock clock;
    // Plain order.
    assert(gate.tryEnter() && !gate.close(clock)); // somebody is inside
    gate.leave();
    assert(gate.close(clock) && gate.closed() && !clock.running && !gate.close(clock));
    assert(!gate.tryEnter() && !clock.running);    // a periodic reader neither gets in nor starts the clocks
    gate.enter(clock);
    assert(clock.running && !gate.closed() && gate.opens == 1 && gate.closes == 1);
    gate.leave();

    // An access never sees a stopped clock.
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> entered{0}, skipped{0};
    std::vector<std::thread> all;
    for (int i = 0; i < 4; ++i)
        all.emplace_back([&] {
            while (!stop) { gate.enter(clock); assert(clock.running); ++entered; gate.leave(); std::this_thread::yield(); }
        });
    for (int i = 0; i < 2; ++i)
        all.emplace_back([&] {
            while (!stop) { if (gate.tryEnter()) { assert(clock.running); gate.leave(); } else ++skipped; std::this_thread::yield(); }
        });
    all.emplace_back([&] { while (!stop) { gate.close(clock); std::this_thread::yield(); } });
    std::this_thread::sleep_for(std::chrono::milliseconds(800));
    stop = true;
    for (auto &t : all) t.join();
    assert(gate.closes > 100 && gate.closes - gate.opens <= 1 && entered > 1000);
    printf("usb gate ok: %u closes, %llu accesses, %llu skipped\n", gate.closes, (unsigned long long)entered, (unsigned long long)skipped);
}

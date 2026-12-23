// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Clock gate of a USB controller that has nothing to do. Accesses of the system bring the clocks back first, the periodic
// ones skip the controller.
namespace acer_usb {
class ClockGate {
    static constexpr uint32_t Off = 1u << 31, Busy = 1u << 30;
    uint32_t word = 0; // number of accesses under way, and the two bits above
    uint32_t load() const { return __atomic_load_n(&word, __ATOMIC_SEQ_CST); }

public:
    uint32_t closes = 0, opens = 0;

    // Hardware: void on(), void off(), uintptr_t mask(), void unmask(uintptr_t), void relax(). on() may run in an
    // interrupt handler and must not sleep. The switch runs with interrupts masked, nobody can wait on its own CPU.
    template<class Hardware>
    void enter(Hardware &h)
    {
        __atomic_fetch_add(&word, 1u, __ATOMIC_SEQ_CST);
        for (uint32_t seen; (seen = load()) & (Off | Busy);) {
            const uintptr_t was = h.mask();
            if (!(seen & Busy) && __atomic_compare_exchange_n(&word, &seen, seen | Busy, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
                h.on();
                ++opens;
                __atomic_fetch_and(&word, ~(Off | Busy), __ATOMIC_SEQ_CST);
            }
            h.unmask(was);
            h.relax();
        }
    }

    bool tryEnter()
    {
        if (!(__atomic_fetch_add(&word, 1u, __ATOMIC_SEQ_CST) & (Off | Busy))) return true;
        leave();
        return false;
    }

    void leave() { __atomic_fetch_sub(&word, 1u, __ATOMIC_SEQ_CST); }

    // Fails while anybody is inside.
    template<class Hardware>
    bool close(Hardware &h)
    {
        const uintptr_t was = h.mask();
        uint32_t none = 0;
        const bool won = __atomic_compare_exchange_n(&word, &none, Off | Busy, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
        if (won) {
            h.off();
            ++closes;
            __atomic_fetch_and(&word, ~Busy, __ATOMIC_SEQ_CST);
        }
        h.unmask(was);
        return won;
    }

    bool closed() const { return load() & Off; }
};
} // namespace acer_usb

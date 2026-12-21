// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// PORTSC fields and link states per xHCI 5.4.8, bus timing per USB 2.0 7.1.7.6 and 7.1.7.7.
namespace acer_usb {
constexpr unsigned linkState(uint32_t portsc) { return (portsc >> 5) & 15u; }
constexpr bool attached(uint32_t portsc) { return (portsc & 3u) == 3u; }

// The host parks a high-speed root port in U3 while it enumerates, and leaves it there. A device needs 3 ms of idle bus to
// notice, 10 ms at most. Resume signaling that starts sooner reaches a link still at high speed: the connection then flaps
// for about 100 ms and the port ends up empty.
struct Resume {
    enum Action { None, Signal, Finish };
    static constexpr uint64_t quietMs = 12, signalMs = 22, recoverMs = 12;
    uint64_t parked = 0, signaled = 0;

    Action step(uint32_t portsc, uint64_t now, bool sleeping)
    {
        const unsigned state = linkState(portsc);
        if (!attached(portsc) || sleeping || (state != 3u && state != 15u)) {
            parked = signaled = 0;
            return None;
        }
        if (signaled) {
            if (now - signaled < signalMs) return None;
            signaled = 0;
            return state == 15u ? Finish : None;
        }
        if (state != 3u) return None; // the device woke it, the controller finishes that
        if (!parked) { parked = now; return None; }
        if (now - parked < quietMs) return None;
        parked = 0;
        signaled = now;
        return Signal;
    }
};

// Last resort after a wake: a port that had a device before the sleep and still has none gets its PHY reset.
struct Rescue {
    static constexpr uint64_t firstMs = 2000, nextMs = 3000;
    static constexpr unsigned limit = 2;
    bool had = false, slept = false;
    uint64_t woke = 0;
    unsigned tries = 0;

    bool step(uint32_t portsc, uint64_t now, bool sleeping)
    {
        if (sleeping) { slept = true; return false; }
        if (slept) { slept = false; woke = now; tries = 0; }
        if (!woke) { had = attached(portsc); return false; }
        const uint64_t due = firstMs + nextMs * tries;
        if (now - woke < due) return false;
        if (attached(portsc) || !had || tries >= limit) { woke = 0; return false; }
        ++tries;
        return true;
    }
};
} // namespace acer_usb
